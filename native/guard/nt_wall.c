/* The page's process may not open, make, rename or remove anything by name. When it tries, the kernel stops the thread and
 * asks the porter (seccomp_unotify(2), Linux 5.9 or later). The porter copies the path, finds the real file, compares it with
 * the rules, does the work itself and hands over an open file. The path is copied once and never read again, so changing it
 * meanwhile gains nothing.
 *
 * Everything else is a list of system calls that are allowed. Chromium's sandbox/linux was the model for it. What isn't
 * listed fails with EPERM, so a new way out in a later kernel is closed as well. */
#ifdef __linux__
#define _GNU_SOURCE
#include "nt_wall.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <poll.h>
#include <sched.h>
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <termios.h>
#include <unistd.h>

#ifndef SECCOMP_FILTER_FLAG_TSYNC_ESRCH
#define SECCOMP_FILTER_FLAG_TSYNC_ESRCH (1UL << 4)
#endif
#ifndef PR_SET_VMA
#define PR_SET_VMA 0x53564d41
#endif
#ifndef RENAME_NOREPLACE
#define RENAME_NOREPLACE 1
#endif

#if defined __x86_64__
#define WALL_ARCH AUDIT_ARCH_X86_64
#elif defined __aarch64__
#define WALL_ARCH AUDIT_ARCH_AARCH64
#else
#error "no sandbox for this processor"
#endif

enum { PATH_ROOM = 4096, MOST_RULES = 256, MOST_FOLDERS = 1024, PORTER_FD = 3 };

/* ---- The page's process. */

static int line = -1;
static pid_t porter;
static int entered, is_heard;
static int serve_all(pid_t browser);
static int send_all(int fd, const void *data, size_t len);

int nt_wall_is_entered(void) { return entered; }

/* A fork, and not this program started again, which would link its 130 MB once more. Nothing of a page is in memory yet. */
int nt_wall_start(void) {
  if (line >= 0) return 0;
  pid_t me = getpid();
  int ends[2];
  if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, ends) != 0) return -1;
  porter = fork();
  if (porter == 0) {
    /* A group of its own, so that Ctrl-C reaches the browser, which then ends the porter by ending. */
    setpgid(0, 0);
    for (int s = 1; s < 32; s++) signal(s, SIG_DFL);
    signal(SIGPIPE, SIG_IGN);
    sigset_t none;
    sigemptyset(&none);
    sigprocmask(SIG_SETMASK, &none, NULL);
    /* Whoever reads from the browser's pipes waits for the end of all copies. */
    if (ends[1] != PORTER_FD) dup2(ends[1], PORTER_FD);
    int nothing = open("/dev/null", O_RDWR);
    for (int fd = 0; fd < 3; fd++) dup2(nothing, fd);
    if (syscall(__NR_close_range, PORTER_FD + 1, ~0u, 0) != 0)
      for (int fd = PORTER_FD + 1; fd < 4096; fd++) close(fd);
    _exit(serve_all(me));
  }
  close(ends[1]);
  if (porter < 0) {
    close(ends[0]);
    return -1;
  }
  line = ends[0];
  /* The porter opens this process's memory once, which many systems allow only to a parent or to a named process, and
   * to nobody once this process is hardened, so that waits. nt_wall_enter hears how it went. */
  prctl(PR_SET_PTRACER, porter);
  char go = 1;
  send_all(line, &go, 1);
  return 0;
}

static int send_all(int fd, const void *data, size_t len) {
  for (const char *p = data; len;) {
    ssize_t n = send(fd, p, len, MSG_NOSIGNAL);
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) return -1;
    p += n;
    len -= (size_t)n;
  }
  return 0;
}
static int take_all(int fd, void *data, size_t len) {
  for (char *p = data; len;) {
    ssize_t n = recv(fd, p, len, 0);
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) return -1;
    p += n;
    len -= (size_t)n;
  }
  return 0;
}

void nt_wall_wait(void) {
  char any;
  if (line < 0 || is_heard) return;
  is_heard = 1;
  take_all(line, &any, 1);
}

#define LOAD(field) BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, field))
#define RETURN(value) BPF_STMT(BPF_RET | BPF_K, value)
#define REFUSE(error) RETURN(SECCOMP_RET_ERRNO | (error))
/* The lower half of an argument. Both processors are little-endian. */
#define LOAD_ARGUMENT(i) LOAD(args[i])

typedef struct { struct sock_filter code[512]; unsigned short n; } filter;
static void put(filter *f, struct sock_filter one) {
  if (f->n < sizeof f->code / sizeof *f->code) f->code[f->n] = one;
  f->n++;
}
/* If the call is `number`, runs the `n` statements, which end with an answer. */
static void when(filter *f, int number, const struct sock_filter *then, unsigned char n) {
  put(f, (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (unsigned)number, 0, n));
  for (unsigned char i = 0; i < n; i++) put(f, then[i]);
}
static void answer(filter *f, int number, unsigned value) {
  struct sock_filter then[] = {RETURN(value)};
  when(f, number, then, 1);
}
/* Allows the call if argument `i`, masked, is one of the values. */
static void if_one_of(filter *f, int number, int i, unsigned mask, const unsigned *values, int n) {
  struct sock_filter then[64];
  int at = 0;
  then[at++] = (struct sock_filter)LOAD_ARGUMENT(i);
  then[at++] = (struct sock_filter)BPF_STMT(BPF_ALU | BPF_AND | BPF_K, mask);
  for (int k = 0; k < n; k++) then[at++] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, values[k], (unsigned char)(n - k), 0);
  then[at++] = (struct sock_filter)REFUSE(EPERM);
  then[at++] = (struct sock_filter)RETURN(SECCOMP_RET_ALLOW);
  when(f, number, then, (unsigned char)at);
}
#define IF_ONE_OF(f, number, i, mask, ...) \
  do { \
    const unsigned values[] = {__VA_ARGS__}; \
    if_one_of(f, number, i, mask, values, sizeof values / sizeof *values); \
  } while (0)

