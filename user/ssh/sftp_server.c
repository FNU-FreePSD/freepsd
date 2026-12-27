#include "sftp.h"
#include <dirent.h>
#include <fcntl.h>
#include <limits.h>
#include <sys/time.h>

struct handle {
  uint32_t id;
  int fd;
  DIR *dir;
};

static struct handle handles[64];
static uint32_t next_id;
static unsigned char data[FX_BLOCK];

static int file_error(void) {
  switch (errno) {
  case ENOENT:
  case ENOTDIR: return FX_NO_FILE;
  case EPERM:
  case EACCES:
  case EROFS: return FX_DENIED;
  case ENOSYS:
  case EOPNOTSUPP: return FX_UNSUPPORTED;
  default: return FX_FAILURE;
  }
}

static int result(int rc) { return rc < 0 ? file_error() : FX_OK; }

static struct handle *get_handle(struct sbuf *p) {
  uint32_t length;
  const unsigned char *key = sb_get_string(p, &length);
  if (!key || length != 4)
    return 0;
  struct sbuf token = {.b = (unsigned char *)key, .len = length};
  uint32_t id = sb_get_u32(&token);
  if (id)
    for (size_t i = 0; i < sizeof(handles) / sizeof(*handles); i++)
      if (handles[i].id == id)
        return &handles[i];
  return 0;
}

static int close_handle(struct handle *h) {
  h->id = 0;
  return result(h->dir ? closedir(h->dir) : close(h->fd));
}

static int open_handle(struct sbuf *p, struct sbuf *out, const char *path, int directory) {
  struct handle *h = 0;
  for (size_t i = 0; i < sizeof(handles) / sizeof(*handles); i++)
    if (!handles[i].id) {
      h = &handles[i];
      break;
    }
  if (!h || next_id == UINT32_MAX)
    return FX_FAILURE;
  if (directory) {
    if (sb_left(p))
      return FX_BAD_MESSAGE;
    h->dir = opendir(path);
    if (!h->dir)
      return file_error();
    h->fd = dirfd(h->dir);
  } else {
    struct stat attrs;
    uint32_t flags = sb_get_u32(p);
    int mask = fx_get_attrs(p, &attrs);
    if (mask < 0 || sb_left(p) || (flags & ~63U) ||
        !(flags & (FX_READ_FLAG | FX_WRITE_FLAG)) ||
        ((flags & (FX_TRUNCATE | FX_APPEND)) && !(flags & FX_WRITE_FLAG)) ||
        ((flags & FX_EXCLUSIVE) && !(flags & FX_CREATE)))
      return FX_BAD_MESSAGE;
    int mode = (flags & FX_WRITE_FLAG) ? (flags & FX_READ_FLAG ? O_RDWR : O_WRONLY)
                                       : O_RDONLY;
    if (flags & FX_CREATE) mode |= O_CREAT;
    if (flags & FX_EXCLUSIVE) mode |= O_EXCL;
    if (flags & FX_TRUNCATE) mode |= O_TRUNC;
    if (flags & FX_APPEND) mode |= O_APPEND;
    h->dir = 0;
    h->fd = open(path, mode, mask & FX_MODE ? attrs.st_mode & 0777 : 0666);
    if (h->fd < 0)
      return file_error();
  }
  h->id = ++next_id;
  sb_put_u8(out, FX_HANDLE);
  sb_put_u32(out, 4);
  sb_put_u32(out, h->id);
  return -1;
}

static int read_dir(struct handle *h, struct sbuf *out) {
  struct sbuf names;
  uint32_t count = 0;
  int status = FX_EOF;

  sb_init(&names);
  while (count < 64 && names.len < FX_BLOCK) {
    errno = 0;
    struct dirent *entry = readdir(h->dir);
    if (!entry) {
      if (errno)
        status = file_error();
      break;
    }
    struct stat st;
    if (fstatat(h->fd, entry->d_name, &st, AT_SYMLINK_NOFOLLOW) < 0) {
      if (errno == ENOENT)
        continue;
      status = file_error();
      break;
    }
    sb_put_cstring(&names, entry->d_name);
    sb_put_cstring(&names, entry->d_name);
    fx_put_attrs(&names, &st);
    count++;
  }
  if (count && !names.err) {
    sb_put_u8(out, FX_NAME);
    sb_put_u32(out, count);
    sb_put(out, names.b, names.len);
    status = -1;
  } else if (names.err)
    status = FX_FAILURE;
  sb_free(&names);
  return status;
}

