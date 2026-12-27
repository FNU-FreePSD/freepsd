#ifndef PRONINX_SFTP_H
#define PRONINX_SFTP_H
#include "ssh.h"
#include <sys/stat.h>
#include <limits.h>

enum {
  FX_INIT = 1, FX_VERSION, FX_OPEN, FX_CLOSE, FX_READ, FX_WRITE, FX_LSTAT,
  FX_FSTAT, FX_SETSTAT, FX_FSETSTAT, FX_OPENDIR, FX_READDIR, FX_REMOVE,
  FX_MKDIR, FX_RMDIR, FX_REALPATH, FX_STAT, FX_RENAME, FX_READLINK, FX_SYMLINK,
  FX_STATUS = 101, FX_HANDLE, FX_DATA, FX_NAME, FX_ATTRS, FX_EXTENDED = 200
};
enum {
  FX_OK, FX_EOF, FX_NO_FILE, FX_DENIED, FX_FAILURE, FX_BAD_MESSAGE,
  FX_NO_CONNECTION, FX_LOST, FX_UNSUPPORTED
};
enum {
  FX_READ_FLAG = 1, FX_WRITE_FLAG = 2, FX_APPEND = 4, FX_CREATE = 8,
  FX_TRUNCATE = 16, FX_EXCLUSIVE = 32
};
enum {
  FX_SIZE = 1, FX_OWNER = 2, FX_MODE = 4, FX_TIMES = 8
};
#define FX_VERSION_NUMBER 3
#define FX_BLOCK 32768
#define FX_PATH_MAX PATH_MAX
#define FX_PACKET_LIMIT (256 * 1024)

int fx_send(int fd, struct sbuf *packet);
int fx_recv(int fd, struct sbuf *packet);
void fx_put64(struct sbuf *packet, uint64_t value);
uint64_t fx_get64(struct sbuf *packet);
void fx_put_attrs(struct sbuf *packet, const struct stat *st);
int fx_get_attrs(struct sbuf *packet, struct stat *st);
int sftp_server(void);
#endif
