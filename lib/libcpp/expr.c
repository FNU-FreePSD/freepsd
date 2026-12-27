#include "internal.h"
#include <ctype.h>
#include <errno.h>

struct value {
  uint64_t bits;
  int uns;
};

struct parser {
  struct context *ctx;
  struct token *next;
  unsigned depth;
};

static struct token *take(struct parser *p) {
  struct token *t = p->next;
  if (!t)
    fail(p->ctx, NULL, "unexpected end of #if expression");
  p->next = t->next;
  return t;
}

static struct value number(struct context *ctx, struct token *t) {
  char *end;
  errno = 0;
  uint64_t n = strtoull(t->value.text, &end, 0);
  if (errno == ERANGE || end == t->value.text)
    fail(ctx, t, "invalid integer constant");
  int uns = 0, longs = 0;
  while (*end) {
    if ((*end == 'u' || *end == 'U') && !uns)
      uns = 1;
    else if ((*end == 'l' || *end == 'L') && !longs) {
      longs = 1;
      if (end[1] == *end)
        end++;
    } else
      fail(ctx, t, "invalid integer suffix in #if");
    end++;
  }
  return (struct value){n, uns || n > INT64_MAX};
}

static unsigned escape(struct context *ctx, struct token *t, const char **cursor) {
  const char *s = *cursor;
  unsigned char c = *s++;
  if (c != '\\') {
    *cursor = s;
    return c;
  }
  c = *s++;
  *cursor = s;
  switch (c) {
  case 'a': return '\a';
  case 'b': return '\b';
  case 'f': return '\f';
  case 'n': return '\n';
  case 'r': return '\r';
  case 't': return '\t';
  case 'v': return '\v';
  case '\\': case '\'': case '"': case '?': return c;
  default: break;
  }
  unsigned value = 0;
  if (c == 'x') {
    if (!isxdigit((unsigned char)*s))
      fail(ctx, t, "empty hexadecimal escape");
    while (isxdigit((unsigned char)*s)) {
      unsigned char digit = *s++;
      value = value * 16 + (isdigit(digit) ? digit - '0' : tolower(digit) - 'a' + 10);
    }
  } else if (c >= '0' && c <= '7') {
    value = c - '0';
    for (int i = 0; i < 2 && *s >= '0' && *s <= '7'; i++)
      value = value * 8 + *s++ - '0';
  } else
    fail(ctx, t, "invalid character escape");
  *cursor = s;
  return value;
}

static struct value character(struct context *ctx, struct token *t) {
  const char *s = strchr(t->value.text, '\'') + 1;
  uint64_t n = 0;
  int count = 0;
  while (*s != '\'') {
    unsigned c = escape(ctx, t, &s);
    n = (n << 8) | (c & 255);
    count++;
  }
  if (!count)
    fail(ctx, t, "empty character constant");
  if (count == 1 && *t->value.text == '\'')
    n = (uint64_t)(int64_t)(signed char)n;
  return (struct value){n, 0};
}

static int precedence(struct token *t) {
  if (is(t, "||")) return 1;
  if (is(t, "&&")) return 2;
  if (is(t, "|")) return 3;
  if (is(t, "^")) return 4;
  if (is(t, "&")) return 5;
  if (is(t, "==") || is(t, "!=")) return 6;
  if (is(t, "<") || is(t, "<=") || is(t, ">") || is(t, ">=")) return 7;
  if (is(t, "<<") || is(t, ">>")) return 8;
  if (is(t, "+") || is(t, "-")) return 9;
  if (is(t, "*") || is(t, "/") || is(t, "%")) return 10;
  return 0;
}