static int set_attrs(struct sbuf *p, int fd, const char *path) {
  struct stat st;
  int flags = fx_get_attrs(p, &st);
  if (flags < 0 || sb_left(p))
    return FX_BAD_MESSAGE;
  if ((flags & FX_SIZE) && (path ? truncate(path, st.st_size) : ftruncate(fd, st.st_size)) < 0)
    return file_error();
  if ((flags & FX_OWNER) && (path ? chown(path, st.st_uid, st.st_gid)
                                  : fchown(fd, st.st_uid, st.st_gid)) < 0)
    return file_error();
  if ((flags & FX_MODE) && (path ? chmod(path, st.st_mode & 07777)
                                 : fchmod(fd, st.st_mode & 07777)) < 0)
    return file_error();
  if (flags & FX_TIMES) {
    struct timespec times[2] = {st.st_atim, st.st_mtim};
    return result(path ? utimensat(AT_FDCWD, path, times, 0) : futimens(fd, times));
  }
  return FX_OK;
}

static int handle_request(int type, struct sbuf *p, struct sbuf *out) {
  struct handle *h = get_handle(p);
  struct stat st;
  if (!h)
    return FX_FAILURE;
  if (type == FX_FSETSTAT)
    return set_attrs(p, h->fd, 0);
  if (type == FX_READ || type == FX_WRITE) {
    uint64_t offset = fx_get64(p);
    uint32_t length;
    const unsigned char *bytes = 0;
    if (type == FX_READ)
      length = sb_get_u32(p);
    else
      bytes = sb_get_string(p, &length);
    if (p->err || sb_left(p) || offset > (uint64_t)INT64_MAX - length || h->dir)
      return FX_BAD_MESSAGE;
    if (type == FX_READ) {
      if (length > sizeof(data))
        length = sizeof(data);
      ssize_t n = pread(h->fd, data, length, (off_t)offset);
      if (n < 0)
        return file_error();
      if (!n)
        return FX_EOF;
      sb_put_u8(out, FX_DATA);
      sb_put_string(out, data, (uint32_t)n);
      return -1;
    }
    while (length) {
      ssize_t n = pwrite(h->fd, bytes, length, (off_t)offset);
      if (n <= 0)
        return n < 0 ? file_error() : FX_FAILURE;
      bytes += n;
      offset += n;
      length -= (uint32_t)n;
    }
    return FX_OK;
  }
  if (sb_left(p))
    return FX_BAD_MESSAGE;
  if (type == FX_CLOSE)
    return close_handle(h);
  if (type == FX_READDIR)
    return h->dir ? read_dir(h, out) : FX_FAILURE;
  if (type == FX_EXTENDED)
    return result(fsync(h->fd));
  if (fstat(h->fd, &st) < 0)
    return file_error();
  sb_put_u8(out, FX_ATTRS);
  fx_put_attrs(out, &st);
  return -1;
}

