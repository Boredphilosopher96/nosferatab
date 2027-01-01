/* The program around the Blood library. In a library a failed check ends one exported call, so one
 * page's crash leaves the other pages alone. In a Blood program it would end the process. */
#define _GNU_SOURCE
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#include <mach-o/ldsyms.h>
#include <sys/param.h>
#include <sys/ucontext.h>
#else
#include <sys/auxv.h>
#include <ucontext.h>
#endif
#include <sys/stat.h>

#include "nosferatab.h"

void nt_v8_use_reserve(void (*give_back)(void));
void nosferatab_large_rest(void);
uint64_t nt_v8_text_keep(const uint8_t *, size_t);
void nt_v8_text_read(uint64_t, uint8_t *, size_t);
void nt_v8_text_drop(uint64_t);
void nt_net_use_texts(uint64_t (*)(const uint8_t *, size_t), void (*)(uint64_t, uint8_t *, size_t), void (*)(uint64_t));
void nt_v8_use_snapshot(const uint8_t *data, size_t len);
void nt_v8_use_own_code(const uint8_t *data, size_t len);
#ifdef __linux__
void nt_guard_use_early(void (*)(void), void (*)(void));
void nt_sk_font_list(void);
void nt_sk_font_list_wait(void);
#endif
/* From tools/build.sh. The first of its two builds has none. */
#ifdef __APPLE__
#define NT_CONSTANT ".const_data\n"
#else
#define NT_CONSTANT ".section .rodata\n"
#endif
/* The bytes of a file as `name` to `name`_end. */
#define NT_EMBED(name, file)                                                                           \
  __asm__(NT_CONSTANT ".balign 16\n.globl _nt_" #name "\n.globl _nt_" #name "_end\n"                  \
          "_nt_" #name ": .incbin \"" file "\"\n_nt_" #name "_end:\n.text\n");                        \
  extern const uint8_t name[] __asm__("_nt_" #name), name##_end[] __asm__("_nt_" #name "_end")
#ifdef NOSFERATAB_SNAPSHOT
NT_EMBED(snapshot, NOSFERATAB_SNAPSHOT);
#endif
#ifdef NOSFERATAB_OWN_CODE
NT_EMBED(own_code, NOSFERATAB_OWN_CODE);
#endif

void nosferatab_trap_source(const char *(*f)(void));
#ifdef NT_QUICK_ENTRY
typedef int32_t host_call(const void *, const void *, size_t, const uint8_t *, size_t);
host_call nosferatab_quick_host_call;
void nosferatab_enter_by(host_call *f);
#endif

#ifdef __APPLE__
/* macOS's malloc keeps the pages of small blocks after they are freed: 46 MB for 16 in use on a small app, and
 * malloc_zone_pressure_relief gives nothing back. It only does with this variable, which it reads before any code
 * of a program runs. So a browser starts itself again with it, in the same process and with the same files open.
 * This runs before the C++ libraries set themselves up. Commands that end after one page do without. */
#define kSetting "MallocLargeCache"
static int runs_long(int argc, char **argv) {
  if (argc > 1 && (!strcmp(argv[1], "serve") || !strcmp(argv[1], "mcp"))) return 1;
  for (int i = 1; i < argc; i++) if (!strncmp(argv[i], "--remote-debugging-", 19)) return 1;
  return 0;
}
__attribute__((constructor)) static void start_again(int argc, char **argv) {
  if (!runs_long(argc, argv)) return;
  if (getenv(kSetting)) {
    /* Nothing that this one starts should have it. */
    unsetenv(kSetting);
    return;
  }
  char path[MAXPATHLEN];
  uint32_t room = sizeof path;
  if (_NSGetExecutablePath(path, &room) != 0 || setenv(kSetting, "0", 1) != 0) return;
  execv(path, argv);
  /* It runs as well without. */
  unsetenv(kSetting);
}
#endif

/* Where the program stopped, counted from its start, so that `atos` or `addr2line` names the function, and what it
 * asked for in memory. */
static void place_of(void *context, uint64_t *at, uint64_t *from) {
  ucontext_t *c = context;
#ifdef __APPLE__
  uint64_t start = (uint64_t)&_mh_execute_header;
  *at = c->uc_mcontext->__ss.__pc - start;
  *from = c->uc_mcontext->__ss.__lr - start;
#else
  extern const char start[] __asm__("__executable_start");
#ifdef __x86_64__
  *at = (uint64_t)c->uc_mcontext.gregs[REG_RIP] - (uint64_t)start;
  *from = 0;
#else
  *at = c->uc_mcontext.pc - (uint64_t)start;
  *from = c->uc_mcontext.regs[30] - (uint64_t)start;
#endif
#endif
}
static char *put_hex(char *to, uint64_t v) {
  for (int shift = 60; shift >= 0; shift -= 4) *to++ = "0123456789abcdef"[v >> shift & 15];
  return to;
}

/* The system ends a program that crashes without a word, and whoever started it only sees that it is gone. This says so,
 * and then lets the system end it as before, so that macOS still writes its report. A failed check in Blood doesn't
 * come here. */
static void say_crash(int sig, siginfo_t *info, void *context) {
  char text[] = "nosferatab: crashed with signal 00 at 0123456789abcdef from 0123456789abcdef for 0123456789abcdef. "
                "Please report it: https://github.com/Boredphilosopher96/nosferatab/issues\n";
  uint64_t at, from;
  place_of(context, &at, &from);
  put_hex(strstr(text, " at ") + 4, at);
  put_hex(strstr(text, " from ") + 6, from);
  put_hex(strstr(text, " for ") + 5, (uint64_t)info->si_addr);
  char *number = strstr(text, "00");
  number[0] = (char)('0' + sig / 10);
  number[1] = (char)('0' + sig % 10);
  if (write(2, text, sizeof text - 1) < 0) {}
  /* Returning would run the instruction at fault again, or go on after a signal that was sent. macOS doesn't tell the
   * two apart, and it keeps this function for SIGILL and SIGTRAP in spite of SA_RESETHAND. */
  signal(sig, SIG_DFL);
  raise(sig);
}

static void watch_crashes(void) {
  /* A stack that is full has no room for this. */
  static char room[1 << 16];
  stack_t stack = {.ss_sp = room, .ss_size = sizeof room};
  sigaltstack(&stack, NULL);
  struct sigaction a = {.sa_sigaction = say_crash, .sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESETHAND | SA_NODEFER};
  sigemptyset(&a.sa_mask);
  static const int kinds[] = {SIGSEGV, SIGBUS, SIGILL, SIGTRAP, SIGABRT, SIGFPE};
  for (size_t i = 0; i < sizeof kinds / sizeof *kinds; i++) sigaction(kinds[i], &a, NULL);
}

/* Paths count from $PWD, which a shell keeps right, also through links. Other programs start one in a folder and leave
 * $PWD as it was, or without: Node's spawn, Python's subprocess, Homebrew. Then the system's answer counts. The sandbox
 * opens that folder as well. */
static void find_folder(void) {
  const char *told = getenv("PWD");
  struct stat here, there;
  if (told && *told == '/' && stat(".", &here) == 0 && stat(told, &there) == 0 && here.st_dev == there.st_dev && here.st_ino == there.st_ino) return;
  char *real = getcwd(NULL, 0);
  if (real) setenv("PWD", real, 1);
  free(real);
}

#ifdef __x86_64__
/* Blood compiles for processors with AVX2. On an older one the program would crash without a reason. */
static void check_processor(void) {
  if (__builtin_cpu_supports("avx2") && __builtin_cpu_supports("bmi2") && __builtin_cpu_supports("fma")) return;
  fputs("nosferatab: this processor has no AVX2, which the program needs. Processors have it since about 2013\n", stderr);
  exit(1);
}
#elif defined __linux__
/* The same for ARM: atomic instructions of version 8.1, and dot products. */
static void check_processor(void) {
  unsigned long has = getauxval(AT_HWCAP);
  if (has & HWCAP_ATOMICS && has & HWCAP_ASIMDDP) return;
  fputs("nosferatab: this processor lacks ARMv8.2's atomics or dot products, which the program needs. Processors have them since about 2018\n", stderr);
  exit(1);
}
#endif

int main(int argc, char **argv) {
#if defined __x86_64__ || defined __linux__
  check_processor();
#endif
  watch_crashes();
  find_folder();
  size_t size = 0;
  for (int i = 1; i < argc; i++) size += strlen(argv[i]) + 1;
  uint8_t *args = malloc(size + 1);
  if (!args) return 1;
  size_t at = 0;
  for (int i = 1; i < argc; i++) {
    size_t n = strlen(argv[i]) + 1;
    memcpy(args + at, argv[i], n);
    at += n;
  }
  nosferatab_trap_source(blood_last_trap_msg);
  nt_v8_use_reserve(nosferatab_large_rest);
#ifdef __linux__
  nt_guard_use_early(nt_sk_font_list, nt_sk_font_list_wait);
#endif
  nt_net_use_texts(nt_v8_text_keep, nt_v8_text_read, nt_v8_text_drop);
#ifdef NOSFERATAB_SNAPSHOT
  nt_v8_use_snapshot(snapshot, (size_t)(snapshot_end - snapshot));
#endif
#ifdef NOSFERATAB_OWN_CODE
  nt_v8_use_own_code(own_code, (size_t)(own_code_end - own_code));
#endif
#ifdef NT_QUICK_ENTRY
  nosferatab_enter_by(nosferatab_quick_host_call);
#endif
  int32_t code = nosferatab_main(args, size);
  free(args);
  if (blood_last_trap_code() == 0) return code;
  fprintf(stderr, "nosferatab: %s\n", blood_last_trap_msg());
  return 70;
}
