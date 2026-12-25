#pragma once
// Clock, memory and the parts of V8 that rusty_v8 exports as C functions.
#include <unistd.h>
#include <cstdio>
#include <ctime>
#include "v8.h"
#include "v8-snapshot.h"
#ifdef __APPLE__
#include <mach/mach.h>
inline double megabytes() {
  task_vm_info_data_t i;
  mach_msg_type_number_t n = TASK_VM_INFO_COUNT;
  task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&i, &n);
  return double(i.phys_footprint) / 1048576;
}
#else
inline double megabytes() {
  FILE *f = fopen("/proc/self/smaps_rollup", "r");
  char l[256];
  unsigned long kb = 0;
  while (fgets(l, sizeof l, f) && sscanf(l, "Anonymous: %lu", &kb) != 1) {}
  fclose(f);
  return double(kb) / 1024;
}
#endif
extern "C" {
v8::Platform *v8__Platform__NewUnprotectedDefaultPlatform(int, bool);
v8::ArrayBuffer::Allocator *v8__ArrayBuffer__Allocator__NewDefaultAllocator();
}

inline double now() {
  timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return double(t.tv_sec) * 1e3 + double(t.tv_nsec) / 1e6;
}
