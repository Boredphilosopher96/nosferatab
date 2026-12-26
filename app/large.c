/* Large blocks of memory straight from the system, for all code that is linked into the program.
 *
 * The lists of a heavy page are blocks of many megabytes that grow by doubling. macOS's malloc keeps such
 * blocks after they are freed, hundreds of megabytes of them, and only reuses one for a request of about its
 * size. glibc's puts them between small blocks, where their space is hard to use again. So blocks from
 * kLarge on are mapped here, and freed at once except for a small reserve.
 *
 * Each block gets kRoom times the addresses it asked for. Addresses cost nothing until they are written to, so
 * a list grows in place, and most copies go away.
 *
 * Everything smaller goes on to the system's malloc. The system's own libraries call that one directly, so a
 * large block must never be given to one of them to free. */
#ifndef __APPLE__
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
#ifdef __APPLE__
#include <dlfcn.h>
#endif

#define kLarge ((size_t)512 << 10)
#define kRoom 8
/* Addresses, not memory: for blocks above this there is no room to grow. */
#define kMostRoom ((size_t)8 << 30)
#define kPage ((size_t)16 << 10) /* a multiple of the page size of each system */
#define kSlots (1u << 15)
/* Blocks kept for reuse, because the system has to clear new pages. macOS takes the pages of a kept block back
 * whenever it needs memory, and doesn't count them as ours, so that reserve can be large. Linux has nothing like it. */
#ifdef __APPLE__
#define kCanLend 1
#define kKept 64
#define kKeptBytes ((size_t)256 << 20)
static int lend(void *p, size_t n) { return madvise(p, n, MADV_FREE_REUSABLE) == 0; }
static int take_back(void *p, size_t n) { return madvise(p, n, MADV_FREE_REUSE) == 0; }
#else
#define kCanLend 0
#define kKept 16
#define kKeptBytes ((size_t)16 << 20)
static int lend(void *p, size_t n) { (void)p; (void)n; return 1; }
static int take_back(void *p, size_t n) { (void)p; (void)n; return 1; }
#endif

#ifdef __APPLE__
static void *(*sys_malloc)(size_t), *(*sys_calloc)(size_t, size_t), *(*sys_realloc)(void *, size_t);
static int (*sys_memalign)(void **, size_t, size_t);
static void (*sys_free)(void *);
static void find_system(void) {
  sys_calloc = (void *(*)(size_t, size_t))dlsym(RTLD_NEXT, "calloc");
  sys_realloc = (void *(*)(void *, size_t))dlsym(RTLD_NEXT, "realloc");
  sys_memalign = (int (*)(void **, size_t, size_t))dlsym(RTLD_NEXT, "posix_memalign");
  sys_free = (void (*)(void *))dlsym(RTLD_NEXT, "free");
  sys_malloc = (void *(*)(size_t))dlsym(RTLD_NEXT, "malloc");
}
/* Constructors of other files may allocate before one of this file could run. */
#define FIND() do { if (__builtin_expect(!sys_malloc, 0)) find_system(); } while (0)
#else
extern void *__libc_malloc(size_t), *__libc_calloc(size_t, size_t), *__libc_realloc(void *, size_t), *__libc_memalign(size_t, size_t);
extern void __libc_free(void *);
#define sys_malloc __libc_malloc
#define sys_calloc __libc_calloc
#define sys_realloc __libc_realloc
#define sys_free __libc_free
static int sys_memalign(void **out, size_t align, size_t size) {
  void *p = align <= 16 ? __libc_malloc(size) : __libc_memalign(align, size);
  if (!p) return ENOMEM;
  *out = p;
  return 0;
}
#define FIND() ((void)0)
#endif

/* `used`: how much of it has pages, because it was written to at some time. Of those, the ones from `size` on are
 * lent to the system, on macOS. */
typedef struct { uintptr_t at; size_t size, used, room; } Block;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static Block blocks[kSlots]; /* by address, open addressing; empty where `at` is 0 */
static uint32_t count;
static Block kept[kKept];
static size_t kept_bytes, large_bytes;

