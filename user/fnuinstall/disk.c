#include "installer.h"
#include "kern/ufs2.h"
#include "kern/fat32.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>

#define SECTOR 512
#define CHUNK (128 * 1024)
#define ROOT "/mnt"

struct gpt {
  char signature[8];
  uint32 revision, size, crc, reserved;
  uint64 current, alternate, first, last;
  uint8 guid[16];
  uint64 table;
  uint32 count, stride, table_crc;
} __attribute__((packed));

struct entry {
  uint8 type[16], guid[16];
  uint64 first, last, attributes;
  uint16 name[36];
};

struct layout {
  uint8 mbr[SECTOR];
  union {
    struct gpt header;
    uint8 sector[SECTOR];
  };
  struct entry entries[128];
  uint swap_index;
  char root[37], swap[37];
};

static uint32 crc32(const void *p, size_t len) {
  const uint8 *data = p;
  uint32 crc = ~0u;
  while (len--) {
    crc ^= *data++;
    for (int i = 0; i < 8; i++)
      crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0);
  }
  return ~crc;
}

static void uuid(uint8 *raw, char *out) {
  static const int order[] = {3,2,1,0,5,4,7,6,8,9,10,11,12,13,14,15};
  static const char digits[] = "0123456789abcdef";
  arc4random_buf(raw, 16);
  raw[7] = (raw[7] & 15) | 0x40;
  raw[8] = (raw[8] & 63) | 0x80;
  if (!out)
    return;
  for (int i = 0; i < 16; i++) {
    if (i == 4 || i == 6 || i == 8 || i == 10)
      *out++ = '-';
    *out++ = digits[raw[order[i]] >> 4];
    *out++ = digits[raw[order[i]] & 15];
  }
  *out = 0;
}

static int named(const struct entry *e, const char *name) {
  for (size_t i = 0; i < sizeof(e->name) / sizeof(*e->name); i++) {
    if (e->name[i] != (uint8)name[i])
      return 0;
    if (!name[i])
      return 1;
  }
  return 0;
}

static int read_layout(int fd, uint64 sectors, struct layout *l) {
  struct gpt *h = &l->header;
  if (pread(fd, l->mbr, SECTOR, 0) != SECTOR ||
      pread(fd, l->sector, SECTOR, SECTOR) != SECTOR ||
      memcmp(h->signature, "EFI PART", 8) || h->size != sizeof(*h) ||
      h->current != 1 || h->alternate != sectors - 1 || h->table != 2 ||
      h->count != sizeof(l->entries) / sizeof(*l->entries) ||
      h->stride != sizeof(*l->entries) || h->last >= sectors - 1 ||
      h->first < 2 + sizeof(l->entries) / SECTOR || h->first >= h->last ||
      pread(fd, l->entries, sizeof(l->entries), 2 * SECTOR) != sizeof(l->entries))
    return -1;
  uint32 crc = h->crc;
  h->crc = 0;
  if (crc32(h, h->size) != crc || crc32(l->entries, sizeof(l->entries)) != h->table_crc)
    return -1;
  uint64 end = h->first;
#ifdef FNU_INSTALL_FILE
  const char *names[] = {"fnu-boot", "fnu-root", "fnu-swap"};
#else
  const char *names[] = {"EFI System", "fnu-boot", "fnu-root", "fnu-swap"};
#endif
  const uint root = sizeof(names) / sizeof(*names) - 2;
  for (uint i = 0; i < h->count; i++) {
    struct entry *e = &l->entries[i];
    if (i >= sizeof(names) / sizeof(*names)) {
      if (memcmp(e->type, (uint8[16]){0}, 16))
        return -1;
      continue;
    }
    if (!named(e, names[i]) || e->first < end || e->last < e->first || e->last > h->last)
      return -1;
    end = e->last + 1;
    uuid(e->guid, i == root ? l->root : i == root + 1 ? l->swap : NULL);
  }
  l->swap_index = root + 1;
  uuid(h->guid, NULL);
  h->table_crc = crc32(l->entries, sizeof(l->entries));
  return 0;
}

static int write_gpt(int fd, struct layout *l, uint64 size) {
  struct gpt *h = &l->header;
  uint64 blocks = sizeof(l->entries) / SECTOR;
  uint32 protective = size - 1 > 0xffffffffu ? 0xffffffffu : (uint32)(size - 1);
  memcpy(l->mbr + 446 + 12, &protective, sizeof(protective));
  h->last = size - 2 - blocks;
  for (int backup = 1; backup >= 0; backup--) {
    h->current = backup ? size - 1 : 1;
    h->alternate = backup ? 1 : size - 1;
    h->table = backup ? size - 1 - blocks : 2;
    h->crc = 0;
    h->crc = crc32(h, h->size);
    if (pwrite(fd, l->entries, sizeof(l->entries), h->table * SECTOR) != sizeof(l->entries) ||
        pwrite(fd, l->sector, SECTOR, h->current * SECTOR) != SECTOR)
      return -1;
  }
  return pwrite(fd, l->mbr, SECTOR, 0) == SECTOR && fsync(fd) == 0 ? 0 : -1;
}

