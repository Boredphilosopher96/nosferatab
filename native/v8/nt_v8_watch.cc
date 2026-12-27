// One thread that notices scripts without an end. It costs a script two plain writes, and sleeps
// while nothing runs.
#include <pthread.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

#include "nt_v8_internal.h"

namespace {
using Clock = std::chrono::steady_clock;
constexpr auto kTick = std::chrono::milliseconds(50);
constexpr int kIdleTicks = 20;  // before the thread sleeps
// How long a sleeping thread can miss a script that began just as it fell asleep.
constexpr auto kNap = std::chrono::seconds(5);

struct Watcher {
  std::mutex lock;
  std::condition_variable wake;
  std::vector<nt_v8_rt *> all;
  bool started = false;
};
// Never freed, because the thread lives as long as the process.
Watcher &watcher() {
  static Watcher *w = new Watcher;
  return *w;
}

void stop(nt_v8_rt *rt, uint32_t ms, const char *text) {
  rt->watch.stopped = true;
  nt_report_stop(rt, ms, text);
  rt->iso->TerminateExecution();
}

void stop_here(v8::Isolate *, void *data) {
  auto *rt = static_cast<nt_v8_rt *>(data);
  Watch &w = rt->watch;
  // The script that ran too long can have ended just before.
  if (w.turn.load(std::memory_order_relaxed) != w.late || w.stopped || w.held.load(std::memory_order_relaxed)) return;
  uint32_t ms = w.limit_ms.load(std::memory_order_relaxed);
  char text[80];
  snprintf(text, sizeof text, "script ran %g s without a pause and was stopped", ms / 1000.0);
  stop(rt, ms, text);
}

// Nobody but the host knows whether the page of a long script is still wanted.
void ask_here(v8::Isolate *iso, void *data) {
  auto *rt = static_cast<nt_v8_rt *>(data);
  Watch &w = rt->watch;
  w.asking.store(false, std::memory_order_relaxed);
  if (w.turn.load(std::memory_order_relaxed) != w.late || w.stopped || w.held.load(std::memory_order_relaxed)) return;
  v8::HandleScope hs(iso);
  World *world = nt_running_world(iso);
  if (!world) return;
  nt_v8_call call{rt, rt->user, world->group->page, world->id, NT_V8_ASK, {}};
  Frame *outer = std::exchange(rt->frame, nullptr);
  Loan loan = std::exchange(rt->loan, {});
  int32_t said = rt->host(&call, nullptr, 0, nullptr, 0);
  rt->frame = outer;
  rt->loan = loan;
  uint32_t ms = w.ran_ms.load(std::memory_order_relaxed), limit = w.limit_ms.load(std::memory_order_relaxed);
  if (said == 2) stop(rt, ms, "script was stopped because its page was closed");
  if (said != 3 || !limit || ms < limit) return;
  char text[80];
  snprintf(text, sizeof text, "script ran %g s without a pause and was stopped", limit / 1000.0);
  stop(rt, limit, text);
}

void stop_full(v8::Isolate *, void *data) {
  auto *rt = static_cast<nt_v8_rt *>(data);
  if (rt->watch.stopped || !rt->watch.depth) return;
  stop(rt, 0, "script needed more memory than a page can have and was stopped");
}
// V8 ends the process when a heap is full. It asks here first, inside a collection, where no script can
// be stopped yet, so the heap gets an eighth more to reach the point where it can.
//
// It also asks when a buffer was refused, which is outside of the heap. The script gets an error for that and
// goes on. Nothing in the heap is larger than 1 GB, so with more than that to spare it isn't full.
size_t near_limit(void *data, size_t now, size_t first) {
  auto *rt = static_cast<nt_v8_rt *>(data);
  v8::HeapStatistics heap;
  rt->iso->GetHeapStatistics(&heap);
  if (heap.used_heap_size() + (size_t(5) << 28) < now) return now;
  rt->iso->RequestInterrupt(stop_full, rt);
  return std::min(now + first / 8, std::max(now, size_t(15) << 28));
}

void watch() {
  Watcher &me = watcher();
  std::unique_lock<std::mutex> hold(me.lock);
  for (int idle = 0;;) {
    if (idle < kIdleTicks) me.wake.wait_for(hold, kTick);
    else {
      nt_watch_awake.store(false);
      me.wake.wait_for(hold, kNap);
      nt_watch_awake.store(true);
      idle = kIdleTicks - 1;
    }
    bool any = false;
    Clock::time_point now = Clock::now();
    for (nt_v8_rt *rt : me.all) {
      Watch &w = rt->watch;
      uint64_t turn = w.turn.load(std::memory_order_relaxed);
      uint32_t limit = w.limit_ms.load(std::memory_order_relaxed), ask = w.ask_ms.load(std::memory_order_relaxed);
      any |= turn != w.seen;
      if (turn != w.seen || !(turn & 1) || (!limit && !ask) || w.held.load(std::memory_order_relaxed)) {
        w.seen = turn;
        w.since = w.asked_at = now;
        w.asked = 0;
        continue;
      }
      any = true;
      if (ask) {
        if (now - w.asked_at < std::chrono::milliseconds(ask)) continue;
        w.asked_at = now;
        w.ran_ms = uint32_t(std::chrono::duration_cast<std::chrono::milliseconds>(now - w.since).count());
        w.late = turn;
        if (!w.asking.exchange(true)) rt->iso->RequestInterrupt(ask_here, rt);
        continue;
      }
      if (now - w.since < std::chrono::milliseconds(limit) || w.asked == turn) continue;
      w.asked = turn;
      w.late = turn;
      rt->iso->RequestInterrupt(stop_here, rt);
    }
    idle = any ? 0 : idle + 1;
  }
}
}  // namespace

