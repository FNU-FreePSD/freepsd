#include "internal.h"

static unsigned hash(const char *name) {
  unsigned n = 0;
  while (*name)
    n = n * 31 + (unsigned char)*name++;
  return n % CPP_BUCKETS;
}

struct macro *lookup(struct context *ctx, const char *name) {
  for (struct macro *m = ctx->macros[hash(name)]; m; m = m->next)
    if (!strcmp(m->name, name))
      return m;
  return NULL;
}

static int builtin(const char *name) {
  return !strcmp(name, "__FILE__") || !strcmp(name, "__LINE__");
}

static struct macro **slot(struct context *ctx, struct token *t) {
  if (!identifier(t) || is(t, "defined") || builtin(t->value.text))
    fail(ctx, t, "expected a valid macro name");
  struct macro **p = &ctx->macros[hash(t->value.text)];
  while (*p && !is(t, (*p)->name))
    p = &(*p)->next;
  return p;
}

void undefine(struct context *ctx, struct token *t) {
  struct macro **p = slot(ctx, t);
  if (t->next)
    fail(ctx, t->next, "extra tokens after #undef");
  if (*p)
    *p = (*p)->next;
}

static int parameter(const struct macro *m, const struct token *t) {
  int index = 0;
  for (struct token *p = m->parameters; p; p = p->next, index++)
    if (is(t, p->value.text))
      return index;
  return -1;
}

static int same_tokens(struct token *a, struct token *b) {
  for (; a && b; a = a->next, b = b->next)
    if (!is(a, b->value.text))
      return 0;
  return !a && !b;
}

static int paste_operator(const struct token *t) {
  return is(t, "##") || is(t, "%:%:");
}

static int hash_operator(const struct token *t) {
  return is(t, "#") || is(t, "%:");
}

void define(struct context *ctx, struct token *name) {
  struct macro **p = slot(ctx, name);
  struct macro *m = allocate(ctx, sizeof(*m));
  struct token *t = name->next;
  m->name = name->value.text;
  if (is(t, "(") && !t->value.leading_space) {
    m->function = 1;
    t = t->next;
    struct token **tail = &m->parameters;
    if (!is(t, ")")) {
      for (;;) {
        if (is(t, "...")) {
          m->variadic = 1;
          *tail = make_token(ctx, CPP_IDENTIFIER, "__VA_ARGS__");
          m->count++;
          t = t->next;
          break;
        }
        if (!identifier(t) || is(t, "__VA_ARGS__") || parameter(m, t) >= 0)
          fail(ctx, t, "invalid or duplicate macro parameter");
        *tail = clone(ctx, t);
        tail = &(*tail)->next;
        m->count++;
        t = t->next;
        if (!is(t, ","))
          break;
        t = t->next;
      }
    }
    if (!is(t, ")"))
      fail(ctx, t, "expected ')' after macro parameters");
    t = t->next;
  }
  m->body = t;
  for (; t; t = t->next) {
    if (paste_operator(t) && (t == m->body || !t->next || paste_operator(t->next)))
      fail(ctx, t, "invalid position for ##");
    if (m->function && hash_operator(t) && parameter(m, t->next) < 0)
      fail(ctx, t, "expected a macro parameter after #");
    if (!m->variadic && is(t, "__VA_ARGS__"))
      fail(ctx, t, "__VA_ARGS__ outside a variadic macro");
  }
  if (*p) {
    if ((*p)->function != m->function || (*p)->variadic != m->variadic ||
        !same_tokens((*p)->parameters, m->parameters) || !same_tokens((*p)->body, m->body))
      report(ctx, name, 1, "macro redefined");
    m->next = (*p)->next;
  }
  *p = m;
}

static int hidden(const struct hide *set, const struct macro *m) {
  for (; set; set = set->next)
    if (set->macro == m)
      return 1;
  return 0;
}

static struct hide *add_hide(struct context *ctx, struct hide *set, const struct macro *m) {
  if (hidden(set, m))
    return set;
  struct hide *entry = allocate(ctx, sizeof(*entry));
  entry->macro = m;
  entry->next = set;
  return entry;
}

static struct hide *intersection(struct context *ctx, struct hide *a, struct hide *b) {
  struct hide *set = NULL;
  for (; a; a = a->next)
    if (hidden(b, a->macro))
      set = add_hide(ctx, set, a->macro);
  return set;
}

static struct token *stringify(struct context *ctx, struct token *arg) {
  size_t len = 3;
  for (struct token *t = arg; t; t = t->next)
    len += 2 * strlen(t->value.text) + 1;
  char *text = allocate(ctx, len), *p = text;
  *p++ = '"';
  for (struct token *t = arg; t; t = t->next) {
    if (t != arg && t->value.leading_space)
      *p++ = ' ';
    int quote = t->value.kind == CPP_STRING || t->value.kind == CPP_CHARACTER;
    for (const char *s = t->value.text; *s; s++) {
      if (quote && (*s == '"' || *s == '\\'))
        *p++ = '\\';
      *p++ = *s;
    }
  }
  *p++ = '"';
  *p = 0;
  return make_token(ctx, CPP_STRING, text);
}

