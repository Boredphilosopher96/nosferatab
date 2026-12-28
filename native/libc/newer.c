/* The Linux program is compiled on a new system and linked against glibc 2.31, so that it starts on older ones too:
 * Debian 11, Ubuntu 20.04, Red Hat 9 and Amazon Linux 2023. These are the functions of newer versions that the compiler's
 * headers and the C++ library ask for. When something needs another one, the link in tools/build.sh fails and names it. */
#define _GNU_SOURCE
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <link.h>
#include <malloc.h>
#include <spawn.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/random.h>
#include <wchar.h>

/* 2.38 gave these new names to the compiler because they also read "0b101" as C23 does. Nothing here needs that. The names
 * below are those of the old functions, whatever this machine's headers call them. */
#define OLD(type, name, args, call) \
  extern type old_##name args __asm__(#name); \
  __attribute__((visibility("hidden"))) type __isoc23_##name args; \
  type __isoc23_##name args { return old_##name call; }
#define INTEGER(type, name, text) OLD(type, name, (const text *s, text **end, int base), (s, end, base))
INTEGER(long, strtol, char)
INTEGER(long long, strtoll, char)
INTEGER(unsigned long, strtoul, char)
INTEGER(unsigned long long, strtoull, char)
INTEGER(long, wcstol, wchar_t)
INTEGER(long long, wcstoll, wchar_t)
INTEGER(unsigned long, wcstoul, wchar_t)
INTEGER(unsigned long long, wcstoull, wchar_t)
INTEGER(uintmax_t, strtoumax, char)

/* In 2.31, plain sscanf reads "%as" as an old extension of GNU. This one doesn't. */
extern int old_vsscanf(const char *, const char *, va_list) __asm__("__isoc99_vsscanf");
int __isoc23_sscanf(const char *s, const char *format, ...);
int __isoc23_sscanf(const char *s, const char *format, ...) {
  va_list args;
  va_start(args, format);
  int n = old_vsscanf(s, format, args);
  va_end(args);
  return n;
}

/* 2.32. The C++ library leaves out atomic operations while it says that there is one thread, so 0 is always right. */
char __libc_single_threaded = 0;

/* 2.36 */
uint32_t arc4random(void);
uint32_t arc4random(void) {
  uint32_t out;
  while (getrandom(&out, sizeof out, 0) != sizeof out)
    if (errno != EINTR) abort();
  return out;
}

/* 2.33. Where the system has it, its answer is right above 2 GB too. */
struct mallinfo2 mallinfo2(void) {
  static struct mallinfo2 (*real)(void);
  static int looked;
  if (!looked) {
    *(void **)&real = dlsym(RTLD_NEXT, "mallinfo2");
    looked = 1;
  }
  if (real) return real();
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
  struct mallinfo m = mallinfo();
  return (struct mallinfo2){
    .arena = (unsigned)m.arena, .ordblks = (unsigned)m.ordblks, .smblks = (unsigned)m.smblks, .hblks = (unsigned)m.hblks,
    .hblkhd = (unsigned)m.hblkhd, .usmblks = (unsigned)m.usmblks, .fsmblks = (unsigned)m.fsmblks, .uordblks = (unsigned)m.uordblks,
    .fordblks = (unsigned)m.fordblks, .keepcost = (unsigned)m.keepcost};
}

/* 2.28, which Chromium leaves out of its copy. The same on 64 bits. */
int fcntl64(int fd, int what, ...);
int fcntl64(int fd, int what, ...) {
  va_list args;
  va_start(args, what);
  void *more = va_arg(args, void *);
  va_end(args);
  extern int old_fcntl(int, int, ...) __asm__("fcntl");
  return old_fcntl(fd, what, more);
}

/* 2.34. Files that this process opens itself close on their own, so what is open now is enough. */
int posix_spawn_file_actions_addclosefrom_np(posix_spawn_file_actions_t *actions, int from) {
  DIR *all = opendir("/proc/self/fd");
  if (!all) return errno;
  int bad = 0;
  for (struct dirent *d; !bad && (d = readdir(all));) {
    int fd = atoi(d->d_name);
    if (fd >= from && fd != dirfd(all)) bad = posix_spawn_file_actions_addclose(actions, fd);
  }
  closedir(all);
  return bad;
}

/* 2.35. Where the C++ library asks for the tables that an exception needs. */
struct wanted { uintptr_t at; struct dl_find_object *out; };
static int look(struct dl_phdr_info *info, size_t size, void *user) {
  (void)size;
  struct wanted *w = user;
  const ElfW(Phdr) *tables = NULL, *here = NULL;
  for (int i = 0; i < info->dlpi_phnum; i++) {
    const ElfW(Phdr) *p = &info->dlpi_phdr[i];
    if (p->p_type == PT_GNU_EH_FRAME) tables = p;
    if (p->p_type == PT_LOAD && w->at - (info->dlpi_addr + p->p_vaddr) < p->p_memsz) here = p;
  }
  if (!here) return 0;
  if (!tables) return -1;
  *w->out = (struct dl_find_object){
    .dlfo_map_start = (void *)(info->dlpi_addr + here->p_vaddr),
    .dlfo_map_end = (void *)(info->dlpi_addr + here->p_vaddr + here->p_memsz),
    .dlfo_eh_frame = (void *)(info->dlpi_addr + tables->p_vaddr)};
  return 1;
}
int _dl_find_object(void *at, struct dl_find_object *out) {
  struct wanted w = {(uintptr_t)at, out};
  return dl_iterate_phdr(look, &w) == 1 ? 0 : -1;
}
