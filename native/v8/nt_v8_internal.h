#pragma once
// The shim is compiled against V8's headers and the platform's own C++ library, while the V8
// archive carries Chromium's libc++ under the inline namespace std::__Cr. A V8 function whose
// signature names a std type therefore does not link here (it never links wrongly). For those, the
// shim uses the C functions that rusty_v8 compiles into the archive (v8__*).
#include <sys/mman.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <list>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "nt_v8.h"
#include "v8.h"
#include "v8-external-memory-accounter.h"
#include "v8-snapshot.h"
#include "v8-fast-api-calls.h"

// A function inside V8, by its full name, for the few that its interface leaves out.
#ifdef __APPLE__
#define NT_SYMBOL(name) __asm__("_" name)
#else
#define NT_SYMBOL(name) __asm__(name)
#endif

using v8::Local;
using v8::Value;

struct World;
struct Group;
struct Inspector;

// What a wrapper's field names. A page that shows a big table has a row like this for every node, so
// rows name each other by their places in nt_v8_rt::wrappers, which take half the room of pointers.
struct Identity {
  uint32_t id = 0, extra = 0;  // `extra` is a node's generation, or an object's interface
  uint16_t iface : 14 = 0, is_node : 1 = 0;
  uint16_t leaves : 1 = 0;  // while a tree splits, see split
  uint16_t only_by = 0;  // the operation of this node that kept `only`
  uint32_t only = 0;  // the slot, from 1, of the one value kept on a node's wrapper, see nt_v8_keep_on
};
struct Wrapper : Identity {
  uint32_t at = 0;  // its own place
  uint32_t world = 0;
  // Its neighbors in the ring of its tree. The wrapper's own field holds `next` too, for V8 to follow.
  uint32_t next = 0, prev = 0;
  v8::Global<v8::Object> handle;  // empty for a window and for an object under construction
};
static_assert(sizeof(Wrapper) == 40);
// Rows for wrappers, all in one range of addresses, so that a getter comes from a node's number to its
// wrapper with one step. The range takes memory only where rows were used. A page can make and drop them
// by the hundred thousand, so a block of rows without any goes back. Place 0 stays free.
class Wrappers {
 public:
  Wrappers() : rows_(static_cast<Row *>(map(nullptr, size_t(kMost) * sizeof(Row)))) {}
  ~Wrappers() { munmap(rows_, size_t(kMost) * sizeof(Row)); }
  Wrappers(const Wrappers &) = delete;
  Wrappers &operator=(const Wrappers &) = delete;
  Wrapper &operator[](uint32_t at) { return rows_[at].wrapper; }
  Wrapper *take() {
    if (blocks_.empty() || is_full(blocks_[current_])) next_block();
    Block &b = blocks_[current_];
    Row *rows = rows_ + size_t(current_) * kBlock;
    uint32_t i = b.free;
    if (i) b.free = rows[i - 1].next; else i = ++b.used;
    b.live++;
    auto *w = new (&rows[--i]) Wrapper;
    w->at = w->next = w->prev = current_ * kBlock + i;
    return w;
  }
  void give(Wrapper *w) {
    uint32_t at = w->at;
    w->~Wrapper();
    Block &b = blocks_[at / kBlock];
    // The current block is never in the list, and every other one with room is there once.
    if (is_full(b) && at / kBlock != current_) roomy_.push_back(at / kBlock);
    rows_[at].next = b.free;
    b.free = at % kBlock + 1;
    if (!--b.live && at / kBlock != current_) {
      b = {};
      // Fresh pages in place of the old ones, which go back at once on every system.
      map(rows_ + at / kBlock * kBlock, kBlock * sizeof(Row));
    }
  }

 private:
  static constexpr uint32_t kBlock = 2048;
  static constexpr uint32_t kMost = uint32_t(1) << 26;  // 2.5 GB of addresses
  union Row {
    Row() {}
    ~Row() {}
    Wrapper wrapper;
    uint32_t next;  // of the free ones in this block, from 1
  };
  static_assert(kBlock * sizeof(Row) % 16384 == 0);  // whole pages, also on a Mac
  struct Block { uint32_t used = 0, live = 0, free = 0; };
  static bool is_full(const Block &b) { return !b.free && b.used == kBlock; }
  static void *map(void *at, size_t size) {
    void *p = mmap(at, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE | (at ? MAP_FIXED : 0), -1, 0);
    if (p == MAP_FAILED) abort();
    return p;
  }
  void next_block() {
    if (roomy_.empty()) {
      if (blocks_.size() >= kMost / kBlock) abort();
      current_ = uint32_t(blocks_.size());
      blocks_.emplace_back();
    } else {
      current_ = roomy_.back();
      roomy_.pop_back();
    }
    Block &b = blocks_[current_];
    if (!current_ && !b.used) b.used = b.live = 1;
  }
  Row *rows_;
  std::vector<Block> blocks_;
  std::vector<uint32_t> roomy_;
  uint32_t current_ = 0;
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
    size_t i = size_t(uint64_t(v8::internal::ValueHelper::ValueAsAddress(*s)) * 0x9e3779b97f4a7c15u >> 54);
    if (all_[i].string == s) return all_[i];
    size_t other = i ^ 1;
    return all_[other].string == s || all_[other].string.IsEmpty() || (++turn_ & 1) ? all_[other] : all_[i];
  }

 private:
  static constexpr size_t kCount = 1024;  // twice as many as a computed style has names
  std::unique_ptr<Name[]> all_;
  uint32_t turn_ = 0;
};
// Where the wrapper of an object is, by the object's id and interface. An open table without anything to allocate for
// one of them, since each event and each list is an object that comes and goes. The key is in the row, and here is only
// a number made of it.
class ObjectTable {
 public:
  ObjectTable() = default;
  ObjectTable(const ObjectTable &) = delete;
  // The place in `rows`, or 0.
  uint32_t find(Wrappers &rows, uint32_t iface, uint32_t id) const {
    if (!count_) return 0;
    uint32_t mix = mixed(iface, id);
    for (size_t i = home(mix); all_[i].at; i = (i + 1) & mask_) {
      if (all_[i].mix != mix) continue;
      const Wrapper &w = rows[all_[i].at];
      if (w.id == id && w.extra == iface) return all_[i].at;
    }
    return 0;
  }
  // It must not be here yet.
  void add(const Wrapper &w) {
    if ((count_ + 1) * 4 > size() * 3) resize(size() ? size() * 2 : 16);
    count_++;
    put({mixed(w.extra, w.id), w.at});
  }
  void remove(const Wrapper &w) {
    if (!count_) return;
    size_t i = home(mixed(w.extra, w.id));
    while (all_[i].at != w.at) {
      if (!all_[i].at) return;
      i = (i + 1) & mask_;
    }
    // Those behind it move up, so that no search stops at the gap too early.
    for (size_t j = (i + 1) & mask_; all_[j].at; j = (j + 1) & mask_)
      if (((j - home(all_[j].mix)) & mask_) >= ((j - i) & mask_)) all_[std::exchange(i, j)] = all_[j];
    all_[i] = {};
    if (--count_ < size() / 16 && size() > 256) resize(size() / 4);
  }
  bool empty() const { return !count_; }
  std::vector<uint32_t> places() const {
    std::vector<uint32_t> r;
    for (size_t i = 0; i < size(); i++) if (all_[i].at) r.push_back(all_[i].at);
    return r;
  }

