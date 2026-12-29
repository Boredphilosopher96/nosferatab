/* Where the Linux program begins, just before the C library's own start.
 *
 * The program can be loaded anywhere, so 110,000 pointers in its data need the place added. The system's loader reads a
 * list of 2.6 MB for that on every start, and goes into the kernel for each of 380 pages when it is first written to. The
 * linker can also write that list as a bitmap of 24 KB, but loaders understand it only from glibc 2.36 on. So
 * tools/build.sh has it written under Android's numbers, which every glibc leaves alone, and this reads it, after having
 * asked for all pages at once.
 *
 * Until this is through, nothing here may use such a pointer. The loader's own work, functions of the C library, is done
 * by then. malloc in program/large.c can be called earlier, by a library that LD_PRELOAD names, and needs none either. */
#define _GNU_SOURCE
#include <elf.h>
#include <link.h>
#include <stdint.h>
#include <sys/auxv.h>
#include <sys/mman.h>
#include <unistd.h>

#define kList 0x6fffe000     /* DT_ANDROID_RELR */
#define kListSize 0x6fffe001 /* DT_ANDROID_RELRSZ */
#ifndef MADV_POPULATE_WRITE
#define MADV_POPULATE_WRITE 23 /* Linux 5.14. On older ones the pages come one by one. */
#endif

extern const ElfW(Ehdr) here[] __asm__("__ehdr_start") __attribute__((visibility("hidden")));
extern const ElfW(Dyn) facts[] __asm__("_DYNAMIC") __attribute__((visibility("hidden")));

__attribute__((used, visibility("hidden"))) void nt_place_pointers(void);
void nt_place_pointers(void) {
  uintptr_t base = (uintptr_t)here;
  const ElfW(Addr) *list = NULL;
  size_t size = 0;
  for (const ElfW(Dyn) *d = facts; d->d_tag != DT_NULL; d++) {
    if (d->d_tag == kList) list = (const ElfW(Addr) *)(base + d->d_un.d_ptr);
    if (d->d_tag == kListSize) size = d->d_un.d_val;
  }
  if (!list) return;
  const ElfW(Addr) *end = list + size / sizeof *list;
  uintptr_t page = getauxval(AT_PAGESZ), from = 0, to = 0;
  const ElfW(Phdr) *parts = (const ElfW(Phdr) *)(base + here->e_phoff);
  for (int i = 0; i < here->e_phnum; i++) {
    const ElfW(Phdr) *p = parts + i;
    uintptr_t a = (base + p->p_vaddr) & ~(page - 1);
    /* The loader has made this part read-only, with the same rounding. */
    if (p->p_type == PT_GNU_RELRO) {
      from = a;
      to = (base + p->p_vaddr + p->p_memsz) & ~(page - 1);
      if (mprotect((void *)from, to - from, PROT_READ | PROT_WRITE) != 0) _exit(127);
    }
  }
  for (int i = 0; i < here->e_phnum; i++) {
    const ElfW(Phdr) *p = parts + i;
    uintptr_t a = (base + p->p_vaddr) & ~(page - 1);
    if (p->p_type == PT_LOAD && p->p_flags & PF_W) (void)madvise((void *)a, ((base + p->p_vaddr + p->p_filesz + page - 1) & ~(page - 1)) - a, MADV_POPULATE_WRITE);
  }
  /* An even entry is a place. Each bit of an odd one stands for one of the next 63 words. */
  ElfW(Addr) *at = NULL;
  for (; list < end; list++) {
    if (!(*list & 1)) {
      at = (ElfW(Addr) *)(base + *list);
      *at++ += base;
      continue;
    }
    for (uint64_t bits = *list >> 1; bits; bits &= bits - 1) at[__builtin_ctzll(bits)] += base;
    at += 63;
  }
  if (from && mprotect((void *)from, to - from, PROT_READ) != 0) _exit(127);
}

/* The loader jumps here. What it leaves in one register, and the stack, are for `_start`. */
#ifdef __x86_64__
__asm__(".text\n.globl nt_begin\n.hidden nt_begin\n.type nt_begin,@function\nnt_begin:\n"
        "  mov %rdx, %rbx\n  call nt_place_pointers\n  mov %rbx, %rdx\n  jmp _start\n");
#elif defined __aarch64__
__asm__(".text\n.globl nt_begin\n.hidden nt_begin\n.type nt_begin,@function\nnt_begin:\n"
        "  mov x19, x0\n  bl nt_place_pointers\n  mov x0, x19\n  b _start\n");
#else
#error "no start for this processor"
#endif
