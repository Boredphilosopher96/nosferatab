/* Tries to get out of the Linux sandbox, as code in a page's process could that took it over. tools/check-sandbox.py builds
 * and runs it in a folder with a.txt, closed/key, and a link `link` to that key. Prints what went wrong. */
#define _GNU_SOURCE
#include "nt_wall.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/ptrace.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <termios.h>
#include <unistd.h>

static int failed;
static void expect(const char *what, long result, int allowed) {
  if ((result >= 0) == allowed) return;
  printf("%s: %s\n", what, allowed ? strerror(errno) : "it worked");
  failed = 1;
}
#define CAN(call) expect(#call, (long)(call), 1)
#define CANNOT(call) expect(#call, (long)(call), 0)

static int ready[2], go[2];
static void *other(void *unused) {
  char c;
  (void)unused;
  if (write(ready[1], "x", 1) != 1 || read(go[0], &c, 1) != 1) failed = 1;
  /* The doors close for threads that were there before, too. */
  CANNOT(open("closed/key", O_RDONLY));
  CANNOT(syscall(SYS_execve, "/bin/true", NULL, NULL));
  return NULL;
}

int main(void) {
  char here[4096], rules[16384], c;
  const char *why = "";
  pthread_t thread;
  if (!getcwd(here, sizeof here) || pipe(ready) || pipe(go)) return 2;
  snprintf(rules, sizeof rules, "N\nR %s\nP %s\nX %s/closed\n", here, here, here);
  if (nt_wall_start() != 0 || pthread_create(&thread, NULL, other, NULL) != 0 || read(ready[0], &c, 1) != 1) return 2;
  /* As the process with the passwords does. Only root could read its memory now. */
  nt_wall_wait();
  prctl(PR_SET_DUMPABLE, 0);
  if (nt_wall_enter(rules, strlen(rules), &why) != 0) {
    printf("can't enter: %s\n", why);
    return 1;
  }
  if (write(go[1], "x", 1) != 1) return 2;
  pthread_join(thread, NULL);

  CAN(open("a.txt", O_RDONLY));
  CAN(open("closed/../a.txt", O_RDONLY));
  CAN(opendir(".") ? 0 : -1);
  CAN(openat(open(".", O_RDONLY | O_DIRECTORY), "a.txt", O_RDONLY));
  CAN(open("x.png", O_CREAT | O_WRONLY, 0644));
  CAN(rename("x.png", "y.jpg"));
  CAN(unlink("y.jpg"));
  CAN(socket(AF_INET, SOCK_STREAM, 0));
  CAN(socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0));
  CAN(socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, 0));
  CAN(open("/etc/ssl/certs", O_RDONLY | O_DIRECTORY));

  CANNOT(open("closed/key", O_RDONLY));
  CANNOT(open("link", O_RDONLY));
  CANNOT(open("closed/../../../../../../../../etc/shadow", O_RDONLY));
  CANNOT(open("/proc/self/root/etc/shadow", O_RDONLY));
  CANNOT(open("/proc/self/mem", O_RDWR));
  CANNOT(open("/proc/1/environ", O_RDONLY));
  CANNOT(open("x.sh", O_CREAT | O_WRONLY, 0755));
  CANNOT(open("a.txt", O_WRONLY));
  CANNOT(truncate("a.txt", 0));
  CANNOT(rename("a.txt", "b.png"));
  CANNOT(symlink("/etc", "z.png"));
  CANNOT(link("a.txt", "z.png"));
  CANNOT(chmod("a.txt", 0777));
  CANNOT(chdir("/"));
  CANNOT(syscall(SYS_openat2, AT_FDCWD, "closed/key", NULL, 0));
  CANNOT(syscall(SYS_open_by_handle_at, 0, NULL, 0));
  CANNOT(syscall(SYS_io_uring_setup, 1, NULL));
  CANNOT(syscall(SYS_bpf, 0, NULL, 0));
  CANNOT(syscall(SYS_mount, NULL, "/", NULL, 0, NULL));
  CANNOT(syscall(SYS_unshare, 0x10000000));
  CANNOT(fork());
  CANNOT(syscall(SYS_execveat, AT_FDCWD, "/bin/true", NULL, NULL, 0));
  CANNOT(kill(getppid(), 0));
  CANNOT(ptrace(PTRACE_ATTACH, getppid(), 0, 0));
  CANNOT(syscall(SYS_pidfd_open, getppid(), 0));
  CANNOT(process_vm_readv(getppid(), NULL, 0, NULL, 0, 0));
  CANNOT(socket(AF_UNIX, SOCK_STREAM, 0));
  CANNOT(socket(AF_PACKET, SOCK_RAW, 0));
  CANNOT(socket(AF_INET, SOCK_RAW, 1));
  CANNOT(socket(AF_NETLINK, SOCK_RAW, 12));
  CANNOT(open("/etc/ssl/private", O_RDONLY | O_DIRECTORY));
  CANNOT(ioctl(0, TIOCSTI, "x"));
  puts(failed ? "" : "held");
  return failed;
}
