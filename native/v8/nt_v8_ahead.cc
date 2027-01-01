// Compiles scripts on other threads while the page waits for the rest of its files.
#include <pthread.h>

#include <condition_variable>
#include <mutex>

#include "nt_v8_internal.h"

// `StreamedSource(std::unique_ptr<FlexibleExternalSourceStream>)`. V8's C++ library passes a unique_ptr
// like the pointer in it.
void nt_streamed_source(void *self, v8::ScriptCompiler::FlexibleExternalSourceStream *stream)
    NT_SYMBOL("_ZN2v814ScriptCompiler14StreamedSourceC1ENSt4__Cr10unique_ptrINS0_28FlexibleExternalSourceStreamENS2_14default_deleteIS4_EEEE");
v8::ScriptCompiler::ConsumeCodeCacheTask *nt_consume_code(v8::Isolate *iso, v8::ScriptCompiler::CachedData *code)
    NT_SYMBOL("_ZN2v814ScriptCompiler35StartConsumingCodeCacheOnBackgroundEPNS_7IsolateENSt4__Cr10unique_ptrINS0_10CachedDataENS3_14default_deleteIS5_EEEE");
// The languages that `Intl` knows for numbers and for dates. V8 finds out once, which takes 10 to 20 ms, and
// whoever comes meanwhile waits for it.
const void *nt_number_locales() NT_SYMBOL("_ZN2v88internal14JSNumberFormat19GetAvailableLocalesEv");
const void *nt_date_locales() NT_SYMBOL("_ZN2v88internal16JSDateTimeFormat19GetAvailableLocalesEv");

namespace {
using Compiler = v8::ScriptCompiler;

// The text of one script in one piece.
class Text final : public Compiler::FlexibleExternalSourceStream {
 public:
  explicit Text(std::string_view utf8, bool is_ascii = false) : from_(utf8), is_ascii_(is_ascii) {}
  Chunk GetNextChunk() override {
    using Encoding = Compiler::FlexibleExternalSourceStream::ChunkEncoding;
    if (given_) return Chunk(nullptr, length_, 0, Encoding::kOneByte);
    given_ = true;
    if (is_ascii_ || std::all_of(from_.begin(), from_.end(), [](char c) { return !(c & 0x80); })) {
      length_ = from_.size();
      return Chunk(reinterpret_cast<const uint8_t *>(from_.data()), 0, length_, Encoding::kOneByte);
    }
    widen();
    length_ = wide_.size();
    return Chunk(reinterpret_cast<const uint8_t *>(wide_.data()), 0, length_, Encoding::kTwoByte);
  }
  // Whether the function whose parameters begin at `at` is a module of a bundle, as in `{123(e,t,n){`,
  // `{123:function(e,t,n){`, `{123:(e,t,n)=>{` and `{"lib/a.js"(exports,module){`. Nearly all of them run as soon as
  // their file does. V8 can't know, and would compile them one by one on the page's thread.
  bool is_module(int at) const { return wide_.empty() ? is_key(from_, at) : is_key(wide_, at); }

