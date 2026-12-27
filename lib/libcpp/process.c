#include "internal.h"
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <sys/stat.h>
#include <time.h>

struct block {
  struct block *next;
  size_t used, capacity;
  uint64_t data[];
};

struct once {
  dev_t device;
  ino_t inode;
  struct once *next;
};

struct conditional {
  struct conditional *parent;
  int active, taken, otherwise;
  struct token *start;
};

void report(struct context *ctx, const struct token *t, int warning, const char *message) {
  const struct cpp_location *loc = t ? &t->value.location : &ctx->location;
  if (ctx->options->diagnostic)
    ctx->options->diagnostic(ctx->options->user, loc, warning, message);
}

void fail(struct context *ctx, const struct token *t, const char *message) {
  report(ctx, t, 0, message);
  longjmp(ctx->failure, 1);
}

void *allocate(struct context *ctx, size_t size) {
  if (size > SIZE_MAX - sizeof(struct block) - 7)
    fail(ctx, NULL, "allocation too large");
  size = (size + 7) & ~(size_t)7;
  struct block *b = ctx->blocks;
  if (!b || b->capacity - b->used < size) {
    size_t capacity = size > 16384 ? size : 16384;
    // Bound exponential macro expansion on machines with limited memory.
    const size_t limit = 64 * 1024 * 1024;
    if (capacity > limit - ctx->allocated)
      fail(ctx, NULL, "preprocessor memory limit exceeded");
    ctx->allocated += capacity;
    b = calloc(1, sizeof(*b) + capacity);
    if (!b)
      fail(ctx, NULL, "out of memory");
    b->capacity = capacity;
    b->next = ctx->blocks;
    ctx->blocks = b;
  }
  void *p = (char *)b->data + b->used;
  b->used += size;
  return p;
}

const char *copy_text(struct context *ctx, const char *s, size_t n) {
  char *str = allocate(ctx, n + 1);
  memcpy(str, s, n);
  str[n] = 0;
  return str;
}

struct splice {
  size_t offset;
  unsigned line;
  struct splice *next;
};

static struct token *scan(struct context *ctx, const char *line, int *comment,
                          struct splice *positions) {
  size_t start = 0;
  struct token *head = NULL, **tail = &head;
  int space = 1;
  for (const char *p = line; *p;) {
    if (*comment) {
      const char *end = strstr(p, "*/");
      if (!end)
        break;
      p = end + 2;
      *comment = 0;
      space = 1;
      continue;
    }
    if (isspace((unsigned char)*p)) {
      p++;
      space = 1;
      continue;
    }
    if (p[0] == '/' && p[1] == '/')
      break;
    if (p[0] == '/' && p[1] == '*') {
      p += 2;
      *comment = 1;
      continue;
    }
    while (positions && positions->offset <= (size_t)(p - line)) {
      start = positions->offset;
      ctx->location.line = positions->line;
      positions = positions->next;
    }
    ctx->location.column = (unsigned)((size_t)(p - line) - start) + 1;
    struct token *t = lex(ctx, p, &p);
    t->value.leading_space = space;
    space = 0;
    append(&tail, t);
  }
  return head;
}

static void option(struct context *ctx, const char *arg) {
  int comment = 0;
  if (arg[0] != '-' || (arg[1] != 'D' && arg[1] != 'U'))
    fail(ctx, NULL, "expected -Dname or -Uname");
  const char *text = arg + 2;
  if (arg[1] == 'U') {
    undefine(ctx, scan(ctx, text, &comment, NULL));
    return;
  }
  const char *eq = strchr(text, '=');
  size_t n = strlen(text);
  char *definition = allocate(ctx, n + 3);
  memcpy(definition, text, n + 1);
  if (eq)
    definition[eq - text] = ' ';
  else
    memcpy(definition + n, " 1", 3);
  struct token *t = scan(ctx, definition, &comment, NULL);
  if (comment)
    fail(ctx, t, "unterminated comment in macro definition");
  define(ctx, t);
}

#define CPP_STRINGIFY_INNER(x) #x
#define CPP_STRINGIFY(x) CPP_STRINGIFY_INNER(x)
#define TARGET_VALUE(x) "-D" #x "=" CPP_STRINGIFY(x)

