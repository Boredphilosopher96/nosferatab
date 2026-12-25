// Runs one command and measures it, printing a JSON object on stdout.
//
//   procmeter [--ready TEXT] [--file PATH] [--memory] [--timeout MS] -- COMMAND [ARG...]
//
// --ready   records when TEXT first appears in the command's output, then stops the command
// --file    records when PATH holds a complete PNG
// --memory  samples memory of the whole process tree and reports the peak. Sampling costs CPU
//           time, so don't take timings from the same run.
//
// Memory is phys_footprint on macOS (what Activity Monitor shows) and PSS on Linux. Both avoid
// counting pages shared between a browser's processes more than once.
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#ifdef __APPLE__
#include <libproc.h>
#include <sys/resource.h>
#else
#include <dirent.h>
#endif

#define MAX_PROCS 1024

static double now_ms(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

static int complete_png(const char *path) {
  static const unsigned char tail[8] = {'I', 'E', 'N', 'D', 0xAE, 0x42, 0x60, 0x82};
  unsigned char buf[8];
  int fd = open(path, O_RDONLY);
  if (fd < 0) return 0;
  struct stat st;
  int ok = fstat(fd, &st) == 0 && st.st_size > 32 && pread(fd, buf, 8, st.st_size - 8) == 8 && !memcmp(buf, tail, 8);
  close(fd);
  return ok;
}

#ifdef __APPLE__

static int process_tree(pid_t root, pid_t *out) {
  int n = 0;
  out[n++] = root;
  for (int i = 0; i < n; i++) {
    int got = proc_listchildpids(out[i], out + n, (int)((MAX_PROCS - n) * sizeof(pid_t)));
    if (got > 0) n += got;
    if (n > MAX_PROCS) n = MAX_PROCS;
  }
  return n;
}

// Returns 0 when the process is gone or the system refuses to say. `*refused` tells the two apart.
static uint64_t memory_of(pid_t pid, uint64_t *lifetime_peak, int *refused) {
  struct rusage_info_v4 info;
  *lifetime_peak = 0;
  if (proc_pid_rusage(pid, RUSAGE_INFO_V4, (rusage_info_t *)&info) != 0) {
    *refused = errno == EPERM;
    return 0;
  }
  *lifetime_peak = info.ri_lifetime_max_phys_footprint;
  return info.ri_phys_footprint;
}

#else

static int process_tree(pid_t root, pid_t *out) {
  static struct { pid_t pid, parent; } all[32768];
  int count = 0, n = 0;
  DIR *dir = opendir("/proc");
  if (!dir) return 0;
  for (struct dirent *e; (e = readdir(dir)) && count < 32768;) {
    if (e->d_name[0] < '0' || e->d_name[0] > '9') continue;
    char path[300], line[512];
    snprintf(path, sizeof path, "/proc/%s/stat", e->d_name);
    FILE *f = fopen(path, "r");
    if (!f) continue;
    char *close_paren = fgets(line, sizeof line, f) ? strrchr(line, ')') : NULL;
    fclose(f);
    int parent;
    if (!close_paren || sscanf(close_paren + 1, " %*c %d", &parent) != 1) continue;
    all[count].pid = atoi(e->d_name);
    all[count++].parent = parent;
  }
  closedir(dir);
  out[n++] = root;
  for (int i = 0; i < n; i++)
    for (int k = 0; k < count && n < MAX_PROCS; k++)
      if (all[k].parent == out[i]) out[n++] = all[k].pid;
  return n;
}

static uint64_t memory_of(pid_t pid, uint64_t *lifetime_peak, int *refused) {
  char path[64], line[256];
  unsigned long kb = 0;
  *lifetime_peak = 0;
  snprintf(path, sizeof path, "/proc/%d/smaps_rollup", pid);
  FILE *f = fopen(path, "r");
  if (!f) {
    *refused = errno == EACCES || errno == EPERM;
    return 0;
  }
  while (fgets(line, sizeof line, f))
    if (sscanf(line, "Pss: %lu", &kb) == 1) break;
  fclose(f);
  return (uint64_t)kb * 1024;
}

#endif

int main(int argc, char **argv) {
  const char *ready = NULL, *file = NULL;
  int memory = 0, i = 1;
  double timeout = 30000;
  for (; i < argc && strcmp(argv[i], "--"); i++) {
    if (!strcmp(argv[i], "--memory")) memory = 1;
    else if (i + 1 < argc && !strcmp(argv[i], "--ready")) ready = argv[++i];
    else if (i + 1 < argc && !strcmp(argv[i], "--file")) file = argv[++i];
    else if (i + 1 < argc && !strcmp(argv[i], "--timeout")) timeout = atof(argv[++i]);
    else break;
  }
  if (i + 1 >= argc || strcmp(argv[i], "--")) {
    fprintf(stderr, "usage: procmeter [--ready TEXT] [--file PATH] [--memory] [--timeout MS] -- COMMAND [ARG...]\n");
    return 2;
  }
  char **command = argv + i + 1;

  int output[2];
  if (pipe(output)) { perror("pipe"); return 1; }
  fcntl(output[0], F_SETFL, O_NONBLOCK);
  fcntl(output[0], F_SETFD, FD_CLOEXEC);

  double start = now_ms();
  pid_t child = fork();
  if (child < 0) { perror("fork"); return 1; }
  if (child == 0) {
    setpgid(0, 0);
    int null = open("/dev/null", O_RDONLY);
    dup2(null, 0);
    dup2(output[1], 1);
    dup2(output[1], 2);
    if (null > 2) close(null);
    if (output[1] > 2) close(output[1]);
    execvp(command[0], command);
    fprintf(stderr, "cannot run %s: %s\n", command[0], strerror(errno));
    _exit(127);
  }
  setpgid(child, child);
  close(output[1]);

  char log[8193] = "";
  size_t used = 0;
  double ready_ms = -1, file_ms = -1, exit_ms = -1;
  uint64_t peak = 0;
  int peak_procs = 0, unreadable = 0, status = 0, timed_out = 0, stopped = 0, open_pipe = 1;

  for (;;) {
    for (ssize_t n; open_pipe;) {
      if (used > sizeof log - 1025) { // keep the newest half
        memmove(log, log + used / 2, used - used / 2);
        used -= used / 2;
      }
      n = read(output[0], log + used, 1024);
      if (n == 0) open_pipe = 0;
      if (n <= 0) break;
      used += (size_t)n;
      for (size_t k = used - (size_t)n; k < used; k++) if (!log[k]) log[k] = ' ';
      log[used] = 0;
      if (ready && ready_ms < 0 && strstr(log, ready)) ready_ms = now_ms() - start;
    }
    if (file && file_ms < 0 && complete_png(file)) file_ms = now_ms() - start;
    if (memory) {
      pid_t pids[MAX_PROCS];
      int n = process_tree(child, pids);
      uint64_t sum = 0, own_peak = 0, largest = 0;
      int refusals = 0;
      for (int k = 0; k < n; k++) {
        int refused = 0;
        sum += memory_of(pids[k], &own_peak, &refused);
        refusals += refused;
        if (own_peak > largest) largest = own_peak;
      }
      if (refusals > unreadable) unreadable = refusals;
      if (n > peak_procs) peak_procs = n;
      if (sum > peak) peak = sum;
      if (largest > peak) peak = largest; // the kernel's exact peak of one process beats sampling
    }
    if (ready && ready_ms >= 0 && !stopped) { stopped = 1; kill(-child, SIGKILL); }
    if (waitpid(child, &status, WNOHANG) == child) { exit_ms = now_ms() - start; break; }
    if (now_ms() - start > timeout && !timed_out) { timed_out = 1; kill(-child, SIGKILL); }
    struct pollfd p = {open_pipe ? output[0] : -1, POLLIN, 0};
    poll(&p, 1, 1);
  }
  kill(-child, SIGKILL); // helpers that outlived the browser
  if (file && file_ms < 0 && complete_png(file)) file_ms = exit_ms;

  int code = WIFEXITED(status) ? WEXITSTATUS(status) : -WTERMSIG(status);
  printf("{\"exitCode\":%d,\"timedOut\":%s,\"exitMs\":%.2f", stopped ? 0 : code, timed_out ? "true" : "false", exit_ms);
  if (ready_ms >= 0) printf(",\"readyMs\":%.2f", ready_ms);
  if (file_ms >= 0) printf(",\"fileMs\":%.2f", file_ms);
  if (memory) printf(",\"peakBytes\":%llu,\"processes\":%d,\"unreadable\":%d", (unsigned long long)peak, peak_procs, unreadable);
  printf("}\n");
  if (timed_out || (!stopped && code)) fprintf(stderr, "%s\n", log);
  return 0;
}
