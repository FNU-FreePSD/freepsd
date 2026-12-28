// BUFFER CACHE

#include "buf.h"
#include "blockdev.h"
#include "defs.h"
#include "mmu.h"
#include "param.h"
#include "proc.h"
#include "sleeplock.h"
#include "mutex.h"

int nbuf;

// A lookup and its free-list transition use only the key's group.
// The global lock protects memory, dirty and pin lists, and transfers
// between groups. Take it before any group lock, never in reverse.
struct buf_group {
  struct mutex lock;
  struct buf head;
  struct buf age;
} __attribute__((aligned(64)));

static struct buf_group groups[MAXCPU];
static uint ngroups;
static struct mutex hint_lock;

struct {
  struct mutex lock;
  struct buf *devices[BUFHASH];
  struct buf *hash[BUFHASH];

  struct buf dirty;
  int ndirty;
  uint seq;
} bcache;

static uchar *cluster;
static uint clusterbytes;
static struct buf clusterbuf;

// BUFFER MEMORY
#define BUF_MINORDER 9                          // 512 bytes
#define BUF_MAXORDER 16                         // 64 KB
#define BUF_ORDERS (BUF_MAXORDER - BUF_MINORDER + 1)

static void hash_remove(struct buf *b);
static int bio_push_oldest(void);
static void bufmem_wake(void);

static uchar *bufregion;
static uint64_t bufregion_bytes;
static uint64_t bufmem_gen;
static uchar *buddy[BUF_ORDERS];
static int bufwaiters;

static int order_of(uint size) {
  int o = BUF_MINORDER;

  while (((uint)1 << o) < size && o < BUF_MAXORDER)
    o++;
  return o;
}

static void buddy_push(int o, uchar *p) {
  *(uchar **)p = buddy[o - BUF_MINORDER];
  buddy[o - BUF_MINORDER] = p;
}

static uchar *buddy_pop(int o) {
  uchar *p = buddy[o - BUF_MINORDER];

  if (p != 0)
    buddy[o - BUF_MINORDER] = *(uchar **)p;
  return p;
}

static int buddy_take(int o, uchar *p) {
  uchar **pp;

  for (pp = &buddy[o - BUF_MINORDER]; *pp != 0; pp = (uchar **)*pp)
    if (*pp == p) {
      *pp = *(uchar **)p;
      return 1;
    }
  return 0;
}

// bcache.lock held
static uchar *buddy_alloc(int o) {
  uchar *p;
  int big;

  if ((p = buddy_pop(o)) != 0)
    return p;
  for (big = o + 1; big <= BUF_MAXORDER; big++)
    if ((p = buddy_pop(big)) != 0) {
      while (--big >= o)
        buddy_push(big, p + ((uintptr_t)1 << big));
      return p;
    }
  return 0;
}

// bcache.lock held
static void buddy_release(int o, uchar *p) {
  while (o < BUF_MAXORDER) {
    uintptr_t off = (uintptr_t)(p - bufregion);
    uchar *mate = bufregion + (off ^ ((uintptr_t)1 << o));

    if ((uint64_t)(mate - bufregion) + ((uint64_t)1 << o) > bufregion_bytes)
      break;
    if (!buddy_take(o, mate))
      break;
    p = p < mate ? p : mate;
    o++;
  }
  buddy_push(o, p);
  bufmem_gen++;
}

// bcache.lock held
static uint64_t buffers_discard(struct buf *keep, uint64_t want) {
  struct buf *lists[2], *head, *b, *next;
  uint64_t got = 0;
  int i;

  for (uint g = 0; g < ngroups && got < want; g++) {
    struct buf_group *group = &groups[g];

    mtx_enter(&group->lock);
    lists[0] = &group->age;
    lists[1] = &group->head;
    for (i = 0; i < 2 && got < want; i++) {
      head = lists[i];
      for (b = head->next; b != head && got < want; b = next) {
        next = b->next;
        if (b == keep || b->data == 0)
          continue;
        hash_remove(b);
        buddy_release(order_of(b->bufsize), b->data);
        got += b->bufsize;
        b->data = 0;
        b->bufsize = 0;
        b->flags &= ~B_VALID;
      }
    }
    mtx_leave(&group->lock);
  }
  return got;
}

// HIBERNATE
void bio_hibernate(void) {
  int o;
  uchar *p;

  mtx_enter(&bcache.lock);
  buffers_discard(0, bufregion_bytes);
  for (o = BUF_MINORDER; o <= BUF_MAXORDER; o++)
    for (p = buddy[o - BUF_MINORDER]; p != 0; p = *(uchar **)p)
      memset(p + sizeof(uchar *), 0, ((uint64_t)1 << o) - sizeof(uchar *));
  mtx_leave(&bcache.lock);
}

static uchar *bufmem_get(struct buf *b, uint size, uint64_t *gen) {
  int o = order_of(size);
  uchar *p;

  mtx_enter(&bcache.lock);
  if ((p = buddy_alloc(o)) == 0) {
    buffers_discard(b, (uint64_t)1 << o);
    p = buddy_alloc(o);
  }
  *gen = bufmem_gen;
  mtx_leave(&bcache.lock);
  return p;
}

static int bufwait(uint64_t gen) {
  int result = 0;

  if (bio_push_oldest() == 0)
    return 0;
  mtx_enter(&bcache.lock);
  if (bufmem_gen == gen) {
    __atomic_add_fetch(&bufwaiters, 1, __ATOMIC_RELAXED);
    msleep(&bufregion_bytes, &bcache.lock, PRIBIO, "bio", HZ);
    __atomic_sub_fetch(&bufwaiters, 1, __ATOMIC_RELAXED);
    if (bufmem_gen == gen)
      result = -1;
  }
  mtx_leave(&bcache.lock);
  return result;
}

static void bufmem_wake(void) {
  if (__atomic_load_n(&bufwaiters, __ATOMIC_RELAXED) > 0)
    wakeup(&bufregion_bytes);
}

