#define _GNU_SOURCE
#include "nt_poll.h"

#include <errno.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

/* Events of one wait. More come next time. */
#define MOST 64

#ifdef __linux__
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/syscall.h>
#include <sys/timerfd.h>

struct nt_poll { int fd, wake, timer, hold; };

static int add(int set, int fd, uint32_t events, uint64_t token) {
  struct epoll_event e = {.events = events, .data.u64 = token};
  return fd >= 0 && !epoll_ctl(set, EPOLL_CTL_ADD, fd, &e);
}

nt_poll *nt_poll_open(void) {
  nt_poll *p = calloc(1, sizeof *p);
  if (!p) return NULL;
  p->timer = p->hold = -1;
  p->fd = epoll_create1(EPOLL_CLOEXEC);
  p->wake = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
  /* Each write to an edge-triggered eventfd is one event, so nobody has to read it. */
  if (p->fd >= 0 && add(p->fd, p->wake, EPOLLIN | EPOLLET, NT_POLL_WAKE)) return p;
  nt_poll_close(p);
  return NULL;
}

void nt_poll_close(nt_poll *p) {
  int all[] = {p->fd, p->wake, p->timer, p->hold};
  for (int i = 0; i < 4; i++)
    if (all[i] >= 0) close(all[i]);
  free(p);
}

int32_t nt_poll_watch(nt_poll *p, int32_t fd, uint64_t token, uint32_t was, uint32_t want) {
  struct epoll_event e = {.events = (want & NT_POLL_READ ? EPOLLIN | EPOLLRDHUP : 0) | (want & NT_POLL_WRITE ? EPOLLOUT : 0), .data.u64 = token};
  if (was == want) return 1;
  return !epoll_ctl(p->fd, !want ? EPOLL_CTL_DEL : was ? EPOLL_CTL_MOD : EPOLL_CTL_ADD, fd, &e);
}

static int wait_for(int fd, struct epoll_event *got, int cap, int64_t wait_ns) {
  if (wait_ns <= 0) return epoll_wait(fd, got, cap, wait_ns < 0 ? -1 : 0);
#ifdef SYS_epoll_pwait2
  static int is_missing; /* Before Linux 5.11, and in some sandboxes. */
  if (!__atomic_load_n(&is_missing, __ATOMIC_RELAXED)) {
    struct timespec t = {.tv_sec = wait_ns / 1000000000, .tv_nsec = wait_ns % 1000000000};
    int n = (int)syscall(SYS_epoll_pwait2, fd, got, cap, &t, NULL, (size_t)8);
    if (n >= 0 || (errno != ENOSYS && errno != EPERM)) return n;
    __atomic_store_n(&is_missing, 1, __ATOMIC_RELAXED);
  }
#endif
  int64_t ms = (wait_ns + 999999) / 1000000;
  return epoll_wait(fd, got, cap, ms > 86400000 ? 86400000 : (int)ms);
}

int32_t nt_poll_wait(nt_poll *p, int64_t wait_ns, nt_poll_event *out, size_t cap) {
  struct epoll_event got[MOST];
  int n = wait_for(p->fd, got, cap < MOST ? (int)cap : MOST, wait_ns);
  if (n < 0) return errno == EINTR ? 0 : -1;
  for (int i = 0; i < n; i++) {
    uint32_t e = got[i].events;
    if (got[i].data.u64 == NT_POLL_TIMER) {
      uint64_t times;
      /* Another thread may have read it already. */
      if (read(p->timer, &times, sizeof times) < 0) {}
    }
    out[i].token = got[i].data.u64;
    out[i].what = (e & (EPOLLIN | EPOLLRDHUP) ? NT_POLL_READ : 0) | (e & EPOLLOUT ? NT_POLL_WRITE : 0) | (e & (EPOLLERR | EPOLLHUP) ? NT_POLL_BROKEN : 0);
  }
  return n;
}

int32_t nt_poll_wait_alone(nt_poll *p, int64_t wait_ns, nt_poll_event *out, size_t cap) { return nt_poll_wait(p, wait_ns, out, cap); }

void nt_poll_wake(nt_poll *p) {
  uint64_t one = 1;
  if (write(p->wake, &one, sizeof one) < 0) {}
}

void nt_poll_timer(nt_poll *p, uint64_t ns) {
  if (p->timer < 0) {
    p->timer = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
    if (!add(p->fd, p->timer, EPOLLIN, NT_POLL_TIMER)) return;
  }
  if (!ns) ns = 1; /* 0 would stop it. */
  struct itimerspec t = {.it_value = {.tv_sec = (time_t)(ns / 1000000000), .tv_nsec = (long)(ns % 1000000000)}};
  timerfd_settime(p->timer, 0, &t, NULL);
}

void nt_poll_timer_off(nt_poll *p) {
  static const struct itimerspec never;
  if (p->timer >= 0) timerfd_settime(p->timer, 0, &never, NULL);
}

void nt_poll_hold(nt_poll *p, int32_t on) {
  uint64_t n = 1;
  if (p->hold < 0) {
    p->hold = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    if (!add(p->fd, p->hold, EPOLLIN, NT_POLL_HOLD)) return;
  }
  if ((on ? write(p->hold, &n, sizeof n) : read(p->hold, &n, sizeof n)) < 0) {}
}

#else
#include <sys/event.h>

/* The tokens of what is no descriptor also serve as its number, which is as large as a pointer. */
struct nt_poll { int fd, has_limit; };

/* The timer that ends an exact wait. Nobody else sees it. */
#define LIMIT (UINT64_MAX - 3)
/* An exact timer costs battery. Three frames of a display need it, longer waits don't. */
#define LONGEST_EXACT 50000000

