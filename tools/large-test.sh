#!/usr/bin/env bash
# Checks program/large.c, which answers malloc for large blocks: threads take, grow, shrink and free blocks of all
# sizes, also each other's, and every block must keep what was written to it. The system's own libraries must be able to
# free, grow and measure these blocks, too. Takes some seconds.
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cat > "$work/test.c" <<'C'
#ifndef __APPLE__
#define _GNU_SOURCE
#endif
#include <dlfcn.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __APPLE__
#include <malloc/malloc.h>
#define usable malloc_size
#else
#include <malloc.h>
#define usable malloc_usable_size
#endif
size_t nosferatab_large_bytes(void);
void nosferatab_large_rest(void);
typedef struct { uint64_t *p; size_t n; uint64_t key; } Held;
static _Atomic(Held *) shelf[64];
static void fail(const char *why) { fprintf(stderr, "large-test: %s\n", why); abort(); }
/* Marks each page's first word and the last word. */
static void mark(Held *h, size_t from) { for (size_t i = from / 512 * 512; i < h->n; i += 512) h->p[i] = h->key + i; h->p[h->n - 1] = h->key; }
static void check(const Held *h, size_t n) { for (size_t i = 0; i < n; i += 512) if (h->p[i] != h->key + i && i != h->n - 1) fail("a block lost what was in it"); }
/* V8 uses all that a block says to have room for, so each byte beyond the ones asked for has to be there. */
static void fill(const Held *h) {
  size_t asked = h->n * 8, room = usable(h->p);
  if (room < asked) fail("a block says it has less room than was asked for");
  memset((char *)h->p + asked, 0xa5, room - asked);
}
static uint64_t next(uint64_t *s) { *s ^= *s << 13; *s ^= *s >> 7; return *s ^= *s << 17; }
static void *work(void *arg) {
  uint64_t seed = (uintptr_t)arg * 0x9e3779b97f4a7c15u + 1;
#define RANDOM() next(&seed)
  for (int k = 0; k < 6000; k++) {
    Held *h = malloc(sizeof *h);
    h->n = ((size_t)1 << (RANDOM() % 13 + 6)) + RANDOM() % 1000;
    h->key = RANDOM();
    switch (RANDOM() % 3) {
      case 0: h->p = malloc(h->n * 8); break;
      case 1:
        h->p = calloc(h->n, 8);
        for (size_t i = 0; i < h->n; i += 64) if (h->p[i]) fail("calloc answered with a used block");
        break;
      default: if (posix_memalign((void **)&h->p, RANDOM() % 2 ? 64 : 4096, h->n * 8)) fail("no memory");
    }
    if (!h->p) fail("no memory");
    mark(h, 0);
    fill(h);
    for (int j = RANDOM() % 4; j > 0; j--) {
      size_t n = RANDOM() % 4 ? h->n * 2 : h->n / 3 + 1, both = n < h->n ? n : h->n;
      if (n > (size_t)4 << 20) break;
      check(h, h->n);
      h->p = realloc(h->p, n * 8);
      if (!h->p) fail("no memory");
      Held old = {h->p, h->n, h->key};
      check(&old, both - 1);
      h->n = n;
      mark(h, 0);
      fill(h);
    }
    check(h, h->n);
    h = atomic_exchange(&shelf[RANDOM() % 64], h);
    if (h) { check(h, h->n); free(h->p); free(h); }
    if (k % 1000 == 0) nosferatab_large_rest();
  }
  return NULL;
}
void grow_strings(void);
#ifdef __APPLE__
/* What a library of the system does with a block that it was given: it calls the system's functions, not ours. */
static void use_as_system(void) {
  void (*sys_free)(void *) = (void (*)(void *))dlsym(RTLD_NEXT, "free");
  void *(*sys_realloc)(void *, size_t) = (void *(*)(void *, size_t))dlsym(RTLD_NEXT, "realloc");
  size_t (*sys_size)(const void *) = (size_t (*)(const void *))dlsym(RTLD_NEXT, "malloc_size");
  if (sys_free == free) fail("this test doesn't reach the system's free");
  for (int k = 0; k < 200; k++) {
    Held h = {malloc((size_t)1 << 20), 1 << 17, (uint64_t)k << 32 | 7};
    mark(&h, 0);
    if (sys_size(h.p) < h.n * 8) fail("the system doesn't know how large a block is");
    h.p = sys_realloc(h.p, h.n * 8 * 3);
    if (!h.p) fail("the system can't grow a block");
    check(&h, h.n - 1);
    if (k % 2) sys_free(h.p); else malloc_zone_free(malloc_zone_from_ptr(h.p), h.p);
  }
  if (!malloc_zone_check(NULL)) fail("the system finds a zone broken");
  malloc_zone_pressure_relief(NULL, 0);
}
#else
static void use_as_system(void) {}
#endif
/* A child of a process with threads can go on using malloc. */
static void use_in_child(void) {
  pid_t child = fork();
  if (!child) {
    for (int i = 0; i < 20; i++) free(malloc((size_t)1 << (10 + i % 12)));
    _exit(0);
  }
  int how = 1;
  if (child < 0 || waitpid(child, &how, 0) != child || how) fail("a child can't use malloc");
}
int main(void) {
  size_t before = nosferatab_large_bytes();
  use_as_system();
  use_in_child();
  grow_strings();
  pthread_t t[8];
  for (uintptr_t i = 0; i < 8; i++) pthread_create(&t[i], NULL, work, (void *)(i + 1));
  for (int i = 0; i < 8; i++) pthread_join(t[i], NULL);
  for (int i = 0; i < 64; i++) if (shelf[i]) { check(shelf[i], shelf[i]->n); free(shelf[i]->p); free(shelf[i]); }
  if (nosferatab_large_bytes() != before) fail("the count of large blocks is off");
  puts("large blocks: 48,000 kept what was written to them");
}
C
# V8's library for macOS has a private operator new like this one, which calls our malloc. A string that is reserved
# here then grows inside the system's C++ library, which frees the old block with its own operator delete.
cat > "$work/strings.cc" <<'C'
#include <cstdio>
#include <cstdlib>
#include <new>
#include <string>
void *operator new(size_t n) { return malloc(n); }
void operator delete(void *p) noexcept { free(p); }
void operator delete(void *p, size_t) noexcept { free(p); }
extern "C" void grow_strings() {
  for (int k = 0; k < 100; k++) {
    std::string s;
    s.reserve(600 << 10);
    while (s.size() < size_t(5) << 20) s.append("a piece of a long answer, ", 26);
    for (size_t i = 0; i < s.size(); i += 26) if (s[i] != 'a') { fprintf(stderr, "large-test: a string lost what was in it\n"); abort(); }
    std::string copy = s;
    s.clear();
    s.shrink_to_fit();
    copy.resize(copy.size() * 2, 'b');
  }
}
C
link=()
if [[ $(uname) == Darwin ]]; then link=('-Wl,-unexported_symbol,__Zn*' '-Wl,-unexported_symbol,__Zd*'); fi
clang -O2 -Wall -Wextra -Werror -c "$work/test.c" -o "$work/test.o"
clang -O2 -Wall -Wextra -Werror -c program/large.c -o "$work/large.o"
clang++ -O2 -std=c++20 -Wall -Wextra -Werror -c "$work/strings.cc" -o "$work/strings.o"
clang++ "$work"/{test,large,strings}.o -pthread -ldl ${link[@]+"${link[@]}"} -o "$work/test"
"$work/test"

