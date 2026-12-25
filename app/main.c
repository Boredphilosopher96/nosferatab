/* The program around the Blood library. In a library a failed check ends one exported call, so one
 * page's crash leaves the other pages alone. In a Blood program it would end the process. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nosferatab.h"

void nosferatab_trap_source(const char *(*f)(void));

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
  int32_t code = nosferatab_main(args, size);
  free(args);
  if (blood_last_trap_code() == 0) return code;
  fprintf(stderr, "nosferatab: %s\n", blood_last_trap_msg());
  return 70;
}
