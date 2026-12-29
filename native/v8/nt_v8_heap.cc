// V8's malloc and new on Linux. Its library brings PartitionAlloc, which has one lock for all blocks above 512 bytes, and
// the threads of pages and of V8's compilers stood in line there: a tenth of the time of Base UI's tests. native/deps/build.sh
// gives V8's calls these names in place of its own, so that they reach the malloc of the program, as ours do.
#include <malloc.h>
#include <stdlib.h>

#define NT_OWN(type, name, ...) extern "C" __attribute__((used)) type nt_own_##name(__VA_ARGS__)

static void *some(void *p) {
  if (__builtin_expect(!p, 0)) abort();
  return p;
}
static void *aligned(size_t to, size_t n) {
  void *p = nullptr;
  return posix_memalign(&p, to, n) ? nullptr : p;
}

NT_OWN(void *, malloc, size_t n) { return malloc(n); }
NT_OWN(void *, calloc, size_t n, size_t each) { return calloc(n, each); }
NT_OWN(void *, realloc, void *p, size_t n) { return realloc(p, n); }
NT_OWN(void, free, void *p) { free(p); }
NT_OWN(void *, aligned_alloc, size_t to, size_t n) { return aligned(to, n); }
NT_OWN(int, posix_memalign, void **out, size_t to, size_t n) { return posix_memalign(out, to, n); }
NT_OWN(size_t, malloc_usable_size, void *p) { return malloc_usable_size(p); }
// new, for one and for many, alone, with `nothrow`, with an alignment and with both.
NT_OWN(void *, _Znwm, size_t n) { return some(malloc(n)); }
NT_OWN(void *, _Znam, size_t n) { return some(malloc(n)); }
NT_OWN(void *, _ZnwmRKSt9nothrow_t, size_t n, const void *) { return malloc(n); }
NT_OWN(void *, _ZnamRKSt9nothrow_t, size_t n, const void *) { return malloc(n); }
NT_OWN(void *, _ZnwmSt11align_val_t, size_t n, size_t to) { return some(aligned(to, n)); }
NT_OWN(void *, _ZnamSt11align_val_t, size_t n, size_t to) { return some(aligned(to, n)); }
NT_OWN(void *, _ZnwmSt11align_val_tRKSt9nothrow_t, size_t n, size_t to, const void *) { return aligned(to, n); }
NT_OWN(void *, _ZnamSt11align_val_tRKSt9nothrow_t, size_t n, size_t to, const void *) { return aligned(to, n); }
// delete, the same way, and with the size.
NT_OWN(void, _ZdlPv, void *p) { free(p); }
NT_OWN(void, _ZdaPv, void *p) { free(p); }
NT_OWN(void, _ZdlPvm, void *p, size_t) { free(p); }
NT_OWN(void, _ZdaPvm, void *p, size_t) { free(p); }
NT_OWN(void, _ZdlPvRKSt9nothrow_t, void *p, const void *) { free(p); }
NT_OWN(void, _ZdaPvRKSt9nothrow_t, void *p, const void *) { free(p); }
NT_OWN(void, _ZdlPvSt11align_val_t, void *p, size_t) { free(p); }
NT_OWN(void, _ZdaPvSt11align_val_t, void *p, size_t) { free(p); }
NT_OWN(void, _ZdlPvmSt11align_val_t, void *p, size_t, size_t) { free(p); }
NT_OWN(void, _ZdaPvmSt11align_val_t, void *p, size_t, size_t) { free(p); }
NT_OWN(void, _ZdlPvSt11align_val_tRKSt9nothrow_t, void *p, size_t, const void *) { free(p); }
NT_OWN(void, _ZdaPvSt11align_val_tRKSt9nothrow_t, void *p, size_t, const void *) { free(p); }
