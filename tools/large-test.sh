#!/usr/bin/env bash
# Checks program/large.c, which answers malloc for large blocks: threads take, grow, shrink and free blocks of all
# sizes, also each other's, and every block must keep what was written to it. Takes some seconds.
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cat > "$work/test.c" <<'C'
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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
int main(void) {
  size_t before = nosferatab_large_bytes();
  pthread_t t[8];
  for (uintptr_t i = 0; i < 8; i++) pthread_create(&t[i], NULL, work, (void *)(i + 1));
  for (int i = 0; i < 8; i++) pthread_join(t[i], NULL);
  for (int i = 0; i < 64; i++) if (shelf[i]) { check(shelf[i], shelf[i]->n); free(shelf[i]->p); free(shelf[i]); }
  if (nosferatab_large_bytes() != before) fail("the count of large blocks is off");
  puts("large blocks: 48,000 kept what was written to them");
}
C
clang -O2 -Wall -Wextra -Werror "$work/test.c" program/large.c -pthread -o "$work/test"
"$work/test"
