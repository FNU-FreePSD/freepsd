#include <tib.h>
#include "inc/fnu.h"

struct tib initial_tib;
char **environ;
char *__progname;
int main(int, char **, char **);

void rv_start(int argc, char **argv, char **envp) {
  TIB_INIT(&initial_tib, 0, 0);
  struct fnu_procids ids;
  if (fnu_procids(0, &ids) == 0)
    initial_tib.tib_tid = ids.pid;
  environ = envp;
  __progname = argc ? argv[0] : "";
  for (char *p = __progname; *p; p++)
    if (*p == '/')
      __progname = p + 1;
  fnu_exit(main(argc, argv, envp));
}
