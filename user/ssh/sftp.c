#include "sftp.h"
#include <err.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>

static struct sbuf query, reply, handle;
static int input, output;
static uint32_t sequence;
static char cwd[FX_PATH_MAX];

static void begin(int type) {
  sb_reset(&query);
  sb_put_u8(&query, type);
  sb_put_u32(&query, ++sequence);
}

static int exchange(int expected) {
  if (fx_send(output, &query) < 0)
    errx(1, "cannot send request");
  int type = fx_recv(input, &reply);
  if (type < 0 || sb_get_u32(&reply) != sequence)
    errx(1, "connection closed or invalid reply");
  if (type == FX_STATUS) {
    uint32_t status = sb_get_u32(&reply);
    char message[256];
    if (sb_get_cstring(&reply, message, sizeof(message)) < 0 ||
        sb_skip_string(&reply) < 0)
      errx(1, "invalid status");
    if (status == FX_EOF && (expected == FX_DATA || expected == FX_NAME))
      return 0;
    if (status == FX_OK && expected == FX_STATUS)
      return 1;
    warnx("%s", *message ? message : "request failed");
    return -1;
  }
  if (type != expected)
    errx(1, "unexpected response");
  return 1;
}

static int remote_path(char *out, const char *path) {
  int n;
  if (*path == '/' || !*cwd)
    n = snprintf(out, FX_PATH_MAX, "%s", path);
  else
    n = snprintf(out, FX_PATH_MAX, "%s/%s", cwd, path);
  if (n >= FX_PATH_MAX) {
    warnx("path too long");
    return -1;
  }
  return 0;
}

static int change_dir(const char *path) {
  char resolved[FX_PATH_MAX];
  struct stat st;
  begin(FX_REALPATH);
  sb_put_cstring(&query, path);
  if (exchange(FX_NAME) < 0)
    return -1;
  if (sb_get_u32(&reply) != 1 || sb_get_cstring(&reply, resolved, sizeof(resolved)) < 0)
    errx(1, "invalid path");
  begin(FX_STAT);
  sb_put_cstring(&query, resolved);
  if (exchange(FX_ATTRS) < 0)
    return -1;
  int flags = fx_get_attrs(&reply, &st);
  if (flags < 0 || !(flags & FX_MODE) || !S_ISDIR(st.st_mode)) {
    warnx("%s: not a directory", resolved);
    return -1;
  }
  strlcpy(cwd, resolved, sizeof(cwd));
  return 0;
}

static int open_remote(const char *path, int flags) {
  begin(flags ? FX_OPEN : FX_OPENDIR);
  sb_put_cstring(&query, path);
  if (flags) {
    sb_put_u32(&query, flags);
    fx_put_attrs(&query, 0);
  }
  if (exchange(FX_HANDLE) < 0)
    return -1;
  uint32_t length;
  const unsigned char *key = sb_get_string(&reply, &length);
  if (!key || !length || length > 256)
    errx(1, "invalid handle");
  sb_reset(&handle);
  sb_put_string(&handle, key, length);
  return 0;
}

static void handle_request(int type) {
  begin(type);
  sb_put(&query, handle.b, handle.len);
}

static int close_remote(void) {
  handle_request(FX_CLOSE);
  return exchange(FX_STATUS) < 0 ? -1 : 0;
}

static int list(const char *path) {
  int rc;
  if (open_remote(path, 0) < 0)
    return -1;
  for (;;) {
    handle_request(FX_READDIR);
    if ((rc = exchange(FX_NAME)) <= 0)
      break;
    uint32_t count = sb_get_u32(&reply);
    for (uint32_t i = 0; i < count; i++) {
      char name[FX_PATH_MAX];
      struct stat st;
      if (sb_get_cstring(&reply, name, sizeof(name)) < 0 ||
          sb_skip_string(&reply) < 0 || fx_get_attrs(&reply, &st) < 0)
        errx(1, "invalid directory entry");
      printf("%s%s\n", name, S_ISDIR(st.st_mode) ? "/" : "");
    }
  }
  return close_remote() < 0 ? -1 : rc;
}

static int transfer(const char *remote, const char *local, int upload) {
  static unsigned char data[FX_BLOCK];
  int fd = -1, rc = -1;
  uint64_t offset = 0;
  if (upload) {
    fd = open(local, O_RDONLY);
    if (fd < 0) {
      warn("%s", local);
      return -1;
    }
  }
  if (open_remote(remote, upload ? FX_WRITE_FLAG | FX_CREATE | FX_TRUNCATE
                                 : FX_READ_FLAG) < 0) {
    if (fd >= 0)
      close(fd);
    return -1;
  }
  if (!upload && (fd = open(local, O_WRONLY | O_CREAT | O_TRUNC, 0666)) < 0) {
    warn("%s", local);
    close_remote();
    return -1;
  }
  for (;;) {
    handle_request(upload ? FX_WRITE : FX_READ);
    fx_put64(&query, offset);
    if (upload) {
      ssize_t n = read(fd, data, sizeof(data));
      if (n < 0) {
        warn("%s", local);
        break;
      }
      if (!n) {
        rc = 0;
        break;
      }
      sb_put_string(&query, data, (uint32_t)n);
      if (exchange(FX_STATUS) < 0)
        break;
      offset += n;
    } else {
      sb_put_u32(&query, sizeof(data));
      if ((rc = exchange(FX_DATA)) <= 0)
        break;
      uint32_t length;
      const unsigned char *bytes = sb_get_string(&reply, &length);
      if (!bytes || !length || length > sizeof(data))
        errx(1, "invalid data");
      if (ssh_writen(fd, bytes, length) < 0) {
        warn("%s", local);
        rc = -1;
        break;
      }
      offset += length;
    }
  }
  if (close(fd) < 0) {
    warn("%s", local);
    rc = -1;
  }
  return close_remote() < 0 ? -1 : rc;
}