 private:
  template <class S>
  static bool is_key(const S &s, int64_t at) {
    if (at < 2 || size_t(at) >= s.size() || s[at] != '(') return false;
    int64_t i = at - 1;
    static constexpr std::string_view kFunction = ":function";
    if (s[i] == 'n' && i >= int64_t(kFunction.size())) {
      for (size_t k = 0; k < kFunction.size(); k++)
        if (s[at - kFunction.size() + k] != uint8_t(kFunction[k])) return false;
      i = at - kFunction.size() - 1;
    } else if (s[i] == ':') {
      i--;
    }
    auto is_digit = [&](int64_t k) { return s[k] >= '0' && s[k] <= '9'; };
    if (is_digit(i)) {
      while (i > 0 && is_digit(i)) i--;
    } else if (s[i] == '"' && i > 3 && s[i - 1] == 's' && s[i - 2] == 'j') {
      for (int64_t end = std::max<int64_t>(i - 300, 0); --i > end && s[i] != '"';) {}
      i--;
    } else {
      return false;
    }
    while (i > 0 && (s[i] == ' ' || s[i] == '\n')) i--;
    return i >= 0 && (s[i] == ',' || s[i] == '{');
  }
  // The engine's texts are always well-formed.
  void widen() {
    wide_.reserve(from_.size());
    auto *s = reinterpret_cast<const uint8_t *>(from_.data()), *end = s + from_.size();
    while (s < end) {
      uint32_t c = *s++;
      int more = c < 0x80 ? 0 : c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
      if (more) c &= 0x3f >> more;
      while (more-- && s < end) c = c << 6 | (*s++ & 0x3f);
      if (c >= 0x10000) {
        wide_.push_back(uint16_t(0xd7c0 + (c >> 10)));
        c = 0xdc00 | (c & 0x3ff);
      }
      wide_.push_back(uint16_t(c));
    }
  }
  std::string_view from_;
  std::vector<uint16_t> wide_;
  size_t length_ = 0;
  bool is_ascii_ = false;
  bool given_ = false;
};
}  // namespace

std::function<bool(int)> nt_bundle_modules(std::string_view text) {
  auto t = std::make_shared<Text>(text);
  t->GetNextChunk();
  return [t](int at) { return t->is_module(at); };
}
bool nt_looks_bundled(std::string_view text) {
  // A bundle begins with little else than its modules.
  Text t(text.substr(0, 64 << 10));
  for (size_t at = 0; (at = text.find('(', at)) < 64 << 10; at++)
    if (t.is_module(int(at))) return true;
  return false;
}

struct Ahead {
  enum State { kQueued = 1, kRunning, kDone };  // as nt_v8_is_ahead tells
  uint64_t id;
  bool module;
  std::shared_ptr<const SharedText> shared;
  std::string own;  // without `shared`
  std::string_view text;
  alignas(Compiler::StreamedSource) unsigned char room[sizeof(Compiler::StreamedSource)];
  Compiler::ScriptStreamingTask *task = nullptr;
  State state = kQueued;  // guarded by the queue's lock
  v8::Isolate *iso;
  bool looks;     // whether there may be bytecode
  Bytecode code;  // then no task ran
  std::chrono::steady_clock::time_point born = std::chrono::steady_clock::now();

  Compiler::StreamedSource *source() { return reinterpret_cast<Compiler::StreamedSource *>(room); }
  Ahead(v8::Isolate *iso, uint64_t i, bool m, std::shared_ptr<const SharedText> s, std::string_view t, bool is_noted) : id(i), module(m), shared(std::move(s)), own(shared ? std::string_view() : t), iso(iso), looks(nt_has_code()) {
    text = shared ? std::string_view(shared->bytes).substr(0, shared->code) : own;
    auto *stream = new Text(text, shared && shared->is_ascii);
    nt_streamed_source(room, stream);
    auto type = m ? v8::ScriptType::kModule : v8::ScriptType::kClassic;
    // V8 can't both take hints and note what ran.
    task = is_noted && !nt_looks_bundled(text) ? Compiler::StartStreaming(iso, source(), type, Compiler::kProduceCompileHints)
                                               : Compiler::StartStreaming(iso, source(), type, Compiler::kConsumeCompileHints, [](int at, void *t) { return static_cast<Text *>(t)->is_module(at); }, stream);
  }
  // Without it, V8 compiles.
  void run() {
    if (looks) code = nt_find_code(shared ? std::string_view(shared->bytes) : text, module);
    if (!code.len) return task->Run();
    code.task = nt_consume_code(iso, nt_saved_code(code.bytes.get(), code.len));
    if (code.task) code.task->Run();
  }
  ~Ahead() {
    delete code.task;
    delete task;
    source()->~StreamedSource();
  }
  Ahead(const Ahead &) = delete;
};

