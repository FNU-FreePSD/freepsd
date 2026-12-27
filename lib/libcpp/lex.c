#include "internal.h"
#include <ctype.h>

struct token *make_token(struct context *ctx, enum cpp_kind kind, const char *text) {
  struct token *t = allocate(ctx, sizeof(*t));
  t->value.kind = kind;
  t->value.text = text;
  t->value.location = ctx->location;
  return t;
}

struct token *clone(struct context *ctx, const struct token *src) {
  struct token *t = allocate(ctx, sizeof(*t));
  *t = *src;
  t->next = NULL;
  return t;
}

static int initial(unsigned char c) {
  return isalpha(c) || c == '_' || c >= 128;
}

static int name_char(unsigned char c) { return initial(c) || isdigit(c); }

static const char *literal(const char *p) {
  if (*p == 'L' || *p == 'U' || *p == 'u') {
    if (*p == 'u' && p[1] == '8')
      p++;
    p++;
  }
  return *p == '"' || *p == '\'' ? p : NULL;
}

struct token *lex(struct context *ctx, const char *start, const char **end) {
  static const char *const punct[] = {
    "%:%:", ">>=", "<<=", "...", "##", "->", "++", "--", "<<", ">>",
    "<=", ">=", "==", "!=", "&&", "||", "*=", "/=", "%=", "+=", "-=",
    "&=", "^=", "|=", "<:", ":>", "<%", "%>", "%:"
  };
  const char *p = start, *quote = literal(p);
  enum cpp_kind kind;
  if (quote) {
    kind = *quote == '"' ? CPP_STRING : CPP_CHARACTER;
    p = quote + 1;
    while (*p && *p != *quote) {
      if (*p == '\\' && p[1])
        p++;
      p++;
    }
    if (!*p)
      fail(ctx, NULL, "unterminated literal");
    p++;
  } else if (initial((unsigned char)*p)) {
    kind = CPP_IDENTIFIER;
    do {
      p++;
    } while (name_char((unsigned char)*p));
  } else if (isdigit((unsigned char)*p) || (*p == '.' && isdigit((unsigned char)p[1]))) {
    kind = CPP_NUMBER;
    p++;
    while (name_char((unsigned char)*p) || *p == '.' ||
           ((*p == '+' || *p == '-') && strchr("eEpP", p[-1])))
      p++;
  } else {
    kind = strchr("[](){}.&*+-~!/%<>^|?:;=,#", *p) ? CPP_PUNCTUATOR : CPP_OTHER;
    p++;
    for (size_t i = 0; i < sizeof(punct) / sizeof(*punct); i++) {
      size_t n = strlen(punct[i]);
      if (!strncmp(start, punct[i], n)) {
        p = start + n;
        break;
      }
    }
  }
  *end = p;
  return make_token(ctx, kind, copy_text(ctx, start, (size_t)(p - start)));
}
