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
 * Everything smaller goes on to the system's malloc. The system's own libraries call that one directly, and are given
 * large blocks all the same: a std::string that our code reserved grows inside libc++.dylib, which frees the old block.
 * On Linux they find the functions here by name. On macOS they don't, so there the blocks are a zone that malloc
 * knows, and its free, realloc and malloc_size ask that. What our own code calls has to be here in full, malloc_size
 * too. */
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
#include <dlfcn.h>
#ifdef __APPLE__
#include <mach/mach.h>
#include <malloc/malloc.h>
#endif

#define kLarge ((size_t)512 << 10)
#define kRoom 8
/* Addresses, not memory: for blocks above this there is no room to grow. */
#define kMostRoom ((size_t)8 << 30)
#define kPage ((size_t)16 << 10) /* a multiple of the page size of each system */
#define kSlots (1u << 15)
/* Blocks kept for reuse, because the system has to clear new pages. The ones freed last stay as they are, up to
 * hot_limit. macOS can have the pages of older ones back whenever it needs memory, and doesn't count them as ours
 * then, so many can stay. But both ways cost a call, a good part of what a new page costs. Linux has nothing like
 * it, so there older ones go. */
#define kKept 64
#define kLeastHot ((size_t)6 << 20)
#ifdef __APPLE__
#define kCanLend 1
#define kHotBytes ((size_t)48 << 20)
#define kKeptBytes ((size_t)256 << 20)
static void lend(void *p, size_t n) { if (n) (void)madvise(p, n, MADV_FREE_REUSABLE); }
/* If this fails the pages still can be written to. */
static void take_back(void *p, size_t n) { if (n) (void)madvise(p, n, MADV_FREE_REUSE); }
#else
#define kCanLend 0
#define kHotBytes ((size_t)16 << 20)
#define kKeptBytes kHotBytes
static void lend(void *p, size_t n) { (void)p; (void)n; }
static void take_back(void *p, size_t n) { (void)p; (void)n; }
#endif
/* Each page of Linux is a trip into the kernel when it is first written to, and for a text of many megabytes that takes
 * several times as long as the copy itself. A block that is so large from the start gets pages of 2 MB where the
 * system has them. Not a list that grows, which mostly has room that it doesn't use yet. Pages on Apple's chips are four
 * times as large, and there more blocks are kept. */
#define kHuge ((size_t)8 << 20)
static void widen(void *p, size_t size) {
#ifdef MADV_HUGEPAGE
  if (size >= kHuge) (void)madvise(p, size, MADV_HUGEPAGE);
#else
  (void)p; (void)size;
#endif
}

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
/* How much a block has room for. The system's own knows nothing of ours and says 0. */
#define usable malloc_size
#define kUsable "malloc_size"
#define kConst const
/* The name of our blocks in the system's lists of memory: `App-Specific Tag 2` in vmmap. */
#define kTag VM_MAKE_TAG(VM_MEMORY_APPLICATION_SPECIFIC_1 + 1)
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
#define usable malloc_usable_size
#define kUsable "malloc_usable_size"
#define kTag -1
#define kConst
#endif
static size_t sys_usable(kConst void *p) {
  static _Atomic(size_t (*)(kConst void *)) known;
  size_t (*f)(kConst void *) = atomic_load_explicit(&known, memory_order_relaxed);
  if (!f) {
    f = (size_t (*)(kConst void *))dlsym(RTLD_NEXT, kUsable);
    atomic_store_explicit(&known, f, memory_order_relaxed);
  }
  return f(p);
}

/* `used`: how much of it has pages, because it was written to at some time. The ones from `ours` on are lent. */
typedef struct { uintptr_t at; size_t size, ours, used, room; uint64_t freed; } Block;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static Block blocks[kSlots]; /* by address, open addressing; empty where `at` is 0 */
static uint32_t count;
static Block kept[kKept];
static size_t kept_bytes, hot_bytes, large_bytes; /* the first two are the `used` and the `ours` of all kept */
static uint64_t frees;

