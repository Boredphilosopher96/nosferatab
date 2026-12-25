#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "tp.h"
static double now() {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec * 1e9 + t.tv_nsec;
}
#ifdef __APPLE__
#include <mach/mach.h>
static long anon() {
  task_vm_info_data_t i;
  mach_msg_type_number_t n = TASK_VM_INFO_COUNT;
  task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&i, &n);
  return (long)(i.phys_footprint / 1024);
}
#else
static long anon() {
  FILE* f = fopen("/proc/self/smaps_rollup", "r");
  char l[200];
  long k = 0;
  while (fgets(l, 200, f)) sscanf(l, "Pss_Anon: %ld", &k);
  fclose(f);
  return k;
}
#endif
static volatile int stop;
static uint64_t good[4];
static void* worker(void* a) {
  long id = (long)a;
  while (!stop) {
    uint64_t r = tp_run(5, 1);
    if (r && !blood_last_trap_code()) good[id]++;
  }
  {
    uint64_t r = tp_nested(3);
    printf("nested ok %lu\n", r);
    r = tp_nested(9999);
    printf("nested trap: outer result %lu, code %d\n", r, (int)blood_last_trap_code());
    double s = now();
    uint64_t x = 0;
    for (int i = 0; i < 50000000; i++) x = tp_nop(x);
    printf("empty export %.1f ns\n", (now() - s) / 5e7);
  }
  return 0;
}
uint64_t tp_c_callback(uint64_t at) {
  uint64_t r = tp_inner(at);
  int c = blood_last_trap_code();
  if (c) printf("  C sees code %d and result %lu, and returns 100\n", c, r);
  return c ? 100 : r;
}
int main() {
  pthread_t t[3];
  for (long i = 0; i < 3; i++) pthread_create(&t[i], 0, worker, (void*)i);
  usleep(50000);
  printf("before: anon %ld KB\n", anon());
  int caught = 0;
  for (int i = 0; i < 200; i++) {
    uint64_t r = tp_run(1ull << 40, 1);
    if (!r && blood_last_trap_code()) caught++;
  }
  printf("caught %d of 200, code %d, anon %ld KB\n", caught, (int)blood_last_trap_code(), anon());
  uint64_t p = tp_pool(1);
  printf("pool ok %lu code %d\n", p, (int)blood_last_trap_code());
  p = tp_pool(99);
  printf("pool trap %lu code %d\n", p, (int)blood_last_trap_code());
  p = tp_pool(1);
  printf("pool after %lu code %d\n", p, (int)blood_last_trap_code());
  uint64_t a = good[0] + good[1] + good[2];
  usleep(100000);
  printf("others still running: %lu more calls\n", good[0] + good[1] + good[2] - a);
  stop = 1;
  for (int i = 0; i < 3; i++) pthread_join(t[i], 0);
  double s = now();
  for (int i = 0; i < 100000; i++) tp_run(5, 0);
  printf("export call with a 800 KB vec: %.0f ns\n", (now() - s) / 1e5);
  {
    uint64_t r = tp_nested(3);
    printf("nested ok %lu\n", r);
    r = tp_nested(9999);
    printf("nested trap: outer result %lu, code %d\n", r, (int)blood_last_trap_code());
    double s = now();
    uint64_t x = 0;
    for (int i = 0; i < 50000000; i++) x = tp_nop(x);
    printf("empty export %.1f ns\n", (now() - s) / 5e7);
  }
  return 0;
}