/* Calls that need nothing but what the process has already. */
static const int kPlain[] = {
  /* Files that are open, and asking about names, which macOS's rules allow too. */
  __NR_read, __NR_write, __NR_readv, __NR_writev, __NR_pread64, __NR_pwrite64, __NR_preadv, __NR_pwritev, __NR_close, __NR_lseek,
  __NR_fstat, __NR_newfstatat, __NR_statx, __NR_faccessat, __NR_faccessat2, __NR_readlinkat, __NR_getdents64, __NR_fsync, __NR_fdatasync,
  __NR_ftruncate, __NR_fallocate, __NR_flock, __NR_fadvise64, __NR_fstatfs, __NR_statfs, __NR_dup, __NR_dup3, __NR_pipe2, __NR_copy_file_range,
  __NR_sendfile, __NR_splice, __NR_memfd_create, __NR_getcwd, __NR_umask, __NR_close_range,
  /* Memory. */
  __NR_mmap, __NR_munmap, __NR_mprotect, __NR_mremap, __NR_madvise, __NR_brk, __NR_msync, __NR_mincore, __NR_mlock, __NR_munlock,
  __NR_pkey_alloc, __NR_pkey_free, __NR_pkey_mprotect, __NR_membarrier, __NR_get_mempolicy,
  /* Threads and time. */
  __NR_futex, __NR_futex_waitv, __NR_set_robust_list, __NR_get_robust_list, __NR_rseq, __NR_set_tid_address, __NR_exit, __NR_exit_group,
  __NR_sched_yield, __NR_sched_getaffinity, __NR_sched_getparam, __NR_sched_getscheduler, __NR_sched_get_priority_max, __NR_sched_get_priority_min,
  __NR_getpid, __NR_getppid, __NR_gettid, __NR_getuid, __NR_geteuid, __NR_getgid, __NR_getegid, __NR_getresuid, __NR_getresgid, __NR_getgroups,
  __NR_nanosleep, __NR_clock_nanosleep, __NR_clock_gettime, __NR_clock_getres, __NR_gettimeofday, __NR_times, __NR_getitimer,
  __NR_timer_create, __NR_timer_settime, __NR_timer_gettime, __NR_timer_delete, __NR_timerfd_create, __NR_timerfd_settime, __NR_timerfd_gettime,
  __NR_getrusage, __NR_sysinfo, __NR_uname, __NR_getrandom, __NR_getcpu, __NR_restart_syscall,
  /* Signals to itself. */
  __NR_rt_sigaction, __NR_rt_sigprocmask, __NR_rt_sigreturn, __NR_rt_sigpending, __NR_rt_sigtimedwait, __NR_rt_sigsuspend, __NR_sigaltstack,
  __NR_signalfd4,
  /* Waiting, and sockets that are open. */
  __NR_epoll_create1, __NR_epoll_ctl, __NR_epoll_pwait, __NR_epoll_pwait2, __NR_ppoll, __NR_pselect6, __NR_eventfd2, __NR_recvfrom, __NR_recvmsg, __NR_recvmmsg,
  __NR_sendto, __NR_sendmsg, __NR_sendmmsg, __NR_shutdown, __NR_getsockname, __NR_getpeername, __NR_getsockopt, __NR_setsockopt,
  __NR_accept, __NR_accept4, __NR_wait4, __NR_waitid,
#ifdef __x86_64__
  __NR_stat, __NR_lstat, __NR_access, __NR_readlink, __NR_dup2, __NR_pipe, __NR_poll, __NR_select, __NR_epoll_create, __NR_epoll_wait, __NR_eventfd,
  __NR_arch_prctl, __NR_time, __NR_alarm, __NR_pause, __NR_getpgrp,
#endif
};
/* Calls with a name in them, for the porter. */
static const int kNamed[] = {
  __NR_openat, __NR_unlinkat, __NR_mkdirat, __NR_renameat2, __NR_fchmodat,
#ifdef __NR_renameat
  __NR_renameat,
#endif
#ifdef __x86_64__
  __NR_open, __NR_creat, __NR_unlink, __NR_rmdir, __NR_mkdir, __NR_rename, __NR_chmod,
#endif
};
/* The C library tries these first and then does without. */
static const int kMissing[] = {__NR_clone3, __NR_openat2};

