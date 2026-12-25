// Prints memory and CPU time of processes and everything they started, as JSON.
//   treemem PID...      once
//   treemem -w MS PID   samples until stdin closes, then prints the peak
// Memory is phys_footprint on macOS and PSS plus its anonymous part on Linux.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <poll.h>
#ifdef __APPLE__
#include <libproc.h>
#include <mach/mach_time.h>
#include <sys/resource.h>
#else
#include <dirent.h>
#endif
#define MAX_PIDS 1024

typedef struct { uint64_t bytes, private_bytes; double cpu_ms; int processes; } Sum;

#ifdef __APPLE__
static int tree(int *pids, int n) {
  for (int i = 0; i < n; i++) {
    int got = proc_listchildpids(pids[i], pids + n, (int)((MAX_PIDS - n) * sizeof(int)));
    if (got > 0) n += got;
    if (n > MAX_PIDS) n = MAX_PIDS;
  }
  return n;
}
static void add(int pid, Sum *s) {
  struct rusage_info_v4 r;
  if (proc_pid_rusage(pid, RUSAGE_INFO_V4, (rusage_info_t *)&r)) return;
  static mach_timebase_info_data_t t;
  if (!t.denom) mach_timebase_info(&t);
  s->bytes += r.ri_phys_footprint;
  s->private_bytes += r.ri_phys_footprint;
  s->cpu_ms += (double)(r.ri_user_time + r.ri_system_time) * t.numer / t.denom / 1e6;
  s->processes++;
}
#else
static int stat_of(int pid, int *parent, double *cpu) {
  char p[64], l[1024];
  snprintf(p, sizeof p, "/proc/%d/stat", pid);
  FILE *f = fopen(p, "r");
  if (!f) return 0;
  char *e = fgets(l, sizeof l, f) ? strrchr(l, ')') : NULL;
  fclose(f);
  unsigned long u, k;
  if (!e || sscanf(e + 1, " %*c %d %*d %*d %*d %*d %*u %*u %*u %*u %*u %lu %lu", parent, &u, &k) != 3) return 0;
  *cpu = (double)(u + k) * 1000 / (double)sysconf(_SC_CLK_TCK);
  return 1;
}
static int tree(int *pids, int n) {
  static struct { int pid, parent; } all[32768];
  int count = 0;
  double cpu;
  DIR *d = opendir("/proc");
  if (!d) return n;
  for (struct dirent *e; (e = readdir(d)) && count < 32768;)
    if (e->d_name[0] >= '1' && e->d_name[0] <= '9' && stat_of(atoi(e->d_name), &all[count].parent, &cpu)) all[count++].pid = atoi(e->d_name);
  closedir(d);
  for (int i = 0; i < n; i++)
    for (int k = 0; k < count && n < MAX_PIDS; k++)
      if (all[k].parent == pids[i]) pids[n++] = all[k].pid;
  return n;
}
static void add(int pid, Sum *s) {
  char p[64], l[256];
  unsigned long kb;
  int parent;
  double cpu;
  if (!stat_of(pid, &parent, &cpu)) return;
  s->cpu_ms += cpu;
  s->processes++;
  snprintf(p, sizeof p, "/proc/%d/smaps_rollup", pid);
  FILE *f = fopen(p, "r");
  if (!f) return;
  while (fgets(l, sizeof l, f)) {
    if (sscanf(l, "Pss: %lu", &kb) == 1) s->bytes += (uint64_t)kb * 1024;
    if (sscanf(l, "Pss_Anon: %lu", &kb) == 1) s->private_bytes += (uint64_t)kb * 1024;
  }
  fclose(f);
}
#endif

static Sum sample(const int *roots, int n) {
  int pids[MAX_PIDS];
  Sum s = {0};
  memcpy(pids, roots, (size_t)n * sizeof(int));
  n = tree(pids, n);
  for (int i = 0; i < n; i++) add(pids[i], &s);
  return s;
}

int main(int argc, char **argv) {
  int every = 0, i = 1, n = 0, roots[MAX_PIDS];
  if (argc > 2 && !strcmp(argv[1], "-w")) every = atoi(argv[2]), i = 3;
  for (; i < argc && n < MAX_PIDS; i++) roots[n++] = atoi(argv[i]);
  if (!n) { fprintf(stderr, "usage: treemem [-w MS] PID...\n"); return 2; }
  Sum peak = sample(roots, n);
  for (struct pollfd p = {0, POLLIN, 0}; every && poll(&p, 1, every) == 0;) {
    Sum s = sample(roots, n);
    if (s.bytes > peak.bytes) peak.bytes = s.bytes;
    if (s.private_bytes > peak.private_bytes) peak.private_bytes = s.private_bytes;
    if (s.processes > peak.processes) peak.processes = s.processes;
    if (s.cpu_ms > peak.cpu_ms) peak.cpu_ms = s.cpu_ms;
  }
  printf("{\"bytes\":%llu,\"privateBytes\":%llu,\"cpuMs\":%.1f,\"processes\":%d}\n", (unsigned long long)peak.bytes,
         (unsigned long long)peak.private_bytes, peak.cpu_ms, peak.processes);
  return 0;
}