static size_t whole(size_t n) { return (n + kPage - 1) & ~(kPage - 1); }
static uint32_t home(uintptr_t at) { return (uint32_t)((at / kPage * 0x9e3779b97f4a7c15u) >> 49); }
static Block *find(uintptr_t at) {
  for (uint32_t i = home(at);; i = (i + 1) % kSlots) {
    if (blocks[i].at == at) return &blocks[i];
    if (!blocks[i].at) return NULL;
  }
}
static int put(Block b) {
  if (count >= kSlots / 2) return 0;
  uint32_t i = home(b.at);
  while (blocks[i].at) i = (i + 1) % kSlots;
  blocks[i] = b;
  count++;
  large_bytes += b.size;
  return 1;
}
static void drop(Block *b) {
  uint32_t hole = (uint32_t)(b - blocks);
  large_bytes -= b->size;
  count--;
  for (uint32_t i = (hole + 1) % kSlots; blocks[i].at; i = (i + 1) % kSlots) {
    uint32_t from = home(blocks[i].at);
    if (((i - from) % kSlots) >= ((i - hole) % kSlots)) { blocks[hole] = blocks[i]; hole = i; }
  }
  blocks[hole] = (Block){0};
}

/* A large block, or NULL if the system has to answer. `clean`: it has to read as zeros. */
static void *take(size_t size, int clean) {
  if (size > SIZE_MAX / 2) return NULL;
  size = whole(size);
  Block b = {0};
  pthread_mutex_lock(&lock);
  if (!clean) {
    int best = -1;
    /* The smallest that has all pages, or else the one with the most. Where nothing can be lent, a small block
     * must not hold a large one's pages. */
    for (int i = 0; i < kKept; i++) {
      if (kept[i].room < size || (!kCanLend && (kept[i].used > size + size / 2 || kept[i].used < size / 4))) continue;
      if (best < 0 || (kept[i].used >= size ? kept[best].used < size || kept[i].used < kept[best].used : kept[i].used > kept[best].used)) best = i;
    }
    if (best >= 0) {
      b = kept[best];
      kept_bytes -= b.used;
      kept[best] = (Block){0};
    }
  }
  pthread_mutex_unlock(&lock);
  if (b.at && !take_back((void *)b.at, b.used < size ? b.used : size)) {
    munmap((void *)b.at, b.room);
    b.at = 0;
  }
  if (!b.at) {
    size_t room = size <= kMostRoom / kRoom ? size * kRoom : size;
    void *p = mmap(NULL, room, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, -1, 0);
    if (p == MAP_FAILED && room > size) p = mmap(NULL, room = size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, -1, 0);
    if (p == MAP_FAILED) return NULL;
    b = (Block){(uintptr_t)p, size, 0, room};
  }
  pthread_mutex_lock(&lock);
  b.size = size;
  if (b.used < size) b.used = size;
  int ok = put(b);
  pthread_mutex_unlock(&lock);
  if (ok) return (void *)b.at;
  munmap((void *)b.at, b.room);
  return NULL;
}
/* Whether `p` was one of ours, which is freed then. */
static int give(void *p) {
  pthread_mutex_lock(&lock);
  Block *found = find((uintptr_t)p);
  if (!found) { pthread_mutex_unlock(&lock); return 0; }
  Block b = *found;
  drop(found);
  Block old[kKept];
  int n = 0;
  if (b.used <= kKeptBytes / 4) {
    pthread_mutex_unlock(&lock);
    if (!lend((void *)b.at, b.size)) { munmap((void *)b.at, b.room); return 1; }
    pthread_mutex_lock(&lock);
    int at = -1;
    for (int i = 0; i < kKept; i++) if (!kept[i].at) at = i;
    /* The oldest go first. They stand in no order, so all go when there is no more place. */
    if (at < 0 || kept_bytes + b.used > kKeptBytes) {
      for (int i = 0; i < kKept; i++) if (kept[i].at) { old[n++] = kept[i]; kept[i] = (Block){0}; }
      kept_bytes = 0;
      at = 0;
    }
    kept[at] = b;
    kept_bytes += b.used;
    b.at = 0;
  }
  pthread_mutex_unlock(&lock);
  if (b.at) munmap((void *)b.at, b.room);
  while (n) { n--; munmap((void *)old[n].at, old[n].room); }
  return 1;
}
/* What `p` can hold if it is one of ours, or 0. */
static size_t size_of(const void *p) {
  pthread_mutex_lock(&lock);
  Block *b = find((uintptr_t)p);
  size_t n = b ? b->size : 0;
  pthread_mutex_unlock(&lock);
  return n;
}
static int maybe_ours(const void *p) { return p && ((uintptr_t)p & (4096 - 1)) == 0; }