#ifdef NOTE_CRITICAL
#define EXACT (NOTE_NSECONDS | NOTE_CRITICAL) /* Not joined with other timers. */
#else
#define EXACT NOTE_NSECONDS
#endif

static int change(nt_poll *p, uint64_t ident, int filter, int flags, uint32_t fflags, int64_t data, uint64_t token) {
  struct kevent e;
  int n;
  EV_SET(&e, (uintptr_t)ident, filter, flags, fflags, data, (void *)(uintptr_t)token);
  while ((n = kevent(p->fd, &e, 1, NULL, 0, NULL)) < 0 && errno == EINTR) {}
  return n >= 0;
}

nt_poll *nt_poll_open(void) {
  nt_poll *p = calloc(1, sizeof *p);
  if (!p) return NULL;
  p->fd = kqueue();
  if (p->fd >= 0 && change(p, NT_POLL_WAKE, EVFILT_USER, EV_ADD | EV_CLEAR, 0, 0, NT_POLL_WAKE)) return p;
  nt_poll_close(p);
  return NULL;
}

void nt_poll_close(nt_poll *p) {
  if (p->fd >= 0) close(p->fd);
  free(p);
}

int32_t nt_poll_watch(nt_poll *p, int32_t fd, uint64_t token, uint32_t was, uint32_t want) {
  static const struct { uint32_t what; int filter; } both[] = {{NT_POLL_READ, EVFILT_READ}, {NT_POLL_WRITE, EVFILT_WRITE}};
  int ok = 1;
  for (int i = 0; i < 2; i++)
    if ((was ^ want) & both[i].what) ok &= change(p, (uint64_t)fd, both[i].filter, want & both[i].what ? EV_ADD : EV_DELETE, 0, 0, token);
  return ok;
}

static int32_t wait_for(nt_poll *p, const struct kevent *first, int64_t wait_ns, nt_poll_event *out, size_t cap) {
  struct kevent got[MOST];
  int count = 0;
  /* The system refuses waits that are too long. */
  if (wait_ns > 86400000000000) wait_ns = 86400000000000;
  struct timespec t = {.tv_sec = (time_t)(wait_ns / 1000000000), .tv_nsec = (long)(wait_ns % 1000000000)};
  int n = kevent(p->fd, first, first ? 1 : 0, got, cap < MOST ? (int)cap : MOST, wait_ns < 0 ? NULL : &t);
  if (n < 0) return errno == EINTR ? 0 : -1;
  for (int i = 0; i < n; i++) {
    if (got[i].filter == EVFILT_TIMER && (uint64_t)got[i].ident == LIMIT) {
      p->has_limit = 0;
      /* The system refused the change, and hasn't waited. */
      if (got[i].flags & EV_ERROR) return wait_for(p, NULL, wait_ns, out, cap);
      continue;
    }
    int reads = got[i].filter == EVFILT_READ;
    /* A plain hang-up is something to read: whoever does gets the last bytes, then the end. */
    int broken = got[i].flags & EV_ERROR || (got[i].flags & EV_EOF && (!reads || got[i].fflags));
    out[count].token = (uint64_t)(uintptr_t)got[i].udata;
    out[count++].what = (reads ? NT_POLL_READ : got[i].filter == EVFILT_WRITE ? NT_POLL_WRITE : 0) | (broken ? NT_POLL_BROKEN : 0);
  }
  return count;
}

int32_t nt_poll_wait(nt_poll *p, int64_t wait_ns, nt_poll_event *out, size_t cap) { return wait_for(p, NULL, wait_ns, out, cap); }

/* The timeout of kevent ends 1 to 2 ms late, a critical timer 0.05 ms (M1 Max, macOS 27). */
int32_t nt_poll_wait_alone(nt_poll *p, int64_t wait_ns, nt_poll_event *out, size_t cap) {
  int exact = wait_ns > 0 && wait_ns <= LONGEST_EXACT;
  struct kevent e;
  /* One that is left from a wait that ended early would end this one. */
  if (!exact && !p->has_limit) return wait_for(p, NULL, wait_ns, out, cap);
  EV_SET(&e, (uintptr_t)LIMIT, EVFILT_TIMER, exact ? EV_ADD | EV_ONESHOT : EV_DELETE, exact ? EXACT : 0, exact ? wait_ns : 0, NULL);
  p->has_limit = exact;
  /* The timeout is only there in case the timer never comes. */
  return wait_for(p, &e, exact ? wait_ns + LONGEST_EXACT : wait_ns, out, cap);
}

void nt_poll_wake(nt_poll *p) { change(p, NT_POLL_WAKE, EVFILT_USER, 0, NOTE_TRIGGER, 0, NT_POLL_WAKE); }

void nt_poll_timer(nt_poll *p, uint64_t ns) {
  change(p, NT_POLL_TIMER, EVFILT_TIMER, EV_ADD | EV_ONESHOT, EXACT, (int64_t)(ns ? ns : 1), NT_POLL_TIMER);
}

/* Refused when it has gone off, which is as good. */
void nt_poll_timer_off(nt_poll *p) { change(p, NT_POLL_TIMER, EVFILT_TIMER, EV_DELETE, 0, 0, NT_POLL_TIMER); }

void nt_poll_hold(nt_poll *p, int32_t on) {
  if (on) {
    change(p, NT_POLL_HOLD, EVFILT_USER, EV_ADD, 0, 0, NT_POLL_HOLD);
    change(p, NT_POLL_HOLD, EVFILT_USER, 0, NOTE_TRIGGER, 0, NT_POLL_HOLD);
  } else change(p, NT_POLL_HOLD, EVFILT_USER, EV_DELETE, 0, 0, NT_POLL_HOLD);
}
#endif

int32_t nt_poll_fd(nt_poll *p) { return p->fd; }
