#pragma once
// The shim is compiled against V8's headers and the platform's own C++ library, while the V8
// archive carries Chromium's libc++ under the inline namespace std::__Cr. A V8 function whose
// signature names a std type therefore does not link here (it never links wrongly). For those, the
// shim uses the C functions that rusty_v8 compiles into the archive (v8__*).
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "nt_v8.h"
#include "v8.h"
#include "v8-fast-api-calls.h"

using v8::Local;
using v8::Value;

struct World;
struct Group;
struct Inspector;

// What a wrapper's field names.
struct Identity {
  uint32_t iface = 0, id = 0, extra = 0;  // `extra` is a node's generation, or an object's interface
  bool is_node = false;
  uint8_t type = 0;  // a node's `nodeType`
  uint16_t only_by = 0;  // the operation of this node that kept `only`
  uint32_t at = 0;  // its place in nt_v8_rt::identities, once an object has it
  uint32_t only = 0;  // the slot, from 1, of the one value kept on a node's wrapper, see nt_v8_keep_on
};
struct Wrapper : Identity {
  v8::Global<v8::Object> handle;
  World *world;
  // Its neighbors in the ring of its tree. The wrapper's own field holds `next` too, for V8 to follow.
  Wrapper *next = this, *prev = this;
};
// Memory for wrappers, in blocks that are used again but not returned before the runtime ends. A page
// can make and drop them by the hundred thousand.
class WrapperPool {
 public:
  void *take() {
    if (!free_) grow();
    Cell *c = free_;
    free_ = c->next;
    return c;
  }
  void give(void *at) { free_ = new (at) Cell{free_}; }

 private:
  union Cell { Cell *next; alignas(Wrapper) char room[sizeof(Wrapper)]; };
  void grow() {
    size_t n = blocks_.size() < 6 ? size_t(64) << blocks_.size() : 4096;
    blocks_.emplace_back(new Cell[n]);
    for (size_t i = n; i--;) give(&blocks_.back()[i]);
  }
  Cell *free_ = nullptr;
  std::vector<std::unique_ptr<Cell[]>> blocks_;
};
// What names of style properties mean to the host, by the string itself: the name in `e.style.width = x` is the
// same string each time. Only its number is kept, never a value.
class StyleNames {
 public:
  struct Name { v8::Global<v8::String> string; uint32_t means[2] = {0, 0}; };
  // One of the two places of a string, which another one may have. Strings that the collector moved are learned
  // again.
  Name &at(Local<v8::String> s) {
    if (!all_) all_.reset(new Name[kCount]);
    size_t i = size_t(uint64_t(v8::internal::ValueHelper::ValueAsAddress(*s)) * 0x9e3779b97f4a7c15u >> 56);
    if (all_[i].string == s) return all_[i];
    size_t other = i ^ 1;
    return all_[other].string == s || all_[other].string.IsEmpty() || (++turn_ & 1) ? all_[other] : all_[i];
  }

 private:
  static constexpr size_t kCount = 256;
  std::unique_ptr<Name[]> all_;
  uint32_t turn_ = 0;
};
// How many worlds hold something, and whether its death was already queued.
struct Holders { uint32_t worlds; bool queued; };
// A table by key without memory for each entry: a page can make a style object or a rectangle for every
// element. Entries move when others come and go. The key ~0 is taken.
template <class V>
class Keyed {
 public:
  V *find(uint64_t key) {
    if (!count_) return nullptr;
    for (size_t i = home(key);; i = (i + 1) & mask()) {
      if (all_[i].key == key) return &all_[i].value;
      if (all_[i].key == kNone) return nullptr;
    }
  }
  // Makes the entry if there is none.
  V &at(uint64_t key) {
    if (V *old = find(key)) return *old;
    if ((count_ + 1) * 4 > all_.size() * 3) grow();
    count_++;
    size_t i = home(key);
    while (all_[i].key != kNone) i = (i + 1) & mask();
    all_[i].key = key;
    return all_[i].value;
  }
  void erase(uint64_t key) {
    V *old = find(key);
    if (!old) return;
    if (!--count_) { all_ = {}; return; }
    size_t hole = size_t(reinterpret_cast<Entry *>(reinterpret_cast<char *>(old) - offsetof(Entry, value)) - all_.data());
    // Those behind it move up, unless they are at home already.
    for (size_t i = (hole + 1) & mask(); all_[i].key != kNone; i = (i + 1) & mask())
      if (((i - home(all_[i].key)) & mask()) >= ((i - hole) & mask())) { all_[hole] = all_[i]; hole = i; }
    all_[hole] = {};
  }
  bool empty() const { return !count_; }
  // Any one of them, of which there must be some.
  V any() const {
    size_t i = 0;
    while (all_[i].key == kNone) i++;
    return all_[i].value;
  }