static int allocbuf(struct buf *b, uint size, int keep, uint64_t *gen) {
  uchar *mem;

  if (size == 0)
    size = BSIZE;
  if (b->bufsize == size)
    return 0;
  if ((mem = bufmem_get(b, size, gen)) == 0)
    return -1;
  if (keep && b->data != 0)
    memmove(mem, b->data, b->bufsize < size ? b->bufsize : size);
  // Publish the replacement before returning the old storage to the
  // allocator. Raw overlays inspect both fields under bcache.lock.
  mtx_enter(&bcache.lock);
  if (b->data != 0) {
    buddy_release(order_of(b->bufsize), b->data);
    bufmem_wake();
  }
  b->data = mem;
  b->bufsize = size;
  mtx_leave(&bcache.lock);
  if (!keep)
    b->flags &= ~B_VALID;
  return 0;
}

static void freelist_insert(struct buf *b) {
  struct buf *head = &b->group->head;

  b->next = head->next;
  b->prev = head;
  head->next->prev = b;
  head->next = b;
}

static void agelist_append(struct buf *b) {
  struct buf *age = &b->group->age;

  b->next = age;
  b->prev = age->prev;
  age->prev->next = b;
  age->prev = b;
}

static void freelist_remove(struct buf *b) {
  b->next->prev = b->prev;
  b->prev->next = b->next;
  b->next = b->prev = 0;
}

static void dirty_insert(struct buf *b) {
  b->dirtyseq = ++bcache.seq;
  b->dnext = &bcache.dirty;
  b->dprev = bcache.dirty.dprev;
  bcache.dirty.dprev->dnext = b;
  bcache.dirty.dprev = b;
  if ((b->flags & B_MARKER) == 0)
    bcache.ndirty++;
}

static void dirty_remove(struct buf *b) {
  b->dnext->dprev = b->dprev;
  b->dprev->dnext = b->dnext;
  b->dnext = b->dprev = 0;
  if ((b->flags & B_MARKER) == 0)
    bcache.ndirty--;
}

static void marker_advance(struct buf *m) {
  struct buf *b = m->dnext;

  m->dnext->dprev = m->dprev;
  m->dprev->dnext = m->dnext;
  m->dprev = b;
  m->dnext = b->dnext;
  b->dnext->dprev = m;
  b->dnext = m;
}

// PINNED BUFFERS
static void pin_unlink(struct buf *b) {
  struct bpinlist *l = b->pinlist;

  if (l == 0)
    return;
  if (b->pprev != 0)
    b->pprev->pnext = b->pnext;
  else
    l->first = b->pnext;
  if (b->pnext != 0)
    b->pnext->pprev = b->pprev;
  l->count--;
  l->bytes -= b->bufsize;
  b->pinlist = 0;
  b->pnext = b->pprev = 0;
  b->flags &= ~B_PINNED;
}

// b is locked
void bpin(struct buf *b, struct bpinlist *l) {
  if (!holdingsleep(&b->lock))
    panic("bpin");
  mtx_enter(&bcache.lock);
  if (b->pinlist != l) {
    if (b->pinlist != 0)
      panic("bpin: held by another log");
    b->pinlist = l;
    b->pprev = 0;
    b->pnext = l->first;
    if (l->first != 0)
      l->first->pprev = b;
    l->first = b;
    l->count++;
    l->bytes += b->bufsize;
  }
  b->flags |= B_PINNED;
  mtx_leave(&bcache.lock);
}

// b is locked
void bunpin(struct buf *b) {
  if (!holdingsleep(&b->lock))
    panic("bunpin");
  mtx_enter(&bcache.lock);
  pin_unlink(b);
  mtx_leave(&bcache.lock);
}

// Do not write uncommitted metadata home when abandoning a failed log.
void bio_discard_pinned(struct buf *b) {
  mtx_enter(&b->group->lock);
  b->refcnt++;
  mtx_leave(&b->group->lock);
  acquiresleep(&b->lock);
  mtx_enter(&bcache.lock);
  pin_unlink(b);
  if (b->flags & B_DELWRI)
    dirty_remove(b);
  b->flags = 0;
  mtx_leave(&bcache.lock);
  brelse(b);
}

void binit(void) {
  struct buf *b = 0;
  int i, hdrs = PGSIZE / sizeof(struct buf);

  mtx_init(&bcache.lock, "bcache");
  mtx_init(&hint_lock, "bio hints");
  initsleeplock(&clusterbuf.lock, "cluster");
  clusterbytes = MAXPHYS;
  if ((cluster = (uchar *)contig_alloc(MAXPHYS)) == 0) {
    cluster = (uchar *)page_alloc();
    clusterbytes = PGSIZE;
  }

  bufmem_region((char **)&bufregion, &bufregion_bytes);
  if (bufregion == 0) {
    bufregion_bytes = 0;
    panic("binit: no buffer memory");
  }
  {
    uint64_t at = 0;
    int o;

    for (o = BUF_MAXORDER; o >= BUF_MINORDER; o--)
      while (at + ((uint64_t)1 << o) <= bufregion_bytes &&
             (at & (((uint64_t)1 << o) - 1)) == 0) {
        buddy_push(o, bufregion + at);
        at += (uint64_t)1 << o;
      }
  }

  nbuf = NBUF;
  while (nbuf > MINBUF && (uint64_t)nbuf * BSIZE > bufregion_bytes)
    nbuf /= 2;

  ngroups = ncpus > 0 ? (uint)ncpus : 1;
  if (ngroups > BUFHASH)
    ngroups = BUFHASH;
  if (ngroups > (uint)nbuf)
    ngroups = nbuf;
  for (uint g = 0; g < ngroups; g++) {
    struct buf_group *group = &groups[g];

    mtx_init(&group->lock, "bufgroup");
    group->head.prev = group->head.next = &group->head;
    group->age.prev = group->age.next = &group->age;
  }
  bcache.dirty.dprev = &bcache.dirty;
  bcache.dirty.dnext = &bcache.dirty;
  bcache.dirty.flags = B_MARKER;
  for (i = 0; i < nbuf; i++) {
    if (i % hdrs == 0) {
      if ((b = (struct buf *)page_alloc()) == 0)
        break;
      memset(b, 0, PGSIZE);
    } else
      b++;
    b->data = 0;
    b->bufsize = 0;
    b->flags = 0;
    b->group = &groups[i % ngroups];
    initsleeplock(&b->lock, "buffer");
    freelist_insert(b);
  }
  nbuf = i;
  printf("BIO: %d buffers over %d MB of memory of its own\n", nbuf,
          (int)(bufregion_bytes / (1024 * 1024)));
}