 private:
  struct Entry { uint32_t mix = 0, at = 0; };
  static uint32_t mixed(uint32_t iface, uint32_t id) { return id ^ iface * 0x9e3779b1u; }
  size_t home(uint32_t mix) const { return size_t(uint64_t(mix) * 0x9e3779b97f4a7c15u >> shift_); }
  size_t size() const { return all_ ? mask_ + 1 : 0; }
  void put(Entry e) {
    size_t i = home(e.mix);
    while (all_[i].at) i = (i + 1) & mask_;
    all_[i] = e;
  }
  void resize(size_t n) {
    size_t before = size();
    auto old = std::exchange(all_, std::make_unique<Entry[]>(n));
    mask_ = n - 1;
    shift_ = 64 - uint32_t(std::countr_zero(n));
    for (size_t i = 0; i < before; i++) if (old[i].at) put(old[i]);
  }
  std::unique_ptr<Entry[]> all_;
  size_t mask_ = 0, count_ = 0;
  uint32_t shift_ = 0;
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
  bool enumerable;  // of a late member
  uint32_t note;    // which NT_V8_NOTE it can wait as
  bool each;        // the group has a function that makes its members one by one
  bool follows;     // works on the page of its first argument, a node
  bool getter = false;  // a late member that is an accessor once it is here
  int32_t namesake = -2;  // the interface called like a late member, -1 for none, -2 before anybody asked
};
// What a call that waits needs of its method.
struct Quick { uint32_t op, radii; };
// The nodes of a page, which the host lent with its last answer. They stay as they are while the script
// runs that got the answer: whatever enters the host or V8 again gives them back first.
struct Loan {
  const nt_v8_tree_node *nodes = nullptr;
  size_t count = 0;
  const nt_v8_element *elements = nullptr;
  const nt_v8_attr *attrs = nullptr;
  const uint8_t *values = nullptr;
  uint32_t rules = 0;  // see nt_v8_lend_tree
  const uint32_t *ids = nullptr;
  size_t id_count = 0;
  // The nodes of one list: every `step`th of these numbers is an id.
  const uint32_t *list = nullptr;
  uint32_t step = 0, list_at = 0;  // Wrapper::at of the list
  size_t list_count = 0;
  const World *owner = nullptr;  // of the script
  uint32_t seat = UINT32_MAX;  // the owner's, or one that no wrapper has
  // `document.activeElement` when the host was last asked, 0 for null.
  uint32_t active = kNotAsked;
  static constexpr uint32_t kNotAsked = UINT32_MAX;
  // The `length` of one computed style: of which node and pseudo-element, as style_kind has it.
  uint32_t styled = 0, styled_kind = 0, styled_length = 0;
  // The style of each node, by its id, while no style is out of date, see nt_v8_lend_styles.
  const uint32_t *styles = nullptr;
  size_t style_count = 0;
  uint32_t style_stamp = 0;
  // A bit for each node that surely has no `::before` or `::after`, or none.
  const uint64_t *bare = nullptr;
  size_t bare_count = 0;
  // See nt_v8_lend_states, and whose they are: frames share a runtime.
  struct States { uint32_t bits = 0, focus = 0; const Group *of = nullptr; } states;
  // See nt_v8_lend_room. Without generations there is none.
  struct Room { const uint32_t *free = nullptr, *generations = nullptr; size_t free_count = 0, slots = 0; uint32_t floor = 0; } room;
  // Whose text nt_v8_rt::said has, which only what changes nothing leaves as it is.
  uint32_t said = 0, said_op = 0;
  uint64_t call = 0;  // the number of the call to the host that lent it, see Host
};
// What computed styles say, by style and property, so that the elements of a page, which share few styles, cost one
// call to the host for each value and not one for each element. The strings are internalized: scripts compare them.
class StyleWords {
 public:
  struct Word { v8::Global<v8::String> text; uint32_t style = 0, prop = 0, stamp = 0; };
  // The place of this value, which another one may have.
  Word &at(uint32_t style, uint32_t prop) {
    if (!all_) all_.reset(new Word[kCount]);
    return all_[(style * 31 + prop) * 0x9e3779b1u >> 23];
  }