static void write_filter(filter *f, int connects, int listens) {
  put(f, (struct sock_filter)LOAD(arch));
  put(f, (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, WALL_ARCH, 1, 0));
  put(f, (struct sock_filter)RETURN(SECCOMP_RET_KILL_PROCESS));
  put(f, (struct sock_filter)LOAD(nr));
#ifdef __x86_64__
  /* The other numbering of the same calls. */
  put(f, (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JGE | BPF_K, 0x40000000, 0, 1));
  put(f, (struct sock_filter)REFUSE(ENOSYS));
#endif
  for (size_t i = 0; i < sizeof kPlain / sizeof *kPlain; i++) answer(f, kPlain[i], SECCOMP_RET_ALLOW);
  for (size_t i = 0; i < sizeof kNamed / sizeof *kNamed; i++) answer(f, kNamed[i], SECCOMP_RET_USER_NOTIF);
  for (size_t i = 0; i < sizeof kMissing / sizeof *kMissing; i++) answer(f, kMissing[i], SECCOMP_RET_ERRNO | ENOSYS);
  /* Threads, and no processes. */
  IF_ONE_OF(f, __NR_clone, 0, CLONE_THREAD | CLONE_NEWUSER | CLONE_NEWNS | CLONE_NEWPID | CLONE_NEWNET, CLONE_THREAD);
  unsigned me = (unsigned)getpid();
  IF_ONE_OF(f, __NR_kill, 0, ~0u, me);
  IF_ONE_OF(f, __NR_tgkill, 0, ~0u, me);
  IF_ONE_OF(f, __NR_prlimit64, 0, ~0u, 0, me);
  /* A thread's own way to wait for a core, 0 for the usual one and 3 for SCHED_BATCH. Nothing that others would wait for. */
  const struct sock_filter how[] = {
    LOAD_ARGUMENT(0),
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 0, 0, 3),
    LOAD_ARGUMENT(1),
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 0, 2, 0),
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 3, 1, 0),
    REFUSE(EPERM),
    RETURN(SECCOMP_RET_ALLOW),
  };
  when(f, __NR_sched_setscheduler, how, sizeof how / sizeof *how);
  /* No F_SETOWN, which sends signals to others. */
  IF_ONE_OF(f, __NR_fcntl, 1, ~0u, F_DUPFD, F_DUPFD_CLOEXEC, F_GETFD, F_SETFD, F_GETFL, F_SETFL, F_GETLK, F_SETLK, F_SETLKW, F_OFD_GETLK, F_OFD_SETLK, F_OFD_SETLKW,
    F_ADD_SEALS, F_GET_SEALS);
  /* No TIOCSTI, which types into the person's terminal. */
  IF_ONE_OF(f, __NR_ioctl, 1, ~0u, FIONREAD, FIONBIO, FIOCLEX, TCGETS, TIOCGWINSZ);
  IF_ONE_OF(f, __NR_prctl, 0, ~0u, PR_SET_NAME, PR_GET_NAME, PR_SET_VMA, PR_GET_DUMPABLE, PR_CAPBSET_READ, PR_GET_NO_NEW_PRIVS, PR_GET_SECCOMP);
  /* No AF_UNIX: Docker, D-Bus and the like would start programs for whoever asks. A pair is closed in itself, unless it
   * is of datagrams, which can go elsewhere. */
  if (connects) {
    /* No raw sockets, which root has in a container. The C library asks AF_NETLINK for this machine's addresses. */
    const struct sock_filter then[] = {
      LOAD_ARGUMENT(0),
      BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AF_NETLINK, 6, 0),
      BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AF_INET, 1, 0),
      BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AF_INET6, 0, 6),
      LOAD_ARGUMENT(1),
      BPF_STMT(BPF_ALU | BPF_AND | BPF_K, ~(unsigned)(SOCK_CLOEXEC | SOCK_NONBLOCK)),
      BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SOCK_STREAM, 4, 0),
      BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SOCK_DGRAM, 3, 2),
      LOAD_ARGUMENT(2),
      BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 0 /* NETLINK_ROUTE */, 1, 0),
      REFUSE(EPERM),
      RETURN(SECCOMP_RET_ALLOW),
    };
    when(f, __NR_socket, then, sizeof then / sizeof *then);
    answer(f, __NR_connect, SECCOMP_RET_ALLOW);
  }
  IF_ONE_OF(f, __NR_socketpair, 1, ~(unsigned)(SOCK_CLOEXEC | SOCK_NONBLOCK), SOCK_STREAM, SOCK_SEQPACKET);
  if (listens) {
    answer(f, __NR_bind, SECCOMP_RET_ALLOW);
    answer(f, __NR_listen, SECCOMP_RET_ALLOW);
  }
  put(f, (struct sock_filter)REFUSE(EPERM));
}

static int has_rule(const char *rules, size_t len, char kind) {
  for (size_t i = 0; i < len; i++)
    if (rules[i] == kind && (i == 0 || rules[i - 1] == '\n') && (i + 1 == len || rules[i + 1] == '\n' || rules[i + 1] == ' ')) return 1;
  return 0;
}

