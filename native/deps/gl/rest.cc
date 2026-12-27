// What ANGLE's build takes from other targets, or from places that the library doesn't have.
#include <dlfcn.h>
#ifdef __APPLE__
#include <mach-o/getsect.h>
#include <malloc/malloc.h>
#else
#include <malloc.h>
#endif

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <new>

#include "absl/container/internal/hashtablez_sampler.h"
#include "volk.h"
#define VMA_IMPLEMENTATION
#define VMA_STATIC_VULKAN_FUNCTIONS 0
#define VMA_DYNAMIC_VULKAN_FUNCTIONS 0
#include <vk_mem_alloc.h>

// abseil can count how its tables are used. Its own file for that needs threads, time and logging.
namespace absl {
ABSL_NAMESPACE_BEGIN
namespace container_internal {
HashtablezInfoHandle ForcedTrySample(const HashtableTypeInfo &) { return HashtablezInfoHandle{nullptr}; }
}  // namespace container_internal
ABSL_NAMESPACE_END
}  // namespace absl

// ANGLE closes what this gives it. SwiftShader is in the same library, so there is nothing to look for.
#ifdef __APPLE__
namespace angle {
struct SystemInfo;
bool GetSystemInfo_mac(SystemInfo *) { return false; }
}  // namespace angle
#endif
namespace angle::vk {
void *OpenLibVulkan() { return dlopen(nullptr, RTLD_NOW); }
}  // namespace angle::vk

// How much memory all of it holds. The browser gives a limit, since a page can ask for any amount in many ways.
// build.sh lets the few places that call malloc for a page's things call these too.
namespace {
std::atomic<int64_t> held{0};
std::atomic<int64_t> most{INT64_MAX};
void (*is_over)() = nullptr;
#ifdef __APPLE__
// The C++ library is a file of its own there, and lets go of what this object made, or makes what this object lets
// go of. So the sum moves with each shader. A zone knows what it really gave, whoever lets go of it, and asking it
// now and then corrects the sum. It takes locks, so not each time.
malloc_zone_t *zone = nullptr;
std::atomic<uint32_t> calls{0};
int64_t size_of(void *p) { return int64_t(malloc_size(p)); }
void *take(size_t bytes) { return malloc_zone_malloc(zone, bytes); }
int take(void **out, size_t alignment, size_t bytes) { return (*out = malloc_zone_memalign(zone, alignment, bytes)) ? 0 : ENOMEM; }
int64_t correct() {
  malloc_statistics_t real{};
  malloc_zone_statistics(zone, &real);
  held.store(int64_t(real.size_in_use), std::memory_order_relaxed);
  return int64_t(real.size_in_use);
}
#else
int64_t size_of(void *p) { return int64_t(malloc_usable_size(p)); }
void *take(size_t bytes) { return malloc(bytes); }
int take(void **out, size_t alignment, size_t bytes) { return posix_memalign(out, alignment, bytes); }
int64_t correct() { return held.load(std::memory_order_relaxed); }
#endif
void before(size_t bytes) {
#ifdef __APPLE__
  if (calls.fetch_add(1, std::memory_order_relaxed) % 65536 == 65535) correct();
#endif
  if (is_over && (bytes > size_t(INT64_MAX) || held.load(std::memory_order_relaxed) > most.load(std::memory_order_relaxed) - int64_t(bytes))) is_over();  // doesn't come back
}
void *counted(void *p) {
  if (p) held.fetch_add(size_of(p), std::memory_order_relaxed);
  return p;
}
void set_limit(int64_t bytes, void (*over)()) { most = bytes, is_over = over; }
int64_t get_held() { return held.load(std::memory_order_relaxed); }
void *made(void *p) {
  if (!p) abort();  // there are no exceptions here
  return p;
}
}  // namespace
void *nt_gl_malloc(size_t bytes) { before(bytes); return counted(take(bytes)); }
void nt_gl_free(void *p) {
  if (!p) return;
  held.fetch_sub(size_of(p), std::memory_order_relaxed);
  free(p);
}
int nt_gl_memalign(void **out, size_t alignment, size_t bytes) {
  before(bytes);
  const int error = take(out, alignment, bytes);
  if (!error) counted(*out);
  return error;
}
void *operator new(size_t bytes) { return made(nt_gl_malloc(bytes ? bytes : 1)); }
void *operator new[](size_t bytes) { return made(nt_gl_malloc(bytes ? bytes : 1)); }
void *operator new(size_t bytes, const std::nothrow_t &) noexcept { return nt_gl_malloc(bytes ? bytes : 1); }
void *operator new[](size_t bytes, const std::nothrow_t &) noexcept { return nt_gl_malloc(bytes ? bytes : 1); }
void *operator new(size_t bytes, std::align_val_t a) {
  void *p = nullptr;
  return made(nt_gl_memalign(&p, std::max(size_t(a), sizeof(void *)), bytes ? bytes : 1) ? nullptr : p);
}
void *operator new[](size_t bytes, std::align_val_t a) { return operator new(bytes, a); }
void operator delete(void *p) noexcept { nt_gl_free(p); }
void operator delete[](void *p) noexcept { nt_gl_free(p); }
void operator delete(void *p, size_t) noexcept { nt_gl_free(p); }
void operator delete[](void *p, size_t) noexcept { nt_gl_free(p); }
void operator delete(void *p, const std::nothrow_t &) noexcept { nt_gl_free(p); }
void operator delete[](void *p, const std::nothrow_t &) noexcept { nt_gl_free(p); }
void operator delete(void *p, std::align_val_t) noexcept { nt_gl_free(p); }
void operator delete[](void *p, std::align_val_t) noexcept { nt_gl_free(p); }
void operator delete(void *p, size_t, std::align_val_t) noexcept { nt_gl_free(p); }
void operator delete[](void *p, size_t, std::align_val_t) noexcept { nt_gl_free(p); }

