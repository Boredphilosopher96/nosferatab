// Watches everything that process PID started, until stdin closes, and then prints who worked, as JSON.
//   who PID BROWSER PERIOD_MS [memory]
// `busy` are the moments, in ms since 1970, at which a thread of the browser was running or wanted to. With
// `memory` it samples memory instead: proportional set size on Linux, which stops processes for a moment, and
// phys_footprint on macOS. With a period of 0 it looks once.
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#ifdef __APPLE__
#include <libproc.h>
#include <mach/mach_time.h>
#include <sys/resource.h>
#else
#include <dirent.h>
#endif

enum { NODE, BROWSER, FFMPEG, CLASSES };
#define MOST 4194304
#define MOST_ALIVE 4096
static unsigned char known[MOST];  // class + 1, or 255 for a process that isn't ours
static double cpu[MOST];
static double busy[2000000];
static int n_busy;

static double now_ms(void) { struct timespec t; clock_gettime(CLOCK_REALTIME, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }

#ifdef __APPLE__
// Adds the children of the `n` processes in `pids`, which stay known when their parent ends.
static int family(int *pids, int n) {
  for (int i = 0; i < n; i++) {
    int children[512], got = proc_listchildpids(pids[i], children, sizeof children);
    for (int k = 0; k < got && k < 512 && n < MOST_ALIVE; k++) {
      if (children[k] <= 0 || children[k] >= MOST || known[children[k]]) continue;
      known[children[k]] = known[pids[i]];
      pids[n++] = children[k];
    }
  }
  return n;
}
static int look(int pid, double *cpu_ms, char *exe, int cap) {
  static mach_timebase_info_data_t t;
  if (!t.denom) mach_timebase_info(&t);
  struct rusage_info_v4 r;
  if (proc_pid_rusage(pid, RUSAGE_INFO_V4, (rusage_info_t *)&r)) return 0;
  *cpu_ms = (double)(r.ri_user_time + r.ri_system_time) * t.numer / t.denom / 1e6;
  int n = proc_pidpath(pid, exe, (unsigned)cap);
  exe[n > 0 ? n : 0] = 0;
  return 1;
}
static int runs(int pid) {
  struct proc_taskinfo i;
  return proc_pidinfo(pid, PROC_PIDTASKINFO, 0, &i, sizeof i) == sizeof i && i.pti_numrunning > 0;
}
static long memory_kb(int pid) {
  struct rusage_info_v4 r;
  return proc_pid_rusage(pid, RUSAGE_INFO_V4, (rusage_info_t *)&r) ? 0 : (long)(r.ri_phys_footprint / 1024);
}
#else
static int slurp(const char *path, char *to, int cap) {
  FILE *f = fopen(path, "r");
  if (!f) return 0;
  int n = (int)fread(to, 1, (size_t)cap - 1, f);
  fclose(f);
  to[n > 0 ? n : 0] = 0;
  return n > 0;
}
// What follows the name in /proc/PID/stat.
static int stat_of(int pid, int *parent, double *cpu_ms) {
  char path[64], text[1024];
  unsigned long user, sys;
  snprintf(path, sizeof path, "/proc/%d/stat", pid);
  char *end = slurp(path, text, sizeof text) ? strrchr(text, ')') : NULL;
  if (!end || sscanf(end + 2, "%*c %d %*d %*d %*d %*d %*u %*u %*u %*u %*u %lu %lu", parent, &user, &sys) != 3) return 0;
  *cpu_ms = (double)(user + sys) * 1000.0 / (double)sysconf(_SC_CLK_TCK);
  return 1;
}
// Adds the children of the `n` processes in `pids`, which stay known when their parent ends.
static int family(int *pids, int n) {
  DIR *d = opendir("/proc");
  for (struct dirent *e; d && (e = readdir(d));) {
    int pid = atoi(e->d_name), parent;
    double t;
    if (pid <= 0 || pid >= MOST || known[pid] || !stat_of(pid, &parent, &t)) continue;
    // Children have larger numbers than their parents here, and /proc lists them in order.
    known[pid] = known[parent] ? known[parent] : 255;
    if (known[pid] != 255 && n < MOST_ALIVE) pids[n++] = pid;
  }
  if (d) closedir(d);
  return n;
}
static int look(int pid, double *cpu_ms, char *exe, int cap) {
  char path[64];
  int parent;
  if (!stat_of(pid, &parent, cpu_ms)) return 0;
  snprintf(path, sizeof path, "/proc/%d/exe", pid);
  ssize_t n = readlink(path, exe, (size_t)cap - 1);
  exe[n > 0 ? n : 0] = 0;
  return 1;
}
static int runs(int pid) {
  char path[64], text[1024];
  snprintf(path, sizeof path, "/proc/%d/task", pid);
  DIR *d = opendir(path);
  int is_running = 0;
  for (struct dirent *e; d && !is_running && (e = readdir(d));) {
    if (e->d_name[0] == '.') continue;
    snprintf(path, sizeof path, "/proc/%d/task/%.20s/stat", pid, e->d_name);
    char *end = slurp(path, text, sizeof text) ? strrchr(text, ')') : NULL;
    if (end && end[2] == 'R') is_running = 1;
  }
  if (d) closedir(d);
  return is_running;
}
static long memory_kb(int pid) {
  char path[64], text[4096];
  snprintf(path, sizeof path, "/proc/%d/smaps_rollup", pid);
  char *at = slurp(path, text, sizeof text) ? strstr(text, "\nPss:") : NULL;
  return at ? atol(at + 5) : 0;
}
#endif

int main(int argc, char **argv) {
  if (argc < 4) return 2;
  int root = atoi(argv[1]), wants_memory = argc > 4;
  double period = atof(argv[3]);
  long peak[CLASSES] = {0}, peak_all = 0;
  double sum[CLASSES] = {0};
  int samples = 0, most_browsers = 0, alive[MOST_ALIVE] = {root}, n = 1;
  known[root] = NODE + 1;
  for (;;) {
    struct pollfd p = {0, POLLIN, 0};
    if (period > 0 ? poll(&p, 1, (int)period) > 0 : samples > 0) break;
    double t = now_ms();
    long memory[CLASSES] = {0};
    int is_busy = 0, browsers = 0, left = 0;
    samples++;
    n = family(alive, n);
    for (int i = 0; i < n; i++) {
      int pid = alive[i];
      char exe[4096];
      if (!look(pid, &cpu[pid], exe, sizeof exe)) continue;
      alive[left++] = pid;
      if (exe[0]) known[pid] = (unsigned char)(1 + (!strcmp(exe, argv[2]) ? BROWSER : strstr(exe, "ffmpeg") ? FFMPEG : NODE));
      int c = known[pid] - 1;
      browsers += c == BROWSER;
      if (wants_memory) memory[c] += memory_kb(pid);
      else if (c == BROWSER && !is_busy) is_busy = runs(pid);
    }
    n = left;
    long all = 0;
    for (int c = 0; c < CLASSES; c++) { all += memory[c]; if (memory[c] > peak[c]) peak[c] = memory[c]; }
    if (all > peak_all) peak_all = all;
    if (browsers > most_browsers) most_browsers = browsers;
    if (is_busy && n_busy < 2000000) busy[n_busy++] = t;
  }
  for (int i = 0; i < MOST; i++) if (known[i] && known[i] != 255) sum[known[i] - 1] += cpu[i];
  printf("{\"samples\":%d,\"cpuMs\":{\"node\":%.0f,\"browser\":%.0f,\"ffmpeg\":%.0f},\"peakMB\":{\"node\":%.1f,\"browser\":%.1f,\"ffmpeg\":%.1f,\"all\":%.1f},\"browserProcesses\":%d,\"busy\":[",
    samples, sum[NODE], sum[BROWSER], sum[FFMPEG], peak[NODE] / 1024.0, peak[BROWSER] / 1024.0, peak[FFMPEG] / 1024.0, peak_all / 1024.0, most_browsers);
  for (int i = 0; i < n_busy; i++) printf(i ? ",%.1f" : "%.1f", busy[i]);
  puts("]}");
}