std::atomic<bool> nt_watch_awake{false};
void nt_watch_wake() { watcher().wake.notify_one(); }

void nt_watch_add(nt_v8_rt *rt) {
  rt->iso->AddNearHeapLimitCallback(near_limit, rt);
  rt->iso->AutomaticallyRestoreInitialHeapLimit();
  Watcher &me = watcher();
  std::lock_guard<std::mutex> hold(me.lock);
  me.all.push_back(rt);
  if (me.started) return;
  me.started = true;
  nt_watch_awake.store(true);
  std::thread(watch).detach();
}
void nt_watch_remove(nt_v8_rt *rt) {
  Watcher &me = watcher();
  std::lock_guard<std::mutex> hold(me.lock);
  me.all.erase(std::remove(me.all.begin(), me.all.end(), rt), me.all.end());
}

extern "C" {
void nt_v8_limit(nt_v8_rt *rt, uint32_t ms) { rt->watch.limit_ms.store(ms, std::memory_order_relaxed); }
void nt_v8_ask(nt_v8_rt *rt, uint32_t ms) { rt->watch.ask_ms.store(ms, std::memory_order_relaxed); }
void nt_v8_hold(nt_v8_rt *rt, int32_t on) { rt->watch.held.store(on != 0, std::memory_order_relaxed); }
}

uintptr_t nt_stack_floor() {
  static thread_local uintptr_t floor = 0;
  if (floor) return floor;
  uintptr_t end = 0;
  size_t size = 0;
#if defined(__APPLE__)
  size = pthread_get_stacksize_np(pthread_self());
  end = reinterpret_cast<uintptr_t>(pthread_get_stackaddr_np(pthread_self())) - size;
#else
  pthread_attr_t attr;
  if (pthread_getattr_np(pthread_self(), &attr) == 0) {
    void *at = nullptr;
    if (pthread_attr_getstack(&attr, &at, &size) == 0) end = reinterpret_cast<uintptr_t>(at);
    pthread_attr_destroy(&attr);
  }
#endif
  return floor = end + std::min<size_t>(size / 4, 1024 * 1024);
}