int nt_wall_enter(const char *rules, size_t len, const char **why) {
  *why = "the helper process doesn't start";
  if (line < 0 && nt_wall_start() != 0) return -1;
  nt_wall_wait();
  uint64_t size = len;
  char ready = 0;
  int bad = send_all(line, &size, sizeof size) != 0 || send_all(line, rules, len) != 0 || take_all(line, &ready, 1) != 0 || ready != 1;
  prctl(PR_SET_PTRACER, 0);
  if (bad) {
    *why = ready == 2 ? "this system doesn't let one process read another's memory" : ready == 3 ? "a rule can't be read" : *why;
    goto failed;
  }
  filter *f = calloc(1, sizeof *f);
  if (!f) goto failed;
  write_filter(f, has_rule(rules, len, 'N'), has_rule(rules, len, 'L'));
  struct sock_fprog program = {.len = f->n, .filter = f->code};
  *why = "the system refuses the filter";
  long listener = -1;
  if (f->n <= sizeof f->code / sizeof *f->code && prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) == 0)
    listener = syscall(__NR_seccomp, SECCOMP_SET_MODE_FILTER, SECCOMP_FILTER_FLAG_NEW_LISTENER | SECCOMP_FILTER_FLAG_TSYNC | SECCOMP_FILTER_FLAG_TSYNC_ESRCH, &program);
  free(f);
  if (listener < 0) goto failed;
  entered = 1;
  /* From here nothing may open a file until the porter has this. */
  char byte = 1;
  struct iovec part = {&byte, 1};
  union { struct cmsghdr head; char room[CMSG_SPACE(sizeof(int))]; } more = {0};
  struct msghdr m = {.msg_iov = &part, .msg_iovlen = 1, .msg_control = more.room, .msg_controllen = sizeof more.room};
  struct cmsghdr *c = CMSG_FIRSTHDR(&m);
  c->cmsg_level = SOL_SOCKET;
  c->cmsg_type = SCM_RIGHTS;
  c->cmsg_len = CMSG_LEN(sizeof(int));
  int fd = (int)listener;
  memcpy(CMSG_DATA(c), &fd, sizeof fd);
  bad = sendmsg(line, &m, MSG_NOSIGNAL) != 1;
  close(fd);
  bad = bad || take_all(line, &ready, 1) != 0;
  close(line);
  line = -1;
  if (bad) *why = "the helper process ended";
  return bad ? -1 : 0;
failed:
  close(line);
  line = -1;
  return -1;
}

/* ---- The porter. It runs none of the page's code and reads nothing of it but paths. */

typedef struct { char kind; const char *path; size_t len; } rule;
static rule all_rules[MOST_RULES];
static int rules_n;
static pid_t client;
static int client_memory = -1;
static char client_folder[PATH_ROOM];
/* The folders that this has handed out, by the client's number for them. A number that is stale, because the client closed
 * it, only leads to another real path, which the rules judge as any other. */
static struct { int fd; char *path; } folders[MOST_FOLDERS];

static int is_within(const char *path, const rule *r) {
  if (r->len == 1) return 1;
  return !strncmp(path, r->path, r->len) && (path[r->len] == 0 || path[r->len] == '/');
}
static int is_in(const char *path, char kind) {
  for (int i = 0; i < rules_n; i++)
    if (all_rules[i].kind == kind && is_within(path, &all_rules[i])) return 1;
  return 0;
}
static int is_closed(const char *path) { return is_in(path, 'X'); }

static int ends_with(const char *name, size_t len, const char *end) {
  size_t n = strlen(end);
  return len > n && !strncmp(name + len - n, end, n);
}
/* The length without `.blood-tmp-1-2`, which a file has until it is whole. */
static size_t without_tail(const char *name) {
  size_t len = strlen(name), at = len;
  static const char kTail[] = ".blood-tmp-";
  const char *tail = NULL;
  for (const char *p = name; (p = strstr(p, kTail)); p++) tail = p;
  if (!tail) return len;
  const char *p = tail + sizeof kTail - 1;
  size_t a = strspn(p, "0123456789");
  if (!a || p[a] != '-') return len;
  size_t b = strspn(p + a + 1, "0123456789");
  if (!b || p[a + 1 + b]) return len;
  at = (size_t)(tail - name);
  return at;
}
static int is_picture(const char *name) {
  size_t n = without_tail(name);
  return ends_with(name, n, ".png") || ends_with(name, n, ".jpg") || ends_with(name, n, ".jpeg") || ends_with(name, n, ".mp4");
}
static int is_report(const char *name) {
  size_t n = without_tail(name);
  return ends_with(name, n, ".png") || ends_with(name, n, ".json") || (n == 9 && !strncmp(name, "report.md", 9)) || (n == 10 && !strncmp(name, ".report.md", 10));
}
/* A random UUID, alone or with `.crdownload`. */
static int is_download(const char *path, const char *name) {
  static const char kShape[] = "xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx";
  for (size_t i = 0; i < sizeof kShape - 1; i++)
    if (kShape[i] == 'x' ? !name[i] || !strchr("0123456789abcdef", name[i]) : name[i] != '-') return 0;
  const char *rest = name + sizeof kShape - 1;
  if (*rest && strcmp(rest, ".crdownload")) return 0;
  /* Tools run whatever is in a folder like cron.d. */
  if (name - path >= 3 && !strncmp(name - 3, ".d/", 3)) return 0;
  return !strstr(path, "/.git/");
}
static int is_data(const char *name) {
  static const char *const ends[] = {".csv", ".tsv", ".pdf", ".xlsx", ".docx", ".pptx", ".ics", ".gif", ".webp"};
  for (size_t i = 0; i < sizeof ends / sizeof *ends; i++)
    if (ends_with(name, strlen(name), ends[i])) return 1;
  return 0;
}