static struct buf **bucket(uint dev, uint64_t owner, uint64_t lblkno) {
  uint64_t h = (lblkno ^ (owner * 0xD6E8FEB86659FD93ull)) *
               0x9E3779B97F4A7C15ull;

  return &bcache.hash[(dev * 2654435761u ^ (uint)(h >> 32) ^ (uint)h) % BUFHASH];
}

static struct buf_group *group_for(uint dev, uint64_t owner, uint64_t lblkno) {
  return &groups[(bucket(dev, owner, lblkno) - bcache.hash) % ngroups];
}

static struct buf *hash_find(uint dev, uint64_t owner, uint64_t lblkno) {
  struct buf *b;

  for (b = *bucket(dev, owner, lblkno); b != 0; b = b->hnext)
    if (b->dev == dev && b->owner == owner && b->lblkno == lblkno)
      return b;
  return 0;
}

// Key changes hold bcache.lock and the affected group lock. The device
// index lets physical I/O visit only buffers that may alias its sectors.
static void hash_remove(struct buf *b) {
  struct buf **pp;

  if (b->devprev == 0)
    return;
  *b->devprev = b->devnext;
  if (b->devnext != 0)
    b->devnext->devprev = b->devprev;
  b->devprev = 0;
  b->devnext = 0;

  for (pp = bucket(b->dev, b->owner, b->lblkno); *pp != 0; pp = &(*pp)->hnext)
    if (*pp == b) {
      *pp = b->hnext;
      break;
    }
  b->hnext = 0;
  b->dev = 0;
  b->owner = 0;
  b->lblkno = 0;
  b->blockno = 0;
}

static void hash_move(struct buf *b, uint dev, uint64_t owner,
                      uint64_t lblkno, uint64_t blockno) {
  struct buf **pp;

  b->dev = dev;
  b->owner = owner;
  b->lblkno = lblkno;
  b->blockno = blockno;
  pp = bucket(dev, owner, lblkno);
  b->hnext = *pp;
  *pp = b;

  pp = &bcache.devices[dev % BUFHASH];
  b->devprev = pp;
  b->devnext = *pp;
  if (*pp != 0)
    (*pp)->devprev = &b->devnext;
  *pp = b;
  b->invalidate = 0;
}

// Only clean, unreferenced buffers are on these lists.
static struct buf *take_free(struct buf_group *group) {
  struct buf *b = group->age.next;

  if (b == &group->age)
    b = group->head.prev;
  if (b == &group->head)
    return 0;
  freelist_remove(b);
  hash_remove(b);
  return b;
}

// The group lock protects both the hash and the transition off the free list.
static struct buf *cache_lookup(uint dev, uint64_t owner, uint64_t lblkno,
                                int *cached) {
  struct buf *b = hash_find(dev, owner, lblkno);

  if (b == 0)
    return 0;
  if (cached != 0) {
    *cached = 1;
    return 0;
  }
  if (b->next != 0)
    freelist_remove(b);
  b->refcnt++;
  return b;
}

static struct buf *cache_get(uint dev, uint64_t owner, uint64_t lblkno,
                             uint64_t blockno, int *cached) {
  struct buf_group *group = group_for(dev, owner, lblkno);
  struct buf *b;

  mtx_enter(&group->lock);
  b = cache_lookup(dev, owner, lblkno, cached);
  mtx_leave(&group->lock);
  if (b != 0 || (cached != 0 && *cached))
    return b;

  // Recheck after taking the global lock. A miss can borrow a clean
  // buffer from another group, without ever duplicating a cache key.
  mtx_enter(&bcache.lock);
  mtx_enter(&group->lock);
  b = cache_lookup(dev, owner, lblkno, cached);
  if (b == 0 && (cached == 0 || !*cached)) {
    b = take_free(group);
    for (uint i = 0; b == 0 && i < ngroups; i++) {
      struct buf_group *other = &groups[i];

      if (other == group)
        continue;
      mtx_enter(&other->lock);
      b = take_free(other);
      mtx_leave(&other->lock);
    }
    if (b != 0) {
      b->group = group;
      hash_move(b, dev, owner, lblkno, blockno);
      b->flags = 0;
      b->addr = 0;
      b->bcount = 0;
      b->dirtyat = 0;
      b->refcnt = 1;
    }
  }
  mtx_leave(&group->lock);
  mtx_leave(&bcache.lock);
  return b;
}

static int bio_push_oldest(void);
static struct buf *bdirty_try(uint dev, uint64_t blockno);
static uint cluster_size(uint dev, uint64_t blockno);
static uint ra_want(uint dev, uint64_t blockno);

static void cache_acquire(struct buf *b) {
  acquiresleep(&b->lock);
  if (__atomic_load_n(&b->invalidate, __ATOMIC_ACQUIRE) &&
      __atomic_exchange_n(&b->invalidate, 0, __ATOMIC_ACQ_REL) &&
      !(b->flags & (B_DIRTY | B_DELWRI)))
    b->flags &= ~B_VALID;
}