namespace {
// For all runtimes. The threads end when nothing is left to do.
struct Queue {
  std::mutex lock;
  std::condition_variable done;
  std::deque<Ahead *> jobs;
  bool numbers = false, dates = false;  // a script will want them
  bool had_numbers = false, had_dates = false;
  int threads = 0, busy = 0;  // all, and those at work

  // Whether a thread is about to take it. It mostly begins within 100 us, so a page that didn't wait for it
  // compiled the script a second time.
  bool is_next(const Ahead *a) const {
    auto i = std::find(jobs.begin(), jobs.end(), a);
    return i != jobs.end() && i - jobs.begin() < threads - busy;
  }
};
// None on a single core, where one made the first page of a large app 6% slower.
int most_threads() {
  static const int n = std::min(nt_cores() - 1, 6);
  return n;
}
Queue &queue() {
  static Queue *q = new Queue;
  return *q;
}
bool start_thread();
// Whether the file is a bundle that starts an app: it has modules, and a function or a call behind them. Others leave their
// modules for later, as `(self.chunks=self.chunks||[]).push([[1],{2:(e,t,n)=>{…}}]);` does.
bool starts_modules(std::string_view text) {
  if (!nt_looks_bundled(text)) return false;
  text = text.substr(text.size() - std::min<size_t>(text.size(), 300));
  text = text.substr(0, text.rfind("\n//#"));
  auto trim = [&](std::string_view what) { text = text.substr(0, text.find_last_not_of(what) + 1); };
  trim("\n; ");
  if (!text.ends_with("}])")) return true;
  text.remove_suffix(3);
  trim("\n ,");
  return !text.ends_with('}');
}
// Has another thread get ready for what the script names, while this one compiles.
void look_for_locales(Queue &q, std::string_view text) {
  // All four names have `For` or `Loc` in them. Looking for each in the whole text took 2 ms for 4 MB, a tenth of that now.
  bool numbers = false, dates = false;
  constexpr size_t kBlock = 4096, kLongest = 18;
  for (size_t at = 0; at + kLongest < text.size() && !(numbers && dates); at += kBlock) {
    const char *s = text.data() + at;
    size_t n = std::min(kBlock, text.size() - at - 2);
    unsigned char hit = 0;
    for (size_t i = 0; i < n; i++) hit |= (s[i + 1] == 'o') & (((s[i] == 'F') & (s[i + 2] == 'r')) | ((s[i] == 'L') & (s[i + 2] == 'c')));
    if (!hit) continue;
    size_t from = at - std::min(at, kLongest);
    std::string_view near = text.substr(from, at + kBlock + kLongest - from);
    auto has = [&](std::string_view name) { return near.find(name) != near.npos; };
    numbers = numbers || has("NumberFormat") || has("toLocaleString");
    dates = dates || has("DateTimeFormat") || has("toLocaleDateString");
  }
  std::lock_guard<std::mutex> hold(q.lock);
  q.numbers |= numbers && !std::exchange(q.had_numbers, q.had_numbers || numbers);
  q.dates |= dates && !std::exchange(q.had_dates, q.had_dates || dates);
  if ((q.numbers || q.dates) && q.threads < most_threads() && start_thread()) q.threads++;
}
void *work(void *) {
  Queue &q = queue();
  std::unique_lock<std::mutex> hold(q.lock);
  while (!q.jobs.empty() || q.numbers || q.dates) {
    if (q.jobs.empty()) {
      auto find = std::exchange(q.numbers, false) ? nt_number_locales : nt_date_locales;
      if (find == nt_date_locales) q.dates = false;
      q.busy++;
      hold.unlock();
      find();
      hold.lock();
      q.busy--;
      continue;
    }
    Ahead *a = q.jobs.front();
    q.jobs.pop_front();
    a->state = Ahead::kRunning;
    q.busy++;
    hold.unlock();
    look_for_locales(q, a->text);
    a->run();
    hold.lock();
    a->state = Ahead::kDone;
    q.busy--;
    q.done.notify_all();
  }
  q.threads--;
  return nullptr;
}
// The parser recurses, and V8 thinks that it has 1 MB for that. A Mac gives threads half as much.
bool start_thread() {
  pthread_attr_t how;
  pthread_attr_init(&how);
  pthread_attr_setstacksize(&how, 4 << 20);
  pthread_attr_setdetachstate(&how, PTHREAD_CREATE_DETACHED);
#ifdef __APPLE__
  pthread_attr_set_qos_class_np(&how, QOS_CLASS_USER_INITIATED, 0);
#endif
  pthread_t t;
  bool ok = !pthread_create(&t, &how, work, nullptr);
  pthread_attr_destroy(&how);
  return ok;
}
// Whether nobody runs it, now or later.
bool withdraw(Ahead *a) {
  Queue &q = queue();
  std::lock_guard<std::mutex> hold(q.lock);
  if (a->state == Ahead::kRunning) return false;
  q.jobs.erase(std::remove(q.jobs.begin(), q.jobs.end(), a), q.jobs.end());
  return true;
}
constexpr size_t kMostText = 32 << 20;
}  // namespace