static void initialize(struct context *ctx) {
  static const char *const definitions[] = {
    "-D__STDC__=1", "-D__STDC_VERSION__=201112L", "-D__STDC_HOSTED__=1",
    "-D__x86_64__=1", "-D__amd64__=1", "-D__LP64__=1", "-D_LP64=1",
    TARGET_VALUE(__SIZEOF_LONG__), TARGET_VALUE(__SIZEOF_POINTER__),
    TARGET_VALUE(__SIZEOF_INT__), TARGET_VALUE(__SIZEOF_SHORT__),
    TARGET_VALUE(__SIZEOF_LONG_LONG__), TARGET_VALUE(__SIZEOF_SIZE_T__),
    TARGET_VALUE(__SIZEOF_FLOAT__), TARGET_VALUE(__SIZEOF_DOUBLE__),
    TARGET_VALUE(__SIZEOF_LONG_DOUBLE__), TARGET_VALUE(__INTMAX_TYPE__),
    TARGET_VALUE(__UINTMAX_TYPE__), TARGET_VALUE(__SIZE_TYPE__),
    TARGET_VALUE(__PTRDIFF_TYPE__), TARGET_VALUE(__ORDER_LITTLE_ENDIAN__),
    TARGET_VALUE(__ORDER_BIG_ENDIAN__), TARGET_VALUE(__BYTE_ORDER__),
    TARGET_VALUE(__CHAR_BIT__), TARGET_VALUE(__FLT_RADIX__),
    TARGET_VALUE(__FLT_MANT_DIG__), TARGET_VALUE(__FLT_EPSILON__),
    TARGET_VALUE(__FLT_DIG__), TARGET_VALUE(__FLT_MIN_EXP__), TARGET_VALUE(__FLT_MIN__),
    TARGET_VALUE(__FLT_MIN_10_EXP__), TARGET_VALUE(__FLT_MAX_EXP__),
    TARGET_VALUE(__FLT_MAX__), TARGET_VALUE(__FLT_MAX_10_EXP__),
    TARGET_VALUE(__DBL_MANT_DIG__), TARGET_VALUE(__DBL_EPSILON__),
    TARGET_VALUE(__DBL_DIG__), TARGET_VALUE(__DBL_MIN_EXP__), TARGET_VALUE(__DBL_MIN__),
    TARGET_VALUE(__DBL_MIN_10_EXP__), TARGET_VALUE(__DBL_MAX_EXP__),
    TARGET_VALUE(__DBL_MAX__), TARGET_VALUE(__DBL_MAX_10_EXP__),
    TARGET_VALUE(__LDBL_MANT_DIG__), TARGET_VALUE(__LDBL_EPSILON__),
    TARGET_VALUE(__LDBL_DIG__), TARGET_VALUE(__LDBL_MIN_EXP__), TARGET_VALUE(__LDBL_MIN__),
    TARGET_VALUE(__LDBL_MIN_10_EXP__), TARGET_VALUE(__LDBL_MAX_EXP__),
    TARGET_VALUE(__LDBL_MAX__), TARGET_VALUE(__LDBL_MAX_10_EXP__),
    "-D__FLT_EVAL_METHOD__=0",
    "-D__has_attribute(x)=0", "-D__has_builtin(x)=0", "-D__has_feature(x)=0"
  };
  ctx->location = (struct cpp_location){"<command-line>", 1, 1};
  if (!ctx->options->no_predefined) {
    for (size_t i = 0; i < sizeof(definitions) / sizeof(*definitions); i++)
      option(ctx, definitions[i]);
    time_t now = time(NULL);
    struct tm tm;
    char date[64], clock[64];
    if (localtime_r(&now, &tm) &&
        strftime(date, sizeof(date), "-D__DATE__=\"%b %e %Y\"", &tm) &&
        strftime(clock, sizeof(clock), "-D__TIME__=\"%H:%M:%S\"", &tm)) {
      option(ctx, date);
      option(ctx, clock);
    }
  }
  for (size_t i = 0; i < ctx->options->macro_count; i++)
    option(ctx, ctx->options->macros[i]);
}

static void flush(struct context *ctx, struct token *tokens) {
  for (struct token *t = expand(ctx, tokens); t; t = t->next)
    if (ctx->options->emit && ctx->options->emit(ctx->options->user, &t->value))
      fail(ctx, t, "output callback failed");
}

static const char *unquote(struct context *ctx, struct token *t) {
  if (!t || t->value.kind != CPP_STRING || *t->value.text != '"')
    fail(ctx, t, "expected a quoted file name");
  const char *text = t->value.text;
  return copy_text(ctx, text + 1, strlen(text) - 2);
}

static const char *message(struct context *ctx, struct token *t) {
  size_t size = 1;
  for (struct token *p = t; p; p = p->next)
    size += strlen(p->value.text) + 1;
  char *str = allocate(ctx, size), *end = str;
  for (struct token *p = t; p; p = p->next) {
    if (p != t && p->value.leading_space)
      *end++ = ' ';
    size_t len = strlen(p->value.text);
    memcpy(end, p->value.text, len);
    end += len;
  }
  *end = 0;
  return str;
}