/* How much of what is freed stays at hand. A page with 10,000 rows frees and takes blocks of megabytes in each
 * step. A small app would only be heavier by them, so they are at most half as much as is in use. */
static size_t hot_limit(void) {
  size_t half = large_bytes / 2;
  return half < kLeastHot ? kLeastHot : half < kHotBytes ? half : kHotBytes;
}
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

static Block forget(int i) {
  Block b = kept[i];
  kept[i] = (Block){0};
  kept_bytes -= b.used;
  hot_bytes -= b.ours;
  return b;
}
static void unmap(Block b) { munmap((void *)b.at, b.room); }
/* The kept block that suits best: one with about as many pages at hand, or else, where that is possible, the one
 * with the fewest lent pages that are enough, or with the most. A small block must not hold a large one's pages. */
static int choose(size_t size) {
  int best = -1;
  for (int i = 0; i < kKept; i++) {
    const Block *k = &kept[i];
    if (k->at && k->room >= size && k->ours <= size + size / 2 && k->ours >= size / 4 && (best < 0 || k->ours > kept[best].ours)) best = i;
  }
  if (best >= 0 || !kCanLend) return best;
  for (int i = 0; i < kKept; i++) {
    const Block *k = &kept[i];
    if (!k->at || k->room < size || k->ours) continue;
    if (best < 0 || (k->used >= size ? kept[best].used < size || k->used < kept[best].used : k->used > kept[best].used)) best = i;
  }
  return best;
}
/* Makes [0, size) of a block that only the caller has usable, and gives what is far beyond that away. */
static void fit(Block *b, size_t size) {
  char *p = (char *)b->at;
  if (b->ours < size) {
    size_t until = b->used < size ? b->used : size;
    if (until > b->ours) take_back(p + b->ours, until - b->ours);
    b->ours = size;
    if (b->used < size) b->used = size;
  } else if (b->ours > size + size / 2) {
    if (kCanLend) lend(p + size, b->ours - size);
    /* The addresses stay, with new pages. */
    else if (mmap(p + size, b->used - size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE | MAP_FIXED, kTag, 0) != MAP_FAILED) b->used = size;
    b->ours = size;
  }
  b->size = size;
}
/* A large block, or NULL if the system has to answer. `clean`: it has to read as zeros. */
static void *take(size_t size, int clean) {
  if (size > SIZE_MAX / 2) return NULL;
  size = whole(size);
  Block b = {0};
  pthread_mutex_lock(&lock);
  int i = choose(size);
  /* To clear pages that are at hand takes a fifth of the time that new ones do. */
  if (i >= 0 && (!clean || kept[i].ours)) b = forget(i);
  pthread_mutex_unlock(&lock);
  size_t stale = b.used < size ? b.used : size;
  if (!b.at) {
    size_t room = size <= kMostRoom / kRoom ? size * kRoom : size;
    void *p = mmap(NULL, room, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, kTag, 0);
    if (p == MAP_FAILED && room > size) p = mmap(NULL, room = size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, kTag, 0);
    if (p == MAP_FAILED) return NULL;
    widen(p, size);
    b = (Block){(uintptr_t)p, size, size, size, room, 0};
  } else {
    fit(&b, size);
    if (clean) memset((void *)b.at, 0, stale);
  }
  pthread_mutex_lock(&lock);
  int ok = put(b);
  pthread_mutex_unlock(&lock);
  if (ok) return (void *)b.at;
  unmap(b);
  return NULL;
}
static int oldest(int hot) {
  int found = -1;
  for (int i = 0; i < kKept; i++) if (kept[i].at && (!hot || kept[i].ours) && (found < 0 || kept[i].freed < kept[found].freed)) found = i;
  return found;
}
/* Whether `p` was one of ours, which is freed then. */
static int give(void *p) {
  pthread_mutex_lock(&lock);
  Block *found = find((uintptr_t)p);
  if (!found) { pthread_mutex_unlock(&lock); return 0; }
  Block b = *found;
  drop(found);
  b.freed = ++frees;
  if (b.used > kKeptBytes / 4) {
    pthread_mutex_unlock(&lock);
    unmap(b);
    return 1;
  }
  for (;;) {
    int free_place = -1;
    for (int i = 0; i < kKept; i++) if (!kept[i].at) free_place = i;
    if (free_place >= 0 && kept_bytes + b.used <= kKeptBytes && hot_bytes + b.ours <= hot_limit()) {
      kept[free_place] = b;
      kept_bytes += b.used;
      hot_bytes += b.ours;
      break;
    }
    /* Lent, the oldest that isn't yet takes no more of the hot ones' room. While it is out of the list, nobody else has it. */
    int too_hot = kCanLend && free_place >= 0 && kept_bytes + b.used <= kKeptBytes;
    if (too_hot && !hot_bytes) {
      pthread_mutex_unlock(&lock);
      lend((void *)b.at, b.ours);
      b.ours = 0;
      pthread_mutex_lock(&lock);
      continue;
    }
    Block old = forget(oldest(too_hot));
    pthread_mutex_unlock(&lock);
    if (too_hot) {
      lend((void *)old.at, old.ours);
      old.ours = 0;
    } else unmap(old);
    pthread_mutex_lock(&lock);
    if (too_hot) {
      int at = -1;
      for (int i = 0; i < kKept; i++) if (!kept[i].at) at = i;
      if (at >= 0) { kept[at] = old; kept_bytes += old.used; continue; }
      pthread_mutex_unlock(&lock);
      unmap(old);
      pthread_mutex_lock(&lock);
    }
  }
  pthread_mutex_unlock(&lock);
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
  kept_bytes = hot_bytes = 0;
  pthread_mutex_unlock(&lock);
  for (int i = 0; i < kKept; i++) if (old[i].at) unmap(old[i]);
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
/* V8 asks this on macOS after each block of its zones and uses all of what it hears. */
size_t usable(kConst void *p) {
  if (!p) return 0;
  size_t n = __builtin_expect(maybe_ours(p), 0) ? size_of(p) : 0;
  return n ? n : sys_usable(p);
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
    size_t to = whole(size);
    Block b;
    pthread_mutex_lock(&lock);
    b = *find((uintptr_t)old);
    pthread_mutex_unlock(&lock);
    if (to <= b.room) {
      /* Only the caller has this block, so nobody else changes its entry. But the entry may move. */
      fit(&b, to);
      pthread_mutex_lock(&lock);
      Block *at = find((uintptr_t)old);
      large_bytes += to - at->size;
      *at = b;
      pthread_mutex_unlock(&lock);
      return old;
    }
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
    size_t had = sys_usable(old);
    void *p = take(size, 0);
    if (p) {
      memcpy(p, old, had < size ? had : size);
      sys_free(old);
      return p;
    }
  }
  return sys_realloc(old, size);
}

