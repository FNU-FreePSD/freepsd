#include <fnu/cpp.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>

struct result {
  char text[1024], file[128];
  size_t used;
  unsigned line, column;
  int errors, count;
  enum cpp_kind kind;
};

static int collect(void *user, const struct cpp_token *t) {
  struct result *r = user;
  size_t n = strlen(t->text);
  if (r->used + n + 2 > sizeof(r->text))
    return -1;
  if (r->used)
    r->text[r->used++] = ' ';
  memcpy(r->text + r->used, t->text, n + 1);
  r->used += n;
  r->line = t->location.line;
  r->column = t->location.column;
  snprintf(r->file, sizeof(r->file), "%s", t->location.file);
  r->kind = t->kind;
  r->count++;
  return 0;
}

static void diagnostic(void *user, const struct cpp_location *where, int warning,
                       const char *message) {
  struct result *r = user;
  if (!warning && where->line && where->column && *message)
    r->errors++;
}

static int run(const char *text, struct result *r, const char *dir) {
  const char *macros[] = {"-DVALUE=17", "-U VALUE", "-DVALUE=23"};
  struct cpp_options options = {
    .include_dirs = &dir, .include_count = dir != NULL,
    .macros = macros, .macro_count = sizeof(macros) / sizeof(*macros),
    .emit = collect, .diagnostic = diagnostic, .user = r
  };
  FILE *fp = tmpfile();
  if (!fp || fputs(text, fp) < 0 || fseek(fp, 0, SEEK_SET) < 0)
    return -2;
  memset(r, 0, sizeof(*r));
  int status = cpp_process(fp, "input.c", &options);
  fclose(fp);
  return status;
}

static int failed;
static void check(int ok, const char *name) {
  printf("cpptest: %s %s\n", name, ok ? "ok" : "FAILED");
  failed |= !ok;
}

int main(void) {
  struct result r;
  check(run("#define CAT(a,b) a##b\n#define XCAT(a,b) CAT(a,b)\n"
            "#define S(x) #x\n#define Q(x) S(x)\n"
            "#define PAIR(x,...) x, __VA_ARGS__\n"
            "CAT(VALUE,1) XCAT(VALUE,1) S(VALUE) Q(VALUE) PAIR(0,1,2)\n"
            "CAT(,x) CAT(y,) CAT(,) S(a /* comment */ + b)\n", &r, NULL) == 0 &&
        !strcmp(r.text, "VALUE1 231 \"VALUE\" \"23\" 0 , 1 , 2 x y \"a + b\""),
        "argument expansion, stringification, concatenation and variadics");
  check(run("#define X Y\n#define Y X\n#define F(x) x+1\n#define G F\n"
            "X G(F(2))\n", &r, NULL) == 0 && !strcmp(r.text, "X 2 + 1 + 1"),
        "recursion suppression and rescanning");
  check(run("#if defined(VALUE) && VALUE == 23 && (1 || 1/0)\n"
            "#if 0\n#error bad\n#elif 'A' == 65 && (1 << 4) == 16\n"
            "selected\n#endif\n#else\n#error bad\n#endif\n", &r, NULL) == 0 &&
        !strcmp(r.text, "selected"), "conditional evaluation and short circuit");
  check(run("#line 50 \"logical.c\"\n__FILE__ \\\n  __LINE__\n", &r, NULL) == 0 &&
        !strcmp(r.text, "\"logical.c\" 51") && r.kind == CPP_NUMBER &&
        r.line == 51 && r.column == 3 && !strcmp(r.file, "logical.c"),
        "source coordinates after line splicing");
  char dir[] = "/tmp/cpptest.XXXXXX";
  if (!mkdtemp(dir))
    return 1;
  char header[128];
  snprintf(header, sizeof(header), "%s/unit.h", dir);
  FILE *fp = fopen(header, "w");
  if (!fp || fputs("#pragma once\n#define FROM_HEADER 8\nmarker\n", fp) < 0 ||
      fclose(fp))
    return 1;
  check(run("#define HEADER <unit.h>\n#include HEADER\n#include <unit.h>\n"
            "FROM_HEADER\n", &r, dir) == 0 && !strcmp(r.text, "marker 8"),
        "macro include and pragma once");
  unlink(header);
  rmdir(dir);
  const char *bad[] = {
    "#if 1/0\n#endif\n", "#if 1\n", "#endif\n", "#error stop\n",
    "#define F(x) x\nF(a,b)\n", "#define C(a,b) a##b\nC(+,x)\n",
    "#include \"missing-cpp-test-header.h\"\n", "/* unterminated", "\"bad\n"
  };
  int errors = 0;
  for (size_t i = 0; i < sizeof(bad) / sizeof(*bad); i++)
    errors += run(bad[i], &r, NULL) == -1 && r.errors == 1;
  check(errors == (int)(sizeof(bad) / sizeof(*bad)), "diagnostics on invalid input");
  return failed;
}