int disks(struct disk *source, struct disk **targets) {
  DIR *dir = opendir("/dev");
  struct dirent *entry;
  int n = 0;
  *targets = NULL;
  source->path[0] = 0;
  if (!dir)
    return -1;
#ifdef FNU_INSTALL_FILE
  struct stat image;
  if (stat(FNU_INSTALL_FILE, &image) || !S_ISREG(image.st_mode) ||
      image.st_size <= 0 || image.st_size % SECTOR) {
    closedir(dir);
    return -1;
  }
  memset(source, 0, sizeof(*source));
  strlcpy(source->path, FNU_INSTALL_FILE, sizeof(source->path));
  source->status.info.sectors = image.st_size / SECTOR;
#endif
  while ((entry = readdir(dir))) {
    struct disk d = {0};
    struct stat st;
    if (snprintf(d.path, sizeof(d.path), "/dev/%s", entry->d_name) >= (int)sizeof(d.path) ||
        stat(d.path, &st) || !S_ISBLK(st.st_mode))
      continue;
    int fd = open(d.path, O_RDONLY);
    if (fd < 0)
      continue;
    int rc = ioctl(fd, FNU_DISKSTATUS, &d.status);
    close(fd);
    if (rc || (d.status.flags & FNU_DISK_PARTITION) || d.status.info.kind == FNU_DISK_RAMDISK)
      continue;
    if (d.status.flags & FNU_DISK_INSTALL) {
      *source = d;
      continue;
    }
    if (d.status.flags & (FNU_DISK_BUSY | FNU_DISK_BOOT))
      continue;
    struct disk *list = realloc(*targets, (n + 1) * sizeof(d));
    if (!list) {
      closedir(dir);
      return -1;
    }
    *targets = list;
    list[n++] = d;
  }
  closedir(dir);
  if (!source->path[0])
    return -1;
  for (int i = 0; i < n; i++)
    if ((*targets)[i].status.info.sectors < source->status.info.sectors)
      (*targets)[i--] = (*targets)[--n];
  return n;
}

static uint32 word(const uint8 *p) {
  uint32 value;
  memcpy(&value, p, sizeof(value));
  return value;
}

// Change the volume identifiers in the primary and backup superblocks
// before the kernel discovers the cloned partitions.
static int volume_ids(int fd, const struct layout *l) {
  uint8 sb[UFS2_SUPERBLOCK_SIZE], id[8];
#ifndef FNU_INSTALL_FILE
  uint8 sector[SECTOR];
  struct fat32_bpb *fat = (struct fat32_bpb *)sector;
  uint64 esp = l->entries[0].first * SECTOR;
  if (pread(fd, sector, SECTOR, esp) != SECTOR || fat->bytes_per_sector != SECTOR ||
      fat->backup_boot_sector == 0 || fat->backup_boot_sector >= fat->reserved_sectors ||
      fat->reserved_sectors > l->entries[0].last - l->entries[0].first + 1)
    return -1;
  fat->volume_id = arc4random();
  if (pwrite(fd, sector, SECTOR, esp) != SECTOR ||
      pwrite(fd, sector, SECTOR, esp + fat->backup_boot_sector * SECTOR) != SECTOR)
    return -1;
#endif
  const uint index = l->swap_index - 1;
  uint64 root = l->entries[index].first * SECTOR;
  uint64 size = (l->entries[index].last - l->entries[index].first + 1) * SECTOR;

  if (size < UFS2_SUPERBLOCK_OFFSET + sizeof(sb) ||
      pread(fd, sb, sizeof(sb), root + UFS2_SUPERBLOCK_OFFSET) != sizeof(sb) ||
      word(sb + UFS2_SB_magic) != UFS2_MAGIC)
    return -1;
  uint32 groups = word(sb + UFS2_SB_ncg);
  uint32 fsize = word(sb + UFS2_SB_fsize);
  uint32 fpg = word(sb + UFS2_SB_fpg);
  uint32 sblk = word(sb + UFS2_SB_sblkno);
  if (!groups || !fpg || fsize < SECTOR || fsize % SECTOR ||
      sblk >= fpg || groups > size / fsize / fpg + 1)
    return -1;
  arc4random_buf(id, sizeof(id));
  for (uint32 i = 0; i <= groups; i++) {
    uint64 pos = i == 0 ? UFS2_SUPERBLOCK_OFFSET : ((uint64)(i - 1) * fpg + sblk) * fsize;
    if (pos > size - sizeof(sb) || pread(fd, sb, sizeof(sb), root + pos) != sizeof(sb) ||
        word(sb + UFS2_SB_magic) != UFS2_MAGIC)
      return -1;
    memcpy(sb + UFS2_SB_id, id, sizeof(id));
    if (pwrite(fd, sb, sizeof(sb), root + pos) != sizeof(sb))
      return -1;
  }
  return 0;
}