enum { NO = 0, ONLY_NEW = 1, YES = 2 };
/* Whether the file at a real path may be written, made or removed. */
static int may_write(const char *path) {
  if (is_closed(path)) return NO;
  if (is_in(path, 'W')) return YES;
  const char *name = strrchr(path, '/') + 1;
  int pictures = is_in(path, 'P');
  if (pictures && is_picture(name)) return YES;
  if (is_in(path, 'O') && is_report(name)) return YES;
  if ((pictures || is_in(path, 'D')) && is_download(path, name)) return YES;
  return pictures && is_data(name) ? ONLY_NEW : NO;
}
static int may_make_folder(const char *path) {
  if (is_closed(path)) return 0;
  if (is_in(path, 'W') || is_in(path, 'P') || is_in(path, 'O')) return 1;
  size_t n = strlen(path);
  return is_in(path, 'D') && !strstr(path, "/.git/") && !(n > 5 && !strcmp(path + n - 5, "/.git"));
}

/* What programs ask about themselves and the machine. */
static int may_read_system(const char *path) {
  char own[64];
  int n = snprintf(own, sizeof own, "/proc/%d/", (int)client);
  if (!strncmp(path, own, (size_t)n)) {
    static const char *const files[] = {"maps", "smaps_rollup", "statm", "stat", "status", "cgroup", "mountinfo"};
    const char *rest = path + n;
    if (!strncmp(rest, "task/", 5) && (rest = strchr(rest + 5, '/'))) rest++;
    for (size_t i = 0; rest && i < sizeof files / sizeof *files; i++)
      if (!strcmp(rest, files[i])) return 1;
    return 0;
  }
  static const char *const files[] = {
    "/proc/meminfo", "/proc/cpuinfo", "/proc/stat", "/proc/filesystems", "/proc/sys/vm/overcommit_memory", "/proc/sys/vm/max_map_count",
    "/proc/sys/kernel/random/boot_id", "/proc/pressure/cpu", "/proc/pressure/memory", "/dev/null", "/dev/zero", "/dev/random", "/dev/urandom", "/etc/hosts", "/etc/host.conf", "/etc/resolv.conf",
    "/etc/nsswitch.conf", "/etc/gai.conf", "/etc/services", "/etc/protocols", "/etc/passwd", "/etc/group", "/etc/localtime", "/etc/timezone", "/etc/ld.so.cache",
    "/etc/ld.so.conf", "/etc/os-release", "/etc/mime.types", "/etc/machine-id",
  };
  for (size_t i = 0; i < sizeof files / sizeof *files; i++)
    if (!strcmp(path, files[i])) return 1;
  static const rule trees[] = {
#define TREE(path) {'R', path, sizeof path - 1}
    TREE("/usr/lib"), TREE("/usr/lib32"), TREE("/usr/lib64"), TREE("/usr/libexec"), TREE("/usr/share"), TREE("/usr/local/lib"), TREE("/usr/local/share"), TREE("/lib"), TREE("/lib64"),
    TREE("/etc/fonts"), TREE("/etc/ssl"), TREE("/etc/pki"), TREE("/etc/ca-certificates"), TREE("/etc/crypto-policies"), TREE("/run/systemd/resolve"),
    TREE("/var/cache/fontconfig"), TREE("/var/lib/ca-certificates"), TREE("/sys/devices/system/cpu"), TREE("/sys/devices/system/node"), TREE("/sys/fs/cgroup"),
    /* Where NixOS and Guix keep libraries, fonts and certificates. */
    TREE("/nix/store"), TREE("/gnu/store"),
  };
  for (size_t i = 0; i < sizeof trees / sizeof *trees; i++)
    if (is_within(path, &trees[i])) return 1;
  return 0;
}
/* In a container this often runs as root, so of the system only what everyone may read, and no keys of servers. */
static int may_read(const char *path, mode_t mode) {
  if (is_closed(path)) return 0;
  int is_public = mode & S_IROTH && !(!strncmp(path, "/etc/", 5) && strstr(path, "/private"));
  return (is_public && may_read_system(path)) || is_in(path, 'R') || is_in(path, 'W') || is_in(path, 'P') || (is_in(path, 'O') && may_write(path) == YES);
}

/* Copies a string of the client. Returns an error number. */
static int copy_path(uint64_t from, char *out) {
  size_t have = 0;
  while (have < PATH_ROOM) {
    /* Never over the end of a page, since the next may not be there. */
    size_t want = 4096 - (from + have) % 4096;
    if (want > PATH_ROOM - have) want = PATH_ROOM - have;
    ssize_t n = pread(client_memory, out + have, want, (off_t)(from + have));
    if (n <= 0) return EFAULT;
    if (memchr(out + have, 0, (size_t)n)) return *out ? 0 : ENOENT;
    have += (size_t)n;
  }
  return ENAMETOOLONG;
}

/* An absolute path for what the client named, with its own /proc/self. It can still go through links. */
static int absolute(int at, uint64_t from, char *out) {
  char given[PATH_ROOM];
  int bad = copy_path(from, given);
  if (bad) return bad;
  const char *base = "";
  char other[64];
  const char *rest = given;
  if (*given != '/') {
    base = NULL;
    if (at == AT_FDCWD) base = client_folder;
    for (int i = 0; !base && i < MOST_FOLDERS; i++)
      if (folders[i].path && folders[i].fd == at) base = folders[i].path;
    if (!base) return EACCES;
  } else if (!strncmp(given, "/proc/self/", 11)) {
    snprintf(other, sizeof other, "/proc/%d/", (int)client);
    base = other;
    rest = given + 11;
  } else if (!strncmp(given, "/proc/thread-self/", 18)) {
    snprintf(other, sizeof other, "/proc/%d/", (int)client);
    base = other;
    rest = given + 18;
  }
  int n = snprintf(out, PATH_ROOM, "%s%s%s", base, *given == '/' ? "" : "/", rest);
  return n < 0 || n >= PATH_ROOM ? ENAMETOOLONG : 0;
}