static int seen(struct context *ctx, FILE *file, int add) {
  struct stat st;
  if (fstat(fileno(file), &st) < 0)
    return 0;
  for (struct once *o = ctx->once; o; o = o->next)
    if (o->device == st.st_dev && o->inode == st.st_ino)
      return 1;
  if (add) {
    struct once *o = allocate(ctx, sizeof(*o));
    o->device = st.st_dev;
    o->inode = st.st_ino;
    o->next = ctx->once;
    ctx->once = o;
  }
  return 0;
}

static void process_file(struct context *, FILE *, const char *);

static int try_header(struct context *ctx, const char *dir, const char *name) {
  size_t len = strlen(dir);
  char *path = allocate(ctx, len + strlen(name) + 2);
  memcpy(path, dir, len);
  if (len && path[len - 1] != '/')
    path[len++] = '/';
  strcpy(path + len, name);
  FILE *file = fopen(path, "r");
  if (!file)
    return 0;
  if (!seen(ctx, file, 0))
    process_file(ctx, file, path);
  fclose(file);
  return 1;
}

static void include_header(struct context *ctx, struct token *directive, struct token *arg) {
  if (!arg)
    fail(ctx, directive, "missing header name");
  if (!is(arg, "<") && arg->value.kind != CPP_STRING)
    arg = expand(ctx, arg);
  int quoted = arg && arg->value.kind == CPP_STRING;
  const char *name;
  if (quoted) {
    name = unquote(ctx, arg);
    if (arg->next)
      fail(ctx, arg->next, "extra tokens after #include");
  } else {
    if (!is(arg, "<"))
      fail(ctx, arg, "expected a header name");
    struct token *end = arg->next;
    while (end && !is(end, ">"))
      end = end->next;
    if (!end || end->next)
      fail(ctx, arg, "invalid angle-bracket header name");
    end->value.text = "";
    end->value.leading_space = 0;
    name = message(ctx, arg->next);
  }
  if (!*name)
    fail(ctx, directive, "empty header name");
  if (ctx->depth >= CPP_DEPTH)
    fail(ctx, directive, "include nesting limit exceeded");
  if (*name == '/') {
    if (try_header(ctx, "", name))
      return;
  } else {
    if (quoted) {
      const char *source = ctx->source->name;
      const char *slash = strrchr(source, '/');
      const char *dir = slash ? copy_text(ctx, source, (size_t)(slash - source + 1)) : "";
      if (try_header(ctx, dir, name))
        return;
    }
    for (size_t i = 0; i < ctx->options->include_count; i++)
      if (try_header(ctx, ctx->options->include_dirs[i], name))
        return;
    if (!ctx->options->no_system_headers && try_header(ctx, "/usr/include", name))
      return;
  }
  char *error = allocate(ctx, strlen(name) + 32);
  sprintf(error, "header not found: %s", name);
  fail(ctx, directive, error);
}

static int condition(struct context *ctx, struct token *cmd, struct token *arg) {
  if (is(cmd, "if") || is(cmd, "elif"))
    return evaluate(ctx, arg);
  if (!identifier(arg) || arg->next)
    fail(ctx, cmd, "expected one macro name");
  int defined = lookup(ctx, arg->value.text) || is(arg, "__LINE__") || is(arg, "__FILE__");
  return is(cmd, "ifdef") ? defined : !defined;
}

static int active(struct conditional *branch) { return !branch || branch->active; }