void nt_ahead_forget(nt_v8_rt *rt, bool only_old) {
  // Which page a script is for isn't known here. When a frame closes, those of the page around it are about to run,
  // and it compiled them again.
  auto old = std::chrono::steady_clock::now() - std::chrono::seconds(3);
  std::erase_if(rt->ahead, [&](Ahead *a) { return (!only_old || a->born < old) && withdraw(a) && (delete a, true); });
}
void nt_ahead_end(nt_v8_rt *rt) {
  if (rt->ahead.empty()) return;
  Enter e(rt);
  nt_ahead_forget(rt);
  while (!rt->ahead.empty()) {
    // A thread that needs a collection waits until this one has done it.
    nt_v8_run_task(rt);
    Queue &q = queue();
    {
      std::unique_lock<std::mutex> hold(q.lock);
      q.done.wait_for(hold, std::chrono::milliseconds(1));
    }
    nt_ahead_forget(rt);
  }
}
bool nt_ahead_take(nt_v8_rt *rt, const std::shared_ptr<const SharedText> &shared, std::string_view text, bool module, const std::function<void(v8::ScriptCompiler::StreamedSource *)> &use, Bytecode *code) {
  auto i = std::find_if(rt->ahead.begin(), rt->ahead.end(), [&](Ahead *a) { return a->module == module && a->shared == shared && (shared || a->text == text); });
  // This thread must not wait for one that still works, since that one may wait for a collection here.
  if (i == rt->ahead.end()) return false;
  Ahead *a = *i;
  if (!withdraw(a)) {
    // The caller compiles it too, and nobody waits for the other one.
    a->id = 0;
    return false;
  }
  rt->ahead.erase(i);
  bool is_done = a->state == Ahead::kDone;
  bool is_code = is_done && a->code.len;
  if (is_code) {
    *code = std::move(a->code);
    a->code.task = nullptr;
  } else if (is_done) {
    use(a->source());
  }
  delete a;
  return is_done && !is_code;
}