/* Gives the reserve back. */
void nosferatab_large_rest(void) {
  Block old[kKept];
  pthread_mutex_lock(&lock);
  memcpy(old, kept, sizeof old);
  memset(kept, 0, sizeof kept);
  kept_bytes = 0;
  pthread_mutex_unlock(&lock);
  for (int i = 0; i < kKept; i++) if (old[i].at) munmap((void *)old[i].at, old[i].room);
}
size_t nosferatab_large_bytes(void) { return large_bytes; }

void *malloc(size_t size) {
  FIND();
  if (__builtin_expect(size >= kLarge, 0)) { void *p = take(size, 0); if (p) return p; }
  return sys_malloc(size);
}
void *calloc(size_t n, size_t each) {
  FIND();
  size_t size;
  if (!__builtin_mul_overflow(n, each, &size) && size >= kLarge) { void *p = take(size, 1); if (p) return p; }
  return sys_calloc(n, each);
}
void free(void *p) {
  FIND();
  if (__builtin_expect(maybe_ours(p), 0) && give(p)) return;
  sys_free(p);
}
int posix_memalign(void **out, size_t align, size_t size) {
  FIND();
  if (__builtin_expect(size >= kLarge, 0) && align <= 4096) { void *p = take(size, 0); if (p) { *out = p; return 0; } }
  return sys_memalign(out, align, size);
}
void *aligned_alloc(size_t align, size_t size) {
  void *p = NULL;
  int e = posix_memalign(&p, align < sizeof(void *) ? sizeof(void *) : align, size);
  if (e) errno = e;
  return e ? NULL : p;
}
#ifndef __APPLE__
void *memalign(size_t align, size_t size) { return aligned_alloc(align, size); }
#endif

static void *grow_ours(void *old, size_t have, size_t size, int *moved) {
  *moved = 0;
  if (size >= kLarge / 2) {
    size_t to = whole(size), cut = 0, room = 0, from = 0, until = 0;
    pthread_mutex_lock(&lock);
    Block *b = find((uintptr_t)old);
    if (to <= b->room) {
      large_bytes += to - b->size;
      from = b->size;
      until = b->used < to ? b->used : to;
      if (b->used < to) b->used = to;
      else if (!kCanLend && b->used > to + to / 4) { cut = b->used; b->used = to; }
      b->size = to;
      room = 1;
    }
    pthread_mutex_unlock(&lock);
    /* What a list no longer needs goes back, but its addresses stay. */
    if (cut) mmap((char *)old + to, cut - to, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE | MAP_FIXED, -1, 0);
    if (room && kCanLend) {
      if (to < from) (void)lend((char *)old + to, from - to);
      /* These pages were lent when the block was smaller. If that fails they still can be written to. */
      else if (until > from) (void)take_back((char *)old + from, until - from);
    }
    if (room) return old;
  }
  void *p = malloc(size);
  if (!p) return NULL;
  memcpy(p, old, have < size ? have : size);
  *moved = 1;
  return p;
}
void *realloc(void *old, size_t size) {
  FIND();
  size_t have = __builtin_expect(maybe_ours(old), 0) ? size_of(old) : 0;
  if (have) {
    if (!size) { free(old); return NULL; }
    int moved;
    void *p = grow_ours(old, have, size, &moved);
    if (moved) give(old);
    return p;
  }
  if (__builtin_expect(size >= kLarge, 0)) {
    /* From here on it is ours, so it is moved once. */
    if (!old) return malloc(size);
#ifdef __APPLE__
    extern size_t malloc_size(const void *);
    size_t had = malloc_size(old);
#else
    extern size_t malloc_usable_size(void *);
    size_t had = malloc_usable_size(old);
#endif
    void *p = take(size, 0);
    if (p) {
      memcpy(p, old, had < size ? had : size);
      sys_free(old);
      return p;
    }
  }
  return sys_realloc(old, size);
}
