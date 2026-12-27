#include <err.h>
#include <fnu/cpp.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

struct output {
  FILE *file;
  char *source;
  unsigned line;
  int plain;
};

static int marker(struct output *out, const struct cpp_location *where) {
  FILE *file = out->file;
  if (fprintf(file, "# %u \"", where->line) < 0)
    return -1;
  for (const char *p = where->file; *p; p++) {
    if ((*p == '\\' || *p == '"') && fputc('\\', file) == EOF)
      return -1;
    if (fputc(*p, file) == EOF)
      return -1;
  }
  return fputs("\"\n", file) < 0 ? -1 : 0;
}

static int emit(void *user, const struct cpp_token *token) {
  struct output *out = user;
  const struct cpp_location *at = &token->location;
  if (!out->source || strcmp(out->source, at->file) || out->line != at->line) {
    if (out->source && fputc('\n', out->file) == EOF)
      return -1;
    if (!out->plain && (!out->source || strcmp(out->source, at->file) ||
                        out->line + 1 != at->line) && marker(out, at) < 0)
      return -1;
    free(out->source);
    out->source = strdup(at->file);
    if (!out->source)
      return -1;
    out->line = at->line;
  } else if (fputc(' ', out->file) == EOF)
    return -1;
  return fputs(token->text, out->file) < 0 ? -1 : 0;
}

static void diagnostic(void *user, const struct cpp_location *where, int warning,
                       const char *message) {
  (void)user;
  fprintf(stderr, "%s:%u:%u: %s: %s\n", where->file, where->line, where->column,
          warning ? "warning" : "error", message);
}

static void usage(void) {
  errx(1, "usage: cpp [-P] [-D name[=value]] [-U name] [-I dir] [-nostdinc] "
          "[-undef] [-o output] [input]");
}

int main(int argc, char **argv) {
  const char **dirs = calloc((size_t)argc, sizeof(*dirs));
  const char **macros = calloc((size_t)argc, sizeof(*macros));
  if (!dirs || !macros)
    err(1, "calloc");
  struct output out = {.file = stdout};
  struct cpp_options options = {
    .include_dirs = dirs, .macros = macros, .emit = emit,
    .diagnostic = diagnostic, .user = &out
  };
  const char *output = NULL, *input = NULL;
  for (int i = 1; i < argc; i++) {
    const char *arg = argv[i];
    if (!strcmp(arg, "-P"))
      out.plain = 1;
    else if (!strcmp(arg, "-E"))
      continue;
    else if (!strcmp(arg, "-nostdinc"))
      options.no_system_headers = 1;
    else if (!strcmp(arg, "-undef"))
      options.no_predefined = 1;
    else if (arg[0] == '-' && arg[1] && strchr("DIUo", arg[1])) {
      const char *value = arg + 2;
      if (!*value && ++i == argc)
        usage();
      if (!*value)
        value = argv[i];
      if (arg[1] == 'I')
        dirs[options.include_count++] = value;
      else if (arg[1] == 'o')
        output = value;
      else {
        char *definition = malloc(strlen(value) + 3);
        if (!definition)
          err(1, "malloc");
        definition[0] = '-';
        definition[1] = arg[1];
        strcpy(definition + 2, value);
        macros[options.macro_count++] = definition;
      }
    } else if (input || (arg[0] == '-' && arg[1]))
      usage();
    else
      input = arg;
  }
  FILE *file = stdin;
  if (!input || !strcmp(input, "-"))
    input = "<stdin>";
  else if (!(file = fopen(input, "r")))
    err(1, "%s", input);
  if (output && strcmp(output, "-")) {
    struct stat src, dst;
    if (!strcmp(output, input) ||
        (fstat(fileno(file), &src) == 0 && stat(output, &dst) == 0 &&
         src.st_dev == dst.st_dev && src.st_ino == dst.st_ino))
      errx(1, "input and output are the same file");
    if (!(out.file = fopen(output, "w")))
      err(1, "%s", output);
  }
  int result = cpp_process(file, input, &options);
  if (out.source)
    fputc('\n', out.file);
  if (fflush(out.file) || ferror(out.file))
    err(1, "output");
  if (out.file != stdout && fclose(out.file))
    err(1, "output");
  if (file != stdin)
    fclose(file);
  for (size_t i = 0; i < options.macro_count; i++)
    free((void *)macros[i]);
  free(macros);
  free(dirs);
  free(out.source);
  return result ? 1 : 0;
}
