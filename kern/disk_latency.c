#include "disk_latency.h"
#include "blockdev.h"
#include "defs.h"
#include "devfs.h"
#include "malloc.h"
#include "mutex.h"

// Four intervals per power of two, covering the full range of signed
// nanosecond timestamps in microseconds. Report inclusive upper bounds.
#define BINS_PER_OCTAVE 4
#define NS_PER_US 1000
#define OCTAVES (64 - __builtin_clzll(__INT64_MAX__ / NS_PER_US))
#define BINS (BINS_PER_OCTAVE * OCTAVES)

_Static_assert(sizeof("hw.disk..command") + DEVFS_NAME_MAX <= FNU_CTL_NAMELEN,
               "disk statistics keys must fit sysctl names");

struct histogram {
  uint64_t bins[BINS];
  uint64_t errors;
};

struct disk_latency {
  struct disk_latency *next;
  char name[DEVFS_NAME_MAX + 1];
  char keys[DISK_OPERATIONS][FNU_CTL_NAMELEN];
  struct histogram hist[DISK_OPERATIONS];
  int64_t attached;
};

static const char *const operations[DISK_OPERATIONS] = {
    [DISK_READ] = "read", [DISK_WRITE] = "write", [DISK_FSYNC] = "fsync",
    [DISK_SLOT] = "slot", [DISK_COMMAND] = "command"};

// sysctl retains the names and callback arguments. Keep one allocation
// per published name, including across removable media changes.
static struct mutex registry_lock = MUTEX_INITIALIZER("disk latency");
static struct disk_latency *registry;
static struct disk_latency *devices[NBLOCKMAJOR][minor(~0u) + 1];

static uint bucket(uint64_t us) {
  uint exponent = 63 - __builtin_clzll(us);
  uint64_t base = 1ULL << exponent;

  return exponent * BINS_PER_OCTAVE + (us - base) * BINS_PER_OCTAVE / base;
}

static uint64_t upper_bound(uint bin) {
  uint64_t base = 1ULL << (bin / BINS_PER_OCTAVE);
  uint step = bin % BINS_PER_OCTAVE + 1;

  return base + (base * step + BINS_PER_OCTAVE - 1) / BINS_PER_OCTAVE - 1;
}

// Nearest rank, rounded up. Avoid multiplying the lifetime count by 100.
static uint64_t percentile(const uint64_t *bins, uint64_t rank) {
  if (rank == 0)
    return 0;
  for (uint i = 0; i < BINS; i++) {
    if (bins[i] >= rank)
      return upper_bound(i);
    rank -= bins[i];
  }
  return 0;
}

static int summary(void *arg, char *out, size_t max) {
  struct histogram *h = arg;
  uint64_t bins[BINS], count = 0;
  uint64_t errors = __atomic_load_n(&h->errors, __ATOMIC_ACQUIRE);

  // Use one snapshot for the count and all three ranks, even as I/O runs.
  for (uint i = 0; i < BINS; i++) {
    bins[i] = __atomic_load_n(&h->bins[i], __ATOMIC_RELAXED);
    count += bins[i];
  }
  return snprintf(out, max, "count=%lu errors=%lu p50_us=%lu p95_us=%lu p99_us=%lu",
                  (ulong)count, (ulong)errors,
                  (ulong)percentile(bins, count - count / 2),
                  (ulong)percentile(bins, count - count / 20),
                  (ulong)percentile(bins, count - count / 100));
}

static void reset_histograms(struct disk_latency *disk) {
  for (uint op = 0; op < DISK_OPERATIONS; op++) {
    struct histogram *h = &disk->hist[op];

    __atomic_store_n(&h->errors, 0, __ATOMIC_RELAXED);
    for (uint i = 0; i < BINS; i++)
      __atomic_store_n(&h->bins[i], 0, __ATOMIC_RELAXED);
  }
}

void disk_latency_attach(uint device, const char *name) {
  struct disk_latency *disk, *fresh;
  struct fnu_diskinfo info;
  int nvme = blockdev_ident(device, &info) == 0 && info.kind == FNU_DISK_NVME;

  fresh = malloc(sizeof(*fresh), M_DEVBUF, M_WAITOK | M_CANFAIL | M_ZERO);
  mtx_enter(&registry_lock);
  for (disk = registry; disk != 0; disk = disk->next)
    if (strcmp(disk->name, name) == 0)
      break;
  if (disk != 0) {
    reset_histograms(disk);
  } else if (fresh != 0) {
    disk = fresh;
    strlcpy(disk->name, name, sizeof(disk->name));
    disk->next = registry;
    registry = disk;
  }
  if (disk != 0) {
    __atomic_store_n(&disk->attached, uptime_ns(), __ATOMIC_RELEASE);
    __atomic_store_n(&devices[major(device)][minor(device)], disk, __ATOMIC_RELEASE);
  }
  mtx_leave(&registry_lock);
  if (disk != fresh) {
    free(fresh, M_DEVBUF);
    return;
  }
  if (disk == 0)
    return;
  for (uint op = 0; op < DISK_OPERATIONS; op++) {
    if (!nvme && (op == DISK_SLOT || op == DISK_COMMAND))
      continue;
    snprintf(disk->keys[op], sizeof(disk->keys[op]), "hw.disk.%s.%s", name,
             operations[op]);
    sysctl_add_string_fn(disk->keys[op], summary, &disk->hist[op], FNU_PLEDGE_VMINFO);
  }
}

void disk_latency_detach(uint device) {
  struct disk_latency *disk =
      __atomic_exchange_n(&devices[major(device)][minor(device)], 0, __ATOMIC_ACQ_REL);
  if (disk != 0)
    __atomic_store_n(&disk->attached, __INT64_MAX__, __ATOMIC_RELEASE);
}

struct disk_sample disk_latency_begin(uint device) {
  struct disk_sample sample = {0};

  if (major(device) < NBLOCKMAJOR)
    sample.disk = __atomic_load_n(&devices[major(device)][minor(device)], __ATOMIC_ACQUIRE);
  if (sample.disk != 0)
    sample.start = uptime_ns();
  return sample;
}

void disk_latency_end(struct disk_sample sample, enum disk_operation op, int failed) {
  if (sample.disk == 0 ||
      sample.start < __atomic_load_n(&sample.disk->attached, __ATOMIC_ACQUIRE))
    return;
  int64_t elapsed = uptime_ns() - sample.start;
  if (elapsed < 0)
    return;
  struct histogram *h = &sample.disk->hist[op];
  uint64_t us = ((uint64_t)elapsed + NS_PER_US - 1) / NS_PER_US;

  __atomic_add_fetch(&h->bins[bucket(us ? us : 1)], 1, __ATOMIC_RELAXED);
  if (failed)
    __atomic_add_fetch(&h->errors, 1, __ATOMIC_RELEASE);
}