static int path_request(int type, struct sbuf *p, struct sbuf *out) {
  char path[FX_PATH_MAX], other[FX_PATH_MAX];
  struct stat st;
  if (sb_get_cstring(p, path, sizeof(path)) < 0)
    return FX_BAD_MESSAGE;
  if (type == FX_OPEN || type == FX_OPENDIR)
    return open_handle(p, out, path, type == FX_OPENDIR);
  if (type == FX_SETSTAT)
    return set_attrs(p, -1, path);
  if (type == FX_MKDIR) {
    int flags = fx_get_attrs(p, &st);
    if (flags < 0 || sb_left(p))
      return FX_BAD_MESSAGE;
    return result(mkdir(path, flags & FX_MODE ? st.st_mode & 0777 : 0777));
  }
  if (type == FX_RENAME || type == FX_SYMLINK || type == FX_EXTENDED) {
    if (sb_get_cstring(p, other, sizeof(other)) < 0 || sb_left(p))
      return FX_BAD_MESSAGE;
    if (type == FX_SYMLINK)
      return result(symlink(path, other));
    if (type == FX_RENAME && (lstat(other, &st) == 0 || errno != ENOENT))
      return FX_FAILURE;
    return result(rename(path, other));
  }
  if (sb_left(p))
    return FX_BAD_MESSAGE;
  switch (type) {
  case FX_REMOVE: return result(unlink(path));
  case FX_RMDIR: return result(rmdir(path));
  case FX_STAT:
  case FX_LSTAT:
    if ((type == FX_STAT ? stat(path, &st) : lstat(path, &st)) < 0)
      return file_error();
    sb_put_u8(out, FX_ATTRS);
    fx_put_attrs(out, &st);
    return -1;
  case FX_REALPATH:
    if (!realpath(*path ? path : ".", other))
      return file_error();
    break;
  case FX_READLINK: {
    ssize_t length = readlink(path, other, sizeof(other));
    if (length < 0)
      return file_error();
    if ((size_t)length == sizeof(other))
      return FX_FAILURE;
    other[length] = 0;
    break;
  }
  default: return FX_UNSUPPORTED;
  }
  sb_put_u8(out, FX_NAME);
  sb_put_u32(out, 1);
  sb_put_cstring(out, other);
  sb_put_cstring(out, other);
  fx_put_attrs(out, 0);
  return -1;
}

static int request(int type, struct sbuf *p, struct sbuf *out) {
  switch (type) {
  case FX_CLOSE: case FX_READ: case FX_WRITE: case FX_FSTAT:
  case FX_FSETSTAT: case FX_READDIR:
    return handle_request(type, p, out);
  case FX_EXTENDED: {
    char name[64];
    if (sb_get_cstring(p, name, sizeof(name)) < 0)
      return FX_BAD_MESSAGE;
    if (!strcmp(name, "fsync@openssh.com"))
      return handle_request(type, p, out);
    if (strcmp(name, "posix-rename@openssh.com"))
      return FX_UNSUPPORTED;
    break;
  }
  default:
    if (type < FX_OPEN || type > FX_SYMLINK)
      return FX_UNSUPPORTED;
  }
  return path_request(type, p, out);
}

int sftp_server(void) {
  struct sbuf p, out, reply;
  int type;
  sb_init(&p);
  sb_init(&out);
  sb_init(&reply);
  if (fx_recv(0, &p) != FX_INIT || sb_get_u32(&p) < FX_VERSION_NUMBER)
    return 1;
  sb_put_u8(&out, FX_VERSION);
  sb_put_u32(&out, FX_VERSION_NUMBER);
  sb_put_cstring(&out, "posix-rename@openssh.com");
  sb_put_cstring(&out, "1");
  sb_put_cstring(&out, "fsync@openssh.com");
  sb_put_cstring(&out, "1");
  if (fx_send(1, &out) < 0)
    return 1;
  while ((type = fx_recv(0, &p)) >= 0) {
    uint32_t id = sb_get_u32(&p);
    sb_reset(&out);
    int status = request(type, &p, &out);
    if (status >= 0) {
      sb_put_u8(&out, FX_STATUS);
      sb_put_u32(&out, status);
      sb_put_cstring(&out, status == FX_OK ? "OK" : status == FX_EOF ? "EOF" :
                     status == FX_NO_FILE ? "No such file" : status == FX_DENIED ?
                     "Permission denied" : status == FX_UNSUPPORTED ? "Unsupported" :
                     status == FX_BAD_MESSAGE ? "Bad message" : "Failure");
      sb_put_cstring(&out, "");
    }
    if (out.err || !out.len)
      return 1;
    sb_reset(&reply);
    sb_put_u8(&reply, out.b[0]);
    sb_put_u32(&reply, id);
    sb_put(&reply, out.b + 1, out.len - 1);
    if (fx_send(1, &reply) < 0)
      return 1;
  }
  for (size_t i = 0; i < sizeof(handles) / sizeof(*handles); i++)
    if (handles[i].id)
      close_handle(&handles[i]);
  sb_free(&p);
  sb_free(&out);
  sb_free(&reply);
  return 0;
}