/* Where an open file or folder really is. */
static int real_path(int fd, char *out) {
  char name[64];
  snprintf(name, sizeof name, "/proc/self/fd/%d", fd);
  ssize_t n = readlink(name, out, PATH_ROOM - 1);
  if (n <= 0 || n >= PATH_ROOM - 1 || *out != '/') return EACCES;
  out[n] = 0;
  /* The kernel says so of a file that was removed. */
  return ends_with(out, (size_t)n, " (deleted)") ? ENOENT : 0;
}

/* Opens the folder that `path` is in, and gives the path as it really is, though the last part may not exist or be a link. */
static int open_above(const char *path, char *real, const char **name) {
  char above[PATH_ROOM];
  size_t n = strlen(path);
  while (n > 1 && path[n - 1] == '/') n--;
  memcpy(above, path, n);
  above[n] = 0;
  char *slash = strrchr(above, '/');
  if (!slash || !slash[1] || !strcmp(slash + 1, ".") || !strcmp(slash + 1, "..")) return -EACCES;
  char last[256];
  if (strlen(slash + 1) >= sizeof last) return -ENAMETOOLONG;
  strcpy(last, slash + 1);
  slash[slash == above] = 0;
  int fd = open(above, O_PATH | O_DIRECTORY | O_CLOEXEC);
  if (fd < 0) return -errno;
  int bad = real_path(fd, real);
  size_t have = strlen(real);
  if (!bad && have + strlen(last) + 2 > PATH_ROOM) bad = ENAMETOOLONG;
  if (bad) {
    close(fd);
    return -bad;
  }
  if (have > 1) real[have++] = '/';
  strcpy(real + have, last);
  *name = real + have;
  return fd;
}

static int error_or(int fd) { return fd < 0 ? -errno : fd; }

/* Does what open(2) does, for a file that the rules allow. Returns a descriptor or an error below 0. */
static int open_for(const char *path, uint64_t flags, unsigned mode, char *real) {
  int writes = (flags & O_ACCMODE) != O_RDONLY || flags & (O_CREAT | O_TRUNC);
  if ((flags & O_TMPFILE) == O_TMPFILE) return -EOPNOTSUPP;
  if (flags & O_PATH) flags = O_PATH | (flags & (O_DIRECTORY | O_NOFOLLOW));
  int keep = (int)(flags & (O_ACCMODE | O_APPEND | O_NONBLOCK | O_DIRECTORY | O_PATH | O_SYNC | O_DSYNC | O_TRUNC)) | O_CLOEXEC | O_NOCTTY;
  /* First without opening it, which would already wait on a pipe or do things to a device. */
  int found = open(path, O_PATH | O_CLOEXEC | (int)(flags & O_NOFOLLOW));
  if (found >= 0) {
    struct stat s;
    int bad = real_path(found, real);
    if (!bad && fstat(found, &s) != 0) bad = errno;
    if (!bad && S_ISLNK(s.st_mode)) bad = ELOOP;
    if (!bad && (flags & (O_CREAT | O_EXCL)) == (O_CREAT | O_EXCL)) bad = EEXIST;
    int is_null = !bad && !strcmp(real, "/dev/null");
    if (!bad && !S_ISREG(s.st_mode) && !S_ISDIR(s.st_mode) && !(S_ISCHR(s.st_mode) && !strncmp(real, "/dev/", 5))) bad = EACCES;
    if (!bad && !is_null && !(writes ? may_write(real) == YES : may_read(real, s.st_mode))) bad = EACCES;
    /* A second name for a file outside. */
    if (!bad && writes && !is_null && s.st_nlink != 1 && !S_ISDIR(s.st_mode)) bad = EACCES;
    int fd = -bad;
    if (!bad && flags & O_PATH) return found;
    if (!bad) {
      char name[64];
      snprintf(name, sizeof name, "/proc/self/fd/%d", found);
      fd = error_or(open(name, keep));
    }
    close(found);
    return fd;
  }
  if (errno != ENOENT || !(flags & O_CREAT)) return -errno;
  const char *name;
  int above = open_above(path, real, &name);
  if (above < 0) return above;
  int fd = may_write(real) == NO ? -EACCES : error_or(openat(above, name, keep | O_CREAT | O_EXCL | O_NOFOLLOW, mode & 0666));
  close(above);
  return fd;
}

static int is_plain_file(int above, const char *name) {
  struct stat s;
  return fstatat(above, name, &s, AT_SYMLINK_NOFOLLOW) == 0 && S_ISREG(s.st_mode);
}