 private:
  static constexpr size_t kCount = 512;
  std::unique_ptr<Word[]> all_;
};
struct Interface {
  uint32_t blank = 0;          // the identity of a new object whose constructor has not answered yet
  std::string name;
  int32_t parent;
  std::string_view setup;      // a part of the program, or in setup_kept
  std::string setup_kept;
  v8::Global<v8::FunctionTemplate> tmpl;  // empty until something needs it, see template_of
  bool is_worker = false;      // pages don't have it
  bool has_window = false;     // the global object is one of these, or inherits from it
  uint8_t type = 0;            // the `nodeType` of its nodes
  Method *construct = nullptr;
  std::vector<Method *> members;  // everything but the constructor and the traps
  Method *traps[NT_V8_INDEX_SET + 1] = {};
};

struct Slot {
  v8::Global<v8::Data> value;  // empty for one of keep_on, which is where `keeper` says
  uint32_t uses = 1, index = 0;
  uint32_t keeper = 0;  // the wrapper with the only value of its node, or a Shelf when `place` is not 0
  uint16_t by = 0;  // the operation that kept it on a node, as in Identity::only_by
  uint8_t place = 0;
  bool live = false, root = true;
};
// Values that nt_v8_keep_on ties to their owner's life. They are in the fields of an object that only the owner
// refers to, so all of them cost V8 one weak handle, and not two for each. A full shelf is followed by another, which
// refers to it in turn.
struct Shelf {
  static constexpr int kAt = 0, kOlder = 1, kFirst = 2, kRoom = 14, kFields = kFirst + kRoom;
  v8::Global<v8::Object> it;  // weak
  uint32_t at = 0;
  uint32_t older = 0, newer = 0;  // 0 for none
  uint32_t used = 0;              // a bit for each place
  uint32_t handlers = 0;          // and for those with what `onclick = f` and the like kept
  uint32_t slots[kRoom] = {};
};
struct OwnScript { std::string source; v8::Global<v8::UnboundScript> script; };
struct Temp { uint32_t serial; const void *where; };