 private:
  static constexpr uint64_t kNone = ~0ull;
  struct Entry { uint64_t key = kNone; V value{}; };
  size_t mask() const { return all_.size() - 1; }
  size_t home(uint64_t key) const { return size_t((key ^ key >> 32) * 0x9e3779b97f4a7c15u >> 32) & mask(); }
  void grow() {
    std::vector<Entry> old(all_.empty() ? 16 : all_.size() * 2);
    old.swap(all_);
    for (Entry &e : old) {
      if (e.key == kNone) continue;
      size_t i = home(e.key);
      while (all_[i].key != kNone) i = (i + 1) & mask();
      all_[i] = e;
    }
  }
  std::vector<Entry> all_;
  size_t count_ = 0;
};

struct Method {
  nt_v8_rt *rt;
  uint32_t at;  // its place in nt_v8_rt::methods
  uint32_t kind, op, iface;
  std::string name;
  std::string args;  // one letter per declared argument
  uint32_t required;
  bool rest;
  double constant;
  bool waits;      // see nt_v8_member
  uint32_t radii;  // a bit for each argument that throws when it is negative
  std::vector<v8::CFunction> fast;  // what optimized code calls, which V8 reads from here
  char near;  // which calls the shim answers alone, see near_callback
};
// The nodes of a page, which the host lent with its last answer. They stay as they are while the script
// runs that got the answer: whatever enters the host or V8 again gives them back first.
struct Loan {
  const nt_v8_tree_node *nodes = nullptr;
  size_t count = 0;
  const World *owner = nullptr;  // of the script
  uint32_t world = UINT32_MAX;
};
struct Interface {
  Identity blank;              // of a new object whose constructor has not answered yet
  std::string name;
  int32_t parent;
  std::string setup;
  v8::Global<v8::FunctionTemplate> tmpl;  // empty until something needs it, see template_of
  bool has_window = false;     // the global object is one of these, or inherits from it
  uint8_t type = 0;            // the `nodeType` of its nodes
  Method *construct = nullptr;
  std::vector<Method *> members;  // everything but the constructor and the traps
  Method *traps[NT_V8_NAMED_KEYS + 1] = {};
};

struct Slot {
  v8::Global<v8::Data> value;
  v8::Global<v8::Object> owner;  // weak; what holds a value of keep_on: a map, or a node's wrapper
  uint32_t uses = 1, index = 0;
  bool live = false, root = true;
};
struct OwnScript { std::string source; v8::Global<v8::UnboundScript> script; };
struct Temp { uint32_t serial; const void *where; };

struct World {
  nt_v8_rt *rt;
  Group *group;
  uint32_t id;
  bool main;  // the first of its group
  std::string name;
  v8::Global<v8::Context> context;
  v8::Global<v8::Map> held;  // what the global object holds
  v8::Global<v8::Function> dom_exception;
  std::vector<bool> ready;  // interfaces that were set up here
  std::vector<v8::Global<v8::Object>> patterns;  // by interface: an object to copy, which no script sees
  v8::Global<v8::Object> own[2];  // the same for the `style` and the `classList` of a node
  std::vector<Wrapper *> nodes;  // by node id
  Keyed<Wrapper *> objects;
};
struct Failure {
  v8::Global<Value> value;
  std::string message, url, stack;
  uint32_t line = 0, column = 0;
};
struct Report { uint32_t kind = 0, world = 0; v8::Global<v8::Promise> promise; Failure failure; };
struct Attributes { std::string type, unknown; };
// A call of import() that waits for its module.
struct Import {
  uint32_t world;
  std::string specifier, referrer;
  Attributes with;
  v8::Global<v8::Promise::Resolver> promise;
};

struct Place { std::string url, function; };

