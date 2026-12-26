/* Local: says on fd 2 (or in RELIEF_LOG) how long each malloc_zone_pressure_relief takes. */
#include <malloc/malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
#include <pthread.h>
static size_t timed(malloc_zone_t *z, size_t goal) {
  uint64_t a = clock_gettime_nsec_np(CLOCK_UPTIME_RAW), c = clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID);
  size_t n = malloc_zone_pressure_relief(z, goal);
  uint64_t b = clock_gettime_nsec_np(CLOCK_UPTIME_RAW), d = clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID);
  const char *p = getenv("RELIEF_LOG"); FILE *f = p ? fopen(p, "a") : stderr;
  if (f) { fprintf(f, "relief at %.3f s: %.2f ms (cpu %.2f), gave back %.1f MB, pid %d main %d\n", a / 1e9, (b - a) / 1e6, (d - c) / 1e6, n / 1048576.0, getpid(), pthread_main_np()); if (p) fclose(f); }
  return n;
}
__attribute__((used, section("__DATA,__interpose"))) static struct { const void *new, *old; } pair[] = {{timed, malloc_zone_pressure_relief}};