// A class written in JavaScript whose objects a structured clone keeps, see nt_v8_clone_maker.
struct Clonable { std::string name; v8::Global<v8::Object> prototype; v8::Global<v8::Function> save, make; };
struct Tried { std::string url; int line = 0, column = 0; std::string what; };
struct World {
  nt_v8_rt *rt;
  Group *group;
  uint32_t id;
  uint32_t seat = 31;  // from its globals on, see nt_v8_rt::seats
  int32_t told_as = 0;  // its number for V8's inspector, which clients may know before it has globals
  int64_t told_names[2] = {};  // and its other number, see nt_inspector_tell
  bool main;  // the first of its group
  bool worker = false;
  bool bequeaths = false;  // see nt_v8_bequeath
  bool shares_memory = false;  // see nt_v8_share_memory
  std::string name;
  World *friend_of = nullptr;  // whose objects its scripts may use, until both have globals
  v8::Global<v8::Value> friend_token;  // that of a friend who closed before
  v8::Global<v8::Context> context;
  v8::Global<v8::Object> window;  // its global object, once `defaultView` answered with it and until it is detached
  bool is_outermost = false;  // its `parent` answered with itself, which is then so for good
  v8::Global<v8::Object> held;  // the newest Shelf of the global object
  v8::Global<v8::Function> dom_exception;
  std::vector<Clonable> clonable;
  v8::Global<v8::Function> cloner;  // see nt_v8_mark_hosted
  v8::Global<v8::Function> stand_in;  // asks the host for what a window of another origin shows here
  std::vector<bool> ready;  // interfaces that were set up here
  std::vector<std::pair<uint32_t, v8::Global<v8::Value>>> same;  // by member, see same_called
  bool bars_code = false;    // `eval` fails here, see nt_v8_code_limit
  bool bars_wasm = false, watches_wasm = false;
  v8::Global<v8::Function> trust;  // what becomes of a text before it is compiled, see nt_v8_code_trust
  std::vector<Tried> barred;  // who tried, or did where that is only watched
  uint64_t loaded = 0;      // the groups of late members that are here, one bit each
  // What the parts could not define on frozen objects, by Method::at, and what stands in for `Object` and `Reflect` while one loads.
  std::unordered_map<uint32_t, v8::Global<v8::Object>> unplaced;
  v8::Global<v8::Object> shadows;
  uint64_t closed_groups = 0;  // the parts that load with them
  std::unordered_map<uint32_t, v8::Global<v8::Function>> makers;  // by group, see Method::each
  std::vector<v8::Global<Value>> stand_ins;  // by interface: what its setup put in its place, or nothing
  std::vector<v8::Global<v8::Object>> patterns;  // by interface: an object to copy, which no script sees
  v8::Global<v8::Object> own[5];  // the same by Own
  size_t born = 0;  // the heap's size when it was opened, or what a collection since has left of that
  // What nt_v8_terms gave the scripts here, each once, with its place. A script has only the place, because V8
  // compares that before it takes a script that it already knows, and keeps those for long. A policy's nonce is
  // another one each time, so each load of a page compiled all its scripts again and left them behind.
  std::vector<std::pair<uint32_t, std::string>> terms;
  size_t ended = 0;  // wrappers of nodes that went since give_back made `nodes` smaller
  // By node id: the slot that V8 keeps for the wrapper's handle, or null. So a getter goes from a node to
  // its object without the row, whose place the object knows.
  std::vector<v8::internal::Address *> nodes;
  ObjectTable objects;
  std::vector<nt_v8_change> records;  // by their number, see nt_v8_records
};
struct Failure {
  v8::Global<Value> value;
  std::string message, url, stack;
  uint32_t line = 0, column = 0, script = 0;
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

// JavaScript's strings for the names of one page. The page keeps an atom and its text for good, so nothing
// here ever goes out of date. A string is made when a script first reads the name.
struct Names {
  std::vector<v8::Global<v8::String>> plain, upper;  // by atom
  // The other way, for the names of attributes that scripts ask for. An open table, by V8's own hash.
  // atom[1] is for HTML elements. As a selector the text may also be the name of a tag or a class, see nt_v8_learn_selector.
  struct Asked { v8::Global<v8::String> text; int hash = 0; uint32_t atom[2] = {}, wanted = 0, bound = 0; };
  std::vector<Asked> asked;
  size_t asked_count = 0;
  StyleWords words;
};

// The worlds of one page. Node and object ids mean something only within one.
struct Group {
  uint32_t id, open = 0;
  // Of a document in a frame: the group of the outermost page, whose inspector sessions see this one too,
  // and the frame's number there.
  uint32_t root = 0, frame = 0;
  nt_v8_page page;  // goes with every call from its scripts
  std::vector<World *> worlds;
  Names names;
  std::vector<nt_v8_object> dead_objects;  // no world held them any more
  bool may_enqueue = false;  // see nt_v8_let_enqueue
  bool may_repeat = false;  // one of `dead_objects` may have got a wrapper again and lost it, so it can be there twice
  std::vector<nt_v8_node> dead_nodes;
  std::deque<Report> reports;
  std::deque<Import> imports;
};
// The way to the host. Any call can change the tree and so move its tables, even one that sets a style: that can be an
// element's first attribute. So each call ends what was lent before, and only the host can lend again.
class Host {
  nt_v8_host f = nullptr;
  uint64_t calls = 0;
public:
  void operator=(nt_v8_host to) { f = to; }
  int32_t operator()(const nt_v8_call *call, const nt_v8_arg *args, size_t argc, const uint8_t *text, size_t text_len);
  uint64_t call() const { return calls; }
  // For a question that has nothing to do with any tree: what was lent stays.
  int32_t ask_clock(const nt_v8_call *call) { return f(call, nullptr, 0, reinterpret_cast<const uint8_t *>(""), 0); }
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
  // What the host throws. V8 hears of it when the host is done, since asking it for anything before loses it.
  Local<Value> thrown = {};
  bool promises = false;  // what is thrown rejects a promise
};
struct Key {
  std::string text;
  v8::Global<v8::String> name;
};
struct Module {
  v8::Global<v8::Module> handle;
  uint32_t world;
  std::string url;                          // for import.meta
  std::string base;                         // where its imports start from, if that isn't the address
  std::vector<v8::Global<v8::Module>> to;  // until it is linked
  v8::Global<Value> json;                   // the export of a JSON module
};

// A std::shared_ptr of the archive's C++ library, which is not ours.
struct SharedStore { void *at, *count; };
struct nt_v8_packet {
  uint8_t *bytes = nullptr;
  size_t len = 0;
  std::vector<SharedStore> buffers;
  std::vector<SharedStore> shared;  // of each `SharedArrayBuffer`
  std::vector<v8::CompiledWasmModule *> modules;
  std::vector<uint32_t> copied;  // ids of the `ImageBitmap`s in it that do not move
  bool has_errors = false;
  std::vector<std::unique_ptr<nt_v8_packet>> described;  // what `clone` said of objects
  mutable std::vector<uint8_t> bundle;                    // for nt_v8_packet_bytes
  ~nt_v8_packet();
};

// Calls that answer nothing, kept until the host has to run anyway, in the form of NT_V8_WAITING.
struct Waiting {
  static constexpr size_t kRecords = 1024, kText = 16384;
  World *world = nullptr;
  size_t count = 0, text_len = 0;
  std::unique_ptr<nt_v8_arg[]> records;
  std::unique_ptr<char[]> text;
  // All of them are changes to nodes of Fresh, which the next call in short form can take along.
  bool notes = false;
  // And listeners of them are among these, so the next call doesn't take them along.
  bool mixed = false;
  void prepare() {
    if (records) return;
    records.reset(new nt_v8_arg[kRecords]);
    text.reset(new char[kText]);
  }
};
// Elements that a script made last, while nothing else could learn of them: no other call reached the host
// since, so nothing observes them, and only the shim's own calls gave them a parent or children. What the
// script does to them then can't fail or run a script, and waits until the host is needed.
struct Fresh {
  static constexpr uint32_t kMost = 256;
  // Whether it has a parent, anything below it, and an element below it, and whether the host changed it since.
  struct One { uint32_t id = 0, round = 0; bool placed = false, filled = false, parent = false, changed = false, is_svg = false, is_text = false; };
  World *world = nullptr;
  uint32_t round = 1;  // of those that count
  One all[kMost];  // by id, where a later one takes the place of another
  bool lost = false;  // one that counted
  void clear() {
    lost = false;
    if (!++round) for (One &one : all) one.round = 0;
    round += !round;
  }
  void add(World *w, uint32_t id, bool is_svg, bool is_text = false) {
    if (world != w) clear();
    world = w;
    One &one = all[id % kMost];
    lost = lost || (one.round == round && one.id != id);
    one = {};
    one.id = id, one.round = round, one.is_svg = is_svg, one.is_text = is_text;
  }
  One *find(const World *w, uint32_t id) {
    One &one = all[id % kMost];
    return w == world && one.id == id && one.round == round ? &one : nullptr;
  }
};
// Values that were right for a property, by its number and text: an element that nobody knows can get them later. Each
// has one place, which another one may have.
class Styles {
 public:
  static constexpr uint32_t kLongest = 32;
  bool has(uint32_t means, const uint8_t *text, uint32_t len) {
    if (!all_ || len > kLongest) return false;
    const One &one = at(means, text, len);
    return one.means == means && one.len == len && !memcmp(one.text, text, len);
  }
  void add(uint32_t means, const uint8_t *text, uint32_t len) {
    if (len > kLongest) return;
    if (!all_) all_.reset(new One[kCount]);
    One &one = at(means, text, len);
    one.means = means, one.len = len;
    memcpy(one.text, text, len);
  }