// The worlds of one page. Node and object ids mean something only within one.
struct Group {
  uint32_t id, open = 0;
  nt_v8_page page;  // goes with every call from its scripts
  std::vector<World *> worlds;
  Keyed<Holders> object_holders;
  std::vector<uint64_t> dead_objects;
  std::vector<nt_v8_node> dead_nodes;
  std::deque<Report> reports;
  std::deque<Import> imports;
};
struct Frame {
  const Method *method;  // or NULL for a plain function
  World *world;
  v8::ReturnValue<Value> *rv;
  Local<v8::Object> fresh = {};  // the object under construction, until it has an identity
  uint32_t fresh_iface = 0;
  bool answered = false;
  Loan loan = {};
  Local<Value> self = {};  // what `serial` is a handle of
  uint32_t serial = 0;
  Frame *outer = nullptr;
  double *number = nullptr;  // where a number goes when V8 itself asked
  std::vector<nt_v8_val> read = {};  // what nt_v8_get handed out, dropped with the frame
};
struct Module {
  v8::Global<v8::Module> handle;
  uint32_t world;
  std::string url;                          // for import.meta
  std::vector<v8::Global<v8::Module>> to;  // until it is linked
  v8::Global<Value> json;                   // the export of a JSON module
};

// A std::shared_ptr of the archive's C++ library, which is not ours.
struct SharedStore { void *at, *count; };
struct nt_v8_packet {
  uint8_t *bytes = nullptr;
  size_t len = 0;
  std::vector<SharedStore> buffers;
  std::vector<v8::CompiledWasmModule *> modules;
  bool has_errors = false;
  ~nt_v8_packet();
};

// Calls that answer nothing, kept until the host has to run anyway: a head, then the arguments, for
// each. The head is `this`, with the number of arguments in `pad` and the operation in `handle`.
struct Waiting {
  static constexpr size_t kArgs = 1024, kText = 16384;
  World *world = nullptr;
  size_t count = 0, text_len = 0;
  std::unique_ptr<nt_v8_arg[]> args;
  std::unique_ptr<char[]> text;
};

// What nt_v8_watch.cc knows of a runtime. Other threads read the atomic parts, the watcher's own
// parts are under its lock.
struct Watch {
  std::atomic<uint64_t> turn{0};  // odd while V8 is entered, and never the same twice
  std::atomic<uint32_t> limit_ms{15000};
  std::atomic<bool> held{false};
  std::atomic<uint64_t> late{0};  // the turn to stop
  uint64_t seen = 0, asked = 0;   // the watcher's
  std::chrono::steady_clock::time_point since{};
  uint32_t depth = 0;             // the runtime's thread
  bool stopped = false;
};

// A long script or module that ran. Its compiled code, with every function that ran, stays when its
// page goes: a program that is tested loads the same bundle over and over. V8's own cache loses it with
// each full collection, and has none for modules.
struct Known {
  v8::Global<v8::String> source;
  std::string url;
  uint32_t line;
  // One of them.
  v8::Global<v8::UnboundScript> script;
  v8::Global<v8::UnboundModuleScript> module;
  // V8 binds a module to another page only by way of its serialized code.
  std::unique_ptr<v8::ScriptCompiler::CachedData> code;
};

