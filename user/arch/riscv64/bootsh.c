// Initial user process for the serial console.
#include "inc/fnu.h"
#include "inc/product.h"
#include <abi/param.h>

#include "inc/string.h"

static long io(int fd, void *p, size_t len) {
  struct fnu_segment seg = {p, len};
  return fd == 1 ? fnu_write(fd, &seg, 1, FNU_IO_HERE)
                 : fnu_read(fd, &seg, 1, FNU_IO_HERE);
}

static void say(const char *s) { io(1, (void *)s, strlen(s)); }

struct command {
  char *args[17];
  char *input, *output;
  int append;
};

static void redirect(int fd, int to) {
  if (fd < 0 || fnu_dup(fd, to, FNU_DUP_EXACT) < 0)
    fnu_exit(1);
  fnu_close(fd);
}

static void launch(struct command *cmd, int input, int output) {
  char **argv = cmd->args;
  char *envp[] = {"PATH=/usr/bin:/usr/tests", "HOME=/", "TERM=vt100", 0};
  if (input >= 0)
    redirect(input, 0);
  if (output >= 0)
    redirect(output, 1);
  if (cmd->input)
    redirect(fnu_open(FNU_FD_CWD, cmd->input, FNU_OPEN_READ, 0), 0);
  if (cmd->output) {
    int flags = FNU_OPEN_WRITE | FNU_OPEN_CREATE |
                (cmd->append ? FNU_OPEN_APPEND : FNU_OPEN_TRUNCATE);
    redirect(fnu_open(FNU_FD_CWD, cmd->output, flags, 0644), 1);
  }
  if (strchr(argv[0], '/')) {
    fnu_exec(argv[0], argv, envp);
  } else {
    char path[160];
    char *dir = envp[0] + sizeof("PATH=") - 1;
    while (*dir) {
      size_t n = 0;
      while (*dir && *dir != ':')
        path[n++] = *dir++;
      if (*dir)
        dir++;
      path[n++] = '/';
      strlcpy(path + n, argv[0], sizeof(path) - n);
      if (fnu_exec(path, argv, envp) != -FNU_ERR_NOTFOUND)
        break;
    }
  }
  fnu_exit(127);
}

static void run(char *line) {
  struct command cmd[8] = {0};
  int last = 0, argc = 0, children[8], count = 0, input = -1, failed = 0;
  char **target = 0;
  while (*line) {
    while (*line == ' ')
      line++;
    if (!*line)
      break;
    char *word = line;
    while (*line && *line != ' ')
      line++;
    if (*line)
      *line++ = 0;
    if (!strcmp(word, "|")) {
      if (target || !argc || last == 7)
        goto syntax;
      last++;
      argc = 0;
    } else if (!strcmp(word, "<") || !strcmp(word, ">") || !strcmp(word, ">>")) {
      if (target)
        goto syntax;
      target = *word == '<' ? &cmd[last].input : &cmd[last].output;
      if (*target)
        goto syntax;
      if (*word == '>')
        cmd[last].append = word[1] != 0;
    } else if (target) {
      *target = word;
      target = 0;
    } else {
      if (argc == 16)
        goto syntax;
      cmd[last].args[argc++] = word;
    }
  }
  if (!argc || target)
    goto syntax;

  // Fork every stage before waiting. Only the next reader stays in init.
  for (int i = 0; i <= last; i++) {
    int pipe[2] = {-1, -1};
    if (i < last && fnu_pipe(pipe, 0)) {
      failed = 1;
      break;
    }
    int child = fnu_fork();
    if (!child) {
      if (pipe[0] >= 0)
        fnu_close(pipe[0]);
      launch(&cmd[i], input, pipe[1]);
    }
    if (input >= 0)
      fnu_close(input);
    if (pipe[1] >= 0)
      fnu_close(pipe[1]);
    input = pipe[0];
    if (child < 0) {
      failed = 1;
      break;
    }
    children[count++] = child;
  }
  if (input >= 0)
    fnu_close(input);
  for (int i = 0; i < count; i++) {
    struct fnu_exitinfo ei;
    if (fnu_wait(children[i], &ei, 0) != children[i] ||
        ei.reason != FNU_EXIT_NORMAL || ei.status)
      failed = 1;
  }
  if (failed)
    say("child failed\n");
  return;
syntax:
  say("invalid command or pipeline\n");
}

// Create only. An existing file must survive a repeated command.
static void create(char *path) {
  char *text = path;
  while (*text && *text != ' ')
    text++;
  if (text == path || !*text) {
    say("usage: create PATH TEXT\n");
    return;
  }
  *text++ = 0;
  int fd = fnu_open(FNU_FD_CWD, path, FNU_OPEN_CREATE | FNU_OPEN_NEW | FNU_OPEN_WRITE, 0644);
  if (fd < 0) {
    say("cannot create file\n");
    return;
  }
  size_t len = strlen(text);
  text[len] = '\n';
  struct fnu_segment seg = {text, len + 1};
  int error = fnu_write(fd, &seg, 1, FNU_IO_HERE) != (long)len + 1 || fnu_flush(fd);
  if (fnu_close(fd) || error)
    say("file write failed\n");
}

void fnu_main(void) {
  for (int i = 0; i < 3; i++)
    if (fnu_open(FNU_FD_CWD, "/dev/console", FNU_OPEN_READWRITE, 0) != i)
      fnu_exit(1);
  say(FNU_PRODUCT_NAME " " FNU_PRODUCT_VERSION " " FNU_ARCH_NAME "\n");
  for (;;) {
    char line[128], c;
    size_t n = 0;
    say("freepsd> ");
    while (io(0, &c, 1) == 1 && c != '\r' && c != '\n') {
      if ((c == 127 || c == 8) && n) {
        n--;
        say("\b \b");
      } else if (c >= ' ' && n < sizeof(line) - 1) {
        line[n++] = c;
        io(1, &c, 1);
      }
    }
    say("\n");
    line[n] = 0;
    if (!strcmp(line, "poweroff"))
      fnu_halt(FNU_HALT_POWEROFF);
    else if (!strcmp(line, "cd") || !strncmp(line, "cd ", 3)) {
      if (fnu_chdir(FNU_FD_CWD, line[2] ? line + 3 : "/"))
        say("cannot change directory\n");
    } else if (!strncmp(line, "create ", 7))
      create(line + 7);
    else if (!strcmp(line, "help"))
      say("help  cat [PATH]  create PATH TEXT  cd [PATH]  poweroff\n"
          "echo  ls  mkdir  ps  pwd  rm  rmdir  sysinfo  uname\n"
          "fnuonly  rvtest  posixtest  true  false\n"
          "Use spaces around | < > >>\n");
    else if (n)
      run(line);
  }
}
