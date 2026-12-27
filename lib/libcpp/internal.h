#ifndef CPP_INTERNAL_H
#define CPP_INTERNAL_H
#include <fnu/cpp.h>
#include <setjmp.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>

#define CPP_DEPTH 128
#define CPP_BUCKETS 257

struct macro;
struct hide {
  const struct macro *macro;
  struct hide *next;
};

struct token {
  struct cpp_token value;
  struct hide *hidden;
  struct token *next;
};

struct macro {
  const char *name;
  struct token *parameters, *body;
  int function, variadic, count;
  struct macro *next;
};

struct source {
  FILE *file;
  const char *name;
  struct source *parent;
};

struct context {
  const struct cpp_options *options;
  struct block *blocks;
  struct source *source;
  struct macro *macros[CPP_BUCKETS];
  struct once *once;
  struct cpp_location location;
  unsigned depth, expansion_depth;
  size_t allocated;
  jmp_buf failure;
};

void *allocate(struct context *, size_t);
const char *copy_text(struct context *, const char *, size_t);
void report(struct context *, const struct token *, int, const char *);
void fail(struct context *, const struct token *, const char *);
struct token *make_token(struct context *, enum cpp_kind, const char *);
struct token *clone(struct context *, const struct token *);
struct token *lex(struct context *, const char *, const char **);
struct token *expand(struct context *, struct token *);
struct macro *lookup(struct context *, const char *);
void define(struct context *, struct token *);
void undefine(struct context *, struct token *);
int evaluate(struct context *, struct token *);

static inline int is(const struct token *t, const char *text) {
  return t && !strcmp(t->value.text, text);
}
static inline int identifier(const struct token *t) {
  return t && t->value.kind == CPP_IDENTIFIER;
}
static inline void append(struct token ***tail, struct token *t) {
  **tail = t;
  if (t) {
    while (t->next)
      t = t->next;
    *tail = &t->next;
  }
}
#endif
