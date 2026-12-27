# C preprocessor

OpenProninx ships `/usr/bin/cpp`, the static library `/usr/lib/libcpp.a`
and its public API in `/usr/include/fnu/cpp.h`. The library processes a
C translation unit for a compiler front end. The command writes the
preprocessed source as text.

## Command line

```sh
cpp -I include -DDEBUG=1 -o main.i main.c
cpp -P -UDEBUG main.c
printf '#define N 12\nint a[N];\n' | cpp -P
```

With no input argument or with `-`, input comes from standard input.
The default output is standard output. The command accepts `-E`, `-P`,
`-Dname[=value]`, `-Uname`, `-Ipath`, `-o file`, `-nostdinc` and
`-undef`. A bare `-Dname` defines the name as 1. Definitions and removals
are applied in command-line order. `-undef` disables the predefined macro
table. `__LINE__` and `__FILE__` are always available.

Quoted includes search the directory containing the current file first.
Both forms then search the `-I` directories in order, followed by
`/usr/include` unless `-nostdinc` is set. FNU headers that include
`inc/...` use the corresponding directory under `/usr/include`.

The text writer separates tokens with spaces and emits line markers
when the source file or line changes discontinuously. `-P` suppresses
the markers. Diagnostics go to standard error. An error produces a
nonzero exit status and may leave partial output.

## Front end interface

Link with `-lcpp` before the C library. A compiler can consume tokens
directly through `cpp_process` and avoid lexing the text output again.

```c
#include <fnu/cpp.h>

static int consume(void *user, const struct cpp_token *token) {
  FILE *out = user;
  return fprintf(out, "%s:%u:%u %s\n", token->location.file,
                 token->location.line, token->location.column,
                 token->text) < 0;
}

int main(void) {
  struct cpp_options options = {.emit = consume, .user = stdout};
  return cpp_process(stdin, "<stdin>", &options) != 0;
}
```

Each call has an independent macro table. The caller owns the input
stream. The callback receives the token kind, spelling, leading-space
flag and source coordinates. Copy any data retained after the callback.
A nonzero callback result stops processing. The optional diagnostic
callback receives the location, a warning flag and a message.

The lexer preserves preprocessing numbers and literal spellings.
Conversion to typed constants, concatenation of adjacent string
literals, parsing and code generation belong to the compiler.

## Supported features and limits

The implementation supports comments, escaped newlines, object and
function macros, variadic arguments, stringification, concatenation and
rescanning. It handles `#define`, `#undef`, `#include`, `#if`, `#ifdef`,
`#ifndef`, `#elif`, `#else`, `#endif`, `#line`, `#error`, `#warning`
and `#pragma once`. Conditional expressions use 64-bit signed and
unsigned arithmetic, with short circuit evaluation.

The target is FNU on x86-64. The implementation covers a subset of C11.
Trigraphs, universal character names, `_Pragma`, `#include_next` and GNU
variadic extensions are unsupported. Other pragmas produce a warning.
The include, expression and nested macro expansion depth limits are 128.
The per-call allocation limit is 64 MiB.

Run `/usr/tests/cpptest` to exercise the library in OpenProninx.