static struct value binary(struct parser *p, struct token *op, struct value a,
                           struct value b, int active) {
  uint64_t x = a.bits, y = b.bits;
  int uns = a.uns || b.uns;
  if (is(op, "||")) return (struct value){x || y, 0};
  if (is(op, "&&")) return (struct value){x && y, 0};
  if (is(op, "==")) return (struct value){x == y, 0};
  if (is(op, "!=")) return (struct value){x != y, 0};
  if (is(op, "<") || is(op, "<=") || is(op, ">") || is(op, ">=")) {
    int less = uns ? x < y : (int64_t)x < (int64_t)y;
    if (is(op, "<")) return (struct value){less, 0};
    if (is(op, "<=")) return (struct value){less || x == y, 0};
    if (is(op, ">")) return (struct value){!less && x != y, 0};
    return (struct value){!less, 0};
  }
  if (is(op, "<<") || is(op, ">>")) {
    if (active && y >= 64)
      fail(p->ctx, op, "invalid shift count");
    if (!active)
      return (struct value){0, a.uns};
    if (is(op, "<<"))
      return (struct value){x << y, a.uns};
    return (struct value){a.uns ? x >> y : (uint64_t)((int64_t)x >> y), a.uns};
  }
  if (is(op, "/") || is(op, "%")) {
    if (!active)
      return (struct value){0, uns};
    if (!y)
      fail(p->ctx, op, "division by zero in #if");
    if (!uns && x == (uint64_t)INT64_MIN && y == UINT64_MAX)
      fail(p->ctx, op, "signed division overflow");
    if (uns)
      return (struct value){is(op, "/") ? x / y : x % y, 1};
    int64_t u = (int64_t)x, v = (int64_t)y;
    return (struct value){(uint64_t)(is(op, "/") ? u / v : u % v), 0};
  }
  if (is(op, "+")) return (struct value){x + y, uns};
  if (is(op, "-")) return (struct value){x - y, uns};
  if (is(op, "*")) return (struct value){x * y, uns};
  if (is(op, "&")) return (struct value){x & y, uns};
  if (is(op, "^")) return (struct value){x ^ y, uns};
  return (struct value){x | y, uns};
}

static struct value expression(struct parser *p, int min, int active) {
  if (++p->depth > CPP_DEPTH)
    fail(p->ctx, p->next, "expression nesting limit exceeded");
  struct token *t = take(p);
  struct value a = {0, 0};
  if (is(t, "(")) {
    a = expression(p, 1, active);
    if (!is(take(p), ")"))
      fail(p->ctx, t, "expected ')' in #if");
  } else if (is(t, "+") || is(t, "-") || is(t, "~") || is(t, "!")) {
    a = expression(p, 11, active);
    if (is(t, "-")) a.bits = 0 - a.bits;
    if (is(t, "~")) a.bits = ~a.bits;
    if (is(t, "!")) a = (struct value){!a.bits, 0};
  } else if (t->value.kind == CPP_NUMBER)
    a = number(p->ctx, t);
  else if (t->value.kind == CPP_CHARACTER)
    a = character(p->ctx, t);
  else if (!identifier(t))
    fail(p->ctx, t, "expected integer expression");

  while (precedence(p->next) >= min) {
    struct token *op = take(p);
    int evaluate_right = active && !(is(op, "&&") && !a.bits) && !(is(op, "||") && a.bits);
    struct value b = expression(p, precedence(op) + 1, evaluate_right);
    a = binary(p, op, a, b, active);
  }
  if (min == 1 && is(p->next, "?")) {
    take(p);
    struct value yes = expression(p, 1, active && a.bits);
    if (!is(take(p), ":"))
      fail(p->ctx, t, "expected ':' in conditional expression");
    struct value no = expression(p, 1, active && !a.bits);
    a = (struct value){a.bits ? yes.bits : no.bits, yes.uns || no.uns};
  }
  p->depth--;
  return a;
}

int evaluate(struct context *ctx, struct token *tokens) {
  for (struct token *t = tokens; t; t = t->next) {
    if (!is(t, "defined"))
      continue;
    struct token *name = t->next;
    int parens = is(name, "(");
    if (parens)
      name = name->next;
    if (!identifier(name) || (parens && !is(name->next, ")")))
      fail(ctx, t, "expected identifier after defined");
    int defined = lookup(ctx, name->value.text) || is(name, "__LINE__") || is(name, "__FILE__");
    t->value.text = defined ? "1" : "0";
    t->value.kind = CPP_NUMBER;
    t->next = parens ? name->next->next : name->next;
  }
  struct parser p = {ctx, expand(ctx, tokens), 0};
  struct value result = expression(&p, 1, 1);
  if (p.next)
    fail(ctx, p.next, "extra tokens in #if expression");
  return result.bits != 0;
}