static struct buf *bget_size(uint dev, uint64_t blockno, uint size) {
  struct buf *b;
  uint64_t gen = 0;

again:
  if ((b = cache_get(dev, 0, blockno, blockno, 0)) != 0) {
    cache_acquire(b);
    if (b->bufsize != size && size != 0) {
      if (b->flags & B_PINNED) {
        brelse(b);
        return 0;
      }
      if ((b->flags & (B_DIRTY | B_DELWRI)) && bwrite(b) < 0)
        return b;
      if (allocbuf(b, size, 0, &gen) < 0) {
        brelse(b);
        if (bufwait(gen) < 0)
          return 0;
        goto again;
      }
    }
    return b;
  }

  if (bio_push_oldest() == 0)
    goto again;
  return 0;
}

static struct buf *bget(uint dev, uint64_t blockno) {
  return bget_size(dev, blockno, BSIZE);
}

static int bio_flush_dev(uint dev, int age) {
  struct buf marker, *b;
  uint64_t now = ticks;
  int written = 0, failed = 0;
  uint bound;

  memset(&marker, 0, sizeof(marker));
  marker.flags = B_MARKER;
  mtx_enter(&bcache.lock);
  bound = bcache.seq;
  marker.dnext = bcache.dirty.dnext;
  marker.dprev = &bcache.dirty;
  bcache.dirty.dnext->dprev = &marker;
  bcache.dirty.dnext = &marker;
  while ((b = marker.dnext) != &bcache.dirty && (int)(b->dirtyseq - bound) <= 0) {
    marker_advance(&marker);
    if ((b->flags & B_MARKER) != 0 || (dev != 0 && b->dev != dev))
      continue;
    if (age > 0 && ((b->flags & B_ERROR) || now - b->dirtyat < (uint64_t)age))
      continue;
    mtx_enter(&b->group->lock);
    b->refcnt++;
    mtx_leave(&b->group->lock);
    mtx_leave(&bcache.lock);

    acquiresleep(&b->lock);
    if ((b->flags & (B_DELWRI | B_PINNED)) == B_DELWRI) {
      if (cluster_write(b) < 0)
        failed = 1;
      else
        written++;
    }
    brelse(b);

    mtx_enter(&bcache.lock);
  }
  dirty_remove(&marker);
  mtx_leave(&bcache.lock);
  return failed ? -1 : written;
}

int bio_flush(void) { return bio_flush_dev(0, 0); }

int bio_flush_device(uint dev) { return bio_flush_dev(dev, 0); }

int bio_sync_device(uint dev) {
  if (bio_flush_device(dev) < 0)
    return -1;
  return blockdev_flush(dev);
}

// THE SYNCER

#define SYNCER_DELAY 30

static int syncer_chan;

void bio_syncer(void *arg __unused) {
  for (;;) {
    tsleep(&syncer_chan, PUSER, "syncer", HZ);
    if (bcache.ndirty >= HIDIRTY)
      while (bcache.ndirty > LODIRTY && bio_push_oldest() == 0)
        ;
    bio_flush_dev(0, SYNCER_DELAY * HZ);
  }
}

// a device has gone
void bio_forget_dev(uint dev) {
  struct buf *b, *next;

  bio_flush_dev(dev, 0);

  mtx_enter(&bcache.lock);
  for (b = bcache.devices[dev % BUFHASH]; b != 0; b = next) {
    next = b->devnext;
    if (b->dev != dev)
      continue;
    mtx_enter(&b->group->lock);
    if (b->next != 0) {
      pin_unlink(b);
      hash_remove(b);
      b->flags = 0;
      freelist_remove(b);
      agelist_append(b);
    }
    mtx_leave(&b->group->lock);
  }
  mtx_leave(&bcache.lock);
}

// Drop the reference even if a speculative reader failed to take the
// buffer lock. The last reference must always return a clean buffer.
static void cache_unref(struct buf *b) {
  mtx_enter(&b->group->lock);
  b->refcnt--;
  if (b->refcnt == 0 && (b->flags & (B_DIRTY | B_DELWRI)) == 0) {
    if (b->flags & B_AGE)
      agelist_append(b);
    else
      freelist_insert(b);
    b->flags &= ~B_AGE;
    bufmem_wake();
  }
  mtx_leave(&b->group->lock);
}

// READ-AHEAD

static struct buf *bget_try(uint dev, uint64_t blockno, int *cached) {
  struct buf *b;

  *cached = 0;
  b = cache_get(dev, 0, blockno, blockno, cached);
  if (b == 0)
    return 0;
  if (trysleep(&b->lock)) {
    uint64_t gen;

    if (b->bufsize == BSIZE || allocbuf(b, BSIZE, 0, &gen) == 0)
      return b;
    brelse(b);
  } else {
    cache_unref(b);
  }
  return 0;
}

static struct buf *bdirty_try_file(uint dev, uint64_t owner, uint64_t lblkno,
                                   uint64_t blockno, uint size) {
  struct buf_group *group = group_for(dev, owner, lblkno);
  struct buf *b;

  mtx_enter(&group->lock);
  b = hash_find(dev, owner, lblkno);
  if (b != 0 && b->refcnt == 0 &&
      (b->flags & (B_DELWRI | B_PINNED | B_ERROR)) == B_DELWRI &&
      b->bufsize == size && (blockno == 0 || b->blockno == blockno) &&
      trysleep(&b->lock))
    b->refcnt++;
  else
    b = 0;
  mtx_leave(&group->lock);
  return b;
}

static struct buf *bdirty_try(uint dev, uint64_t blockno) {
  return bdirty_try_file(dev, 0, blockno, blockno, BSIZE);
}

#define NRA 16
#define RA_SMALL 8
static struct {
  uint dev;
  uint64_t next;
} readahead[NRA];
static int ra_victim;

static int ra_find(uint dev, uint64_t blockno) {
  int i;

  for (i = 0; i < NRA; i++)
    if (readahead[i].dev == dev && blockno - readahead[i].next < BCLUSTER)
      return i;
  return -1;
}

static uint ra_want(uint dev, uint64_t blockno) {
  int found;

  mtx_enter(&hint_lock);
  found = ra_find(dev, blockno);
  mtx_leave(&hint_lock);
  return found >= 0 ? BCLUSTER : RA_SMALL;
}