static struct token *predefined(struct context *ctx, struct token *t) {
  if (is(t, "__LINE__")) {
    char *text = allocate(ctx, 16);
    snprintf(text, 16, "%u", t->value.location.line);
    return make_token(ctx, CPP_NUMBER, text);
  }
  const char *file = t->value.location.file;
  char *text = allocate(ctx, 2 * strlen(file) + 3), *p = text;
  *p++ = '"';
  for (; *file; file++) {
    if (*file == '\\' || *file == '"')
      *p++ = '\\';
    *p++ = *file;
  }
  *p++ = '"';
  *p = 0;
  return make_token(ctx, CPP_STRING, text);
}

struct argument {
  struct token *raw, *expanded;
  int expanded_once;
};

static struct token *arguments(struct context *ctx, struct macro *m, struct token *call,
                               struct argument *args) {
  struct token *start = call->next->next;
  int depth = 0, index = 0;
  for (struct token *t = start; t; t = t->next) {
    if (is(t, "("))
      depth++;
    if (is(t, ")") && depth)
      depth--;
    else if (!depth && (is(t, ")") ||
             (is(t, ",") && (!m->variadic || index < m->count - 1)))) {
      if (index >= m->count && (start != t || index || is(t, ",")))
        fail(ctx, call, "too many macro arguments");
      if (index < m->count) {
        struct token **tail = &args[index].raw;
        for (struct token *a = start; a != t; a = a->next)
          append(&tail, clone(ctx, a));
        index++;
      }
      if (is(t, ")")) {
        if (index < m->count - m->variadic)
          fail(ctx, call, "too few macro arguments");
        return t;
      }
      start = t->next;
    }
  }
  fail(ctx, call, "unterminated macro invocation");
  return NULL;
}

static struct token *join(struct context *ctx, struct token *a, struct token *b) {
  if (!*a->value.text)
    return b;
  if (!*b->value.text)
    return a;
  size_t left = strlen(a->value.text), right = strlen(b->value.text);
  char *text = allocate(ctx, left + right + 1);
  memcpy(text, a->value.text, left);
  memcpy(text + left, b->value.text, right + 1);
  const char *end;
  struct token *t = lex(ctx, text, &end);
  if (*end || t->value.kind == CPP_OTHER)
    fail(ctx, a, "## does not form a preprocessing token");
  t->value.leading_space = a->value.leading_space;
  t->hidden = intersection(ctx, a->hidden, b->hidden);
  return t;
}

static struct token *substitute(struct context *ctx, struct macro *m, struct token *call,
                                struct argument *args, struct hide *set) {
  struct token *head = NULL, **tail = &head, **last = NULL;
  int paste = 0;
  for (struct token *t = m->body; t; t = t->next) {
    struct token *part = NULL;
    int index = parameter(m, t);
    if (paste_operator(t)) {
      paste = 1;
      continue;
    }
    if (m->function && hash_operator(t)) {
      t = t->next;
      part = stringify(ctx, args[parameter(m, t)].raw);
    } else if (index >= 0) {
      struct argument *arg = &args[index];
      struct token *src = arg->raw;
      if (!paste && !paste_operator(t->next)) {
        if (!arg->expanded_once) {
          struct token *copy = NULL, **end = &copy;
          for (; src; src = src->next)
            append(&end, clone(ctx, src));
          arg->expanded = expand(ctx, copy);
          arg->expanded_once = 1;
        }
        src = arg->expanded;
      }
      struct token **end = &part;
      for (; src; src = src->next)
        append(&end, clone(ctx, src));
      if (!part && (paste || paste_operator(t->next)))
        part = make_token(ctx, CPP_OTHER, "");
    } else {
      part = clone(ctx, t);
      part->value.location = call->value.location;
    }
    if (!part)
      continue;
    part->value.leading_space = t->value.leading_space;
    if (paste) {
      struct token *rest = part->next;
      part = join(ctx, *last, part);
      part->next = rest;
      tail = last;
      paste = 0;
    }
    while (part) {
      last = tail;
      *tail = part;
      tail = &part->next;
      part = part->next;
    }
  }
  for (struct token **p = &head; *p;) {
    struct token *t = *p;
    if (!*t->value.text) {
      *p = t->next;
      continue;
    }
    for (struct hide *h = set; h; h = h->next)
      t->hidden = add_hide(ctx, t->hidden, h->macro);
    p = &t->next;
  }
  if (head)
    head->value.leading_space = call->value.leading_space;
  return head;
}

struct token *expand(struct context *ctx, struct token *input) {
  if (++ctx->expansion_depth > CPP_DEPTH)
    fail(ctx, input, "macro nesting limit exceeded");
  struct token *output = NULL, **tail = &output;
  while (input) {
    struct token *t = input;
    ctx->location = t->value.location;
    input = t->next;
    struct macro *m = identifier(t) ? lookup(ctx, t->value.text) : NULL;
    if (m && !hidden(t->hidden, m) && (!m->function || is(input, "("))) {
      struct hide *set = t->hidden;
      struct argument *args = NULL;
      if (m->function) {
        args = allocate(ctx, sizeof(*args) * m->count);
        struct token *end = arguments(ctx, m, t, args);
        set = intersection(ctx, set, end->hidden);
        input = end->next;
      }
      set = add_hide(ctx, set, m);
      struct token *body = substitute(ctx, m, t, args, set);
      struct token **end = &body;
      while (*end)
        end = &(*end)->next;
      *end = input;
      input = body;
      continue;
    }
    if (identifier(t) && builtin(t->value.text)) {
      struct token *value = predefined(ctx, t);
      value->value.leading_space = t->value.leading_space;
      t = value;
    }
    t->next = NULL;
    append(&tail, t);
  }
  ctx->expansion_depth--;
  return output;
}