static int command(int count, char **args) {
  const char *cmd = args[0];
  char path[FX_PATH_MAX], other[FX_PATH_MAX];
  if (!strcmp(cmd, "pwd") && count == 1) {
    puts(cwd);
    return 0;
  }
  if (!strcmp(cmd, "help")) {
    puts("pwd, cd path, ls [path], get remote [local], put local [remote], "
         "mkdir path, rmdir path, rm path, rename old new, quit");
    return 0;
  }
  if (!strcmp(cmd, "ls") && count == 1)
    return list(cwd);
  if (count < 2 || count > 3)
    goto usage;
  if (!strcmp(cmd, "put") || !strcmp(cmd, "get")) {
    int upload = !strcmp(cmd, "put");
    const char *base = strrchr(args[1], '/');
    const char *dest = count == 3 ? args[2] : base ? base + 1 : args[1];
    if (remote_path(path, upload ? dest : args[1]) < 0)
      return -1;
    return transfer(path, upload ? args[1] : dest, upload);
  }
  if (remote_path(path, args[1]) < 0)
    return -1;
  if (!strcmp(cmd, "cd") && count == 2)
    return change_dir(path);
  if (!strcmp(cmd, "ls") && count == 2)
    return list(path);
  if (!strcmp(cmd, "rename") && count == 3) {
    if (remote_path(other, args[2]) < 0)
      return -1;
    begin(FX_RENAME);
    sb_put_cstring(&query, path);
    sb_put_cstring(&query, other);
  } else if (count == 2 && (!strcmp(cmd, "rm") || !strcmp(cmd, "mkdir") ||
                            !strcmp(cmd, "rmdir"))) {
    int type = !strcmp(cmd, "rm") ? FX_REMOVE : !strcmp(cmd, "mkdir") ? FX_MKDIR : FX_RMDIR;
    begin(type);
    sb_put_cstring(&query, path);
    if (type == FX_MKDIR)
      fx_put_attrs(&query, 0);
  } else
    goto usage;
  return exchange(FX_STATUS) < 0 ? -1 : 0;
usage:
  warnx("invalid command, try help");
  return -1;
}

static int split(char *line, char **args) {
  int count = 0;
  char *dst = line;
  while (*line) {
    while (*line == ' ' || *line == '\t')
      line++;
    if (!*line)
      break;
    if (count == 3)
      return -1;
    args[count++] = dst;
    char quote = 0;
    while (*line) {
      char c = *line++;
      if (!quote && (c == ' ' || c == '\t'))
        break;
      if (c == quote)
        quote = 0;
      else if (!quote && (c == '"' || c == '\''))
        quote = c;
      else if (c == '\\' && *line)
        *dst++ = *line++;
      else
        *dst++ = c;
    }
    if (quote)
      return -1;
    *dst++ = 0;
  }
  return count;
}

int main(int argc, char **argv) {
  int to[2], from[2], status = 0, child_status, interactive = isatty(0);
  char *ssh_args[12] = {"ssh", "-s"};
  int n = 2, ch;
  while ((ch = getopt(argc, argv, "6P:i:")) != -1) {
    if (n + 4 >= (int)(sizeof(ssh_args) / sizeof(*ssh_args)))
      errx(1, "too many options");
    if (ch == '6')
      ssh_args[n++] = "-6";
    else if (ch == 'P' || ch == 'i') {
      ssh_args[n++] = ch == 'P' ? "-p" : "-i";
      ssh_args[n++] = optarg;
    } else
      return 1;
  }
  if (argc - optind != 1 || argv[optind][0] == '-')
    errx(1, "usage: sftp [-6] [-P port] [-i key] [user@]host");
  ssh_args[n++] = argv[optind];
  ssh_args[n] = "sftp";
  if (pipe(to) < 0 || pipe(from) < 0)
    err(1, "pipe");
  pid_t child = fork();
  if (child < 0)
    err(1, "fork");
  if (!child) {
    if (dup2(to[0], 0) < 0 || dup2(from[1], 1) < 0)
      err(1, "dup2");
    close(to[0]);
    close(to[1]);
    close(from[0]);
    close(from[1]);
    execv("/usr/bin/ssh", ssh_args);
    err(1, "ssh");
  }
  close(to[0]);
  close(from[1]);
  output = to[1];
  input = from[0];
  signal(SIGPIPE, SIG_IGN);
  sb_init(&query);
  sb_init(&reply);
  sb_init(&handle);
  sb_put_u8(&query, FX_INIT);
  sb_put_u32(&query, FX_VERSION_NUMBER);
  if (fx_send(output, &query) < 0 || fx_recv(input, &reply) != FX_VERSION ||
      sb_get_u32(&reply) != FX_VERSION_NUMBER || change_dir(".") < 0)
    errx(1, "SFTP v3 startup failed");
  char line[2 * FX_PATH_MAX + 32], *args[3];
  for (;;) {
    if (interactive) {
      printf("sftp> ");
      fflush(stdout);
    }
    if (!fgets(line, sizeof(line), stdin))
      break;
    line[strcspn(line, "\r\n")] = 0;
    int count = split(line, args);
    if (!count)
      continue;
    if (count == 1 && (!strcmp(args[0], "quit") || !strcmp(args[0], "exit")))
      break;
    if (count < 0 || command(count, args) < 0) {
      status = 1;
      if (!interactive)
        break;
    }
  }
  close(output);
  close(input);
  if (waitpid(child, &child_status, 0) < 0 || !WIFEXITED(child_status) ||
      WEXITSTATUS(child_status))
    status = 1;
  return status;
}
