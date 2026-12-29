/* Waits for many descriptors at once: epoll on Linux, kqueue on macOS.
 *
 * Against Blood's std.sys.Poll it costs no more memory than the few events that come at a time, and a
 * wake-up is one system call instead of two. A set is a descriptor itself, so one set can watch another. */
#ifndef NT_POLL_H
#define NT_POLL_H
#include <stddef.h>
#include <stdint.h>

#define NT_API __attribute__((visibility("default")))

typedef struct nt_poll nt_poll;

/* What a descriptor is watched for, and what came. BROKEN comes unasked: a hang-up or an error, which
 * the next read or write explains. */
enum { NT_POLL_READ = 1, NT_POLL_WRITE = 2, NT_POLL_BROKEN = 4 };

/* `token` names the descriptor. One of these stands for something else. */
#define NT_POLL_WAKE UINT64_MAX
#define NT_POLL_TIMER (UINT64_MAX - 1)
#define NT_POLL_HOLD (UINT64_MAX - 2)

/* Reading and writing may come as two events. */
typedef struct { uint64_t token; uint64_t what; } nt_poll_event;

/* NULL when the system has no descriptors left. */
NT_API nt_poll *nt_poll_open(void);
NT_API void nt_poll_close(nt_poll *);
/* Readable while an event waits. */
NT_API int32_t nt_poll_fd(nt_poll *);
/* Changes what `fd` is watched for from `was` to `want`. 0 is nothing. The system forgets a
 * closed descriptor by itself. Returns 0 when it can't be watched. */
NT_API int32_t nt_poll_watch(nt_poll *, int32_t fd, uint64_t token, uint32_t was, uint32_t want);
/* Waits for at most `wait_ns`, or for ever when that is negative. Writes at most `cap` events, 64 at
 * most, and returns how many. The rest comes next time. Returns -1 when the set is unusable. */
NT_API int32_t nt_poll_wait(nt_poll *, int64_t wait_ns, nt_poll_event *out, size_t cap);
/* The same for a set that only one thread ever waits for. A short wait ends on time then: macOS ends others
 * a millisecond or two late, which is much of a frame. */
NT_API int32_t nt_poll_wait_alone(nt_poll *, int64_t wait_ns, nt_poll_event *out, size_t cap);
/* Gives one WAKE event, also to a wait that begins later. From any thread. */
NT_API void nt_poll_wake(nt_poll *);
/* Gives one TIMER event in `ns`, in place of an earlier timer. */
NT_API void nt_poll_timer(nt_poll *, uint64_t ns);
/* Takes the timer back, with an event that nobody has seen yet. */
NT_API void nt_poll_timer_off(nt_poll *);
/* As long as it is on, every wait gives a HOLD event. Only call it to change that, one thread at a time. */
NT_API void nt_poll_hold(nt_poll *, int32_t on);

#endif