// The constructors, which build.sh takes off the list of what runs at the start of the program.
using Constructor = void (*)(int, char **, char **);
#ifndef __APPLE__
extern "C" __attribute__((visibility("hidden"))) const Constructor nt_gl_first[], nt_gl_last[];
#endif
static bool construct() {
#ifdef __APPLE__
  zone = malloc_create_zone(0, 0);
  if (!zone) abort();
  malloc_set_zone_name(zone, "WebGL");
  Dl_info here;
  unsigned long size = 0;
  if (!dladdr(reinterpret_cast<void *>(&construct), &here)) abort();
  const auto *program = static_cast<const mach_header_64 *>(here.dli_fbase);
  auto *first = reinterpret_cast<const Constructor *>(getsectiondata(program, "__DATA", "__nt_gl_start", &size));
  if (!first) first = reinterpret_cast<const Constructor *>(getsectiondata(program, "__DATA_CONST", "__nt_gl_start", &size));
  if (!first) abort();
  const Constructor *last = first + size / sizeof(Constructor);
#else
  const Constructor *first = nt_gl_first, *last = nt_gl_last;
#endif
  char *none = nullptr;
  for (; first != last; first++) (*first)(0, &none, &none);
  return true;
}

// The only visible function. It finds all the others, those of EGL too.
extern "C" {
void (*EGL_GetProcAddress(const char *))();
__attribute__((visibility("default"))) void (*nt_angle_find(const char *name))() {
  static const bool is_ready = construct();
  (void)is_ready;
  if (!strcmp(name, "nt_angle_limit")) return reinterpret_cast<void (*)()>(set_limit);
  if (!strcmp(name, "nt_angle_held")) return reinterpret_cast<void (*)()>(get_held);
  if (!strcmp(name, "nt_angle_count")) return reinterpret_cast<void (*)()>(correct);  // slower, and exact
  return EGL_GetProcAddress(name);
}
}