// What tells V8 to compile the modules of a bundle with it, or nothing where nobody would start them.
std::shared_ptr<void> nt_bundle_hints(nt_v8_rt *rt, std::string_view text, bool is_ascii, bool (**ask)(int, void *)) {
  if (rt->has_company ? !nt_looks_bundled(text) : !starts_modules(text)) return nullptr;
  *ask = [](int at, void *t) { return static_cast<Text *>(t)->is_module(at); };
  auto t = std::make_shared<Text>(text, is_ascii);
  t->GetNextChunk();
  return t;
}
// `name` is that of nt_v8_text_keep, or 0.
static void start_ahead(nt_v8_rt *rt, uint64_t id, uint64_t name, const uint8_t *text, size_t len, const uint8_t *url, size_t url_len, int32_t module) {
  // A recording wants to know what ran.
  if (most_threads() < 1 || len < NT_V8_LONG_SCRIPT || nt_recording()) return;
  std::string_view from(reinterpret_cast<const char *>(url), url_len);
  if (rt->known.has(from, module)) return;
  // It came before its element did.
  for (const Ahead *a : rt->ahead) if (a->id == id) return;
  Enter e(rt);
  // What nobody came for.
  size_t all = len;
  for (Ahead *a : rt->ahead) all += a->text.size();
  if (all > kMostText) nt_ahead_forget(rt);
  auto *a = new Ahead(rt->iso, id, module, name ? nt_kept_text(rt, name) : nt_share_text(rt, text, len), {reinterpret_cast<const char *>(text), len}, nt_is_noted(from));
  if (!a->task) { delete a; return; }
  rt->ahead.push_back(a);
  Queue &q = queue();
  std::lock_guard<std::mutex> hold(q.lock);
  // The longest first, or the others would all be done and wait for it.
  q.jobs.insert(std::find_if(q.jobs.begin(), q.jobs.end(), [&](Ahead *b) { return b->text.size() < a->text.size(); }), a);
  if (q.threads < most_threads() && start_thread()) q.threads++;
}
extern "C" {
void nt_v8_ahead(nt_v8_rt *rt, uint64_t id, const uint8_t *text, size_t len, const uint8_t *url, size_t url_len, int32_t module) { start_ahead(rt, id, 0, text, len, url, url_len, module); }
void nt_v8_ahead_kept(nt_v8_rt *rt, uint64_t id, uint64_t name, const uint8_t *url, size_t url_len) {
  if (auto text = nt_kept_text(rt, name)) start_ahead(rt, id, name, reinterpret_cast<const uint8_t *>(text->bytes.data()), text->bytes.size(), url, url_len, 1);
}
int32_t nt_v8_is_bundled(const uint8_t *text, size_t len, int32_t at) {
  Text t({reinterpret_cast<const char *>(text), len});
  t.GetNextChunk();
  return t.is_module(at);
}
// For both of those below. `mine` is the page's own question, which needs the script next.
static int32_t ask_ahead(nt_v8_rt *rt, uint64_t id, uint32_t wait_us, bool mine) {
  for (Ahead *a : rt->ahead) {
    if (a->id != id) continue;
    Queue &q = queue();
    std::unique_lock<std::mutex> hold(q.lock);
    // Nobody has begun it. A thread would compile all modules while the page waits, 18 ms more for 4 MB of which few run.
    // So the page compiles it, and then what runs.
    if (mine && a == rt->ahead.front() && a->state == Ahead::kQueued && !starts_modules(a->text)) std::erase(q.jobs, a);
    auto state = [&] { return a->state == Ahead::kQueued && q.is_next(a) ? Ahead::kRunning : a->state; };
    if (wait_us && state() == Ahead::kRunning) q.done.wait_for(hold, std::chrono::microseconds(wait_us));
    return state();
  }
  return 0;
}
int32_t nt_v8_is_ahead(nt_v8_rt *rt, uint64_t id, uint32_t wait_us) { return ask_ahead(rt, id, wait_us, false); }
int32_t nt_v8_waits_for_ahead(nt_v8_rt *rt, uint64_t id, uint32_t wait_us) { return ask_ahead(rt, id, wait_us, true) == Ahead::kRunning; }
void nt_v8_has_company(nt_v8_rt *rt, int32_t yes) { rt->has_company = yes != 0; }
int32_t nt_v8_starts_modules(const uint8_t *text, size_t len) { return starts_modules({reinterpret_cast<const char *>(text), len}); }
}