static int remove_for(const char *path, int is_folder) {
  char real[PATH_ROOM];
  const char *name;
  int above = open_above(path, real, &name);
  if (above < 0) return above;
  int bad = 0;
  if (is_folder ? !is_in(real, 'W') || is_closed(real) : may_write(real) != YES) bad = faccessat(above, name, F_OK, AT_SYMLINK_NOFOLLOW) ? errno : EACCES;
  else if (unlinkat(above, name, is_folder ? AT_REMOVEDIR : 0) != 0) bad = errno;
  close(above);
  return -bad;
}
static int make_folder_for(const char *path, unsigned mode) {
  char real[PATH_ROOM];
  const char *name;
  int above = open_above(path, real, &name);
  if (above < 0) return above;
  /* Whoever makes all folders of a path counts on this answer for those that are there. */
  int bad = faccessat(above, name, F_OK, AT_SYMLINK_NOFOLLOW) == 0 ? EEXIST : !may_make_folder(real) ? EACCES : mkdirat(above, name, mode & 0777) ? errno : 0;
  close(above);
  return -bad;
}
static int rename_for(const char *from, const char *to, unsigned flags) {
  char real_from[PATH_ROOM], real_to[PATH_ROOM];
  const char *name_from, *name_to;
  if (flags & ~(unsigned)RENAME_NOREPLACE) return -EINVAL;
  int a = open_above(from, real_from, &name_from);
  if (a < 0) return a;
  int b = open_above(to, real_to, &name_to);
  if (b < 0) {
    close(a);
    return b;
  }
  int bad = 0, may = may_write(real_to);
  if (may_write(real_from) != YES || may == NO || !is_plain_file(a, name_from)) bad = EACCES;
  else if (syscall(__NR_renameat2, a, name_from, b, name_to, may == ONLY_NEW ? RENAME_NOREPLACE : flags) != 0) bad = errno;
  close(a);
  close(b);
  return -bad;
}
static int change_mode_for(const char *path, unsigned mode) {
  char real[PATH_ROOM];
  int fd = open(path, O_PATH | O_NOFOLLOW | O_CLOEXEC);
  if (fd < 0) return -errno;
  struct stat s;
  int bad = real_path(fd, real);
  if (!bad && (fstat(fd, &s) != 0 || !S_ISREG(s.st_mode) || s.st_nlink != 1 || may_write(real) != YES)) bad = EACCES;
  if (!bad) {
    char name[64];
    snprintf(name, sizeof name, "/proc/self/fd/%d", fd);
    if (chmod(name, mode & 0666) != 0) bad = errno;
  }
  close(fd);
  return -bad;
}

static void remember(int fd, const char *path) {
  int empty = -1;
  for (int i = 0; i < MOST_FOLDERS; i++) {
    if (folders[i].path && folders[i].fd == fd) {
      free(folders[i].path);
      folders[i].path = NULL;
    }
    if (!folders[i].path && empty < 0) empty = i;
  }
  if (empty < 0 || !path) return;
  folders[empty].fd = fd;
  folders[empty].path = strdup(path);
}

static void serve(int listener, struct seccomp_notif *q, struct seccomp_notif_resp *r) {
  const __u64 *a = q->data.args;
  char one[PATH_ROOM], two[PATH_ROOM], real[PATH_ROOM];
  int result = -EPERM, opens = 0, at = AT_FDCWD;
  uint64_t name = a[0], flags = 0, mode = 0;
  switch (q->data.nr) {
#ifdef __x86_64__
    case __NR_open: flags = a[1], mode = a[2], opens = 1; break;
    case __NR_creat: flags = O_CREAT | O_WRONLY | O_TRUNC, mode = a[1], opens = 1; break;
    case __NR_mkdir: mode = a[1]; break;
    case __NR_chmod: mode = a[1]; break;
    case __NR_unlink: case __NR_rmdir: case __NR_rename: break;
#endif
    default: at = (int)a[0], name = a[1], flags = a[2], mode = a[3], opens = q->data.nr == __NR_openat;
  }
  int bad = absolute(at, name, one);
  if (bad) result = -bad;
  else if (opens) result = open_for(one, flags, (unsigned)mode, real);
  else switch (q->data.nr) {
#ifdef __x86_64__
    case __NR_unlink: result = remove_for(one, 0); break;
    case __NR_rmdir: result = remove_for(one, 1); break;
    case __NR_mkdir: result = make_folder_for(one, (unsigned)mode); break;
    case __NR_chmod: result = change_mode_for(one, (unsigned)mode); break;
    case __NR_rename: result = (bad = absolute(AT_FDCWD, a[1], two)) ? -bad : rename_for(one, two, 0); break;
#endif
    case __NR_unlinkat: result = remove_for(one, (a[2] & AT_REMOVEDIR) != 0); break;
    case __NR_mkdirat: result = make_folder_for(one, (unsigned)a[2]); break;
    case __NR_fchmodat: result = change_mode_for(one, (unsigned)a[2]); break;
#ifdef __NR_renameat
    case __NR_renameat: result = (bad = absolute((int)a[2], a[3], two)) ? -bad : rename_for(one, two, 0); break;
#endif
    case __NR_renameat2: result = (bad = absolute((int)a[2], a[3], two)) ? -bad : rename_for(one, two, (unsigned)a[4]); break;
    default: break;
  }
  r->id = q->id;
  r->flags = 0;
  r->val = 0;
  r->error = result < 0 ? result : 0;
  if (opens && result >= 0) {
    struct seccomp_notif_addfd add = {.id = q->id, .srcfd = (unsigned)result, .newfd_flags = (unsigned)(flags & O_CLOEXEC)};
    int given = ioctl(listener, SECCOMP_IOCTL_NOTIF_ADDFD, &add);
    struct stat s;
    int is_folder = given >= 0 && fstat(result, &s) == 0 && S_ISDIR(s.st_mode);
    int why = errno;
    close(result);
    if (given >= 0) {
      remember(given, is_folder ? real : NULL);
      r->val = given;
    } else r->error = -why;
  }
  /* Fails when the thread is gone. Nothing is left to do then. */
  ioctl(listener, SECCOMP_IOCTL_NOTIF_SEND, r);
}

