/* How V8 enters Blood on macOS, once for each property that a script reads or sets.
 *
 * nosferatab_host_call, which Blood makes, is right but slow here: it looks up 25 thread-local variables, and on
 * macOS each lookup is a call. They all lie in one block, at distances that never change while the program runs,
 * so this function looks up one and adds. Everything else is what the entry of Blood 0.0.23 does, step by step,
 * so a failed check still ends only this call. In a state that is rare here it leaves the call to Blood's own
 * entry. tools/build.sh uses this file only with that version of Blood, and tools/crash-test.mjs tests it. */
#include <setjmp.h>
#include <stddef.h>
#include <stdint.h>

/* Thread-local variables of Blood's runtime. */
#define VAR(type, name) extern __attribute__((visibility("hidden"))) _Thread_local type __blood_##name
VAR(uint64_t, rt_tls)[];
VAR(jmp_buf *, export_jmp);
VAR(struct frame *, export_frame);
VAR(uint64_t, arena_base);
VAR(uint64_t, arena_wm);
VAR(uint64_t *, arena_drops);
VAR(uint64_t, steps_left);
VAR(uint64_t, heap_allocs);
VAR(uint64_t, heap_deadline);
VAR(uint64_t, buffer_copies);
VAR(uint64_t, copy_deadline);
VAR(uint8_t, draining);
VAR(uint64_t, active_scope);
VAR(uint32_t, trap_code);
/* What Blood restores when a check fails, in the order in which its __blood_export_unwind reads it. */
struct frame {
  struct frame *outer;
  jmp_buf *jmp;
  uint64_t *drops;
  uint64_t arena_wm, no_arena, dead_len, steps_left, heap_allocs, heap_deadline, buffer_copies, copy_deadline, scope;
};
void __blood_arena_restore(uint64_t wm);
void __blood_arena_scratch_reset(void);
void __blood_trap_guard_reset(void);
int32_t nosferatab_host_call(const void *call, const void *args, size_t argc, const uint8_t *bytes, size_t len);
/* The function behind nosferatab_host_call. Its name has a hash, so tools/build.sh gives it this one. */
int32_t nosferatab_on_host_call(const void *call, const void *args, size_t argc, const uint8_t *bytes, size_t len);

/* Distances from __blood_rt_tls. */
static ptrdiff_t at_jmp, at_frame, at_base, at_wm, at_drops, at_steps, at_allocs, at_heap, at_copies, at_copy, at_draining, at_scope, at_trap;
__attribute__((constructor)) static void measure(void) {
  char *b = (char *)__blood_rt_tls;
#define AT(to, name) to = (char *)&__blood_##name - b
  AT(at_jmp, export_jmp); AT(at_frame, export_frame); AT(at_base, arena_base); AT(at_wm, arena_wm); AT(at_drops, arena_drops);
  AT(at_steps, steps_left); AT(at_allocs, heap_allocs); AT(at_heap, heap_deadline); AT(at_copies, buffer_copies);
  AT(at_copy, copy_deadline); AT(at_draining, draining); AT(at_scope, active_scope); AT(at_trap, trap_code);
}

int32_t nosferatab_quick_host_call(const void *call, const void *args, size_t argc, const uint8_t *bytes, size_t len) {
  char *b = (char *)__blood_rt_tls;
#define V(type, where) (*(type *)(b + (where)))
#define DEPTH V(uint64_t, 0x40)
#define LOW V(uint32_t, 0x118)
#define HELD V(uint64_t, 0x120)
  /* Blood keeps a list of what is still to be freed only while it drains one. */
  if (__builtin_expect(V(uint8_t, at_draining) != 0 || V(uint32_t, at_trap) != 0 || HELD != 0, 0)) return nosferatab_host_call(call, args, argc, bytes, len);
  jmp_buf here;
  struct frame f;
  jmp_buf *volatile outer = V(jmp_buf *, at_jmp);
  volatile uint32_t low = LOW;
  if (_setjmp(here)) {
    b = (char *)__blood_rt_tls;
    V(jmp_buf *, at_jmp) = outer;
    HELD = 0;
    LOW = low;
    return 0;
  }
  V(jmp_buf *, at_jmp) = &here;
  uint64_t base = V(uint64_t, at_base), wm = V(uint64_t, at_wm);
  f.outer = V(struct frame *, at_frame);
  f.jmp = &here;
  f.drops = V(uint64_t *, at_drops);
  f.arena_wm = wm;
  f.no_arena = base == 0;
  f.dead_len = 0;
  f.steps_left = V(uint64_t, at_steps);
  f.heap_allocs = V(uint64_t, at_allocs);
  f.heap_deadline = V(uint64_t, at_heap);
  f.buffer_copies = V(uint64_t, at_copies);
  f.copy_deadline = V(uint64_t, at_copy);
  f.scope = V(uint64_t, at_scope) & ~1ull;
  V(struct frame *, at_frame) = &f;
  V(uint64_t, 0x110) = 1;
  DEPTH++;
  int32_t done = nosferatab_on_host_call(call, args, argc, bytes, len);
  if (V(uint64_t, at_base)) {
    uint64_t *drops = V(uint64_t *, at_drops);
    if (drops && drops[1] >= wm) __blood_arena_restore(wm); else V(uint64_t, at_wm) = wm;
    if (!base) __blood_arena_scratch_reset();
  }
  if (V(jmp_buf *, at_jmp) == &here) V(jmp_buf *, at_jmp) = outer;
  V(struct frame *, at_frame) = f.outer;
  if (DEPTH) DEPTH--;
  if (V(uint32_t, at_trap)) __blood_trap_guard_reset();
  if (HELD) HELD = 0;
  return done;
}