/* The rest of the ways to say realloc and free. The system's would not find blocks from here. */
#ifdef __APPLE__
void *reallocf(void *old, size_t size) {
  void *p = realloc(old, size);
  if (!p && size) free(old);
  return p;
}
#endif
void *reallocarray(void *old, size_t n, size_t each) {
  size_t size;
  if (!__builtin_mul_overflow(n, each, &size)) return realloc(old, size);
  errno = ENOMEM;
  return NULL;
}
void free_sized(void *p, size_t size) { (void)size; free(p); }
void free_aligned_sized(void *p, size_t align, size_t size) { (void)align; (void)size; free(p); }

#ifdef __APPLE__
/* The same blocks for the system's malloc, which asks each zone in turn whose a block is. Ours comes last, so only the
 * system's own calls for one of our blocks get here. */
static size_t zone_size(malloc_zone_t *z, const void *p) { (void)z; return maybe_ours(p) ? size_of(p) : 0; }
static void *zone_malloc(malloc_zone_t *z, size_t n) { (void)z; return malloc(n); }
static void *zone_calloc(malloc_zone_t *z, size_t n, size_t each) { (void)z; return calloc(n, each); }
static void *zone_memalign(malloc_zone_t *z, size_t align, size_t n) { (void)z; return aligned_alloc(align, n); }
static void *zone_valloc(malloc_zone_t *z, size_t n) { (void)z; return aligned_alloc(kPage, n); }
static void zone_free(malloc_zone_t *z, void *p) { (void)z; free(p); }
static void zone_free_sized(malloc_zone_t *z, void *p, size_t n) { (void)z; (void)n; free(p); }
static void *zone_realloc(malloc_zone_t *z, void *p, size_t n) { (void)z; return realloc(p, n); }
static void zone_destroy(malloc_zone_t *z) { (void)z; }
static size_t zone_relief(malloc_zone_t *z, size_t goal) {
  (void)z; (void)goal;
  pthread_mutex_lock(&lock);
  size_t n = hot_bytes;
  pthread_mutex_unlock(&lock);
  nosferatab_large_rest();
  return n;
}
/* For tools that look into another process. They see the blocks as mapped memory. */
static kern_return_t zone_blocks(task_t t, void *a, unsigned kinds, vm_address_t z, memory_reader_t read, vm_range_recorder_t tell) {
  (void)t; (void)a; (void)kinds; (void)z; (void)read; (void)tell;
  return KERN_SUCCESS;
}
static size_t zone_good_size(malloc_zone_t *z, size_t n) { (void)z; return n >= kLarge ? whole(n) : n; }
static boolean_t zone_check(malloc_zone_t *z) { (void)z; return 1; }
static void zone_print(malloc_zone_t *z, boolean_t more) { (void)z; (void)more; }
static void zone_log(malloc_zone_t *z, void *p) { (void)z; (void)p; }
/* Around a fork, so that the child finds the list whole. */
static void zone_lock(malloc_zone_t *z) { (void)z; pthread_mutex_lock(&lock); }
static void zone_unlock(malloc_zone_t *z) { (void)z; pthread_mutex_unlock(&lock); }
static void zone_new_lock(malloc_zone_t *z) { (void)z; pthread_mutex_init(&lock, NULL); }
static boolean_t zone_locked(malloc_zone_t *z) {
  (void)z;
  if (pthread_mutex_trylock(&lock)) return 1;
  pthread_mutex_unlock(&lock);
  return 0;
}
static void zone_statistics(malloc_zone_t *z, malloc_statistics_t *out) {
  (void)z;
  pthread_mutex_lock(&lock);
  *out = (malloc_statistics_t){.blocks_in_use = count, .size_in_use = large_bytes, .max_size_in_use = large_bytes, .size_allocated = large_bytes + kept_bytes};
  pthread_mutex_unlock(&lock);
}
static struct malloc_introspection_t about = {
  .enumerator = zone_blocks, .good_size = zone_good_size, .check = zone_check, .print = zone_print, .log = zone_log,
  .force_lock = zone_lock, .force_unlock = zone_unlock, .statistics = zone_statistics, .zone_locked = zone_locked,
  .reinit_lock = zone_new_lock,
};
static malloc_zone_t zone = {
  .size = zone_size, .malloc = zone_malloc, .calloc = zone_calloc, .valloc = zone_valloc, .free = zone_free,
  .realloc = zone_realloc, .destroy = zone_destroy, .zone_name = "nosferatab large blocks", .introspect = &about,
  /* The one that has reinit_lock and all before it. */
  .version = 9,
  .memalign = zone_memalign, .free_definite_size = zone_free_sized, .pressure_relief = zone_relief,
};
__attribute__((constructor)) static void tell_system(void) { malloc_zone_register(&zone); }
#endif