 private:
  static constexpr size_t kCount = 256;
  struct One { uint32_t means = 0, len = 0; uint8_t text[kLongest]; };
  One &at(uint32_t means, const uint8_t *text, uint32_t len) {
    uint64_t h = means * 0x9e3779b97f4a7c15u + len;
    for (uint32_t i = 0; i < len; i++) h = (h ^ text[i]) * 0x100000001b3u;
    return all_[(h ^ h >> 32) % kCount];
  }
  std::unique_ptr<One[]> all_;
};

// The names of elements that the host made as PLAIN, and the interface of each. Whether they do is the name's own.
struct Tags {
  static constexpr size_t kLongest = 16;
  struct One { uint64_t lo = 0, hi = 0; uint32_t iface = 0; bool is_svg = false; };
  One all[128];
  uint32_t text_iface = 0;  // of text nodes, or 0
  // The place of this name, which another one may have.
  One &at(uint64_t lo, uint64_t hi, bool is_svg) { return all[((lo ^ hi * 31 ^ uint64_t(is_svg)) * 0x9e3779b97f4a7c15u) >> 57]; }
};

// What nt_v8_watch.cc knows of a runtime. Other threads read the atomic parts, the watcher's own
// parts are under its lock.
struct Watch {
  std::atomic<uint64_t> turn{0};  // odd while V8 is entered, and never the same twice
  std::atomic<uint32_t> limit_ms{15000};
  std::atomic<bool> held{false};
  std::atomic<uint64_t> late{0};  // the turn to stop
  std::atomic<uint32_t> ask_ms{0};
  std::atomic<uint32_t> ran_ms{0};  // how long the turn that is asked about has run
  std::atomic<bool> asking{false};  // the script hasn't come to the question yet
  uint64_t seen = 0, asked = 0;   // the watcher's
  std::chrono::steady_clock::time_point since{}, asked_at{};
  uint32_t depth = 0;             // the runtime's thread
  bool stopped = false;
};

// What nt_v8_snapshot writes: this, a Kept for each interface, and V8's own blob.
struct Snapshot {
  uint64_t magic, table;  // of the interfaces that it was made with
  uint32_t interfaces, dom_exception;
};
// `tmpl` and `dom_exception` are places in the blob plus one, or 0.
struct Kept { uint32_t tmpl, ready; };
// A long script or module that ran. Its compiled code, with every function that ran, stays when its
// page goes: a program that is tested loads the same bundle over and over. V8's own cache loses it with
// each full collection, and has none for modules. Those are here whatever their length: a runner of tests loads the
// same hundreds of short ones into a new frame for each file.
// The text of a long script, see nt_v8_sources.cc.
constexpr size_t kShareText = 2 << 10;
struct Shared;
struct SharedText {
  std::shared_ptr<const Shared> all;
  std::string_view bytes;
  size_t code;   // the first so many bytes are what V8 compiles, and after them comes at most a source map
  size_t map_end;  // where the address of that ends
  size_t units;  // of UTF-16 in the code
  bool is_ascii, is_latin;
};
class Widened;
// Bytecode of an earlier run, for as long as V8 reads it. `task` is V8's, when another thread has read it already.
struct Bytecode {
  std::unique_ptr<uint8_t[]> bytes;
  size_t len = 0;
  v8::ScriptCompiler::ConsumeCodeCacheTask *task = nullptr;  // V8 deletes it with its source
  bool was_asked = false;
};
// Where some lines of a long text are, for [[nt_line_of]]. Filled as far as it was asked.
struct LineMark {
  size_t at, units, lines, begin;
};
struct LineMarks {
  std::vector<LineMark> all;
  bool is_odd = false;  // it has other ends of lines than `\n`
};
struct Known {
  std::shared_ptr<const SharedText> text;
  std::string own;  // the text, if it is too short to be shared
  std::string url;
  uint32_t line;
  uint32_t terms;  // see World::terms
  uint32_t world;  // the last that a module was made for
  size_t units;    // of the source, as V8 counts
  v8::Global<v8::String> source;  // while they are recorded
  // One of them.
  v8::Global<v8::UnboundScript> script;
  v8::Global<v8::UnboundModuleScript> module;
  LineMarks marks{};
  bool is_saved = false;  // it came with bytecode
  bool is_driver = false;  // what Playwright sends to each document, see run_again
};
struct KnownScripts {
  std::list<Known> all;  // the most recent last
  std::unordered_multimap<std::string_view, std::list<Known>::iterator> by_url;
  size_t units = 0;

