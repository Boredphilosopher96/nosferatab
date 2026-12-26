// What ANGLE's build takes from other targets, or from places that the library doesn't have.
#include <dlfcn.h>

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
namespace angle::vk {
void *OpenLibVulkan() { return dlopen(nullptr, RTLD_NOW); }
}  // namespace angle::vk

// The library's only visible function. It finds all the others, those of EGL too.
extern "C" {
void (*EGL_GetProcAddress(const char *))();
__attribute__((visibility("default"))) void (*nt_angle_find(const char *name))() { return EGL_GetProcAddress(name); }
}