static void ra_note(uint dev, uint64_t blockno, uint got) {
  int i;

  mtx_enter(&hint_lock);
  i = ra_find(dev, blockno);

  if (i < 0) {
    i = ra_victim;
    ra_victim = (ra_victim + 1) % NRA;
    readahead[i].dev = dev;
  }
  readahead[i].next = blockno + got;
  mtx_leave(&hint_lock);
}

static uint cluster_size(uint dev, uint64_t blockno) {
  uint64_t blocks = blockdev_device_size(dev) / (BSIZE / FNU_BLOCKDEV_SECTOR_SIZE);
  uint n = blockdev_maxphys(dev) / BSIZE;

  if (n > clusterbytes / BSIZE)
    n = clusterbytes / BSIZE;
  if (n > (uint)nbuf / 2)
    n = (uint)nbuf / 2;
  if (blocks != 0 && blockno + n > blocks)
    n = (uint)(blocks - blockno);
  return n;
}

static void cluster_release(struct buf *list) {
  struct buf *b;

  while ((b = list) != 0) {
    list = b->cnext;
    b->cnext = 0;
    brelse(b);
  }
}

static int cluster_read(uint dev, uint64_t blockno, struct buf *first) {
  struct buf *list = 0, **tail = &list, *b;
  uint n = cluster_size(dev, blockno), i, got = 1;
  int cached;

  if (n > ra_want(dev, blockno))
    n = ra_want(dev, blockno);
  if (cluster == 0 || n < 2)
    return -1;
  for (i = 1; i < n; i++) {
    if ((b = bget_try(dev, blockno + i, &cached)) == 0 && !cached)
      break;
    if (b != 0) {
      b->cnext = 0;
      *tail = b;
      tail = &b->cnext;
      got = i + 1;
    }
  }
  ra_note(dev, blockno, got);
  if (list == 0)
    return -1;

  acquiresleep(&clusterbuf.lock);
  clusterbuf.flags = 0;
  clusterbuf.dev = dev;
  clusterbuf.blockno = blockno;
  clusterbuf.addr = cluster;
  clusterbuf.bcount = got * BSIZE;
  blockdev_rw(&clusterbuf);
  if (clusterbuf.flags & B_ERROR) {
    releasesleep(&clusterbuf.lock);
    cluster_release(list);
    return -1;
  }
  memmove(first->data, cluster, BSIZE);
  first->flags |= B_VALID;
  for (b = list; b != 0; b = b->cnext) {
    memmove(b->data, cluster + (b->blockno - blockno) * BSIZE, BSIZE);
    b->flags |= B_VALID;
  }
  releasesleep(&clusterbuf.lock);
  cluster_release(list);
  return 0;
}

// WRITE-BEHIND
static struct {
  uint dev;
  uint64_t owner;
  uint64_t start;
  uint64_t next;
} writebehind[NRA];
static int wb_victim;

static int wb_note(uint dev, uint64_t owner, uint64_t blockno, uint size,
                   uint64_t *start) {
  uint n = owner == 0 ? cluster_size(dev, blockno) : clusterbytes / size;
  int i, k = -1;

  if (n < 2)
    return 0;
  if (n > BCLUSTER)
    n = BCLUSTER;
  mtx_enter(&hint_lock);
  for (i = 0; i < NRA; i++)
    if (writebehind[i].dev == dev && writebehind[i].owner == owner &&
        writebehind[i].next == blockno) {
      k = i;
      break;
    }
  if (k < 0) {
    k = wb_victim;
    wb_victim = (wb_victim + 1) % NRA;
    writebehind[k].dev = dev;
    writebehind[k].owner = owner;
    writebehind[k].start = blockno;
  }
  writebehind[k].next = blockno + 1;
  if (writebehind[k].next - writebehind[k].start < n) {
    mtx_leave(&hint_lock);
    return 0;
  }
  *start = writebehind[k].start;
  writebehind[k].start = writebehind[k].next;
  mtx_leave(&hint_lock);
  return 1;
}

static void wb_push(uint dev, uint64_t owner, uint64_t start, uint size) {
  struct buf *b = owner == 0 ? bdirty_try(dev, start)
                             : bdirty_try_file(dev, owner, start, 0, size);

  if (b == 0)
    return;
  cluster_write(b);
  brelse(b);
}

static void bclean(struct buf *b) {
  mtx_enter(&bcache.lock);
  if (b->flags & B_DELWRI)
    dirty_remove(b);
  b->flags &= ~(B_DIRTY | B_DELWRI | B_ERROR);
  bufmem_wake();
  mtx_leave(&bcache.lock);
}

static int cluster_unwind(struct buf *first, struct buf *list) {
  struct buf *b;

  int error = bwrite(first);

  while ((b = list) != 0) {
    list = b->cnext;
    b->cnext = 0;
    if (bwrite(b) < 0)
      error = -1;
    brelse(b);
  }
  return error;
}

// and what did is clean
static void cluster_done(struct buf *first, struct buf *list) {
  struct buf *b;

  bclean(first);
  for (b = list; b != 0; b = b->cnext)
    bclean(b);
  cluster_release(list);
}

static int cluster_write_file(struct buf *first) {
  struct buf *list = 0, **tail = &list, *b;
  uint size = first->bufsize, n, i, got = 1;
  uint64_t step = size / BSIZE;

  n = clusterbytes / size;
  if (n > BCLUSTER)
    n = BCLUSTER;
  if (cluster == 0 || n < 2) {
    return bwrite(first);
  }
  for (i = 1; i < n; i++) {
    if ((b = bdirty_try_file(first->dev, first->owner, first->lblkno + i,
                             first->blockno + i * step, size)) == 0)
      break;
    b->cnext = 0;
    *tail = b;
    tail = &b->cnext;
    got++;
  }
  if (got < 2) {
    return bwrite(first);
  }

  acquiresleep(&clusterbuf.lock);
  memmove(cluster, first->data, size);
  for (b = list; b != 0; b = b->cnext)
    memmove(cluster + (b->lblkno - first->lblkno) * size, b->data, size);
  clusterbuf.flags = B_DIRTY;
  clusterbuf.dev = first->dev;
  clusterbuf.blockno = first->blockno;
  clusterbuf.addr = cluster;
  clusterbuf.bcount = got * size;
  blockdev_rw(&clusterbuf);
  if (clusterbuf.flags & B_ERROR) {
    releasesleep(&clusterbuf.lock);
    return cluster_unwind(first, list);
  }
  releasesleep(&clusterbuf.lock);
  cluster_done(first, list);
  return 0;
}

