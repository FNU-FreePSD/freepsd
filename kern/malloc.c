// MALLOC

#include "defs.h"
#include "malloc.h"
#include "mmu.h"
#include "proc.h"

#define MAGIC 0x6d616c63u
#define HDR 16
#define NCLASS 8 // 16 ... 2048
#define BIG (PGSIZE / 2)

struct page {
  uint32_t magic;
  uint32_t class;
};

struct chunk {
  struct chunk *next;
};

static struct {
  struct mutex lock;
  struct chunk *list;
} cls[NCLASS];

// Keep at most one recently freed chunk per size and CPU.
struct local_cache {
  struct chunk *spare[NCLASS];
  int64_t inuse[M_LAST];
  int64_t small;
} __attribute__((aligned(64)));

static struct local_cache local[MAXCPU];

void kmeminit(void) {
  for (int i = 0; i < NCLASS; i++)
    mtx_init(&cls[i].lock, "malloc");
}

static int class_of(size_t n) {
  size_t size = 16;
  int c = 0;

  while (size < n) {
    size <<= 1;
    c++;
  }
  return c;
}

// lock held
static int grow(int c, int flags) {
  char *pg = (flags & (M_NOWAIT | M_CANFAIL)) ? page_alloc_optional() : page_alloc();
  struct page *h;
  size_t size = (size_t)16 << c, off;

  if (pg == 0)
    return -1;
  h = (struct page *)pg;
  h->magic = MAGIC;
  h->class = (uint32_t)c;
  for (off = HDR; off + size <= PGSIZE; off += size) {
    struct chunk *f = (struct chunk *)(pg + off);

    f->next = cls[c].list;
    cls[c].list = f;
  }
  return 0;
}

static void count(int type, int64_t bytes, int small) {
  struct local_cache *cache;

  spinlock_enter();
  cache = &local[cpuid()];
  if (type >= 0 && type < M_LAST)
    __atomic_fetch_add(&cache->inuse[type], bytes, __ATOMIC_RELAXED);
  if (small)
    __atomic_fetch_add(&cache->small, bytes, __ATOMIC_RELAXED);
  spinlock_exit();
}

void *malloc(size_t size, int type, int flags) {
  struct chunk *f;
  void *p;
  int c;

  if (size == 0)
    size = 1;
  if (size > BIG) {
    p = kheap_alloc(size, 0, flags);
    if (p == 0) {
      if (flags & (M_NOWAIT | M_CANFAIL))
        return 0;
      panic("malloc: out of memory");
    }
    if (flags & M_ZERO)
      memset(p, 0, size);
    count(type, (int64_t)size, 0);
    return p;
  }
  c = class_of(size);
  spinlock_enter();
  struct local_cache *cache = &local[cpuid()];
  f = cache->spare[c];
  if (f != 0) {
    cache->spare[c] = 0;
  } else {
    mtx_enter(&cls[c].lock);
    if (cls[c].list == 0 && grow(c, flags) < 0) {
      mtx_leave(&cls[c].lock);
      spinlock_exit();
      if (flags & (M_NOWAIT | M_CANFAIL))
        return 0;
      panic("malloc: out of memory");
    }
    f = cls[c].list;
    cls[c].list = f->next;
    mtx_leave(&cls[c].lock);
  }
  spinlock_exit();
  if (flags & M_ZERO)
    memset(f, 0, (size_t)16 << c);
  count(type, (int64_t)16 << c, 1);
  return f;
}

void free(void *p, int type) {
  struct page *h;
  struct chunk *f = p;
  int c;

  if (p == 0)
    return;
  if (kheap_owns(p)) {
    count(type, -(int64_t)kheap_free(p), 0);
    return;
  }
  h = (struct page *)((uintptr_t)p & ~(uintptr_t)(PGSIZE - 1));
  if (h->magic != MAGIC || h->class >= NCLASS)
    panic("free: %p is not from malloc", p);
  c = (int)h->class;
  spinlock_enter();
  struct local_cache *cache = &local[cpuid()];
  if (cache->spare[c] == 0) {
    cache->spare[c] = f;
  } else {
    mtx_enter(&cls[c].lock);
    f->next = cls[c].list;
    cls[c].list = f;
    mtx_leave(&cls[c].lock);
  }
  spinlock_exit();
  count(type, -((int64_t)16 << c), 1);
}

int64_t malloc_inuse(void) {
  int64_t bytes = 0;

  for (int i = 0; i < ncpus; i++)
    bytes += __atomic_load_n(&local[i].small, __ATOMIC_RELAXED);
  return bytes;
}

int64_t malloc_inuse_type(int type) {
  int64_t bytes = 0;

  if (type < 0 || type >= M_LAST)
    return 0;
  for (int i = 0; i < ncpus; i++)
    bytes += __atomic_load_n(&local[i].inuse[type], __ATOMIC_RELAXED);
  return bytes;
}