static int take_descriptor(int fd) {
  char byte;
  struct iovec part = {&byte, 1};
  union { struct cmsghdr head; char room[CMSG_SPACE(sizeof(int))]; } more = {0};
  struct msghdr m = {.msg_iov = &part, .msg_iovlen = 1, .msg_control = more.room, .msg_controllen = sizeof more.room};
  if (recvmsg(fd, &m, MSG_CMSG_CLOEXEC) != 1) return -1;
  struct cmsghdr *c = CMSG_FIRSTHDR(&m);
  if (!c || c->cmsg_level != SOL_SOCKET || c->cmsg_type != SCM_RIGHTS || c->cmsg_len != CMSG_LEN(sizeof(int))) return -1;
  int got;
  memcpy(&got, CMSG_DATA(c), sizeof got);
  return got;
}

/* Reads "K /path" lines in place. */
static int read_rules(char *text) {
  for (char *next, *at = text; *at; at = next) {
    next = strchr(at, '\n');
    if (next) *next++ = 0;
    else next = at + strlen(at);
    if (!strcmp(at, "M") || !strcmp(at, "N") || !strcmp(at, "L")) continue;
    if (rules_n == MOST_RULES || !strchr("RWPDOX", *at) || at[1] != ' ' || at[2] != '/') return -1;
    all_rules[rules_n++] = (rule){*at, at + 2, strlen(at + 2)};
  }
  return 0;
}

static int serve_all(pid_t browser) {
  uint64_t size;
  char ready = 1, go;
  prctl(PR_SET_NAME, "nosferatab-file");
  prctl(PR_SET_DUMPABLE, 0);
  client = browser;
  if (take_all(PORTER_FD, &go, 1) != 0) return 0;
  char name[64];
  snprintf(name, sizeof name, "/proc/%d/mem", (int)client);
  client_memory = open(name, O_RDONLY | O_CLOEXEC);
  snprintf(name, sizeof name, "/proc/%d/cwd", (int)client);
  ssize_t n = readlink(name, client_folder, sizeof client_folder - 1);
  if (client_memory < 0 || n <= 0) ready = 2;
  else client_folder[n] = 0;
  if (send_all(PORTER_FD, &go, 1) != 0 || chdir("/") != 0) return 1;
  if (take_all(PORTER_FD, &size, sizeof size) != 0) return 0;
  if (size > 1 << 20) return 1;
  char *text = calloc(1, size + 1);
  if (!text || take_all(PORTER_FD, text, size) != 0) return 1;
  if (ready == 1 && read_rules(text) != 0) ready = 3;
  if (send_all(PORTER_FD, &ready, 1) != 0 || ready != 1) return 1;
  int listener = take_descriptor(PORTER_FD);
  if (listener < 0) return 1;
  /* It needs no rights that the user has given to files, and starts nothing. */
  prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0);
  send_all(PORTER_FD, &ready, 1);
  close(PORTER_FD);
  struct seccomp_notif_sizes sizes;
  if (syscall(__NR_seccomp, SECCOMP_GET_NOTIF_SIZES, 0, &sizes) != 0) return 1;
  /* A newer kernel can write more than this was compiled for. */
  /* Hands the processor straight to the porter and back, from Linux 6.6 on. */
#ifndef SECCOMP_IOCTL_NOTIF_SET_FLAGS
#define SECCOMP_IOCTL_NOTIF_SET_FLAGS SECCOMP_IOW(4, __u64)
#define SECCOMP_USER_NOTIF_FD_SYNC_WAKE_UP (1UL << 0)
#endif
  ioctl(listener, SECCOMP_IOCTL_NOTIF_SET_FLAGS, SECCOMP_USER_NOTIF_FD_SYNC_WAKE_UP);
  size_t in = sizes.seccomp_notif > sizeof(struct seccomp_notif) ? sizes.seccomp_notif : sizeof(struct seccomp_notif);
  size_t out = sizes.seccomp_notif_resp > sizeof(struct seccomp_notif_resp) ? sizes.seccomp_notif_resp : sizeof(struct seccomp_notif_resp);
  struct seccomp_notif *q = malloc(in);
  struct seccomp_notif_resp *r = calloc(1, out);
  if (!q || !r) return 1;
  for (;;) {
    struct pollfd p = {.fd = listener, .events = POLLIN};
    if (poll(&p, 1, -1) < 0 && errno != EINTR) return 1;
    if (p.revents & POLLIN) {
      memset(q, 0, in);
      if (ioctl(listener, SECCOMP_IOCTL_NOTIF_RECV, q) == 0) serve(listener, q, r);
      else if (errno != EINTR && errno != ENOENT) return 1;
    } else if (p.revents & (POLLHUP | POLLERR)) return 0; /* The browser is gone. */
  }
}
#endif