int cluster_write(struct buf *first) {
  struct buf *list = 0, **tail, *b;
  uint n = cluster_size(first->dev, first->blockno), i, back = 0, got;
  uint64_t start;

  if (first->owner != 0) {
    return cluster_write_file(first);
  }
  if (cluster == 0 || n < 2 || first->bufsize != BSIZE) {
    return bwrite(first);
  }
  for (i = 1; i < n && i <= first->blockno; i++) {
    if ((b = bdirty_try(first->dev, first->blockno - i)) == 0)
      break;
    b->cnext = list;
    list = b;
    back++;
  }
  start = first->blockno - back;
  got = back + 1;
  for (tail = &list; *tail != 0; tail = &(*tail)->cnext)
    ;
  for (i = 1; got < n; i++) {
    if ((b = bdirty_try(first->dev, first->blockno + i)) == 0)
      break;
    b->cnext = 0;
    *tail = b;
    tail = &b->cnext;
    got++;
  }
  if (got < 2) {
    return bwrite(first);
  }

  acquiresleep(&clusterbuf.lock);
  memmove(cluster + back * BSIZE, first->data, BSIZE);
  for (b = list; b != 0; b = b->cnext)
    memmove(cluster + (b->blockno - start) * BSIZE, b->data, BSIZE);
  clusterbuf.flags = B_DIRTY;
  clusterbuf.dev = first->dev;
  clusterbuf.blockno = start;
  clusterbuf.addr = cluster;
  clusterbuf.bcount = got * BSIZE;
  blockdev_rw(&clusterbuf);
  if (clusterbuf.flags & B_ERROR) {
    releasesleep(&clusterbuf.lock);
    return cluster_unwind(first, list);
  }
  releasesleep(&clusterbuf.lock);
  cluster_done(first, list);
  return 0;
}

struct buf *bgetblk(uint dev, uint64_t blockno) {
  struct buf *b = bget(dev, blockno);
  if (b == 0)
    return 0;

  b->flags |= B_VALID;
  return b;
}

uint bio_run_max(void) { return cluster != 0 ? clusterbytes : 0; }

uint64_t bio_capacity(void) { return bufregion_bytes; }

// RAW RUNS
static int read_overlay(uint dev, uint64_t blockno, uint nblk, uchar *dst) {
  struct buf *b;

  mtx_enter(&bcache.lock);
  for (b = bcache.dirty.dnext; b != &bcache.dirty; b = b->dnext) {
    uint64_t lo, hi;

    if (b->dev != dev || b->flags & B_MARKER)
      continue;
    lo = b->blockno > blockno ? b->blockno : blockno;
    hi = b->blockno + b->bufsize / BSIZE;
    if (hi > blockno + nblk)
      hi = blockno + nblk;
    if (lo < hi)
      memmove(dst + (lo - blockno) * BSIZE,
              b->data + (lo - b->blockno) * BSIZE,
              (size_t)(hi - lo) * BSIZE);
  }
  mtx_leave(&bcache.lock);
  return 0;
}

static int write_overlay(uint dev, uint64_t blockno, uint nblk, const uchar *src);

// The caller owns a physically contiguous staging area until the request
// completes. Ordinary kernel destinations still use the cluster bounce buffer.

int bio_transfer_stage(uint dev, uint64_t blockno, uint nblk, uchar *buf, int write) {
  struct buf request = {0};

  if (nblk == 0 || nblk > blockdev_maxphys(dev) / BSIZE)
    return -1;
  initsleeplock(&request.lock, "bio stage");
  request.flags = write ? B_DIRTY : 0;
  request.dev = dev;
  request.blockno = blockno;
  request.addr = buf;
  request.bcount = nblk * BSIZE;
  acquiresleep(&request.lock);
  blockdev_rw(&request);
  releasesleep(&request.lock);
  if (request.flags & B_ERROR)
    return -1;
  return write ? write_overlay(dev, blockno, nblk, buf)
               : read_overlay(dev, blockno, nblk, buf);
}

int bio_read_run(uint dev, uint64_t blockno, uint nblk, uchar *dst) {
  uint bytes = nblk * BSIZE;

  if (cluster == 0 || nblk == 0 || bytes > clusterbytes)
    return -1;
  acquiresleep(&clusterbuf.lock);
  clusterbuf.flags = 0;
  clusterbuf.dev = dev;
  clusterbuf.blockno = blockno;
  clusterbuf.addr = cluster;
  clusterbuf.bcount = bytes;
  blockdev_rw(&clusterbuf);
  if (clusterbuf.flags & B_ERROR) {
    releasesleep(&clusterbuf.lock);
    return -1;
  }
  memmove(dst, cluster, bytes);
  releasesleep(&clusterbuf.lock);

  return read_overlay(dev, blockno, nblk, dst);
}

int bio_write_run(uint dev, uint64_t blockno, uint nblk, const uchar *src) {
  uint bytes = nblk * BSIZE;
  int err;

  if (cluster == 0 || nblk == 0 || bytes > clusterbytes)
    return -1;
  acquiresleep(&clusterbuf.lock);
  memmove(cluster, src, bytes);
  clusterbuf.flags = B_DIRTY;
  clusterbuf.dev = dev;
  clusterbuf.blockno = blockno;
  clusterbuf.addr = cluster;
  clusterbuf.bcount = bytes;
  blockdev_rw(&clusterbuf);
  err = (clusterbuf.flags & B_ERROR) != 0;
  releasesleep(&clusterbuf.lock);
  if (err)
    return -1;
  return write_overlay(dev, blockno, nblk, src);
}

