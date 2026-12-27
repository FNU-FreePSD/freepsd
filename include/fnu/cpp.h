#ifndef FNU_CPP_H
#define FNU_CPP_H

#include <stddef.h>
#include <stdio.h>

enum cpp_kind {
  CPP_IDENTIFIER, CPP_NUMBER, CPP_STRING, CPP_CHARACTER, CPP_PUNCTUATOR,
  CPP_OTHER
};

struct cpp_location {
  const char *file;
  unsigned line, column;
};

struct cpp_token {
  enum cpp_kind kind;
  const char *text;
  struct cpp_location location;
  int leading_space;
};

struct cpp_options {
  const char *const *include_dirs;
  size_t include_count;
  // Ordered -D and -U arguments, including their prefixes.
  const char *const *macros;
  size_t macro_count;
  int no_system_headers;
  int no_predefined;
  int (*emit)(void *, const struct cpp_token *);
  void (*diagnostic)(void *, const struct cpp_location *, int warning, const char *);
  void *user;
};

// Input remains open. Token and diagnostic strings are borrowed during the
// callbacks. A nonzero emit result stops processing. Returns 0 on success.
int cpp_process(FILE *input, const char *name, const struct cpp_options *options);

#endif
