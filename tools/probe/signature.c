// Temporary: what macOS answers about a program's own signature.
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
extern int csops(pid_t pid, unsigned int what, void *out, size_t out_len);
int main(void) {
  uint32_t flags = 0;
  int r = csops(getpid(), 0, &flags, sizeof flags);
  printf("status %d errno %d flags %08x\n", r, r ? errno : 0, flags);
  size_t sizes[] = {8, 1024, 4096, 16384, 65535, 65536, 1 << 20};
  for (int i = 0; i < 7; i++) {
    unsigned char *all = calloc(1, sizes[i] + 1);
    errno = 0;
    r = csops(getpid(), 7, all, sizes[i]);
    uint32_t len = (uint32_t)all[4] << 24 | all[5] << 16 | all[6] << 8 | all[7];
    printf("list of %zu: %d errno %d name %02x%02x%02x%02x len %u text %zu\n", sizes[i], r, errno, all[0], all[1], all[2], all[3], len, sizes[i] > 8 ? strlen((char *)all + 8) : 0);
    if (i == 4) printf("[%s]\n", all + 8);
    free(all);
  }
}