static int write_overlay(uint dev, uint64_t blockno, uint nblk, const uchar *src) {
  struct buf *b;

  mtx_enter(&bcache.lock);
  for (b = bcache.devices[dev % BUFHASH]; b != 0; b = b->devnext) {
    uint64_t lo, hi;

    if (b->dev != dev)
      continue;
    if (b->data == 0)
      continue;
    lo = b->blockno > blockno ? b->blockno : blockno;
    hi = b->blockno + b->bufsize / BSIZE;
    if (hi > blockno + nblk)
      hi = blockno + nblk;
    if (lo >= hi)
      continue;
    mtx_enter(&b->group->lock);
    if (b->refcnt != 0) {
      // A current reader owns the bytes. Force a fresh read on reuse.
      __atomic_store_n(&b->invalidate, 1, __ATOMIC_RELEASE);
      mtx_leave(&b->group->lock);
      continue;
    }
    pin_unlink(b);
    if (lo != b->blockno || hi != b->blockno + b->bufsize / BSIZE) {
      b->flags &= ~B_VALID;
    } else {
      memmove(b->data, src + (lo - blockno) * BSIZE, b->bufsize);
      b->flags |= B_VALID;
    }
    if (b->flags & B_DELWRI)
      dirty_remove(b);
    b->flags &= ~(B_DIRTY | B_DELWRI | B_ERROR);
    if (b->next == 0)
      freelist_insert(b);
    mtx_leave(&b->group->lock);
  }
  mtx_leave(&bcache.lock);
  return 0;
}

struct buf *bread(uint dev, uint64_t blockno) {
  struct buf *b;

  b = bget(dev, blockno);
  if (b == 0)
    return 0;
  if ((b->flags & B_VALID) == 0 && cluster_read(dev, blockno, b) == 0)
    return b;
  if ((b->flags & B_VALID) == 0) {
    blockdev_rw(b);
    if (b->flags & B_ERROR)
      memset(b->data, 0, BSIZE);
  }
  return b;
}

struct buf *bread_size(uint dev, uint64_t blockno, uint size) {
  struct buf *b;

  if (size == BSIZE)
    return bread(dev, blockno);
  b = bget_size(dev, blockno, size);
  if (b == 0)
    return 0;
  if ((b->flags & B_VALID) == 0) {
    blockdev_rw(b);
    if (b->flags & B_ERROR)
      memset(b->data, 0, size);
  }
  return b;
}

struct buf *bgetblk_size(uint dev, uint64_t blockno, uint size) {
  struct buf *b = bget_size(dev, blockno, size);
  if (b == 0)
    return 0;

  b->flags |= B_VALID;
  return b;
}

static int regrow(struct buf *b, uint64_t blockno, uint size, uint64_t *gen) {
  uint was = b->bufsize;

  if (allocbuf(b, size, 1, gen) < 0)
    return -1;
  mtx_enter(&bcache.lock);
  b->blockno = blockno;
  if (b->pinlist != 0)
    b->pinlist->bytes += (uint64_t)b->bufsize - was;
  mtx_leave(&bcache.lock);
  return 0;
}

// A FILE'S OWN BLOCKS
static struct buf *bget_file(uint dev, uint64_t owner, uint64_t lblkno,
                             uint64_t blockno, uint size) {
  struct buf *b;
  uint64_t gen = 0;

again:
  if ((b = cache_get(dev, owner, lblkno, blockno, 0)) != 0) {
    cache_acquire(b);
    if (b->bufsize != size && (b->flags & B_PINNED) != 0) {
      uint was = b->bufsize;

      if (regrow(b, blockno, size, &gen) < 0) {
        brelse(b);
        if (bufwait(gen) < 0)
          return 0;
        goto again;
      }
      if (size > was)
        memset(b->data + was, 0, size - was);
      return b;
    }
    if (b->bufsize < size && (b->flags & (B_DIRTY | B_DELWRI)) != 0 &&
        bwrite(b) < 0)
      return b;
    if (b->bufsize != size &&
        allocbuf(b, size, b->bufsize > size ? 1 : 0, &gen) < 0) {
      brelse(b);
      if (bufwait(gen) < 0)
        return 0;
      goto again;
    }
    if (b->blockno != blockno) {
      mtx_enter(&bcache.lock);
      b->blockno = blockno;
      mtx_leave(&bcache.lock);
    }
    return b;
  }
  if (bio_push_oldest() == 0)
    goto again;
  return 0;
}

struct buf *bread_file(uint dev, uint64_t owner, uint64_t lblkno,
                       uint64_t blockno, uint size) {
  struct buf *b = bget_file(dev, owner, lblkno, blockno, size);
  if (b == 0)
    return 0;

  if ((b->flags & B_VALID) == 0) {
    blockdev_rw(b);
    if (b->flags & B_ERROR)
      memset(b->data, 0, size);
  }
  return b;
}

struct buf *bgetblk_file(uint dev, uint64_t owner, uint64_t lblkno,
                         uint64_t blockno, uint size) {
  struct buf *b = bget_file(dev, owner, lblkno, blockno, size);
  if (b == 0)
    return 0;

  b->flags |= B_VALID;
  return b;
}

int bio_regrow(struct buf *b, uint64_t blockno, uint size) {
  uint64_t gen;

  if (!holdingsleep(&b->lock))
    panic("bio_regrow");
  return regrow(b, blockno, size, &gen);
}

