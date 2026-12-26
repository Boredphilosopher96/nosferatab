// Watches everything that process PID started, until stdin closes, and then prints who worked, as JSON.
//   who PID BROWSER PERIOD_MS [memory]
// `busy` are the moments, in ms since 1970, at which a thread of the browser was running or wanted to. With
// `memory` it samples memory instead (proportional set size), which stops processes for a moment. Linux only.
#include <dirent.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

enum { NODE, BROWSER, FFMPEG, CLASSES };
#define MOST 4194304
static unsigned char known[MOST];  // class + 1, or 255 for a process that isn't ours
static double cpu[MOST];
static double busy[2000000];
static int n_busy;

static double now_ms(void) { struct timespec t; clock_gettime(CLOCK_REALTIME, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static int slurp(const char *path, char *to, int cap) {
  FILE *f = fopen(path, "r");
  if (!f) return 0;
  int n = (int)fread(to, 1, (size_t)cap - 1, f);
  fclose(f);
  to[n > 0 ? n : 0] = 0;
  return n > 0;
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
static long pss_kb(int pid) {
  char path[64], text[4096];
  snprintf(path, sizeof path, "/proc/%d/smaps_rollup", pid);
  char *at = slurp(path, text, sizeof text) ? strstr(text, "\nPss:") : NULL;
  return at ? atol(at + 5) : 0;
}

int main(int argc, char **argv) {
  if (argc < 4) return 2;
  int root = atoi(argv[1]), wants_memory = argc > 4;
  double period = atof(argv[3]), tick = 1000.0 / (double)sysconf(_SC_CLK_TCK);
  long peak[CLASSES] = {0}, peak_all = 0;
  double sum[CLASSES] = {0};
  int samples = 0, most_browsers = 0;
  known[root] = NODE + 1;
  for (;;) {
    struct pollfd p = {0, POLLIN, 0};
    if (poll(&p, 1, (int)period) > 0) break;
    double t = now_ms();
    long memory[CLASSES] = {0};
    int is_busy = 0, browsers = 0;
    samples++;
    DIR *d = opendir("/proc");
    for (struct dirent *e; d && (e = readdir(d));) {
      int pid = atoi(e->d_name);
      if (pid <= 0 || pid >= MOST || known[pid] == 255) continue;
      char path[64], text[1024], exe[1024];
      snprintf(path, sizeof path, "/proc/%d/stat", pid);
      char *end = slurp(path, text, sizeof text) ? strrchr(text, ')') : NULL;
      if (!end) continue;
      char state;
      int parent;
      unsigned long user, sys;
      if (sscanf(end + 2, "%c %d %*d %*d %*d %*d %*u %*u %*u %*u %*u %lu %lu", &state, &parent, &user, &sys) != 4) continue;
      if (!known[pid]) {
        // Children have larger numbers than their parents here, and /proc lists them in order.
        if (!known[parent] || known[parent] == 255) { known[pid] = 255; continue; }
        known[pid] = known[parent];
      }
      snprintf(path, sizeof path, "/proc/%d/exe", pid);
      ssize_t n = readlink(path, exe, sizeof exe - 1);
      if (n > 0) { exe[n] = 0; known[pid] = (unsigned char)(1 + (!strcmp(exe, argv[2]) ? BROWSER : strstr(exe, "ffmpeg") ? FFMPEG : NODE)); }
      int c = known[pid] - 1;
      cpu[pid] = (double)(user + sys) * tick;
      browsers += c == BROWSER;
      if (wants_memory) memory[c] += pss_kb(pid);
      else if (c == BROWSER && !is_busy) is_busy = runs(pid);
    }
    if (d) closedir(d);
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