struct nt_v8_rt {
  // The getter of `Event.isTrusted`, which every kind of event has as its own.
  v8::Global<v8::FunctionTemplate> trusted;
  int trusted_owner = -1;
  std::deque<Known> known;     // the most recent last
  Watch watch;
  v8::Isolate *iso = nullptr;  // starts with the first operation that needs it
  uint64_t heap_limit = 0;
  nt_v8_host host;
  uint64_t user;
  std::deque<Method> methods;  // stable addresses
  std::deque<Interface> interfaces;
  WrapperPool wrappers;
  std::vector<Identity *> identities{nullptr};
  std::vector<uint32_t> free_identities;
  // The world that called last, since it nearly always calls again.
  v8::Global<v8::Context> last_context;
  World *last_world = nullptr;
  StyleNames style_names;
  uint32_t own_iface[2] = {UINT32_MAX, UINT32_MAX};  // CSSStyleDeclaration and DOMTokenList, once a node has one
  std::deque<Identity> windows;    // global objects can outlive their world
  int32_t window = -1;
  bool has_global = false;     // the global object's template is complete
  v8::Global<v8::Context> spare;  // for the next world
  std::vector<std::unique_ptr<World>> worlds;
  std::deque<Slot> slots;
  std::vector<uint32_t> free_slots;
  uint64_t roots = 0;
  size_t live = 0;      // bytes in the heap after the last collection of closed worlds
  bool litter = false;  // a world was closed since
  std::vector<Temp> temps;
  uint32_t serial = 0;
  Loan loan;
  Frame *frame = nullptr;
  std::vector<OwnScript> own_scripts;
  int64_t broken = -1;  // the group whose host call failed last
  std::unordered_map<uint32_t, std::unique_ptr<Group>> groups;  // those with an open world
  std::unordered_multimap<int, Module> modules;  // by identity hash
  Import import;  // the one taken last, for its texts
  Failure failure;
  Report taken;
  std::string lent;
  Attributes lent_attributes;
  v8::Global<v8::ObjectTemplate> error_object;  // of DOMExceptions
  Place places[2];  // what nt_v8_caller and nt_v8_site_of lent
  Inspector *inspector = nullptr;
  nt_v8_pause pause = nullptr;
  std::deque<nt_v8_collection> collections;  // not taken yet, with times of steady_ns
  nt_v8_collection collecting = {};
  Waiting waiting;
};
void nt_send_waiting(nt_v8_rt *);

extern std::atomic<bool> nt_watch_awake;
void nt_watch_wake();
void nt_watch_add(nt_v8_rt *);
void nt_watch_remove(nt_v8_rt *);
// Tells the page whose script runs that it is about to be stopped.
void nt_report_stop(nt_v8_rt *, uint32_t ms, const char *text);
// Starts V8 for a runtime that has only noted its worlds so far.
void nt_wake(nt_v8_rt *);
inline v8::Isolate *nt_awake(nt_v8_rt *rt) {
  if (!rt->iso) nt_wake(rt);
  return rt->iso;
}

// Entered around everything that is not already inside a host call of the right world.
struct Enter {
  v8::Isolate::Scope isolate;
  v8::HandleScope handles;
  nt_v8_rt *rt;
  explicit Enter(nt_v8_rt *r) : isolate(nt_awake(r)), handles(r->iso), rt(r) {
    rt->loan = {};
    if (rt->watch.depth++) return;
    turn();
    if (!nt_watch_awake.load(std::memory_order_relaxed)) nt_watch_wake();
  }
  ~Enter() {
    // The host looks at what scripts did as soon as they are done.
    if (rt->waiting.count) nt_send_waiting(rt);
    if (--rt->watch.depth) {
      // The scripts further out end as well, or they could call the next one that never does.
      if (rt->watch.stopped) rt->iso->TerminateExecution();
      return;
    }
    turn();
    if (!rt->watch.stopped) return;
    // All of the script has unwound, so later ones may run.
    rt->watch.stopped = false;
    rt->iso->CancelTerminateExecution();
  }
  Enter(const Enter &) = delete;

 private:
  void turn() { rt->watch.turn.store(rt->watch.turn.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed); }
};

template <class T>
inline const void *raw(Local<T> v) {
  static_assert(sizeof(Local<T>) == sizeof(void *));
  const void *p;
  memcpy(&p, &v, sizeof p);
  return p;
}
// The other way, for what the archive's C functions return.
template <class T>
inline Local<T> local(const void *p) {
  Local<T> v;
  memcpy(static_cast<void *>(&v), &p, sizeof p);
  return v;
}
[[noreturn]] void nt_die(const char *);
World *nt_world(nt_v8_rt *, uint32_t);
inline v8::MaybeLocal<v8::String> nt_str(v8::Isolate *iso, const void *s, size_t n, v8::NewStringType t = v8::NewStringType::kNormal) {
  if (n > size_t(v8::String::kMaxLength)) return {};
  return v8::String::NewFromUtf8(iso, n ? static_cast<const char *>(s) : "", t, int(n));
}
// Whether a value is the wrapper of a node, and which. `v` points to where its handle does.
bool nt_node_of(const Value *v, nt_v8_node *);
Local<Value> nt_value(nt_v8_rt *, nt_v8_val);
void nt_inspector_world(nt_v8_rt *, World *, bool open);
void nt_inspector_free(nt_v8_rt *);