void bio_forget_file(uint dev, uint64_t owner, uint64_t from) {
  struct buf *b, *next;

  mtx_enter(&bcache.lock);
  for (b = bcache.devices[dev % BUFHASH]; b != 0; b = next) {
    next = b->devnext;
    if (b->dev != dev)
      continue;
    mtx_enter(&b->group->lock);
    if (b->owner != owner || b->lblkno < from ||
        b->refcnt != 0) {
      mtx_leave(&b->group->lock);
      continue;
    }
    pin_unlink(b);
    if (b->flags & B_DELWRI)
      dirty_remove(b);
    b->flags = 0;
    hash_remove(b);
    if (b->next != 0)
      freelist_remove(b);
    agelist_append(b);
    mtx_leave(&b->group->lock);
  }
  mtx_leave(&bcache.lock);
}

void bio_forget_run(uint dev, uint64_t blockno, uint nblk) {
  struct buf *b, *next;

  mtx_enter(&bcache.lock);
  for (b = bcache.devices[dev % BUFHASH]; b != 0; b = next) {
    next = b->devnext;
    if (b->dev != dev)
      continue;
    mtx_enter(&b->group->lock);
    if (b->refcnt != 0 || b->owner != 0 || b->blockno < blockno ||
        b->blockno >= blockno + nblk) {
      mtx_leave(&b->group->lock);
      continue;
    }
    pin_unlink(b);
    if (b->flags & B_DELWRI)
      dirty_remove(b);
    b->flags = 0;
    hash_remove(b);
    if (b->next != 0)
      freelist_remove(b);
    agelist_append(b);
    mtx_leave(&b->group->lock);
  }
  mtx_leave(&bcache.lock);
}

void bio_forget_mount(uint dev, uint owner_high) {
  struct buf *b, *next;

  mtx_enter(&bcache.lock);
  for (b = bcache.devices[dev % BUFHASH]; b != 0; b = next) {
    next = b->devnext;
    if (b->dev != dev)
      continue;
    mtx_enter(&b->group->lock);
    if ((uint)(b->owner >> 32) != owner_high ||
        b->refcnt != 0) {
      mtx_leave(&b->group->lock);
      continue;
    }
    pin_unlink(b);
    if (b->flags & B_DELWRI)
      dirty_remove(b);
    b->flags = 0;
    hash_remove(b);
    if (b->next != 0)
      freelist_remove(b);
    agelist_append(b);
    mtx_leave(&b->group->lock);
  }
  mtx_leave(&bcache.lock);
}

int bwrite(struct buf *b) {
  if (!holdingsleep(&b->lock)) {
    panic("bwrite");
  }
  if (b->flags & B_PINNED)
    panic("bwrite: a pinned block before its log has it");
  b->flags |= B_DIRTY;
  blockdev_rw(b);
  if (b->flags & B_ERROR) {
    // A failed write still owns the newest data. Keep it queued for retry.
    mtx_enter(&bcache.lock);
    b->flags |= B_DIRTY | B_VALID;
    if (!(b->flags & B_DELWRI)) {
      b->flags |= B_DELWRI;
      b->dirtyat = ticks;
      dirty_insert(b);
    }
    mtx_leave(&bcache.lock);
    return -1;
  }
  bclean(b);
  return 0;
}

static int ioflag(void) {
  struct proc *p = curproc;

  return p != 0 ? p->ioflag : 0;
}

int bdwrite(struct buf *b) {
  uint dev = b->dev, size = b->bufsize;
  uint64_t owner = b->owner, key = owner != 0 ? b->lblkno : b->blockno;
  uint64_t start = 0;
  int full;

  if ((ioflag() & (PIO_NOREUSE | PIO_SYNC)) && !(b->flags & B_PINNED)) {
    int error = bwrite(b);

    brelse(b);
    return error;
  }
  full = (b->flags & B_AGE) != 0 && wb_note(dev, owner, key, size, &start);
  bdirty(b);
  brelse(b);
  if (full)
    wb_push(dev, owner, start, size);
  return 0;
}

void bdirty(struct buf *b) {
  if (!holdingsleep(&b->lock))
    panic("bdirty");
  mtx_enter(&bcache.lock);
  if ((b->flags & B_DELWRI) == 0) {
    b->flags |= B_DELWRI;
    b->dirtyat = ticks;
    dirty_insert(b);
  }
  b->flags |= B_VALID;
  mtx_leave(&bcache.lock);

  if (bcache.ndirty > HIDIRTY)
    wakeup(&syncer_chan);
  while (bcache.ndirty > HIDIRTY && bio_push_oldest() == 0)
    ;
}

static int bio_push_oldest(void) {
  struct buf marker, *b;
  int found = -1;

  memset(&marker, 0, sizeof(marker));
  marker.flags = B_MARKER;
  mtx_enter(&bcache.lock);
  marker.dnext = bcache.dirty.dnext;
  marker.dprev = &bcache.dirty;
  bcache.dirty.dnext->dprev = &marker;
  bcache.dirty.dnext = &marker;
  while ((b = marker.dnext) != &bcache.dirty) {
    marker_advance(&marker);
    if (b->flags & B_MARKER)
      continue;
    mtx_enter(&b->group->lock);
    if (b->refcnt != 0 || (b->flags & (B_PINNED | B_ERROR)) != 0) {
      mtx_leave(&b->group->lock);
      continue;
    }
    b->refcnt++;
    mtx_leave(&b->group->lock);
    mtx_leave(&bcache.lock);
    if (trysleep(&b->lock)) {
      if ((b->flags & (B_DELWRI | B_PINNED)) == B_DELWRI)
        found = cluster_write(b);
      brelse(b);
      mtx_enter(&bcache.lock);
      break;
    }
    mtx_enter(&bcache.lock);
    mtx_enter(&b->group->lock);
    b->refcnt--;
    mtx_leave(&b->group->lock);
  }
  dirty_remove(&marker);
  mtx_leave(&bcache.lock);
  return found;
}

// release a locked buffer
void brelse(struct buf *b) {
  if (b == 0)
    return;
  if (!holdingsleep(&b->lock)) {
    panic("brelse");
  }

  if (ioflag() & PIO_NOREUSE)
    b->flags |= B_AGE;
  releasesleep(&b->lock);
  cache_unref(b);
}