  // Without a `line`, one from anywhere in the file counts.
  bool has(std::string_view url, bool module, std::optional<uint32_t> line = {}) const {
    auto [i, end] = by_url.equal_range(url);
    return std::any_of(i, end, [&](const auto &k) { return k.second->script.IsEmpty() == module && k.second->line == line.value_or(k.second->line); });
  }
  void forget_first();
};

struct Ahead;
struct nt_v8_rt {
  // The getter of `Event.isTrusted`, which every kind of event has as its own.
  v8::Global<v8::FunctionTemplate> trusted;
  KnownScripts known;
  std::vector<Widened *> widened;
  bool shows_sources = false;  // a driver has asked for scripts or their coverage, so V8 gets them whole
  std::vector<Ahead *> ahead;  // scripts that other threads compile, see nt_v8_ahead
  bool has_company = true;     // see nt_v8_has_company
  uintptr_t stack_limit = 0;   // what V8 was last told, see Room
  Watch watch;
  v8::Isolate *iso = nullptr;  // starts with the first operation that needs it
  uint64_t heap_limit = 0;
  bool may_wait = false;  // see nt_v8_may_wait
  int32_t stops = 0;  // how many scripts were stopped
  Host host;
  uint64_t user;
  std::deque<Method> methods;  // stable addresses
  uint64_t table = 0xcbf29ce484222325;  // the sum of all interfaces and methods, see `note`
  std::vector<Quick> quick;    // by the place of a method
  std::deque<Interface> interfaces;
  Wrappers wrappers;
  // The world that called last, since it nearly always calls again.
  v8::Global<v8::Context> last_context;
  World *last_world = nullptr;
  StyleNames style_names;
  std::array<v8::Global<v8::String>, 3> record_types;  // by nt_v8_change::type
  std::vector<v8::Global<v8::String>> computed_names;  // what a computed style lists, as far as somebody asked, without custom properties
  uint32_t own_iface[5] = {UINT32_MAX, UINT32_MAX, UINT32_MAX, UINT32_MAX, UINT32_MAX};  // by Own, once there is one
  int32_t window = -1;
  bool hosted = false;         // nt_v8_mark_hosted was called
  int32_t location = -1;
  uint32_t class_name = 0;     // the atom of `class`, the same in every page
  v8::Global<v8::String> node_names[9];  // by nt.dom.Kind, of nodes without a name of their own
  std::vector<v8::Global<v8::Object>> loosened;  // see fasten
  v8::Global<v8::String> said;      // the text of a node that a script read last, see Loan::said
  bool has_said = false;            // it is kept, which only pays while scripts read texts more than once
  int repeats = 0;                  // how likely that is
  v8::Global<v8::String> none;      // that word
  Local<v8::String> asked_name;     // what the current call asks for, see nt_v8_wants_name
  bool has_global = false;     // the global object's template is complete
  v8::ExternalMemoryAccounter outside;  // see nt_v8_weigh
  int64_t weight = 0, light = 0;        // its bytes, now and after the last collection that they started
  std::vector<std::vector<Method *>> late;  // by group
  const Method *late_now = nullptr;  // the late member that scripts are being given
  bool probe = false;            // is_stand_in asks
  const Method *probed = nullptr;
  const Snapshot *snapshot = nullptr;  // what new worlds are copied from
  v8::StartupData blob = {};           // V8's part of it
  v8::SnapshotCreator *recorder = nullptr;   // while the snapshot is made
  v8::Global<v8::Context> spare;  // for the next world
  std::vector<std::unique_ptr<World>> worlds;
  std::deque<Slot> slots;
  std::vector<uint32_t> free_slots;
  std::deque<Shelf> shelves;  // 0 stays free
  std::vector<uint32_t> free_shelves;
  uint32_t filling = 0;  // the shelf that got a value last
  v8::Global<v8::ObjectTemplate> shelf;
  uint64_t roots = 0;
  bool has_collected = false;  // all of the heap, by itself since the last time that was asked for here
  size_t live = 0;      // bytes in the heap at the last collection that was started here
  size_t unlittered = 0;  // the heap's size after the last collection of closed worlds
  size_t kept = 0;        // the same if that was a small heap and had freed little, else 0
  size_t clears = 0;      // V8 marks on its other threads to collect closed worlds, and this much was too much
  bool is_marking = false;  // for a full collection
  size_t cleaned = 0;   // the heap's size after the last nt_v8_collect
  size_t left = 0;      // the same after the last full collection, whoever began it
  bool is_littered = false; // whether the last scavenge left much more than the little that was alive
  bool is_emptied = false;  // whether a collection just found most of the heap dead
  bool is_messy = false;    // whether the last one since the load did
  uint64_t next_sweep = 0;  // no collection begins before this only because of that
  uint64_t piled_at = 0;    // when the last scavenge left so much that a full collection would pay, or 0
  uint64_t next_early = 0;  // none begins before this only because of that
  bool is_loading = false;
  std::unordered_map<uint32_t, std::vector<v8::Eternal<v8::String>>> name_lists;  // see nt_v8_names_in
  std::array<Key, 256> keys;  // names of properties that the host has read lately
  size_t bare = SIZE_MAX / 4;  // the smallest that the heap was after a collection of closed worlds, since the last without compiled scripts
  bool litter = false;  // a world was closed since
  // Closed worlds, until a collection for them, and what each may have left: how much the heap grew while it was open.
  struct Closed { v8::Global<v8::Context> context; size_t weight; bool tried; };  // weak, and whether one left it
  std::vector<Closed> closed;
  bool is_held = false;  // the last such collection left one of them, and is worth a second try
  bool ends = false;  // it is being freed
  std::vector<Temp> temps;
  uint32_t serial = 0;
  // One bit for each number that an open world with globals has to itself, so that wrappers can name theirs in a few
  // bits. A world that finds none left asks the host for everything.
  static constexpr uint32_t kSeats = 31;
  uint32_t seats = 1u << kSeats;
  Loan loan;
  Loan noted;  // while notes wait, the one before them: still right for all but the nodes of Fresh
  Frame *frame = nullptr;
  // The call in short form that the host is in, see quick_called, and its answer.
  World *short_world = nullptr;
  uint32_t traces = 0;  // numbers given for NT_V8_TRACE_NUMBER
  int64_t acts_for = -1;
  uint32_t changed = 0, made_iface = 0;
  nt_v8_node made{};
  Fresh fresh;
  Tags tags;
  Styles sure_styles;
  uint32_t handed = 0;  // ids of Loan::room that notes took
  std::vector<OwnScript> own_scripts;
  std::string terms;  // for the script that is compiled next
  // The place in World::terms by what a script's terms are but for the nonce. Without this it depended on which
  // of them a page's first script had, and a page that loaded in another order compiled everything again.
  std::unordered_map<std::string, uint32_t> term_places;
  bool keeps_state = false;  // whether a page has [[nt_v8_task_state]]
  int64_t broken = -1;  // the group whose host call failed last
  bool shares = false;        // scripts of one page reach into another, as with frames
  World *asked = nullptr;     // while such a runtime converts arguments: whose member is called
  std::unordered_map<uint32_t, std::unique_ptr<Group>> groups;  // those with an open world
  std::unordered_multimap<int, Module> modules;  // by identity hash
  Import import;  // the one taken last, for its texts
  Failure failure;
  Report taken;
  v8::Global<v8::StackTrace> thrown_at;  // of the last failure that was no error object
  std::string lent;
  Attributes lent_attributes;
  v8::Global<v8::FunctionTemplate> worker_scope;  // of a worker's global object, whose prototype is not the window's
  v8::Global<v8::ObjectTemplate> error_object;  // of DOMExceptions
  Place places[2];  // what nt_v8_caller and nt_v8_site_of lent
  Inspector *inspector = nullptr;
  nt_v8_pause pause = nullptr;
  std::deque<nt_v8_collection> collections;  // not taken yet, with times of steady_ns
  nt_v8_collection collecting = {};
  bool dropped_much = false;  // since the last nt_v8_give_back
  bool saves_memory = false;
  v8::Eternal<v8::String> words[7];  // what word_of answers
  v8::Eternal<v8::String> listen_names[4];  // what listen_later reads, made when first needed
  uint32_t hearing = 0;  // listeners that run, see nt_v8_hear
  bool has_pool = false;  // a collection since the last nt_v8_empty_pool
  // See nt_v8_give_way. Until `patient_until` a collection that nt_v8_start_marking began can wait.
  uint64_t patient_until = 0, quiet_until = 0;
  // See nt_v8_stay. Whether its thread has entered the isolate for good.
  bool stays = false, is_in = false;
  Waiting waiting;
};
void nt_send_waiting(nt_v8_rt *);
void nt_begin_notes(nt_v8_rt *, World *);
// Drops what other threads have compiled or not begun with. nt_ahead_end waits for the rest.
void nt_ahead_forget(nt_v8_rt *, bool only_old = false);  // or only what nobody came for in 3 s
void nt_ahead_end(nt_v8_rt *);
// Hands over a script that another thread has compiled. False if none has.
bool nt_ahead_take(nt_v8_rt *, const std::shared_ptr<const SharedText> &shared, std::string_view text, bool module, const std::function<void(v8::ScriptCompiler::StreamedSource *)> &use, Bytecode *code);

extern std::atomic<bool> nt_watch_awake;
void nt_watch_wake();
void nt_watch_add(nt_v8_rt *);
void nt_watch_remove(nt_v8_rt *);
// Tells the page whose script runs that it is about to be stopped.
void nt_report_stop(nt_v8_rt *, uint32_t ms, const char *text);
// The world of the script that runs now. The caller has a handle scope.
World *nt_running_world(v8::Isolate *);
// Starts V8 for a runtime that has only noted its worlds so far.
void nt_wake(nt_v8_rt *);
inline v8::Isolate *nt_awake(nt_v8_rt *rt) {
  if (!rt->iso) nt_wake(rt);
  return rt->iso;
}

// Scripts may run again after one was stopped. V8 may have thrown away all queued microtasks, which hosts
// notice by the count.
inline void nt_go_on(nt_v8_rt *rt) {
  rt->iso->CancelTerminateExecution();
  rt->stops = (rt->stops + 1) & 0x3fffffff;
}

// Entered around everything that is not already inside a host call of the right world.
// How many processors this process may keep busy.
int nt_cores();

// nt_v8_code.cc. The bytes are borrowed until V8 has compiled.
bool nt_recording();
// Whether the next start of the program should have bytecode for this script, which this process then tells about.
bool nt_is_noted(std::string_view url);
// Tells of a position whether the function there is a module of a bundle, see `Text` in nt_v8_ahead.cc.
std::function<bool(int)> nt_bundle_modules(std::string_view text);
bool nt_looks_bundled(std::string_view text);
std::shared_ptr<void> nt_bundle_hints(nt_v8_rt *, std::string_view text, bool is_ascii, bool (**ask)(int, void *));
// Whether there is bytecode of earlier runs at all, and that of a script with this text. On any thread, once the first was asked.
bool nt_has_code();
Bytecode nt_find_code(std::string_view text, bool module);
v8::ScriptCompiler::CachedData *nt_saved_code(const uint8_t *code, size_t len);
void nt_count_code(const v8::ScriptCompiler::CachedData *code);

// Where scripts of this thread have to stop, so that a host call at the very end still has stack.
uintptr_t nt_stack_floor();

// Gives scripts as much stack as Chromium's from where they are entered. V8 measures from where the
// isolate was made, so our own frames would count as the page's: an event that a host call sends stands
// on top of that call and all of its callers.
struct Room {
  static constexpr uintptr_t kScripts = 984 * 1024, kSlack = 128 * 1024;
  nt_v8_rt *rt;
  uintptr_t outer = 0;
  explicit Room(nt_v8_rt *r) : rt(r) {
    auto here = reinterpret_cast<uintptr_t>(this);
    auto limit = std::max(here - kScripts, nt_stack_floor()), now = rt->stack_limit;
    if (now && limit <= now + (rt->watch.depth ? 0 : kSlack) && now <= limit + kSlack) return;
    if (rt->watch.depth && limit > now) return;
    if (rt->watch.depth) outer = now;
    set(limit);
  }
  ~Room() { if (outer) set(outer); }
  Room(const Room &) = delete;