# On macOS the blocks are a zone of the system's malloc. Here threads share blocks and use the system's functions and ours
# on them in turn, while the process forks.
if [[ $(uname) != Darwin ]]; then exit 0; fi
cat > "$work/threads.c" <<'C'
#include <dlfcn.h>
#include <malloc/malloc.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
size_t nosferatab_large_bytes(void);
enum { THREADS = 10, SHELF = 48, SECONDS = 4 };
static const size_t kMost = 3 << 17; /* words */
static void (*sys_free)(void *);
static void *(*sys_realloc)(void *, size_t);
static size_t (*sys_size)(const void *);
static _Atomic(uint64_t *) shelf[SHELF];
static atomic_int stop;
static void fail(const char *why) { fprintf(stderr, "large-test: %s\n", why); abort(); }
/* The first word says how many there are. */
static void mark(uint64_t *p, size_t n) {
  p[0] = n;
  for (size_t i = 512; i < n; i += 512) p[i] = n ^ i;
  p[n - 1] = ~n;
}
static void check(const uint64_t *p, size_t most) {
  size_t n = p[0];
  if (!n || n > kMost + 1024) fail("a shared block lost its first word");
  for (size_t i = 512; i < n && i < most; i += 512) if (i != n - 1 && p[i] != (n ^ i)) fail("a shared block lost what was in it");
  if (n <= most && p[n - 1] != ~n) fail("a shared block lost its last word");
}
static void *run(void *arg) {
  uint64_t x = (uintptr_t)arg * 0x9e3779b97f4a7c15u;
  while (!stop) {
    x ^= x << 13; x ^= x >> 7; x ^= x << 17;
    size_t n = (x >> 8) % kMost + 1024;
    uint64_t *p = x & 1 ? malloc(n * 8) : calloc(n, 8);
    if (!p) fail("no memory");
    mark(p, n);
    p = atomic_exchange(&shelf[(x >> 40) % SHELF], p);
    if (!p) continue;
    size_t have = p[0];
    check(p, have);
    if (sys_size(p) < have * 8 || malloc_size(p) < have * 8) fail("a shared block says it is too small");
    if (x >> 50 & 1) {
      size_t to = (x >> 20) % kMost + 1024;
      p = x >> 51 & 1 ? sys_realloc(p, to * 8) : realloc(p, to * 8);
      if (!p) fail("no memory");
      check(p, to);
    }
    if (x >> 52 & 1) sys_free(p); else free(p);
    malloc_statistics_t s;
    if ((x >> 53) % 512 == 0) malloc_zone_pressure_relief(NULL, 0);
    if ((x >> 53) % 512 == 1) malloc_zone_statistics(NULL, &s);
  }
  return NULL;
}
int main(void) {
  sys_free = (void (*)(void *))dlsym(RTLD_NEXT, "free");
  sys_realloc = (void *(*)(void *, size_t))dlsym(RTLD_NEXT, "realloc");
  sys_size = (size_t (*)(const void *))dlsym(RTLD_NEXT, "malloc_size");
  if (sys_free == free) fail("this test doesn't reach the system's free");
  size_t before = nosferatab_large_bytes();
  pthread_t t[THREADS];
  for (uintptr_t i = 0; i < THREADS; i++) pthread_create(&t[i], NULL, run, (void *)(i + 1));
  for (time_t end = time(NULL) + SECONDS; time(NULL) < end; usleep(2000)) {
    pid_t child = fork();
    if (!child) {
      alarm(10);
      for (int i = 0; i < 12; i++) sys_free(sys_realloc(malloc((size_t)1 << (12 + i)), (size_t)3 << (12 + i)));
      _exit(0);
    }
    int how = 1;
    if (child < 0 || waitpid(child, &how, 0) != child || how) fail("a child of busy threads can't use malloc");
  }
  stop = 1;
  for (int i = 0; i < THREADS; i++) pthread_join(t[i], NULL);
  for (int i = 0; i < SHELF; i++) sys_free(shelf[i]);
  if (!malloc_zone_check(NULL)) fail("the system finds a zone broken");
  if (nosferatab_large_bytes() != before) fail("the count of large blocks is off");
  puts("large blocks: 10 threads and the system's functions agree");
}
C
clang -O2 -Wall -Wextra -Werror "$work/threads.c" program/large.c -o "$work/threads"
"$work/threads"