static void directive(struct context *ctx, struct token *cmd, struct conditional **stack,
                      const char **logical, unsigned *line) {
  if (!cmd)
    return;
  struct token *arg = cmd->next;
  struct conditional *branch = *stack;
  if (is(cmd, "if") || is(cmd, "ifdef") || is(cmd, "ifndef")) {
    struct conditional *next = allocate(ctx, sizeof(*next));
    next->parent = branch;
    next->start = cmd;
    next->active = active(branch) && condition(ctx, cmd, arg);
    next->taken = next->active;
    *stack = next;
  } else if (is(cmd, "elif") || is(cmd, "else") || is(cmd, "endif")) {
    if (!branch)
      fail(ctx, cmd, "unmatched conditional directive");
    if (arg && !is(cmd, "elif"))
      fail(ctx, arg, "unexpected tokens after conditional directive");
    if (is(cmd, "endif")) {
      *stack = branch->parent;
      return;
    }
    if (branch->otherwise)
      fail(ctx, cmd, "conditional directive after #else");
    branch->otherwise = is(cmd, "else");
    branch->active = active(branch->parent) && !branch->taken &&
                     (branch->otherwise || condition(ctx, cmd, arg));
    branch->taken |= branch->active;
  } else if (!active(branch))
    return;
  else if (is(cmd, "define"))
    define(ctx, arg);
  else if (is(cmd, "undef"))
    undefine(ctx, arg);
  else if (is(cmd, "include"))
    include_header(ctx, cmd, arg);
  else if (is(cmd, "error") || is(cmd, "warning")) {
    const char *text = message(ctx, arg);
    if (is(cmd, "error"))
      fail(ctx, cmd, text);
    report(ctx, cmd, 1, text);
  } else if (is(cmd, "pragma")) {
    if (is(arg, "once") && !arg->next)
      seen(ctx, ctx->source->file, 1);
    else
      report(ctx, cmd, 1, "unsupported pragma ignored");
  } else if (is(cmd, "line")) {
    arg = expand(ctx, arg);
    if (!arg || arg->value.kind != CPP_NUMBER)
      fail(ctx, cmd, "expected a line number");
    char *end;
    unsigned long number = strtoul(arg->value.text, &end, 10);
    if (*end || number == 0 || number > INT_MAX)
      fail(ctx, arg, "invalid line number");
    *line = (unsigned)number;
    if (arg->next) {
      *logical = unquote(ctx, arg->next);
      if (arg->next->next)
        fail(ctx, arg->next->next, "extra tokens after #line");
    }
  } else
    fail(ctx, cmd, "unknown preprocessing directive");
}

static char *read_line(struct context *ctx, FILE *file, unsigned *line,
                       struct splice **positions) {
  size_t capacity = 128, size = 0;
  char *text = allocate(ctx, capacity);
  for (;;) {
    int c = fgetc(file);
    if (c == EOF) {
      if (ferror(file))
        fail(ctx, NULL, "input read failed");
      if (!size)
        return NULL;
      break;
    }
    if (c == '\r') {
      int next = fgetc(file);
      if (next != '\n' && next != EOF)
        ungetc(next, file);
      c = '\n';
    }
    if (!c)
      fail(ctx, NULL, "NUL in source file");
    if (c == '\n') {
      (*line)++;
      if (size && text[size - 1] == '\\') {
        size--;
        struct splice *pos = allocate(ctx, sizeof(*pos));
        pos->offset = size;
        pos->line = *line;
        *positions = pos;
        positions = &pos->next;
        continue;
      }
      break;
    }
    if (size == capacity - 1) {
      capacity *= 2;
      char *larger = allocate(ctx, capacity);
      memcpy(larger, text, size);
      text = larger;
    }
    text[size++] = (char)c;
  }
  text[size] = 0;
  return text;
}

static void process_file(struct context *ctx, FILE *file, const char *name) {
  struct source *src = allocate(ctx, sizeof(*src));
  src->file = file;
  src->name = name;
  src->parent = ctx->source;
  ctx->source = src;
  ctx->depth++;
  unsigned line = 1;
  int comment = 0;
  const char *logical = name;
  struct conditional *branch = NULL;
  struct token *body = NULL, **tail = &body;
  for (;;) {
    ctx->location = (struct cpp_location){logical, line, 1};
    struct splice *positions = NULL;
    char *text = read_line(ctx, file, &line, &positions);
    if (!text)
      break;
    struct token *tokens = scan(ctx, text, &comment, positions);
    if (is(tokens, "#") || is(tokens, "%:")) {
      flush(ctx, body);
      body = NULL;
      tail = &body;
      directive(ctx, tokens->next, &branch, &logical, &line);
    } else if (active(branch))
      append(&tail, tokens);
  }
  if (comment)
    fail(ctx, NULL, "unterminated block comment");
  if (branch)
    fail(ctx, branch->start, "missing #endif");
  flush(ctx, body);
  ctx->source = src->parent;
  ctx->depth--;
}

int cpp_process(FILE *input, const char *name, const struct cpp_options *options) {
  if (!input || !name || !options || (options->macro_count && !options->macros) ||
      (options->include_count && !options->include_dirs))
    return -1;
  struct context *ctx = calloc(1, sizeof(*ctx));
  if (!ctx)
    return -1;
  ctx->options = options;
  int failed = setjmp(ctx->failure);
  if (!failed) {
    initialize(ctx);
    process_file(ctx, input, name);
  }
  for (struct source *src = ctx->source; src; src = src->parent)
    if (src->parent)
      fclose(src->file);
  while (ctx->blocks) {
    struct block *next = ctx->blocks->next;
    free(ctx->blocks);
    ctx->blocks = next;
  }
  free(ctx);
  return failed ? -1 : 0;
}