 private:
  void set(uintptr_t limit) { rt->iso->SetStackLimit(rt->stack_limit = limit); }
};

// V8 takes a lock and allocates each time it enters an isolate, and most of these are inside of a call from a script,
// where it is entered already. A runtime that stays on one thread is entered only once, as in Chromium.
struct Entered {
  v8::Isolate *iso = nullptr;
  Entered(nt_v8_rt *rt, v8::Isolate *i) {
    v8::Isolate *now = v8::Isolate::TryGetCurrent();
    if (now == i) return;
    i->Enter();
    // Within another runtime this one has to be left again.
    if (rt->stays && !now && !rt->is_in) rt->is_in = true;
    else iso = i;
  }
  ~Entered() { if (iso) iso->Exit(); }
  Entered(const Entered &) = delete;
};

struct Enter {
  Entered isolate;
  v8::HandleScope handles;
  nt_v8_rt *rt;
  Room room;
  explicit Enter(nt_v8_rt *r) : isolate(r, nt_awake(r)), handles(r->iso), rt(r), room(r) {
    rt->loan = {};
    if (rt->watch.depth++) return;
    turn();
    if (!nt_watch_awake.load(std::memory_order_relaxed)) nt_watch_wake();
  }
  ~Enter() {
    // The host looks at what scripts did as soon as they are done.
    if (rt->waiting.count) nt_send_waiting(rt);
    rt->fresh.clear();
    if (--rt->watch.depth) {
      // The scripts further out end as well, or they could call the next one that never does.
      if (rt->watch.stopped) rt->iso->TerminateExecution();
      return;
    }
    turn();
    if (!rt->watch.stopped) return;
    // All of the script has unwound, so later ones may run.
    rt->watch.stopped = false;
    nt_go_on(rt);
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
// The one copy of a long text, or nothing if it is short or not UTF-8. Equal texts have the same.
std::shared_ptr<const SharedText> nt_share_text(nt_v8_rt *, const uint8_t *s, size_t len);
// The same for what nt_v8_text_keep has named.
std::shared_ptr<const SharedText> nt_kept_text(nt_v8_rt *, uint64_t name);
// How much of a script is left without a source map in its last line, which development servers put there.
size_t nt_code_length(const uint8_t *s, size_t len);
// Compiles a setup of the engine, with the bytecode that the program brings.
v8::Local<v8::Script> nt_own_script(nt_v8_rt *rt, v8::Local<v8::Context> cx, v8::Local<v8::String> source, std::string_view text);
// Where a position in UTF-16 is, counted from 1. False for a text with other ends of lines than `\n`.
bool nt_line_of(std::string_view text, LineMarks *marks, size_t position, int *line, int *column);
// The address of the source map that nt_source left out, for the script's origin, or nothing.
Local<Value> nt_source_map(nt_v8_rt *, const std::shared_ptr<const SharedText> &text);
void nt_sources_end(nt_v8_rt *);
// The source of a script. `text` is what nt_share_text said.
v8::MaybeLocal<v8::String> nt_source(nt_v8_rt *, const std::shared_ptr<const SharedText> &text, const uint8_t *s, size_t len);
// Whether a value is the wrapper of a node, and which. `v` points to where its handle does.
bool nt_node_of(const Value *v, nt_v8_node *);
// The object of ours that a value is, with a handle that its reader drops, and the world of `cx`.
void nt_describe(nt_v8_rt *, Local<v8::Context> cx, Local<Value>, nt_v8_page *page, uint32_t *world, nt_v8_arg *out);
bool nt_is_dom_exception(Local<Value>);
Local<Value> nt_value(nt_v8_rt *, nt_v8_val);
nt_v8_val nt_make(nt_v8_rt *, Local<Value>);
void nt_inspector_world(nt_v8_rt *, World *, bool open);
// Tells clients of a world that gets its globals when a script needs them. False if it has to have them now.
bool nt_inspector_tell(nt_v8_rt *, World *);
// The end of such a world.
void nt_inspector_untell(nt_v8_rt *, World *);
void nt_inspector_forget(nt_v8_rt *, uint32_t group);  // if it has no worlds and no sessions
// Whether a session looks at the page.
bool nt_inspected(const nt_v8_rt *, uint32_t group);
void nt_inspector_free(nt_v8_rt *);
// A message for V8's inspector as CBOR, and one of its messages as JSON. False for what V8 must convert.
bool nt_to_cbor(const uint8_t *json, size_t len, std::string *out);
// `deep` is where too many levels began, or left alone.
bool nt_to_json(const uint8_t *cbor, size_t len, std::string *out, size_t *deep);