static int copy_image(int in, int out, const struct layout *l) {
  uint8 *data = malloc(CHUNK), *verify = malloc(CHUNK);
  uint64 start = l->entries[0].first * SECTOR;
  uint64 end = (l->entries[l->swap_index].last + 1) * SECTOR;
  int result = -1;
  if (!data || !verify)
    goto done;
  for (uint64 at = start; at < end;) {
    size_t n = end - at < CHUNK ? end - at : CHUNK;
    if (pread(in, data, n, at) != (ssize_t)n ||
        pwrite(out, data, n, at) != (ssize_t)n ||
        pread(out, verify, n, at) != (ssize_t)n || memcmp(data, verify, n))
      goto done;
    at += n;
    progress("Copying and verifying the system", (int)((at - start) * 100 / (end - start)));
  }
  result = fsync(out);
done:
  free(data);
  free(verify);
  return result;
}

static int save(const char *path, const char *data, mode_t mode) {
  int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, mode);
  if (fd < 0)
    return -1;
  int failed = write(fd, data, strlen(data)) != (ssize_t)strlen(data) || fsync(fd);
  return close(fd) || failed ? -1 : 0;
}

static int configure(const struct layout *l, const struct settings *cfg) {
  char text[1024], line[256];
  FILE *fp = fopen(ROOT "/etc/master.passwd", "r");
  if (!fp)
    return -1;
  int found = 0;
  text[0] = 0;
  while (fgets(line, sizeof(line), fp)) {
    if (!strncmp(line, "root:", 5)) {
      char *rest = strchr(line + 5, ':');
      if (!rest || snprintf(text + strlen(text), sizeof(text) - strlen(text),
                            "root:%s%s", cfg->hash, rest) >= (int)(sizeof(text) - strlen(text))) {
        fclose(fp);
        return -1;
      }
      found = 1;
    } else if (strlcat(text, line, sizeof(text)) >= sizeof(text)) {
      fclose(fp);
      return -1;
    }
  }
  int bad = ferror(fp);
  fclose(fp);
  if (bad || !found || save(ROOT "/etc/master.passwd", text, 0600))
    return -1;
  snprintf(text, sizeof(text), "%s\n", cfg->hostname);
  if (save(ROOT "/etc/myname", text, 0644))
    return -1;
  snprintf(text, sizeof(text), "from=/dev/part-by-uuid/%s type=swap at=boot\n"
           "from=/dev/part-by-uuid/%s on=/ type=ufs2 mode=rw at=boot\n", l->swap, l->root);
  if (save(ROOT "/etc/filesystems", text, 0644))
    return -1;
  // The evaluation image creates a preset administrator and starts sshd.
  // Installed systems use the chosen password and local logins by default.
  if (unlink(ROOT "/firstboot") || unlink(ROOT "/etc/firstboot"))
    return -1;
  if (cfg->interface[0]) {
    snprintf(text, sizeof(text), "desc=Static IPv4\nstage=boot\nrequires=root\n"
             "step=/usr/bin/netconfig %s %s %s %s %s\n", cfg->interface,
             cfg->ip[0], cfg->ip[1], cfg->ip[2], cfg->ip[3]);
    if (save(ROOT "/etc/rc.d/staticip", text, 0644))
      return -1;
  }
  snprintf(text, sizeof(text), "services=fsck root sysctl hostname mountall swap tmp var "
           "dmesg syslogd powerd fnuplug %s moused consolemouse login1 login2 login3 login4 loginu0\n",
           cfg->interface[0] ? "staticip" : "");
  if (save(ROOT "/etc/rc.conf", text, 0644))
    return -1;
#ifdef FNU_INSTALL_FILE
  return 0;
#else
  return unlink(ROOT "/boot/loader.conf");
#endif
}

int deploy(const struct disk *source, const struct disk *target, const struct settings *cfg) {
  struct layout *l = calloc(1, sizeof(*l));
  struct fnu_diskstatus status;
  struct fnu_mount_req mount = {.on = ROOT, .type = "ufs2"};
  int in = -1, out = -1, result = -1;
  if (!l || (in = open(source->path, O_RDONLY)) < 0 ||
#ifndef FNU_INSTALL_FILE
      ioctl(in, FNU_DISKSTATUS, &status) || !(status.flags & FNU_DISK_INSTALL) ||
      memcmp(&status, &source->status, sizeof(status)) ||
#endif
      read_layout(in, source->status.info.sectors, l))
    goto done;
  if ((out = open(target->path, O_RDWR)) < 0 || ioctl(out, FNU_DISKSTATUS, &status) ||
      status.flags || memcmp(&status, &target->status, sizeof(status)) ||
      status.info.sectors < source->status.info.sectors)
    goto done;
  if (copy_image(in, out, l) || volume_ids(out, l) || write_gpt(out, l, status.info.sectors))
    goto done;
  // Closing a writable whole disk triggers a partition scan.
  if (close(out)) {
    out = -1;
    goto done;
  }
  out = -1;
  progress("Configuring the new root filesystem", 100);
  snprintf(mount.from, sizeof(mount.from), "/dev/part-by-uuid/%s", l->root);
  if (fnu_mount(&mount) < 0)
    goto done;
  result = configure(l, cfg);
  if (fnu_unmount(ROOT, 0) < 0)
    result = -1;
done:
  if (in >= 0)
    close(in);
  if (out >= 0)
    close(out);
  free(l);
  return result;
}
