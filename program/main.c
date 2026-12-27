/* The program around the Blood library. In a library a failed check ends one exported call, so one
 * page's crash leaves the other pages alone. In a Blood program it would end the process. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nosferatab.h"

void nt_v8_use_reserve(void (*give_back)(void));
void nosferatab_large_rest(void);
uint64_t nt_v8_text_keep(const uint8_t *, size_t);
void nt_v8_text_read(uint64_t, uint8_t *, size_t);
void nt_v8_text_drop(uint64_t);
void nt_net_use_texts(uint64_t (*)(const uint8_t *, size_t), void (*)(uint64_t, uint8_t *, size_t), void (*)(uint64_t));
void nt_v8_use_snapshot(const uint8_t *data, size_t len);
/* From tools/build.sh. The first of its two builds has none. */
#ifdef NOSFERATAB_SNAPSHOT
__asm__(
#ifdef __APPLE__
    ".const_data\n"
#else
    ".section .rodata\n"
#endif
    ".balign 16\n.globl _nt_snapshot\n.globl _nt_snapshot_end\n"
    "_nt_snapshot: .incbin \"" NOSFERATAB_SNAPSHOT "\"\n_nt_snapshot_end:\n.text\n");
extern const uint8_t snapshot[] __asm__("_nt_snapshot"), snapshot_end[] __asm__("_nt_snapshot_end");
#endif

void nosferatab_trap_source(const char *(*f)(void));
#ifdef NT_QUICK_ENTRY
typedef int32_t host_call(const void *, const void *, size_t, const uint8_t *, size_t);
host_call nosferatab_quick_host_call;
void nosferatab_enter_by(host_call *f);
#endif

int main(int argc, char **argv) {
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
  nt_net_use_texts(nt_v8_text_keep, nt_v8_text_read, nt_v8_text_drop);
#ifdef NOSFERATAB_SNAPSHOT
  nt_v8_use_snapshot(snapshot, (size_t)(snapshot_end - snapshot));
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
