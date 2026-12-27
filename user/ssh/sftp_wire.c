#include "sftp.h"
#include <arpa/inet.h>

int fx_send(int fd, struct sbuf *p) {
  uint32_t length = htonl(p->len);
  if (p->err || !p->len || p->len > FX_PACKET_LIMIT ||
      ssh_writen(fd, &length, sizeof(length)) < 0)
    return -1;
  return ssh_writen(fd, p->b, p->len);
}

int fx_recv(int fd, struct sbuf *p) {
  uint32_t length;
  sb_reset(p);
  if (ssh_readn(fd, &length, sizeof(length)) < 0)
    return -1;
  length = ntohl(length);
  if (length < 5 || length > FX_PACKET_LIMIT || sb_reserve(p, length) < 0 ||
      ssh_readn(fd, p->b, length) < 0)
    return -1;
  p->len = length;
  return sb_get_u8(p);
}

void fx_put64(struct sbuf *p, uint64_t value) {
  sb_put_u32(p, (uint32_t)(value >> 32));
  sb_put_u32(p, (uint32_t)value);
}

uint64_t fx_get64(struct sbuf *p) {
  uint64_t high = sb_get_u32(p);
  return (high << 32) | sb_get_u32(p);
}

void fx_put_attrs(struct sbuf *p, const struct stat *st) {
  if (!st) {
    sb_put_u32(p, 0);
    return;
  }
  sb_put_u32(p, FX_SIZE | FX_OWNER | FX_MODE | FX_TIMES);
  fx_put64(p, st->st_size);
  sb_put_u32(p, st->st_uid);
  sb_put_u32(p, st->st_gid);
  sb_put_u32(p, st->st_mode);
  sb_put_u32(p, st->st_atime);
  sb_put_u32(p, st->st_mtime);
}

int fx_get_attrs(struct sbuf *p, struct stat *st) {
  uint32_t flags = sb_get_u32(p);
  memset(st, 0, sizeof(*st));
  if (flags & ~(FX_SIZE | FX_OWNER | FX_MODE | FX_TIMES))
    return -1;
  if (flags & FX_SIZE)
    st->st_size = (off_t)fx_get64(p);
  if (flags & FX_OWNER) {
    st->st_uid = sb_get_u32(p);
    st->st_gid = sb_get_u32(p);
  }
  if (flags & FX_MODE)
    st->st_mode = sb_get_u32(p);
  if (flags & FX_TIMES) {
    st->st_atime = sb_get_u32(p);
    st->st_mtime = sb_get_u32(p);
  }
  return p->err || st->st_size < 0 ? -1 : (int)flags;
}
