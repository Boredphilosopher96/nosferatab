#include "nt_v8_internal.h"

#ifdef __linux__
#include <sched.h>
#include <sys/random.h>
#endif
#include <algorithm>
#include <atomic>
#include <chrono>
#include <charconv>
#include <cmath>
#include <fcntl.h>
#include <mutex>
#include <thread>
#include <unordered_set>
#ifdef __APPLE__
#include <malloc/malloc.h>
#else
#include <malloc.h>
#endif
#include <unistd.h>

// From native/deps/v8/patches/release-pool.patch.
namespace v8 { void ReleasePooledMemoryInBackground(Isolate *); }
// `Factory::NewSourceTextModule`: a new module from what V8 has compiled for another page, as `UnboundScript`
// makes scripts. V8's interface has no such thing for modules, only a way through their serialized code, which
// takes as long as compiling. A factory is its isolate, and V8's handles are locations like ours. V8 never
// drops the bytecode of a module itself. The test "a module is compiled once for all pages" is about this.
Local<v8::Module> nt_new_module(v8::Isolate *factory, Local<v8::UnboundModuleScript> compiled)
    NT_SYMBOL("_ZN2v88internal7Factory19NewSourceTextModuleENS0_12DirectHandleINS0_18SharedFunctionInfoEEE");

extern "C" {
v8::Platform *v8__Platform__NewUnprotectedDefaultPlatform(int workers, bool idle_tasks);
bool v8__Platform__PumpMessageLoop(v8::Platform *, v8::Isolate *, bool wait);
void v8__Platform__NotifyIsolateShutdown(v8::Platform *, v8::Isolate *);
// A std::shared_ptr of the archive's C++ library, which is not ours.
const void *v8__JSON__Parse(const void *context, const void *text);
SharedStore v8__ArrayBuffer__GetBackingStore(const void *buffer);
const void *v8__ArrayBuffer__New__with_backing_store(v8::Isolate *, const SharedStore &);
SharedStore v8__SharedArrayBuffer__GetBackingStore(const void *buffer);
const void *v8__SharedArrayBuffer__New__with_backing_store(v8::Isolate *, const SharedStore &);
void std__shared_ptr__v8__BackingStore__reset(SharedStore *);
v8::CompiledWasmModule *v8__WasmModuleObject__GetCompiledModule(const void *module);
const void *v8__WasmModuleObject__FromCompiledModule(v8::Isolate *, const v8::CompiledWasmModule *);
void v8__CompiledWasmModule__DELETE(v8::CompiledWasmModule *);
const void *v8__FunctionTemplate__New(v8::Isolate *, v8::FunctionCallback, const void *data, const void *signature, int length, v8::ConstructorBehavior,
                                      v8::SideEffectType, const v8::CFunction *, size_t);
const void *v8__Module__CreateSyntheticModule(v8::Isolate *, const void *name, size_t count, const void *exports[], v8::Module::SyntheticModuleEvaluationSteps);
v8::ArrayBuffer::Allocator *v8__ArrayBuffer__Allocator__NewDefaultAllocator();
}

namespace {

// The internal fields of a wrapper. kSelf has the place of its Identity in a table of ours, since V8
// looks up a pointer in a table of its own, by a call that is not inlined. kNext is the next wrapper in
// the ring of its tree, and kHeld the values kept on it: a Shelf, or the value itself while a node has only
// one. kNode has what the shortest answers need, see near. In a MutationRecord kNext and kNode have `addedNodes` and
// `removedNodes` once a script has asked for them, and in a list of the shim kNext has its only node, or null, see own_list. kOwn has the node's
// `style`, once a script has asked for it.
// The `style` and the `classList` of a node are of the shim alone: they have no identity, the node in kHeld, and their
// Own in kOwn. The first keeps the second in kNext. What `getComputedStyle` answers is one too, a new one each time,
// which nothing keeps, with the pseudo-element in kNext if it has one. So is a DOMRect that the host answers with, but it has no node: its four doubles are the bytes of
// a string in kNext, since V8 finds no other so small thing to keep them in at once.
enum Own { kOwnStyle = 1, kOwnClasses = 2, kOwnComputed = 3, kOwnRect = 4, kOwnList = 5 };
enum { kSelf, kNext, kHeld, kNode, kOwn, kFields };
// The id of the page's document among its nodes.
constexpr uint32_t kSelection = UINT32_MAX;  // in World::same
constexpr uint32_t kDocument = 1;
// Those of a DOMException. V8 gives two to every buffer and view of one, so this must not be two.
// The last two are those of a QuotaExceededError, a number or null, and undefined in others.
enum { kErrorName, kErrorMessage, kErrorQuota, kErrorRequested, kErrorFields };
constexpr v8::EmbedderDataTypeTag kTag = 1;
// The inspector shows what a script threw only if its origin says so.
constexpr bool kOpen = true;
constexpr int kWorldSlot = 1;
constexpr nt_v8_val kTemp = 1ull << 63;
// What nt.script.quick_style calls the name of any custom property.
constexpr uint32_t kCustomName = 2;
constexpr uint32_t kSelfTemp = UINT32_MAX;  // in place of an index: what the current call is made on

v8::Platform *g_platform;
v8::ArrayBuffer::Allocator *g_allocator;

// V8's allocator aborts the process where it should answer with null, so this one refuses first. Scripts
// then get a RangeError. V8 frees buffers on other threads too.
class Buffers final : public v8::ArrayBuffer::Allocator {
 public:
  explicit Buffers(v8::ArrayBuffer::Allocator *of) : of_(of) {}
  void *Allocate(size_t n) override { return take(n) ? of_->Allocate(n) : nullptr; }
  void *AllocateUninitialized(size_t n) override { return take(n) ? of_->AllocateUninitialized(n) : nullptr; }
  void Free(void *at, size_t n) override {
    of_->Free(at, n);
    held_.fetch_sub(n, std::memory_order_relaxed);
  }

 private:
  // The most that V8's allocator gives at once, and the most for all pages. Chromium gives 8 GB and more.
  static constexpr size_t kMostAtOnce = (size_t(1) << 31) - (size_t(1) << 21), kMost = size_t(4) << 30;
  // V8 can't go on without these, such as the bytes of a small array that move out of its heap.
  static constexpr size_t kSmall = 64 << 10;
  bool take(size_t n) {
    if (n > kMostAtOnce) return false;
    size_t before = held_.fetch_add(n, std::memory_order_relaxed);
    if (n <= kSmall || before + n <= kMost) return true;
    held_.fetch_sub(n, std::memory_order_relaxed);
    return false;
  }
  v8::ArrayBuffer::Allocator *of_;
  std::atomic<size_t> held_{0};
};


World *world_of(Local<v8::Context> c) {
  if (c->GetNumberOfEmbedderDataFields() <= kWorldSlot) return nullptr;
  return static_cast<World *>(c->GetAlignedPointerFromEmbedderData(kWorldSlot, kTag));
}
// The world of a call from a script.
World *calling_world(nt_v8_rt *rt) {
  Local<v8::Context> c = rt->iso->GetCurrentContext();
  if (rt->last_world && c == rt->last_context) return rt->last_world;
  World *w = world_of(c);
  rt->last_world = w;
  if (w) rt->last_context.Reset(rt->iso, c); else rt->last_context.Reset();
  return w;
}
Local<v8::String> literal(v8::Isolate *iso, const std::string &s) {
  Local<v8::String> r;
  if (!nt_str(iso, s.data(), s.size(), v8::NewStringType::kInternalized).ToLocal(&r)) nt_die("a name is too long");
  return r;
}
std::string utf8(v8::Isolate *iso, Local<v8::String> s) {
  std::string r(s->Utf8Length(iso), '\0');
  r.resize(s->WriteUtf8(iso, r.data(), r.size(), v8::String::WriteFlags::kReplaceInvalidUtf8));
  return r;
}

// ---- values

uint32_t new_slot(nt_v8_rt *rt) {
  uint32_t i;
  if (rt->free_slots.empty()) {
    i = uint32_t(rt->slots.size());
    rt->slots.emplace_back();
    rt->slots.back().index = i;
  } else {
    i = rt->free_slots.back();
    rt->free_slots.pop_back();
  }
  rt->slots[i].live = true;
  return i;
}
nt_v8_val make(nt_v8_rt *rt, Local<v8::Data> v) {
  uint32_t i = new_slot(rt);
  Slot &s = rt->slots[i];
  s.value.Reset(rt->iso, v);
  s.root = true;
  rt->roots++;
  return uint64_t(s.uses) << 32 | (i + 1);
}
Slot *slot_of(nt_v8_rt *rt, nt_v8_val v) {
  uint32_t i = uint32_t(v) - 1;
  if (!v || v & kTemp || i >= rt->slots.size()) return nullptr;
  Slot &s = rt->slots[i];
  return s.live && s.uses == v >> 32 ? &s : nullptr;
}
nt_v8_val lend(nt_v8_rt *rt, Local<Value> v) {
  uint32_t serial = ++rt->serial & 0x7fffffff;
  rt->temps.push_back({serial, raw(v)});
  return kTemp | uint64_t(serial) << 32 | (rt->temps.size() - 1);
}
Local<v8::Data> held_in(nt_v8_rt *rt, const Slot &s) {
  if (!s.keeper) return s.value.Get(rt->iso);
  Local<v8::Object> o = s.place ? rt->shelves[s.keeper].it.Get(rt->iso) : rt->wrappers[s.keeper].handle.Get(rt->iso);
  return o.IsEmpty() ? Local<v8::Data>() : o->GetInternalField(s.place ? Shelf::kFirst + s.place - 1 : kHeld);
}
// Empty when there is no such value, or it was collected.
Local<v8::Data> find(nt_v8_rt *rt, nt_v8_val v) {
  if (v & kTemp) {
    uint32_t i = uint32_t(v);
    Local<v8::Data> r;
    if (i == kSelfTemp) return rt->frame && rt->frame->serial == (v >> 32 & 0x7fffffff) ? rt->frame->self.As<v8::Data>() : r;
    if (i < rt->temps.size() && rt->temps[i].serial == (v >> 32 & 0x7fffffff)) memcpy(static_cast<void *>(&r), &rt->temps[i].where, sizeof r);
    return r;
  }
  Slot *s = slot_of(rt, v);
  return s ? held_in(rt, *s) : Local<v8::Data>();
}
Local<Value> value(nt_v8_rt *rt, nt_v8_val v) {
  Local<v8::Data> d = find(rt, v);
  return d.IsEmpty() || !d->IsValue() ? Local<Value>(v8::Undefined(rt->iso)) : d.As<Value>();
}
Local<v8::Module> module_at(nt_v8_rt *rt, nt_v8_val v) {
  Local<v8::Data> d = find(rt, v);
  return d.IsEmpty() || !d->IsModule() ? Local<v8::Module>() : d.As<v8::Module>();
}
void free_slot(nt_v8_rt *rt, uint32_t i) {
  Slot &s = rt->slots[i];
  if (s.root) rt->roots--;
  s.value.Reset();
  s.keeper = s.by = s.place = 0;
  s.live = false;
  if (++s.uses < 0x7fffffff) rt->free_slots.push_back(i);
}
Identity *identity(v8::Isolate *iso, Local<v8::Object> o);

// The owner of a shelf is gone, and so are its values.
void shelf_died(const v8::WeakCallbackInfo<Shelf> &info) {
  auto *rt = static_cast<nt_v8_rt *>(info.GetIsolate()->GetData(0));
  Shelf &b = *info.GetParameter();
  for (uint32_t left = b.used; left; left &= left - 1) free_slot(rt, b.slots[std::countr_zero(left)]);
  if (b.older) rt->shelves[b.older].newer = 0;
  if (b.newer) rt->shelves[b.newer].older = 0;
  b.it.Reset();
  rt->free_shelves.push_back(b.at);
}
bool is_shelf(Local<v8::Data> v) { return v->IsValue() && v.As<Value>()->IsObject() && v.As<v8::Object>()->InternalFieldCount() == Shelf::kFields; }
// Another shelf, in front of the owner's others. Empty when V8 is being stopped.
Local<v8::Object> new_shelf(nt_v8_rt *rt, Local<v8::Context> cx, Local<v8::Data> older) {
  v8::Isolate *iso = rt->iso;
  if (rt->shelf.IsEmpty()) {
    Local<v8::ObjectTemplate> t = v8::ObjectTemplate::New(iso);
    t->SetInternalFieldCount(Shelf::kFields);
    rt->shelf.Reset(iso, t);
    rt->shelves.resize(1);
  }
  Local<v8::Object> o;
  if (!rt->shelf.Get(iso)->NewInstance(cx).ToLocal(&o)) return o;
  uint32_t at;
  if (rt->free_shelves.empty()) {
    at = uint32_t(rt->shelves.size());
    rt->shelves.emplace_back();
  } else {
    at = rt->free_shelves.back();
    rt->free_shelves.pop_back();
  }
  Shelf &b = rt->shelves[at];
  b.at = at;
  b.older = b.newer = b.used = b.handlers = 0;
  b.it.Reset(iso, o);
  b.it.SetWeak(&b, shelf_died, v8::WeakCallbackType::kParameter);
  o->SetInternalField(Shelf::kAt, v8::Integer::NewFromUnsigned(iso, at));
  if (!older.IsEmpty()) {
    b.older = older.As<v8::Object>()->GetInternalField(Shelf::kAt).As<v8::Uint32>()->Value();
    rt->shelves[b.older].newer = at;
    o->SetInternalField(Shelf::kOlder, older);
  }
  return o;
}
inline bool field(Local<v8::Object> o, int i, uint32_t *out);
Shelf &shelf_of(nt_v8_rt *rt, Local<v8::Object> o) {
  uint32_t at;
  if (!field(o, Shelf::kAt, &at)) at = o->GetInternalField(Shelf::kAt).As<v8::Uint32>()->Value();
  return rt->shelves[at];
}
inline bool is_handler_set(uint32_t op) { return op >= NT_V8_HANDLER_SET && op < 2 * NT_V8_HANDLER_SET - NT_V8_HANDLER_GET; }
void put_on(nt_v8_rt *rt, Shelf &b, Local<v8::Object> o, uint32_t slot, Local<v8::Data> v) {
  int i = std::countr_one(b.used);
  b.used |= 1u << i;
  if (is_handler_set(rt->slots[slot].by)) b.handlers |= 1u << i;
  rt->filling = b.at;
  b.slots[i] = slot;
  o->SetInternalField(Shelf::kFirst + i, v);
  rt->slots[slot].keeper = b.at;
  rt->slots[slot].place = uint8_t(i + 1);
}
// Takes a value of nt_v8_keep_on away from its owner.
void take_off(nt_v8_rt *rt, Slot &s) {
  if (!s.place) {
    Wrapper &w = rt->wrappers[s.keeper];
    w.only = 0;
    if (Local<v8::Object> o = w.handle.Get(rt->iso); !o.IsEmpty()) o->SetInternalField(kHeld, v8::Undefined(rt->iso));
    return;
  }
  Shelf &b = rt->shelves[s.keeper];
  b.used &= ~(1u << (s.place - 1));
  b.handlers &= b.used;
  Local<v8::Object> o = b.it.Get(rt->iso);
  if (o.IsEmpty()) return;
  o->SetInternalField(Shelf::kFirst + s.place - 1, v8::Undefined(rt->iso));
  if (b.used || !b.newer) return;
  // New values go to the newest shelf, so an empty one behind it is of no more use.
  Shelf &newer = rt->shelves[b.newer];
  if (Local<v8::Object> n = newer.it.Get(rt->iso); !n.IsEmpty()) n->SetInternalField(Shelf::kOlder, o->GetInternalField(Shelf::kOlder));
  newer.older = b.older;
  if (b.older) rt->shelves[b.older].newer = b.newer;
  b.older = b.newer = 0;
}
// The wrapper of a node goes, and with it the one value that was kept on it.
void drop_only(nt_v8_rt *rt, Wrapper *w) {
  if (w->only) free_slot(rt, std::exchange(w->only, 0) - 1);
}
void drop(nt_v8_rt *rt, nt_v8_val v) {
  Slot *s = slot_of(rt, v);
  if (!s) return;
  if (s->keeper) {
    Enter e(rt);
    take_off(rt, *s);
  }
  free_slot(rt, uint32_t(v) - 1);
}

// ---- wrappers and trees

// Reads a small number from a field of a wrapper, if it has one. V8's own functions for this are not inlined whole.
inline bool field(Local<v8::Object> o, int i, uint32_t *out) {
  using I = v8::internal::Internals;
  uint32_t v = I::ReadRawField<uint32_t>(v8::internal::ValueHelper::ValueAsAddress(*o), I::kJSAPIObjectWithEmbedderSlotsHeaderSize + I::kEmbedderDataSlotSize * i);
  *out = v >> 1;
  return !I::HasHeapObjectTag(v);
}
// Only objects made from an interface have exactly these fields, so the count identifies them.
bool is_wrapper(Local<v8::Object> o) { return o->InternalFieldCount() == kFields; }
// NULL before the wrapper has an identity.
Identity *identity(v8::Isolate *iso, Local<v8::Object> o) {
  uint32_t place;
  return field(o, kSelf, &place) && place ? &static_cast<nt_v8_rt *>(iso->GetData(0))->wrappers[place] : nullptr;
}
// Whether a wrapper is one of the objects of a node that own_object makes.
inline bool is_own(Local<v8::Object> o) { uint32_t n; return field(o, kOwn, &n); }
inline bool is_own(Local<v8::Object> o, Own what) { uint32_t n; return field(o, kOwn, &n) && n == what; }
// The node of such an object, or NULL once its world is closed.
const Identity *own_owner(v8::Isolate *iso, Local<v8::Object> o) {
  if (is_own(o, kOwnRect) || is_own(o, kOwnList)) return nullptr;
  return identity(iso, o->GetInternalField(kHeld).As<Value>().As<v8::Object>());
}
// Whether this is the interface of styles, as far as one is of the shim.
inline bool is_style(const nt_v8_rt *rt, uint32_t iface) { return iface == rt->own_iface[kOwnStyle - 1] || iface == rt->own_iface[kOwnComputed - 1]; }
// How the host tells the style of a node from what `getComputedStyle` answered for it, see NT_V8_COMPUTED.
uint32_t style_kind(Local<v8::Object> o) {
  uint32_t pseudo = 0;
  if (!is_own(o, kOwnComputed)) return 0;
  return field(o, kNext, &pseudo) ? NT_V8_COMPUTED | pseudo : NT_V8_COMPUTED;
}
uint32_t own_iface(const nt_v8_rt *rt, Local<v8::Object> o) {
  uint32_t what = kOwnStyle;
  field(o, kOwn, &what);
  return rt->own_iface[what - 1];
}
void identify(nt_v8_rt *rt, Local<v8::Object> o, const Wrapper *who) {
  o->SetInternalField(kSelf, v8::Integer::NewFromUnsigned(rt->iso, who ? who->at : 0));
}

// What a node's wrapper says about itself in one number: the id, a code for `nodeType`, and the seat of
// the world unless it has none or closed. Worlds are never numbered twice, so a browser that runs a while
// has high numbers. Seats are few and go from a closed world to a new one.
constexpr uint32_t kIdBits = 22, kTypeBits = 4, kNoSeat = nt_v8_rt::kSeats;
static_assert(kIdBits + kTypeBits + 5 == 31 && kNoSeat == 31);
constexpr uint8_t kTypes[1 << kTypeBits] = {0, 1, 3, 7, 8, 9, 10, 11, 4, 2};
uint32_t near_of(nt_v8_rt *rt, const Identity &who, uint32_t seat) {
  uint32_t type = 0, own = rt->interfaces[who.iface].type;
  while (kTypes[type] != own) type++;
  if (who.id >> kIdBits) seat = kNoSeat;
  return (who.id & ((1u << kIdBits) - 1)) | type << kIdBits | seat << (kIdBits + kTypeBits);
}
void set_near(nt_v8_rt *rt, Local<v8::Object> o, uint32_t near) { o->SetInternalField(kNode, v8::Integer::New(rt->iso, int32_t(near << 1) >> 1)); }
// Reads it back from the wrapper of a node. False if a constructor has not given it an identity yet.
inline bool near(Local<v8::Object> o, uint32_t *out) { return field(o, kNode, out); }
// The same for a wrapper that has only just been made, as plain writes: a small integer in place of
// V8's `undefined` is nothing that its collector has to hear of, also while it marks on another thread.
void set_new(Local<v8::Object> o, int field, uint32_t n) {
  using I = v8::internal::Internals;
  auto at = v8::internal::ValueHelper::ValueAsAddress(*o) - v8::internal::kHeapObjectTag + I::kJSAPIObjectWithEmbedderSlotsHeaderSize + I::kEmbedderDataSlotSize * field;
  __atomic_store_n(reinterpret_cast<uint32_t *>(at), n << 1, __ATOMIC_RELAXED);
}
template <class T>
void settle(std::vector<T> &v) {
  if (v.capacity() > 256 && v.size() < v.capacity() / 4) v.shrink_to_fit();
}
// Makes the lists by node id smaller once most of a page's wrappers went.
void give_back(nt_v8_rt *rt) {
  for (auto &w : rt->worlds) {
    if (!w || w->ended < 1024 || w->ended < w->nodes.size() / 4) continue;
    w->ended = 0;
    size_t n = w->nodes.size();
    while (n && !w->nodes[n - 1]) n--;
    w->nodes.resize(n);
    settle(w->nodes);
  }
}
// An object that another world still holds, after its own world closed.
void disown(nt_v8_rt *rt, Wrapper *w) {
  Local<v8::Object> o = w->handle.Get(rt->iso);
  if (!o.IsEmpty()) {
    identify(rt, o, nullptr);
    if (w->only) o->SetInternalField(kHeld, v8::Undefined(rt->iso));
    if (w->is_node) set_near(rt, o, near_of(rt, *w, kNoSeat));
  }
  drop_only(rt, w);
  rt->wrappers.give(w);
}

// The wrappers of one tree form a ring, each holding the next, so they live and die together. While any
// node of a tree has a wrapper in a world, so does the root, which is where others join the ring.
void link(Wrapper *a, Local<v8::Object> a_object, Wrapper *b, Local<v8::Object> b_object) {
  a->next = b->at;
  b->prev = a->at;
  a_object->SetInternalField(kNext, b_object);
}
// Makes one ring of two. In one ring it would cut that in two.
void join(nt_v8_rt *rt, Wrapper *a, Wrapper *b) {
  v8::Isolate *iso = rt->iso;
  Wrapper *after_a = &rt->wrappers[a->next], *after_b = &rt->wrappers[b->next];
  Local<v8::Object> x = a->handle.Get(iso), y = b->handle.Get(iso);
  link(a, x, after_b, after_b == b ? y : after_b->handle.Get(iso));
  link(b, y, after_a, after_a == a ? x : after_a->handle.Get(iso));
}
// Takes the wrappers that are marked to leave, all of one ring, out of it and makes them a ring of their own.
// What is made together stands together, so mostly this is one piece and costs two links. Touches no wrapper
// that stays, since a ring can be long.
template <class F>
void split(nt_v8_rt *rt, size_t len, F at) {
  v8::Isolate *iso = rt->iso;
  auto prev = [rt](Wrapper *w) { return &rt->wrappers[w->prev]; };
  auto next = [rt](Wrapper *w) { return &rt->wrappers[w->next]; };
  Wrapper *first = nullptr, *last = nullptr;
  for (size_t i = 0; i < len; i++) {
    Wrapper *one = at(i);
    if (!one || !one->leaves) continue;
    Wrapper *from = one, *to = one;
    while (prev(from)->leaves && prev(from) != one) from = prev(from);
    // Else the whole ring leaves, or this is alone in it.
    bool some_stay = !prev(from)->leaves;
    if (!some_stay) from = one;
    while (next(to)->leaves && next(to) != from) to = next(to);
    for (Wrapper *w = from; w->leaves = false, w != to;) w = next(w);
    if (some_stay) link(prev(from), prev(from)->handle.Get(iso), next(to), next(to)->handle.Get(iso));
    if (last) link(last, last->handle.Get(iso), from, from->handle.Get(iso));
    else first = from;
    last = to;
  }
  if (last && next(last) != first) link(last, last->handle.Get(iso), first, first->handle.Get(iso));
}
v8::internal::Address *slot_of(const Wrapper &w) {
  static_assert(sizeof w.handle == sizeof(void *));
  return *reinterpret_cast<v8::internal::Address *const *>(&w.handle);
}
inline Wrapper *wrapper_in(nt_v8_rt *rt, v8::internal::Address *slot) {
  uint32_t at = 0;
  field(*reinterpret_cast<const Local<v8::Object> *>(&slot), kSelf, &at);
  return &rt->wrappers[at];
}
Wrapper *wrapper_at(World *w, nt_v8_node n) {
  auto *slot = n.id < w->nodes.size() ? w->nodes[n.id] : nullptr;
  if (!slot) return nullptr;
  Wrapper *found = wrapper_in(w->rt, slot);
  return found->extra == n.generation ? found : nullptr;
}
// Whether a world of this page has a wrapper for an object.
bool is_held(nt_v8_rt *rt, const Group *g, nt_v8_object x) {
  for (World *w : g->worlds) if (w->objects.find(rt->wrappers, x.iface, x.id)) return true;
  return false;
}
void note_object(World *w, Wrapper *made) {
  w->objects.add(*made);
  if (!w->group->dead_objects.empty()) w->group->may_repeat = true;
}
// Before its handle goes.
void forget(nt_v8_rt *rt, Wrapper *w) {
  World *world = rt->worlds[w->world].get();
  if (w->is_node) {
    // The list may have got smaller since a newer wrapper took this place.
    if (w->id < world->nodes.size() && world->nodes[w->id] == slot_of(*w)) world->nodes[w->id] = nullptr;
    world->ended++;
    world->group->dead_nodes.push_back({w->id, w->extra});
  } else {
    world->objects.remove(*w);
    if (!is_held(rt, world->group, {w->extra, w->id})) world->group->dead_objects.push_back({w->extra, w->id});
  }
}
void wrapper_died(const v8::WeakCallbackInfo<Wrapper> &info) {
  Wrapper *w = info.GetParameter();
  auto *rt = static_cast<nt_v8_rt *>(info.GetIsolate()->GetData(0));
  // The others of the ring die in this same collection.
  rt->wrappers[w->prev].next = w->next;
  rt->wrappers[w->next].prev = w->prev;
  forget(rt, w);
  w->handle.Reset();
  drop_only(rt, w);
  rt->wrappers.give(w);
}
Local<v8::FunctionTemplate> template_of(nt_v8_rt *rt, size_t iface);
void interface_wanted(Local<v8::Name>, const v8::PropertyCallbackInfo<Value> &info);
void native_text(const v8::FunctionCallbackInfo<Value> &info);
void task_state(const v8::FunctionCallbackInfo<Value> &info) {
  v8::Isolate *iso = info.GetIsolate();
  if (info.Length()) iso->SetContinuationPreservedEmbedderData(info[0]);
  else if (Local<v8::Data> now = iso->GetContinuationPreservedEmbedderData(); now->IsValue()) info.GetReturnValue().Set(now.As<Value>());
}
void add_clonable(const v8::FunctionCallbackInfo<Value> &info) {
  v8::Isolate *iso = info.GetIsolate();
  Local<v8::Context> cx = iso->GetCurrentContext();
  World *w = world_of(cx);
  Local<Value> prototype;
  if (!w || info.Length() != 4 || !info[0]->IsString() || !info[1]->IsObject() || !info[2]->IsFunction() || !info[3]->IsFunction()) return;
  if (!info[1].As<v8::Object>()->Get(cx, literal(iso, "prototype")).ToLocal(&prototype) || !prototype->IsObject()) return;
  w->clonable.push_back({utf8(iso, info[0].As<v8::String>()), {iso, prototype.As<v8::Object>()}, {iso, info[2].As<v8::Function>()}, {iso, info[3].As<v8::Function>()}});
  w->rt->hosted = true;
}
Local<Value> prepare(World *w, uint32_t iface);
// The interface with this name, set up, for a setup that needs another one. Its name in the page may be the
// property that is being made right now, or something else that a script put there.
void interface_named(const v8::FunctionCallbackInfo<Value> &info) {
  v8::Isolate *iso = info.GetIsolate();
  Local<v8::Context> cx = iso->GetCurrentContext();
  World *w = world_of(cx);
  if (!w || info.Length() != 1 || !info[0]->IsString()) return;
  nt_v8_rt *rt = w->rt;
  std::string name = utf8(iso, info[0].As<v8::String>());
  for (uint32_t i = 0; i < rt->interfaces.size(); i++) {
    if (rt->interfaces[i].name != name) continue;
    Local<Value> other = prepare(w, i);
    Local<v8::Function> f;
    if (!other.IsEmpty()) info.GetReturnValue().Set(other);
    else if (template_of(rt, i)->GetFunction(cx).ToLocal(&f)) info.GetReturnValue().Set(f);
    return;
  }
}
// Runs the setup of an interface and of its parents, before any script of this world can see it.
// Answers what stands in for the interface, if anything.
Local<Value> prepare(World *w, uint32_t iface) {
  nt_v8_rt *rt = w->rt;
  if (w->ready.size() < rt->interfaces.size()) w->ready.resize(rt->interfaces.size());
  if (w->ready[iface]) return iface < w->stand_ins.size() ? w->stand_ins[iface].Get(rt->iso) : Local<Value>();
  w->ready[iface] = true;
  const Interface &k = rt->interfaces[iface];
  if (k.parent >= 0) prepare(w, uint32_t(k.parent));
  if (k.setup.empty()) return {};
  v8::Isolate *iso = rt->iso;
  Local<v8::Context> cx = w->context.Get(iso);
  v8::Context::Scope cs(cx);
  v8::TryCatch tc(iso);
  Local<v8::String> source;
  Local<v8::Script> script;
  Local<v8::Function> own;
  Local<Value> f, r;
  if (nt_str(iso, k.setup.data(), k.setup.size()).ToLocal(&source) && !(script = nt_own_script(rt, cx, source, {reinterpret_cast<const char *>(k.setup.data()), k.setup.size()})).IsEmpty() && script->Run(cx).ToLocal(&f) &&
      f->IsFunction() && template_of(rt, iface)->GetFunction(cx).ToLocal(&own)) {
    Local<v8::Function> maker, named;
    if (!v8::Function::New(cx, add_clonable).ToLocal(&maker) || !v8::Function::New(cx, interface_named).ToLocal(&named)) return {};
    Local<Value> args[] = {own, maker, named};
    if (f.As<v8::Function>()->Call(cx, v8::Undefined(iso), 3, args).ToLocal(&r)) {
      if (!r->IsObject()) return {};
      // Whoever asks later gets the same one.
      if (w->stand_ins.size() < rt->interfaces.size()) w->stand_ins.resize(rt->interfaces.size());
      w->stand_ins[iface].Reset(iso, r);
      return r;
    }
  }
  // A page that is being stopped or has no stack left gets another chance.
  w->ready[iface] = false;
  return {};
}
// The object of a new wrapper: the one that a constructor is making, or a fresh one.
Local<v8::Object> new_object(World *w, uint32_t iface) {
  Frame *f = w->rt->frame;
  if (f && f->world == w && !f->fresh.IsEmpty() && f->fresh_iface == iface) {
    Local<v8::Object> o = f->fresh;
    f->fresh = {};
    return o;
  }
  v8::Isolate *iso = w->rt->iso;
  bool alone = int32_t(iface) == w->rt->location;  // each world has one
  if (!alone && iface < w->patterns.size() && !w->patterns[iface].IsEmpty()) return w->patterns[iface].Get(iso)->Clone(iso);
  Local<v8::Object> o;
  if (iface >= w->rt->interfaces.size()) nt_die("no such interface");
  prepare(w, iface);
  Local<v8::ObjectTemplate> t = template_of(w->rt, iface)->InstanceTemplate();
  Local<v8::Context> cx = w->context.Get(iso);
  if (!t->NewInstance(cx).ToLocal(&o) || !w->ready[iface] || alone) return o;
  Local<v8::Object> pattern;
  if (w->patterns.size() <= iface) w->patterns.resize(w->rt->interfaces.size());
  if (t->NewInstance(cx).ToLocal(&pattern)) w->patterns[iface].Reset(iso, pattern);
  return o;
}
Wrapper *bind(World *w, Local<v8::Object> o, uint32_t iface, bool is_node, uint32_t id, uint32_t extra) {
  Wrapper *r = w->rt->wrappers.take();
  static_cast<Identity &>(*r) = {id, extra, uint16_t(iface), is_node, false, 0, 0};
  r->world = w->id;
  r->handle.Reset(w->rt->iso, o);
  set_new(o, kSelf, r->at);
  if (is_node) set_new(o, kNode, near_of(w->rt, *r, w->seat));
  else if (w->rt->interfaces[iface].type) set_new(o, kNode, near_of(w->rt, *r, kNoSeat));  // an attribute, whose `nodeType` is known too
  r->handle.SetWeak(r, wrapper_died, v8::WeakCallbackType::kParameter);
  return r;
}
Local<v8::Private> constant_key(v8::Isolate *iso, const std::string &name);
// NULL when V8 is being stopped.
Wrapper *wrap_alone(World *w, nt_v8_node n, uint32_t iface) {
  Local<v8::Object> o = new_object(w, iface);
  if (o.IsEmpty()) return nullptr;
  // The setup of its interface can run code of the page, which may have got there first.
  if (Wrapper *known = wrapper_at(w, n)) return known;
  if (n.id >= w->nodes.size()) w->nodes.resize(std::max(size_t(n.id) + 1, w->nodes.size() + w->nodes.size() / 2));
  if (n.id == kDocument && w->rt->window >= 0) {
    Local<v8::Context> cx = w->context.Get(w->rt->iso);
    (void)cx->Global()->SetPrivate(cx, constant_key(w->rt->iso, "document"), o);
  }
  Wrapper *made = bind(w, o, iface, true, n.id, n.generation);
  w->nodes[n.id] = slot_of(*made);
  return made;
}
Local<v8::Object> wrap(World *w, nt_v8_node n, uint32_t iface, nt_v8_node root, uint32_t root_iface) {
  v8::Isolate *iso = w->rt->iso;
  if (Wrapper *known = wrapper_at(w, n)) return known->handle.Get(iso);
  Wrapper *made = wrap_alone(w, n, iface);
  if (!made) return {};
  if (root.id != n.id) {
    Wrapper *top = wrapper_at(w, root);
    if (!top) top = wrap_alone(w, root, root_iface);
    if (top && made->next == made->at) join(w->rt, top, made);
  }
  return made->handle.Get(iso);
}
Local<v8::Object> wrap(World *w, nt_v8_object x) {
  Wrappers &rows = w->rt->wrappers;
  if (uint32_t at = w->objects.find(rows, x.iface, x.id)) return rows[at].handle.Get(w->rt->iso);
  Local<v8::Object> o = new_object(w, x.iface);
  if (o.IsEmpty()) return o;
  // As in wrap_alone.
  if (uint32_t at = w->objects.find(rows, x.iface, x.id)) return rows[at].handle.Get(w->rt->iso);
  note_object(w, bind(w, o, x.iface, false, x.id, x.iface));
  return o;
}

// ---- host calls

// The text of a call's arguments: on the C stack until it outgrows that.
class Text {
 public:
  const uint8_t *data() const { return reinterpret_cast<const uint8_t *>(data_); }
  size_t size() const { return size_; }
  // False, with an exception pending, when a call has more text than any one string can hold.
  bool add(v8::Isolate *iso, Local<v8::String> s, nt_v8_arg &a) {
    // Most texts are short and plain, and then their length needs no counting.
    if (size_t n = size_t(s->Length()); n <= cap_ - size_ && s->IsOneByte()) {
      s->WriteOneByte(iso, 0, uint32_t(n), reinterpret_cast<uint8_t *>(data_ + size_));
      unsigned char all = 0;
      for (size_t i = 0; i < n; i++) all |= static_cast<unsigned char>(data_[size_ + i]);
      if (all < 0x80) {
        a.kind = NT_V8_TEXT;
        a.at = uint32_t(size_);
        a.len = uint32_t(n);
        size_ += n;
        return true;
      }
    }
    size_t n = s->Utf8Length(iso);
    if (n > cap_ - size_) {
      if (n > kMax - size_) {
        iso->ThrowException(v8::Exception::RangeError(v8::String::NewFromUtf8Literal(iso, "Invalid string length")));
        return false;
      }
      grow(n);
    }
    a.kind = NT_V8_TEXT;
    a.at = uint32_t(size_);
    a.len = uint32_t(s->WriteUtf8(iso, data_ + size_, n, v8::String::WriteFlags::kReplaceInvalidUtf8));
    size_ += a.len;
    return true;
  }

  void add_latin1(const char *s, size_t n, nt_v8_arg &a) {
    if (n * 2 > cap_ - size_) grow(n * 2);
    a.kind = NT_V8_TEXT;
    a.at = uint32_t(size_);
    for (size_t i = 0; i < n; i++) {
      auto c = static_cast<unsigned char>(s[i]);
      if (c < 0x80) { data_[size_++] = char(c); continue; }
      data_[size_++] = char(0xc0 | c >> 6);
      data_[size_++] = char(0x80 | (c & 0x3f));
    }
    a.len = uint32_t(size_) - a.at;
  }

 private:
  // V8's allocator ends the process when asked for 2 GB.
  static constexpr size_t kMax = size_t(v8::String::kMaxLength) * 3;
  static_assert(kMax < size_t(1) << 31);
  void grow(size_t n) {
    size_t cap = std::min(std::max(cap_ * 2, size_ + n), kMax);
    std::unique_ptr<char[]> bigger(new char[cap]);
    memcpy(bigger.get(), data_, size_);
    heap_ = std::move(bigger);
    data_ = heap_.get();
    cap_ = cap;
  }
  char small_[512];
  char *data_ = small_;
  size_t size_ = 0, cap_ = sizeof small_;
  std::unique_ptr<char[]> heap_;
};

// The world whose page knows this wrapper's id. NULL for a window, for its `location`, and before a
// constructor has answered.
World *home_of(nt_v8_rt *rt, const Identity *who) {
  if (!who || int32_t(who->iface) == rt->window || int32_t(who->iface) == rt->location) return nullptr;
  uint32_t world = static_cast<const Wrapper *>(who)->world;
  return world < rt->worlds.size() ? rt->worlds[world].get() : nullptr;
}
// The world of the page that a wrapper belongs to: `w`, or that of a page which shares scripts with it.
// NULL when that page is gone.
World *owner_of(World *w, Local<Value> v) {
  if (!w->rt->shares || !v->IsObject() || !is_wrapper(v.As<v8::Object>())) return w;
  Local<v8::Object> of = v.As<v8::Object>();
  // Nodes and events can move to another page than the one whose script made them, and a `style` goes along.
  if (World *home = home_of(w->rt, is_own(of) ? own_owner(w->rt->iso, of) : identity(w->rt->iso, of))) return home->group == w->group ? w : home;
  Local<v8::Context> cx;
  if (!of->GetCreationContext(w->rt->iso).ToLocal(&cx)) return w;
  World *o = world_of(cx);
  return o && o->group == w->group ? w : o;
}
void describe_wrapper(v8::Isolate *iso, Local<v8::Object> o, nt_v8_arg &a) {
  a.kind = NT_V8_OBJECT;
  const Identity *who = identity(iso, o);
  if (!who) return;
  if (who->is_node) a.kind = NT_V8_NODE;
  a.at = who->id;
  a.len = who->is_node ? who->extra : who->iface + 1;
}
void describe_object(v8::Isolate *iso, Local<v8::Object> o, nt_v8_arg &a) {
  a.kind = NT_V8_OBJECT;
  if (!is_wrapper(o)) {
    if (o->IsProxy()) a.pad = NT_V8_PROXY;
    return;
  }
  // Ids mean something only within one page.
  auto *rt = static_cast<nt_v8_rt *>(iso->GetData(0));
  if (rt->shares) {
    World *w = rt->asked ? rt->asked : rt->frame ? rt->frame->world : nullptr;
    if (w && owner_of(w, o) != w) {
      const Identity *who = identity(iso, o);
      a.pad = who && who->is_node;
      return;
    }
  }
  describe_wrapper(iso, o, a);
}
// Fills everything but `handle`. Returns whether the value needs one.
bool describe(v8::Isolate *iso, Local<Value> v, nt_v8_arg &a) {
  a = {NT_V8_UNDEFINED, 0, 0, 0, 0, 0};
  if (v->IsUndefined()) return false;
  if (v->IsNull()) { a.kind = NT_V8_NULL; return false; }
  if (v->IsBoolean()) { a.kind = NT_V8_BOOL; a.number = v->BooleanValue(iso); return false; }
  if (v->IsNumber()) { a.kind = NT_V8_NUMBER; a.number = v.As<v8::Number>()->Value(); return false; }
  if (v->IsString()) { a.kind = NT_V8_TEXT; return false; }
  if (v->IsFunction()) { a.kind = NT_V8_FUNCTION; return true; }
  if (v->IsObject()) describe_object(iso, v.As<v8::Object>(), a);
  else a.kind = NT_V8_OBJECT;  // a symbol or a BigInt
  return true;
}
// False means that an exception is pending.
bool put_value(nt_v8_rt *rt, Local<Value> v, Text &text, nt_v8_arg &a) {
  if (describe(rt->iso, v, a)) a.handle = lend(rt, v);
  else if (a.kind == NT_V8_TEXT) return text.add(rt->iso, v.As<v8::String>(), a);
  return true;
}

void type_error(v8::Isolate *iso, const std::string &text) {
  Local<v8::String> s;
  if (!nt_str(iso, text.data(), text.size()).ToLocal(&s)) s = v8::String::Empty(iso);
  iso->ThrowException(v8::Exception::TypeError(s));
}
// Chromium's words for a failed call of this member.
std::string failed_to(const Method &m) {
  const std::string &owner = m.rt->interfaces[m.iface].name;
  switch (m.kind) {
    case NT_V8_CONSTRUCTOR: return "Failed to construct '" + owner + "': ";
    case NT_V8_GETTER: return "Failed to read the '" + m.name + "' property from '" + owner + "': ";
    // `window.location = …` goes on to `location.href`.
    case NT_V8_SETTER: if (m.name == "location") return "Failed to set the 'href' property on 'Location': "; return "Failed to set the '" + m.name + "' property on '" + owner + "': ";
    case NT_V8_METHOD: case NT_V8_STATIC: return "Failed to execute '" + m.name + "' on '" + owner + "': ";
    case NT_V8_INDEX: return "Failed to read an indexed property from '" + owner + "': ";
    case NT_V8_INDEX_SET: return "Failed to set an indexed property on '" + owner + "': ";
    case NT_V8_NAMED: return "Failed to read a named property from '" + owner + "': ";
    case NT_V8_NAMED_SET: return "Failed to set a named property on '" + owner + "': ";
    case NT_V8_NAMED_DELETE: return "Failed to delete a named property from '" + owner + "': ";
    default: return "Failed to enumerate the properties of '" + owner + "': ";
  }
}
void fail_call(const Method &m, const std::string &what) { type_error(m.rt->iso, failed_to(m) + what); }
void wrong_type(const Method &m, uint32_t i, const char *type) {
  if (m.kind == NT_V8_SETTER) return fail_call(m, std::string("Failed to convert value to '") + type + "'.");
  fail_call(m, "parameter " + std::to_string(i + 1) + " is not of type '" + type + "'.");
}

// Whether an object of ours that is no node still counts as one for scripts, as an `Attr` does.
bool is_like_node(nt_v8_rt *rt, const nt_v8_arg &a) {
  if (a.kind != NT_V8_OBJECT || a.len == 0) return false;
  for (int32_t i = int32_t(a.len) - 1; i >= 0; i = rt->interfaces[size_t(i)].parent)
    if (rt->interfaces[size_t(i)].name == "Node") return true;
  return false;
}
// Converts one argument by its letter. False means that an exception is pending.
bool convert(const Method &m, Local<v8::Context> cx, uint32_t i, char letter, Local<Value> v, Text &text, nt_v8_arg &a) {
  nt_v8_rt *rt = m.rt;
  v8::Isolate *iso = rt->iso;
  a = {NT_V8_UNDEFINED, 0, 0, 0, 0, 0};
  // `add(undefined)` names a token, unlike an argument that was left out.
  if (i >= m.required && v->IsUndefined() && !(m.rest && (letter == 'S' || letter == 'm'))) return true;
  bool nothing = v->IsNullOrUndefined();
  switch (letter) {
    case 's':
      if (nothing) { a.kind = NT_V8_NULL; return true; }
      break;
    case 'T': case 'E': case 'M':
      if (letter == 'T' ? nothing : v->IsNull()) { a.kind = NT_V8_TEXT; a.at = uint32_t(text.size()); return true; }
      break;
    case 'n': case 'g':
      if (nothing) { a.kind = NT_V8_NULL; return true; }
      break;
    default: break;
  }
  switch (letter) {
    case 'S': case 's': case 'E': case 'T': case 'm': case 'M': {
      Local<v8::String> s;
      if (!v->ToString(cx).ToLocal(&s)) return false;
      if (!text.add(iso, s, a)) return false;
      if ((letter == 'm' || letter == 'M') && v->IsObject()) a.handle = lend(rt, v);
      return true;
    }
    case 'P':  // an object of ours, or else its text
      if (v->IsObject()) describe_object(iso, v.As<v8::Object>(), a);
      if (a.kind == NT_V8_OBJECT && a.len) { a.handle = lend(rt, v); return true; }
      a = {NT_V8_UNDEFINED, 0, 0, 0, 0, 0};
      return convert(m, cx, i, 'S', v, text, a);
    case 'c':  // a node, or else text
      if (v->IsObject()) describe_object(iso, v.As<v8::Object>(), a);
      if (a.pad || a.kind == NT_V8_NODE || is_like_node(rt, a)) { a.handle = lend(rt, v); return true; }
      a = {NT_V8_UNDEFINED, 0, 0, 0, 0, 0};
      return convert(m, cx, i, 'S', v, text, a);
    case 'N': case 'n':
      if (v->IsObject()) describe_object(iso, v.As<v8::Object>(), a);
      // The host refuses a node of another page, since that is a gap of ours and it keeps the list.
      if (a.pad && a.pad != NT_V8_PROXY) a.pad = 2;
      else if (a.kind != NT_V8_NODE && !is_like_node(rt, a)) { wrong_type(m, i, "Node"); return false; }
      a.handle = lend(rt, v);
      return true;
    case 'f': case 'g':
      if (!v->IsFunction()) { wrong_type(m, i, "Function"); return false; }
      a.kind = NT_V8_FUNCTION;
      a.handle = lend(rt, v);
      return true;
    case 'd': case 'r':
      a.kind = NT_V8_NUMBER;
      return v->NumberValue(cx).To(&a.number);
    case 'l': {
      int32_t n;
      if (!v->Int32Value(cx).To(&n)) return false;
      a.kind = NT_V8_NUMBER;
      a.number = n;
      return true;
    }
    case 'b':
      a.kind = NT_V8_BOOL;
      a.number = v->BooleanValue(iso);
      return true;
    default: return put_value(rt, v, text, a);
  }
}

// Says for whom arguments are converted, which can run scripts that call other members.
struct Asked {
  nt_v8_rt *rt;
  World *outer;
  explicit Asked(World *w) : rt(w->rt), outer(w->rt->asked) { rt->asked = rt->shares ? w : nullptr; }
  ~Asked() { rt->asked = outer; }
};
// Forgets the call's borrowed values on every way out.
struct Borrowed {
  nt_v8_rt *rt;
  size_t base;
  explicit Borrowed(nt_v8_rt *r) : rt(r), base(r->temps.size()) {}
  ~Borrowed() { rt->temps.resize(base); }
};
// Ties a value to the life of `o`, an object of `cx`, which is entered. `f` is the call that wants that, if it counts for
// Identity::only_by.
nt_v8_val keep_for(nt_v8_rt *rt, Local<v8::Context> cx, Local<v8::Object> o, Local<Value> kept, const Frame *f, uint16_t by = 0) {
  v8::Isolate *iso = rt->iso;
  if (f && f->method && f->method->op <= UINT16_MAX && f->self == o) by = uint16_t(f->method->op);
  uint32_t at = new_slot(rt);
  rt->slots[at].root = false;
  rt->slots[at].by = by;
  nt_v8_val r = uint64_t(rt->slots[at].uses) << 32 | (at + 1);
  // Where the owner refers to its newest shelf from.
  bool is_plain = is_wrapper(o) && !is_own(o);
  Identity *who = is_plain ? identity(iso, o) : nullptr;
  World *w = is_plain && !(who && who->is_node) ? world_of(cx) : nullptr;
  bool is_global = w && o == cx->Global(), is_ours = is_plain && !is_global;
  Local<v8::Private> key;
  Local<v8::Object> shelf;
  uint32_t first = 0;
  if (is_global) {
    shelf = w->held.Get(iso);
  } else if (is_ours) {
    Local<v8::Data> old = o->GetInternalField(kHeld);
    first = who ? std::exchange(who->only, 0) : 0;
    if (!first && is_shelf(old)) {
      shelf = old.As<v8::Object>();
    } else if (!first && who && who->is_node) {
      // Most nodes keep one listener at most, which needs no shelf.
      o->SetInternalField(kHeld, kept);
      who->only = at + 1;
      who->only_by = by;
      rt->slots[at].keeper = static_cast<Wrapper *>(who)->at;
      return r;
    }
  } else {
    key = v8::Private::ForApi(iso, literal(iso, "nt.held"));
    Local<Value> old;
    if (o->GetPrivate(cx, key).ToLocal(&old) && is_shelf(old)) shelf = old.As<v8::Object>();
  }
  if (shelf.IsEmpty() || shelf_of(rt, shelf).used == (1u << Shelf::kRoom) - 1) {
    Local<v8::Object> next = new_shelf(rt, cx, shelf);
    if (next.IsEmpty()) {
      if (first) free_slot(rt, first - 1);
      free_slot(rt, at);
      return make(rt, v8::Undefined(iso));
    }
    if (first) put_on(rt, shelf_of(rt, next), next, first - 1, o->GetInternalField(kHeld));
    if (is_global) w->held.Reset(iso, next);
    else if (is_ours) o->SetInternalField(kHeld, next);
    else (void)o->SetPrivate(cx, key, next);
    shelf = next;
  }
  put_on(rt, shelf_of(rt, shelf), shelf, at, kept);
  return r;
}
// The same for a node. React gives its root more than a hundred listeners in a row.
nt_v8_val keep_for_node(nt_v8_rt *rt, Local<v8::Context> cx, Local<v8::Object> o, Local<Value> kept, uint16_t by = 0) {
  if (rt->filling) {
    Shelf &b = rt->shelves[rt->filling];
    if (!b.it.IsEmpty() && b.used != (1u << Shelf::kRoom) - 1 && b.it == o->GetInternalField(kHeld).As<Value>()) {
      uint32_t at = new_slot(rt);
      rt->slots[at].root = false;
      rt->slots[at].by = by;
      put_on(rt, b, b.it.Get(rt->iso), at, kept);
      return uint64_t(rt->slots[at].uses) << 32 | (at + 1);
    }
  }
  return keep_for(rt, cx, o, kept, nullptr, by);
}
// What `onclick = f` or the like kept on a node. `known` is false when only the host can tell.
Local<Value> handler_on(nt_v8_rt *rt, Local<v8::Object> o, const Identity &who, uint32_t op, bool *known) {
  Local<v8::Data> held = o->GetInternalField(kHeld);
  *known = true;
  if (who.only) return who.only_by == op ? held.As<Value>() : Local<Value>();
  if (!held->IsValue() || held.As<Value>()->IsUndefined()) return {};
  *known = is_shelf(held);
  // Its style alone: there is no handler.
  if (!*known && held.As<Value>()->IsObject() && is_own(held.As<Value>().As<v8::Object>(), kOwnStyle)) *known = true;
  else if (*known)
    for (uint32_t at = shelf_of(rt, held.As<v8::Object>()).at; at; at = rt->shelves[at].older) {
      const Shelf &b = rt->shelves[at];
      for (uint32_t left = b.handlers; left; left &= left - 1)
        if (int i = std::countr_zero(left); rt->slots[b.slots[i]].by == op) return b.it.Get(rt->iso)->GetInternalField(Shelf::kFirst + i).As<Value>();
    }
  return {};
}
// Keeps calls back. `self` is an object of the member's interface, which V8 has checked.
class Later {
 public:
  static constexpr size_t kValues = 12;
  // Makes room for a call. False when this object's calls can't wait.
  bool open(nt_v8_rt *rt, Local<v8::Object> self, size_t text, bool of_node = false) {
    uint32_t at;
    if (!field(self, kSelf, &at) || !at) return false;
    const Wrapper *who = &rt->wrappers[at];
    // An object that a constructor is still making is no such one yet.
    if (who->is_node != of_node || (!of_node && who->extra != who->iface)) return false;
    World *w = rt->worlds[who->world].get();
    Waiting &q = rt->waiting;
    // What a script does to its new elements waits together.
    bool joins = of_node && (q.notes || !q.count) && rt->fresh.find(w, who->id);
    if (joins && !q.notes) { q.prepare(); nt_begin_notes(rt, w); }
    if (q.notes != joins || q.world != w || Waiting::kRecords - q.count < 1 + kValues / 4 || Waiting::kText - q.text_len < text) {
      if (q.count) nt_send_waiting(rt);
      q.prepare();
      if (joins) nt_begin_notes(rt, w);
      q.world = w;
    }
    if (joins) q.mixed = true;
    q_ = &q;
    head_ = &q.records[q.count];
    head_->at = who->id;
    head_->len = of_node ? who->extra : who->iface + 1;
    text_ = q.text_len;
    return true;
  }
  void put(size_t i, double v) { memcpy(place(i), &v, 8); }
  // False when it is not plain ASCII.
  bool put(size_t i, const char *s, size_t n) {
    if (s) memcpy(room(), s, n);
    unsigned char all = 0;
    for (size_t k = 0; k < n; k++) all |= static_cast<unsigned char>(room()[k]);
    uint64_t v = text_ | uint64_t(n) << 32;
    memcpy(place(i), &v, 8);
    text_ += n;
    return all < 0x80;
  }
  char *room() { return &q_->text[text_]; }
  // Until here nothing has happened. `kinds` has two bits for each of the `n` values.
  void close(uint32_t op, size_t n, uint32_t kinds) {
    for (size_t i = n; i < 2 || i % 4 != 2; i++) put(i, 0.0);
    head_->kind = op;
    head_->pad = uint32_t(n) | kinds << 8;
    q_->count += n > 2 ? 1 + (n + 1) / 4 : 1;
    q_->text_len = text_;
  }

 private:
  char *place(size_t i) { return reinterpret_cast<char *>(&head_->number) + i * 8; }
  Waiting *q_;
  nt_v8_arg *head_;
  size_t text_;
};
// A smi, without a call into V8.
inline uint32_t small(Local<Value> v) { return uint32_t(v8::internal::Internals::SmiValue(v8::internal::ValueHelper::ValueAsAddress(*v))); }
// The host failed a check of its own and gave up the call, so the page can't go on.
void stop_broken(World *w) {
  nt_v8_rt *rt = w->rt;
  rt->broken = int64_t(w->group->id);
  rt->iso->TerminateExecution();
  // Scripts notice at their next loop or call. This one notices for them, before they go on.
  Local<v8::Context> cx = w->context.Get(rt->iso);
  Local<v8::Script> stop;
  if (v8::Script::Compile(cx, literal(rt->iso, "for (;;);")).ToLocal(&stop)) (void)stop->Run(cx);
}
// Takes what the host lent during a call that is over, unless it was called again since. With `before`, from a call that
// makes and changes no list, a loop over one goes on with what it has.
inline void take_loan(nt_v8_rt *rt, const Loan &lent, const Loan *before) {
  rt->loan = lent.call == rt->host.call() ? lent : Loan{};
  if (!before || !before->owner || before->owner != rt->loan.owner) return;
  rt->loan.active = before->active;
  if (!before->list || rt->loan.list) return;
  rt->loan.list = before->list;
  rt->loan.step = before->step;
  rt->loan.list_at = before->list_at;
  rt->loan.list_count = before->list_count;
}
// For one that changes no style either.
inline void keep_styles(nt_v8_rt *rt, const Loan &before) {
  if (!before.owner || before.owner != rt->loan.owner) return;
  rt->loan.said = before.said;
  rt->loan.said_op = before.said_op;
  if (!rt->loan.states.bits) rt->loan.states = before.states;
  if (!before.styles || rt->loan.styles) return;
  rt->loan.bare = before.bare;
  rt->loan.bare_count = before.bare_count;
  rt->loan.styles = before.styles;
  rt->loan.style_count = before.style_count;
  rt->loan.style_stamp = before.style_stamp;
}
// For one that also leaves the number of custom properties alone.
inline void take_styled(nt_v8_rt *rt, const Loan &lent, const Loan &before) {
  take_loan(rt, lent, &before);
  if (!before.owner || before.owner != rt->loan.owner) return;
  rt->loan.styled = before.styled;
  rt->loan.styled_kind = before.styled_kind;
  rt->loan.styled_length = before.styled_length;
}
bool call_host(World *w, const Method *m, uint32_t op, Local<Value> self, v8::ReturnValue<Value> *rv, Local<v8::Object> fresh, uint32_t iface, const nt_v8_arg *args, size_t argc, const Text &text) {
  nt_v8_rt *rt = w->rt;
  if (rt->waiting.count) nt_send_waiting(rt);
  rt->fresh.clear();
  Frame f{m, w, rv, fresh, iface, false, {}, {}, 0, rt->frame};
  nt_v8_call call{rt, rt->user, w->group->page, w->id, op, {}};
  // V8 has checked the receiver of a member against its interface.
  bool sure = m && (m->kind == NT_V8_GETTER || m->kind == NT_V8_SETTER || m->kind == NT_V8_METHOD) && !rt->interfaces[m->iface].has_window;
  if (sure) describe_wrapper(rt->iso, self.As<v8::Object>(), call.self);
  World *asked = rt->asked;
  rt->asked = rt->shares ? w : nullptr;
  if (sure || describe(rt->iso, self, call.self)) {
    f.self = self;
    f.serial = ++rt->serial & 0x7fffffff;
    call.self.handle = kTemp | uint64_t(f.serial) << 32 | kSelfTemp;
    if (Local<v8::Object> o = self.As<v8::Object>(); call.self.kind == NT_V8_OBJECT && !call.self.len && self->IsObject() && is_wrapper(o) && is_own(o))
      if (const Identity *who = own_owner(rt->iso, o)) { call.self.kind = NT_V8_NODE; call.self.at = who->id; call.self.len = who->extra; call.self.pad = style_kind(o); }
  }
  rt->asked = nullptr;
  // Reading a node neither changes nor makes a list.
  Loan before;
  if (sure && ((m->kind == NT_V8_GETTER && op < NT_V8_CHILD_NODES) || op == NT_V8_MATCHES || op == NT_V8_CLOSEST)) before = rt->loan;
  uint32_t active = op == NT_V8_LIST_LENGTH || op == NT_V8_LIST_INDEX || (op == NT_V8_LABELS && sure) ? rt->loan.active : Loan::kNotAsked;
  const World *owner = rt->loan.owner;
  rt->frame = &f;
  if (!rt->host(&call, args, argc, text.data(), text.size())) stop_broken(w);
  take_loan(rt, f.loan, &before);
  keep_styles(rt, before);
  if (active != Loan::kNotAsked && rt->loan.owner == owner) rt->loan.active = active;
  if (op == NT_V8_ACTIVE_ELEMENT && sure && f.answered && call.self.kind == NT_V8_NODE && call.self.at == kDocument) {
    Local<Value> v = rv->Get();
    uint32_t of;
    if (v->IsNull()) rt->loan.active = 0;
    else if (v->IsObject() && near(v.As<v8::Object>(), &of)) rt->loan.active = of & ((1u << kIdBits) - 1);
  }
  rt->frame = f.outer;
  rt->asked = asked;
  for (nt_v8_val v : f.read) drop(rt, v);
  if (!f.thrown.IsEmpty() && !rt->iso->IsExecutionTerminating()) {
    Local<v8::Context> cx = w->context.Get(rt->iso);
    Local<v8::Promise::Resolver> d;
    if (f.promises && v8::Promise::Resolver::New(cx).ToLocal(&d)) {
      (void)d->Reject(cx, f.thrown);
      rv->Set(d->GetPromise());
    } else {
      rt->iso->ThrowException(f.thrown);
    }
  }
  return f.answered;
}

// `Date` shows the page's own time, which the host tells. V8 asks its platform for the time, without
// saying for whom.
double (*g_real_time)(v8::Platform *);
double time_of(World *w, uint32_t op) {
  nt_v8_rt *rt = w->rt;
  double now = 0;
  Frame f{nullptr, w, nullptr};
  f.outer = rt->frame;
  f.number = &now;
  nt_v8_call call{rt, rt->user, w->group->page, w->id, op, {}};
  rt->frame = &f;
  rt->host.ask_clock(&call);
  rt->frame = f.outer;
  return now;
}
double page_time(v8::Platform *platform) {
  v8::Isolate *iso = v8::Isolate::TryGetCurrent();
  auto *rt = iso ? static_cast<nt_v8_rt *>(iso->GetData(0)) : nullptr;
  if (rt && iso->InContext()) {
    v8::HandleScope hs(iso);
    World *w = world_of(iso->GetCurrentContext());
    if (w) {
      double now = time_of(w, NT_V8_CLOCK);
      if (now > 0) return now;
    }
  }
  return g_real_time(platform);
}
int64_t page_time_ms(v8::Platform *p) { return int64_t(std::floor(page_time(p))); }
double page_time_whole(v8::Platform *p) { return std::floor(page_time(p)); }

// Where a virtual function is in its class's table, by the C++ ABI of both systems.
template <class F>
size_t slot_of(F f) {
  struct { uintptr_t at; ptrdiff_t adjust; } m;
  static_assert(sizeof m == sizeof f);
  memcpy(&m, &f, sizeof m);
  return (m.adjust & 1 ? m.at : m.at - 1) / sizeof(void *);
}
// The platform belongs to the archive, and most of its functions take types of the archive's C++
// library, so no class of ours can stand in for it. It gets a copy of its own table instead, with
// other functions for the time of day.
void take_over_clock(v8::Platform *p) {
  size_t whole = slot_of(&v8::Platform::CurrentClockTimeMilliseconds), plain = slot_of(&v8::Platform::CurrentClockTimeMillis),
         fine = slot_of(&v8::Platform::CurrentClockTimeMillisecondsHighResolution);
  // Two words stand before the table: an offset and the type. Seven more functions come after the clock's.
  const size_t before = 2, count = std::max({whole, plain, fine}) + 1 + 7;
  static void *table[64];
  if (before + count > 64) nt_die("the platform's table is longer than expected");
  void ***object = reinterpret_cast<void ***>(p);
  memcpy(table, *object - before, (before + count) * sizeof(void *));
  void **functions = table + before;
  memcpy(&g_real_time, &functions[plain], sizeof g_real_time);
  functions[whole] = reinterpret_cast<void *>(page_time_ms);
  functions[plain] = reinterpret_cast<void *>(page_time_whole);
  functions[fine] = reinterpret_cast<void *>(page_time);
  *object = functions;
}

struct Args {
  nt_v8_arg few[6];
  std::unique_ptr<nt_v8_arg[]> many;
  nt_v8_arg *at = few;
  explicit Args(size_t n) {
    if (n > 6) { many.reset(new nt_v8_arg[n]); at = many.get(); }
  }
};

bool may_reach(Local<v8::Context> cx, Local<v8::Object> window, Local<Value>);
// Whether strangers may not use the object: a window or its `location`.
bool is_guarded(nt_v8_rt *rt, Local<v8::Object> o) {
  const Identity *who = is_wrapper(o) ? identity(rt->iso, o) : nullptr;
  return who && !who->is_node && (int32_t(who->iface) == rt->window || int32_t(who->iface) == rt->location);
}
Local<v8::Object> ask_for_window(v8::Isolate *iso, uint32_t group, bool location = false);
// What members of a window and its `location` answer whose page is gone. The rest gives nothing.
void answer_orphan(const Method &m, const v8::FunctionCallbackInfo<Value> &info) {
  v8::Isolate *iso = info.GetIsolate();
  if (m.kind == NT_V8_SETTER) return;
  if (int32_t(m.iface) == m.rt->window) {
    if (m.name == "closed") info.GetReturnValue().Set(true);
    if (m.name == "length") info.GetReturnValue().Set(0);
    if (m.name == "parent" || m.name == "top" || m.name == "opener" || m.name == "frameElement") info.GetReturnValue().SetNull();
  } else if (int32_t(m.iface) == m.rt->location) {
    if (m.name == "ancestorOrigins") return info.GetReturnValue().Set(v8::Array::New(iso));
    bool whole = m.name == "href" || m.name == "toString";
    info.GetReturnValue().Set(literal(iso, whole ? "about:blank" : m.name == "origin" ? "null" : m.name == "protocol" ? "about:" : m.name == "pathname" ? "blank" : ""));
  }
}
// Members that strangers may use work on a window or `location` of theirs, too: `focus.call(other)`.
void call_foreign(const Method &m, World *of, const v8::FunctionCallbackInfo<Value> &info) {
  static const std::unordered_set<std::string> window = {"window", "self", "location", "closed", "frames", "length", "top", "opener", "parent", "postMessage", "focus", "blur", "close"};
  v8::Isolate *iso = info.GetIsolate();
  Local<v8::Context> cx = iso->GetCurrentContext();
  const Identity *who = identity(iso, info.This());
  bool place = int32_t(who->iface) == m.rt->location;
  if (!(place ? m.name == "replace" || (m.name == "href" && m.kind == NT_V8_SETTER) : window.contains(m.name) && int32_t(m.iface) == m.rt->window))
    return (void)ask_for_window(iso, UINT32_MAX);
  Local<v8::Object> o;
  if (uint32_t(info.Length()) < m.required) return fail_call(m, std::to_string(m.required) + " argument required, but only 0 present.");
  Local<v8::String> name = literal(iso, m.name), text;
  Local<Value> f, r;
  std::vector<Local<Value>> args;
  for (int i = 0; i < info.Length(); i++) args.push_back(info[i]);
  if ((place || m.kind == NT_V8_SETTER) && !args[0]->ToString(cx).ToLocal(&text)) return;
  if (!(o = ask_for_window(iso, of->group->id, place)).IsEmpty()) {
    if (m.kind == NT_V8_SETTER) (void)o->Set(cx, name, text);
    else if (m.kind == NT_V8_GETTER && o->Get(cx, name).ToLocal(&r)) info.GetReturnValue().Set(r);
    else if (m.kind == NT_V8_METHOD && o->Get(cx, name).ToLocal(&f) && f->IsFunction() && f.As<v8::Function>()->Call(cx, o, int(args.size()), args.data()).ToLocal(&r)) info.GetReturnValue().Set(r);
  }
}
// V8's own functions for this are not inlined.
inline bool number_in(Local<Value> v, double *out) {
  using I = v8::internal::Internals;
  auto at = v8::internal::ValueHelper::ValueAsAddress(*v);
  if (!I::HasHeapObjectTag(at)) { *out = I::SmiValue(at); return true; }
  if (!v->IsNumber()) return false;
  *out = v.As<v8::Number>()->Value();
  return true;
}
// Keeps back a call whose arguments are what the member wants, so that nothing has to be converted.
bool called_later(const Method &m, const v8::FunctionCallbackInfo<Value> &info) {
  size_t n = size_t(info.Length());
  if (n < m.required || n > Later::kValues || (!m.rest && n > m.args.size())) return false;
  constexpr size_t kLongest = 256;  // of a text
  Later call;
  if (!call.open(m.rt, info.This(), n * kLongest)) return false;
  uint32_t kinds = 0;
  for (size_t i = 0; i < n; i++) {
    Local<Value> v = info[int(i)];
    char letter = m.args[std::min(i, m.args.size() - 1)];
    if (letter == 'd' || letter == 'r') {
      double d;
      if (!number_in(v, &d) || (letter == 'r' && d < 0)) return false;
      call.put(i, d);
      kinds |= NT_V8_VALUE_NUMBER << 2 * i;
    } else if (letter == 'b') {
      if (!v->IsBoolean()) return false;
      call.put(i, v->IsTrue());
      kinds |= NT_V8_VALUE_BOOL << 2 * i;
    } else {
      if (!v->IsString()) return false;
      Local<v8::String> s = v.As<v8::String>();
      size_t len = size_t(s->Length());
      if (len > kLongest || !s->IsOneByte()) return false;
      s->WriteOneByte(info.GetIsolate(), 0, uint32_t(len), reinterpret_cast<uint8_t *>(call.room()));
      if (!call.put(i, nullptr, len)) return false;
      kinds |= NT_V8_VALUE_TEXT << 2 * i;
    }
  }
  call.close(m.op, n, kinds);
  return true;
}

constexpr uint16_t kConnected = 1;  // of nt.dom
inline const nt_v8_tree_node *lent_node(const Loan &t, Local<v8::Object> self);
// Sets a property of an inline style the short way, see NT_V8_STYLE_PUT. The host lends the tree again, whose tables can
// have moved for the attribute. Answers false when the operation itself has to run.
bool style_set(nt_v8_rt *rt, uint32_t op, Local<v8::Object> self, Local<v8::String> name, Local<Value> v) {
  if (!is_own(self, kOwnStyle)) return false;
  const Identity *who = own_owner(rt->iso, self);
  if (!who) return false;
  World *w = rt->worlds[static_cast<const Wrapper *>(who)->world].get();
  constexpr int kLongest = 64;
  if (name->Length() > kLongest) return false;
  uint8_t text[2 * kLongest];
  nt_v8_arg a[2] = {};
  if (v->IsString()) {
    Local<v8::String> s = v.As<v8::String>();
    if (s->Length() > kLongest || !s->IsOneByte()) return false;
    a[1].kind = NT_V8_TEXT;
    a[1].len = uint32_t(s->Length());
    s->WriteOneByte(rt->iso, 0, a[1].len, text);
  } else if (v->IsNumber()) {
    a[1].kind = NT_V8_NUMBER;
    a[1].number = v.As<v8::Number>()->Value();
  } else if (v->IsNull()) {
    a[1].kind = NT_V8_TEXT;
  } else {
    return false;
  }
  for (uint32_t i = 0; i < a[1].len; i++) if (text[i] >= 0x80) return false;
  StyleNames::Name &known = rt->style_names.at(name);
  bool is_set = op == NT_V8_STYLE_SET;
  if (known.string != name) {
    known.string.Reset(rt->iso, name);
    known.means[0] = known.means[1] = 0;
  }
  a[0].kind = NT_V8_TEXT;
  a[0].at = a[1].len;
  a[0].pad = known.means[is_set];
  // A custom property has no number for its name, only one that says so.
  if (a[0].pad == 0 || a[0].pad == kCustomName) {
    if (!name->IsOneByte()) return false;
    a[0].len = uint32_t(name->Length());
    name->WriteOneByte(rt->iso, 0, a[0].len, text + a[0].at);
    for (uint32_t i = 0; i < a[0].len; i++) if (text[a[0].at + i] >= 0x80) return false;
  }
  Waiting &q = rt->waiting;
  bool may_wait = a[1].kind == NT_V8_TEXT && a[1].len && rt->fresh.find(w, who->id);
  if (may_wait && a[0].pad && (q.notes || !q.count) && rt->sure_styles.has(a[0].pad, text, a[1].len)) {
    q.prepare();
    if (q.count && (Waiting::kRecords - q.count < 2 || Waiting::kText - q.text_len < kLongest)) nt_send_waiting(rt);
    nt_begin_notes(rt, w);
    memcpy(&q.text[q.text_len], text, a[1].len);
    q.records[q.count++] = {NT_V8_STYLE_PUT | NT_V8_QUICK, who->id, uint32_t(q.text_len), a[1].len, 0, a[0].pad};
    q.text_len += a[1].len;
    return true;
  }
  if (q.count) nt_send_waiting(rt);
  nt_v8_call call{rt, rt->user, w->group->page, w->id, op, {NT_V8_NODE, who->id, who->extra, 0, 0, 0}};
  // On the page a new custom property makes computed styles longer.
  if (const nt_v8_tree_node *n = lent_node(rt->loan, self->GetInternalField(kHeld).As<Value>().As<v8::Object>()); !n || n->flags & kConnected) rt->loan.styled = 0;
  Loan before = rt->loan;
  World *outer = std::exchange(rt->short_world, w);
  int32_t done = rt->host(&call, a, 2, text, a[0].at + a[0].len);
  rt->short_world = outer;
  take_styled(rt, Loan(rt->loan), before);
  if (!done) { stop_broken(w); return true; }
  known.means[is_set] = uint32_t(done) >> 2;
  if (may_wait && (done & 3) == NT_V8_STYLE_SURE) rt->sure_styles.add(known.means[is_set], text, a[1].len);
  return (done & 3) >= NT_V8_STYLE_DONE;
}

// The node of a computed style whose values the shim may know, or NULL.
inline const nt_v8_tree_node *styled_node(nt_v8_rt *rt, Local<v8::Object> self) {
  const Loan &t = rt->loan;
  // The size of a frame can change the styles in it.
  if (!t.styles || rt->shares || rt->waiting.count) return nullptr;
  const nt_v8_tree_node *n = lent_node(t, self->GetInternalField(kHeld).As<Value>().As<v8::Object>());
  return n && n->flags & kConnected && n->kind == 3 ? n : nullptr;
}
// Whether this is the style of a `::before` or `::after` that isn't there.
bool has_no_box(nt_v8_rt *rt, Local<v8::Object> self) {
  const Loan &t = rt->loan;
  if (!t.bare_count || !(style_kind(self) & (NT_V8_BEFORE | NT_V8_AFTER))) return false;
  const nt_v8_tree_node *n = styled_node(rt, self);
  size_t at = n ? size_t(n - t.nodes) : 0;
  return n && at / 64 < t.bare_count && t.bare[at / 64] >> at % 64 & 1;
}
// Where the value of a property is that the style of an element decides alone, or NULL when only the host can say. The
// place is empty until keep_word.
StyleWords::Word *word_of(nt_v8_rt *rt, Local<v8::Object> self, uint32_t prop) {
  const Loan &t = rt->loan;
  const nt_v8_tree_node *n = style_kind(self) == NT_V8_COMPUTED ? styled_node(rt, self) : nullptr;
  if (!n) return nullptr;
  size_t at = size_t(n - t.nodes);
  if (at >= t.style_count || t.styles[at] == NT_V8_NO_STYLE) return nullptr;
  StyleWords::Word &word = t.owner->group->names.words.at(t.styles[at], prop);
  if (word.style != t.styles[at] || word.prop != prop || word.stamp != t.style_stamp) {
    word.text.Reset();
    word.style = t.styles[at];
    word.prop = prop;
    word.stamp = t.style_stamp;
  }
  return &word;
}
void keep_word(nt_v8_rt *rt, Local<v8::Object> self, uint32_t prop, v8::ReturnValue<Value> rv) {
  constexpr int kLongest = 64;  // of a text that many elements share
  Local<Value> v = rv.Get();
  if (!v->IsString() || v.As<v8::String>()->Length() > kLongest) return;
  StyleWords::Word *word = word_of(rt, self, prop);
  if (!word) return;
  Local<v8::String> s = v.As<v8::String>()->InternalizeString(rt->iso);
  word->text.Reset(rt->iso, s);
  rv.Set(s);
}
// Reads a property of an inline or a computed style the short way, see NT_V8_STYLE_READ. The host only does that
// while nothing has to be brought up to date for it.
bool style_read(nt_v8_rt *rt, uint32_t op, Local<v8::Object> self, Local<v8::String> name, v8::ReturnValue<Value> rv) {
  if (!is_own(self, kOwnComputed) && !is_own(self, kOwnStyle)) return false;
  const Identity *who = own_owner(rt->iso, self);
  if (!who) return false;
  if (rt->waiting.count) nt_send_waiting(rt);
  World *w = rt->worlds[static_cast<const Wrapper *>(who)->world].get();
  constexpr int kLongest = 64;
  if (name->Length() > kLongest) return false;
  uint8_t text[kLongest];
  nt_v8_arg a{NT_V8_TEXT, 0, 0, 0, 0, 0};
  StyleNames::Name &known = rt->style_names.at(name);
  bool is_css = op == NT_V8_STYLE_ASK;
  if (known.means[is_css] & NT_V8_STYLE_CONTENT && known.string == name && has_no_box(rt, self)) {
    if (rt->none.IsEmpty()) rt->none.Reset(rt->iso, literal(rt->iso, "none"));
    rv.SetNonEmpty(rt->none);
    return true;
  }
  if (known.means[is_css] & NT_V8_STYLE_ALONE && known.string == name)
    if (const StyleWords::Word *word = word_of(rt, self, known.means[is_css]); word && !word->text.IsEmpty()) {
      rv.SetNonEmpty(word->text);
      return true;
    }
  if (known.string != name) {
    known.string.Reset(rt->iso, name);
    known.means[0] = known.means[1] = 0;
  }
  a.pad = known.means[is_css];
  if (a.pad == 0 || a.pad == kCustomName) {
    if (!name->IsOneByte()) return false;
    a.len = uint32_t(name->Length());
    name->WriteOneByte(rt->iso, 0, a.len, text);
    for (uint32_t i = 0; i < a.len; i++) if (text[i] >= 0x80) return false;
  }
  Frame f{nullptr, w, &rv};
  f.outer = rt->frame;
  nt_v8_call call{rt, rt->user, w->group->page, w->id, op, {NT_V8_NODE, who->id, who->extra, style_kind(self) | (rt->shares ? NT_V8_FRAMED : 0), 0, 0}};
  rt->frame = &f;
  Loan before = rt->loan;
  int32_t done = rt->host(&call, &a, 1, text, a.len);
  rt->frame = f.outer;
  take_styled(rt, f.loan, before);
  if (!done) { stop_broken(w); return true; }
  known.means[is_css] = uint32_t(done) >> 2;
  if ((done & 3) != NT_V8_STYLE_DONE) return false;
  keep_styles(rt, before);
  if (known.means[is_css] & NT_V8_STYLE_ALONE) keep_word(rt, self, known.means[is_css], rv);
  return true;
}

void called(const Method &m, const v8::FunctionCallbackInfo<Value> &info) {
  if (m.waits && called_later(m, info)) return;
  bool construct = m.kind == NT_V8_CONSTRUCTOR;
  if (construct && !info.IsConstructCall())
    return fail_call(m, "Please use the 'new' operator, this DOM object constructor cannot be called as a function.");
  v8::Isolate *iso = info.GetIsolate();
  Local<v8::Context> cx = iso->GetCurrentContext();
  World *w = calling_world(m.rt);
  // A node can outlive the page that made it, in another one.
  if (!w && !construct && is_wrapper(info.This())) w = home_of(m.rt, identity(iso, info.This()));
  if (!w) return;
  uint32_t given = uint32_t(info.Length()), declared = uint32_t(m.args.size());
  if (w->rt->shares && !construct) {
    // A member borrowed from another page works on the object's own. So does `getComputedStyle`.
    w = owner_of(w, info.This());
    if (w && given && m.follows) w = owner_of(w, info[0]);
    if (!w) return answer_orphan(m, info);
    // V8 checks members that are read from a window of another origin, not those that are lent to it.
    Local<v8::Context> to = w->context.Get(iso);
    // Everything else stays usable for whoever got it when that was allowed.
    if (w != world_of(cx) && to->GetSecurityToken() != cx->GetSecurityToken() && is_guarded(m.rt, info.This()) && !may_reach(cx, to->Global(), {}))
      return call_foreign(m, w, info);
  }
  Asked asked(w);
  if (given < m.required) {
    return fail_call(m, std::to_string(m.required) + " argument" + (m.required == 1 ? "" : "s") + " required, but only " +
                            std::to_string(given) + " present.");
  }
  uint32_t argc = m.rest ? std::max(given, declared - 1) : declared;
  Borrowed borrowed(m.rt);
  Args args(argc);
  Text text;
  for (uint32_t i = 0; i < argc; i++)
    if (char letter = m.args[std::min(i, declared - 1)]; !convert(m, cx, i, letter, letter == 't' ? info.NewTarget() : info[int(i)], text, args.at[i])) return;
  v8::ReturnValue<Value> rv = info.GetReturnValue();
  if (construct) {
    Interface &k = m.rt->interfaces[m.iface];
    if (!k.blank) {
      Wrapper *blank = m.rt->wrappers.take();
      blank->iface = uint16_t(m.iface);
      blank->world = UINT32_MAX;
      k.blank = blank->at;
    }
    identify(m.rt, info.This(), &m.rt->wrappers[k.blank]);
  }
  call_host(w, &m, m.op, info.This(), &rv, construct ? info.This() : Local<v8::Object>(), m.iface, args.at, argc, text);
}
void member_called(const v8::FunctionCallbackInfo<Value> &info) {
  auto *rt = static_cast<nt_v8_rt *>(info.GetIsolate()->GetData(0));
  called(rt->methods[info.Data().As<v8::Uint32>()->Value()], info);
}

// `setProperty` with a name and a value.
void style_called(const v8::FunctionCallbackInfo<Value> &info) {
  auto *rt = static_cast<nt_v8_rt *>(info.GetIsolate()->GetData(0));
  // An empty priority, as whoever copies styles passes, is none.
  bool plain = info.Length() == 2 || (info.Length() == 3 && info[2]->IsString() && info[2].As<v8::String>()->Length() == 0);
  if (!plain || !info[0]->IsString() || !style_set(rt, NT_V8_STYLE_SET, info.This(), info[0].As<v8::String>(), info[1])) member_called(info);
}
// `getPropertyValue`.
void style_asked(const v8::FunctionCallbackInfo<Value> &info) {
  auto *rt = static_cast<nt_v8_rt *>(info.GetIsolate()->GetData(0));
  if (!info.Length() || !info[0]->IsString() || !style_read(rt, NT_V8_STYLE_ASK, info.This(), info[0].As<v8::String>(), info.GetReturnValue())) member_called(info);
}
// `getPropertyPriority`. A computed style has none.
void priority_asked(const v8::FunctionCallbackInfo<Value> &info) {
  if (info.Length() && info[0]->IsString() && is_own(info.This(), kOwnComputed)) info.GetReturnValue().SetEmptyString();
  else member_called(info);
}

// Optimized code calls these instead of member_called for a call that can wait.
void put_fast(Text &, nt_v8_arg &a, double v) { a = {NT_V8_NUMBER, 0, 0, 0, v, 0}; }
void put_fast(Text &, nt_v8_arg &a, bool v) { a = {NT_V8_BOOL, 0, 0, 0, double(v), 0}; }
void put_fast(Text &text, nt_v8_arg &a, const v8::FastOneByteString &v) {
  a = {NT_V8_UNDEFINED, 0, 0, 0, 0, 0};
  text.add_latin1(v.data, v.length, a);
}
bool later(Later &call, size_t i, double v, uint32_t &kinds) { call.put(i, v); kinds |= NT_V8_VALUE_NUMBER << 2 * i; return true; }
bool later(Later &call, size_t i, bool v, uint32_t &kinds) { call.put(i, v); kinds |= NT_V8_VALUE_BOOL << 2 * i; return true; }
bool later(Later &call, size_t i, const v8::FastOneByteString &v, uint32_t &kinds) { kinds |= NT_V8_VALUE_TEXT << 2 * i; return call.put(i, v.data, v.length); }
bool negative(double v) { return v < 0; }
template <class T> bool negative(const T &) { return false; }
size_t text_of(const v8::FastOneByteString &v) { return v.length; }
template <class T> size_t text_of(const T &) { return 0; }

template <class... A>
struct Fast {
  static void call(Local<v8::Object> self, A... values, v8::FastApiCallbackOptions &options) {
    auto *rt = static_cast<nt_v8_rt *>(options.isolate->GetData(0));
    uint32_t at = small(options.DataV2().template As<Value>());
    const Quick q = rt->quick[at];
    size_t text = (text_of(values) + ... + 0), i = 0;
    bool wrong = text > Waiting::kText;
    if (q.radii) ((wrong |= (q.radii >> i++ & 1) && negative(values)), ...);
    Later call;
    if (!wrong && call.open(rt, self, text)) {
      uint32_t kinds = 0;
      i = 0;
      if ((later(call, i++, values, kinds) && ... && true)) return call.close(q.op, sizeof...(A), kinds);
    }
    now(rt->methods[at], self, values..., options);
  }
  // It throws, or says something that has to be converted.
  static void now(const Method &m, Local<v8::Object> self, A... values, v8::FastApiCallbackOptions &options) {
    v8::HandleScope hs(options.isolate);
    auto *w = static_cast<World *>(self->GetAlignedPointerFromEmbedderDataInCreationContext(options.isolate, kWorldSlot, kTag));
    if (!w) return;
    constexpr size_t n = sizeof...(A);
    nt_v8_arg args[n + 1];
    Text text;
    size_t i = 0;
    (put_fast(text, args[i++], values), ...);
    call_host(w, &m, m.op, self, nullptr, {}, 0, args, n, text);
  }
};
// By the letters of the arguments, where `d` stands for `r` too.
struct FastCall { const char *letters; v8::CFunction function; };
const std::vector<FastCall> &fast_calls() {
  using d = double;
  using b = bool;
  using s = const v8::FastOneByteString &;
  static const std::vector<FastCall> all = {
      {"", v8::CFunction::Make(Fast<>::call)}, {"d", v8::CFunction::Make(Fast<d>::call)}, {"dd", v8::CFunction::Make(Fast<d, d>::call)},
      {"dddd", v8::CFunction::Make(Fast<d, d, d, d>::call)}, {"ddddd", v8::CFunction::Make(Fast<d, d, d, d, d>::call)},
      {"dddddb", v8::CFunction::Make(Fast<d, d, d, d, d, b>::call)}, {"dddddd", v8::CFunction::Make(Fast<d, d, d, d, d, d>::call)},
      {"b", v8::CFunction::Make(Fast<b>::call)}, {"S", v8::CFunction::Make(Fast<s>::call)}, {"Sdd", v8::CFunction::Make(Fast<s, d, d>::call)}};
  return all;
}
std::vector<v8::CFunction> fast_forms(const Method &m) {
  std::vector<v8::CFunction> out;
  std::string letters = m.args;
  for (char &c : letters) if (c == 'r') c = 'd'; else if (c == 'o') c = 'S';  // objects take the slow way
  for (size_t n = m.required; n <= letters.size(); n++)
    for (const FastCall &f : fast_calls())
      if (letters.compare(0, n, f.letters) == 0) out.push_back(f.function);
  return out;
}
// ---- changes in short form

// What scripts do most while they build a page. The host gets bare ids and texts, and no value of V8 has to
// be kept for it, since it can't run a script here. When anything is unusual, the ordinary call follows.
inline bool quick_id(const World *w, Local<v8::Object> o, uint32_t *id) {
  uint32_t n;
  if (!near(o, &n) || n >> (kIdBits + kTypeBits) != w->seat) return false;
  *id = n & ((1u << kIdBits) - 1);
  return true;
}
inline bool quick_node(const World *w, Local<Value> v, uint32_t *id) {
  return v->IsObject() && is_wrapper(v.As<v8::Object>()) && quick_id(w, v.As<v8::Object>(), id);
}
// The texts of such a call. What doesn't fit goes the ordinary way.
struct QuickText {
  static constexpr size_t kMost = 1024;
  char *at;  // the waiting texts, with room for as many more
  uint32_t size, end;
  QuickText(char *all, size_t used) : at(all), size(uint32_t(used)), end(uint32_t(used + kMost)) {}
  bool add(v8::Isolate *iso, Local<Value> v, nt_v8_arg &a) {
    a.kind = NT_V8_TEXT;
    a.at = size;
    if (v->IsInt32()) {
      auto done = std::to_chars(at + size, at + end, v.As<v8::Int32>()->Value());
      if (done.ec != std::errc()) return false;
      a.len = uint32_t(done.ptr - at) - size;
      size += a.len;
      return true;
    }
    if (!v->IsString()) return false;
    Local<v8::String> s = v.As<v8::String>();
    size_t n = size_t(s->Length()), room = end - size;
    if (n + 8 > room) return false;
    if (s->IsOneByte() && add_ascii(iso, s, n)) a.len = uint32_t(n);
    else if (n * 3 > room) return false;
    else a.len = uint32_t(s->WriteUtf8(iso, at + size, room, v8::String::WriteFlags::kReplaceInvalidUtf8));
    size += a.len;
    return true;
  }

 private:
  // Eight at a time: nearly all names and texts are short and plain. The last piece reaches back over the
  // one before it, so only three bytes or fewer go one by one.
  bool add_ascii(v8::Isolate *iso, Local<v8::String> s, size_t n) {
    v8::String::ValueView view(iso, s);
    if (!view.is_one_byte()) return false;
    const uint8_t *from = view.data8();
    char *to = at + size;
    uint64_t all = 0;
    auto copy = [&](size_t i, auto piece) {
      memcpy(&piece, from + i, sizeof piece);
      memcpy(to + i, &piece, sizeof piece);
      all |= piece;
    };
    if (n >= 8) {
      for (size_t i = 0; i + 8 < n; i += 8) copy(i, uint64_t());
      copy(n - 8, uint64_t());
    } else if (n >= 4) {
      copy(0, uint32_t());
      copy(n - 4, uint32_t());
    } else {
      for (size_t i = 0; i < n; i++) copy(i, uint8_t());
    }
    return !(all & 0x8080808080808080);
  }
};
// An attribute that nobody has to follow on an element outside of the page, in a valid name that every kind of element takes
// as it is. Capitals only mean something in SVG.
bool can_wait(const char *s, size_t n, bool is_svg) {
  std::string_view name(s, n);
  if (name.starts_with("data-") || name.starts_with("aria-")) {
    for (size_t i = 5; i < n; i++) if (!(s[i] >= 'a' && s[i] <= 'z') && !(s[i] >= '0' && s[i] <= '9') && s[i] != '-') return false;
    return n > 5;
  }
  static const std::unordered_set<std::string_view> all = {"class", "id", "role", "title", "tabindex", "type", "width", "height"};
  static const std::unordered_set<std::string_view> drawn = {"viewBox", "fill", "stroke", "stroke-width", "stroke-linecap", "stroke-linejoin", "fill-rule", "clip-rule", "d", "points", "transform", "x", "y", "cx", "cy", "r", "rx", "ry", "x1", "x2", "y1", "y2", "opacity", "focusable"};
  return all.contains(name) || (is_svg && drawn.contains(name));
}
// The place in Tags of the name of a new element, if it fits there.
Tags::One *tag_place(nt_v8_rt *rt, const Method &m, const nt_v8_arg *args, const QuickText &text, Tags::One *wanted) {
  bool is_svg = m.note == NT_V8_NOTE_ELEMENT_NS;
  const nt_v8_arg &name = args[is_svg];
  static constexpr std::string_view kSvg = "http://www.w3.org/2000/svg";
  if (!name.len || name.len > Tags::kLongest || (is_svg && std::string_view(text.at + args[0].at, args[0].len) != kSvg)) return nullptr;
  // Its contents are a node of their own.
  if (std::string_view(text.at + name.at, name.len) == "template") return nullptr;
  uint64_t both[2] = {0, 0};
  memcpy(both, text.at + name.at, name.len);
  *wanted = {both[0], both[1], 0, is_svg};
  return &rt->tags.at(both[0], both[1], is_svg);
}
const Tags::One *tag_of(nt_v8_rt *rt, const Method &m, const nt_v8_arg *args, const QuickText &text) {
  Tags::One wanted;
  const Tags::One *tag = tag_place(rt, m, args, text, &wanted);
  return tag && tag->iface && tag->lo == wanted.lo && tag->hi == wanted.hi && tag->is_svg == wanted.is_svg ? tag : nullptr;
}
// The record of a call that waits, whose texts are already there.
void put_note(const Method &m, World *w, uint32_t self, nt_v8_arg *args, const QuickText &text, Waiting &q) {
  nt_v8_rt *rt = w->rt;
  nt_v8_arg first = args[0], second = args[1];
  nt_begin_notes(rt, w);
  args[0] = {m.op | NT_V8_QUICK, self, first.at, first.len, 0, uint64_t(second.at) | uint64_t(second.len) << 32};
  q.count++;
  q.text_len = text.size;
}
// Lets a change to a node of Fresh wait. `args` are where its record goes.
bool take_note(const Method &m, World *w, uint32_t self, nt_v8_arg *args, const QuickText &text, Waiting &q) {
  nt_v8_rt *rt = w->rt;
  Fresh::One *to = rt->fresh.find(w, self);
  if (!to || to->is_text) return false;
  nt_v8_arg first = args[0];
  uint32_t new_ids = 0;
  switch (m.note) {
    case NT_V8_NOTE_ATTRIBUTE: if (!can_wait(text.at + first.at, first.len, to->is_svg)) return false; break;
    case NT_V8_NOTE_TEXT:
      if (to->filled) return false;
      to->filled = true;
      if (first.len) new_ids = 1;
      break;
    case NT_V8_NOTE_APPEND: {
      Fresh::One *child = rt->fresh.find(w, first.at);
      // Without elements of its own the child can't be around its new parent, nor around one that is in nothing.
      if (!child || child == to || child->placed || (child->parent && to->placed)) return false;
      v8::HandleScope hs(rt->iso);
      join(rt, wrapper_in(rt, w->nodes[self]), wrapper_in(rt, w->nodes[first.at]));
      child->placed = to->filled = true;
      to->parent = to->parent || !child->is_text;
      break;
    }
  }
  put_note(m, w, self, args, text, q);
  rt->handed += new_ids;
  return true;
}
// Makes an element of a name that the host made before, or a text. The host makes its node when it runs again.
bool make_noted(const Method &m, World *w, nt_v8_arg *args, const QuickText &text, Waiting &q, v8::ReturnValue<Value> out) {
  nt_v8_rt *rt = w->rt;
  const Loan &t = q.notes ? rt->noted : rt->loan;
  const Loan::Room &room = t.room;
  if (!room.generations || t.owner != w) return false;
  bool is_text = m.note == NT_V8_NOTE_NEW_TEXT, is_svg = m.note == NT_V8_NOTE_ELEMENT_NS;
  uint32_t iface = rt->tags.text_iface;
  if (!is_text) {
    const Tags::One *tag = tag_of(rt, m, args, text);
    if (!tag) return false;
    iface = tag->iface;
  }
  // The first object of an interface can run code of the page.
  if (!iface || iface >= w->patterns.size() || w->patterns[iface].IsEmpty()) return false;
  uint32_t taken = q.notes ? rt->handed : 0;
  nt_v8_node n{};
  n.id = taken < room.free_count ? room.free[room.free_count - 1 - taken] : uint32_t(room.slots + (taken - room.free_count));
  n.generation = n.id < room.slots ? room.generations[n.id] : room.floor;
  if (n.id >> kIdBits || wrapper_at(w, n)) return false;
  Frame *outer = std::exchange(rt->frame, nullptr);
  Wrapper *made = wrap_alone(w, n, iface);
  rt->frame = outer;
  if (!made) return true;  // V8 is being stopped
  put_note(m, w, n.id, args, text, q);
  rt->handed = taken + 1;
  rt->fresh.add(w, n.id, is_svg, is_text);
  out.SetNonEmpty(made->handle);
  return true;
}
bool quick_answer(const Method &m, const v8::FunctionCallbackInfo<Value> &info) {
  nt_v8_rt *rt = m.rt;
  World *w = calling_world(rt);
  // More than two are options, which only the long way reads.
  size_t all = m.args.size(), argc = std::min(all, size_t(2));
  if (!w || w->seat == kNoSeat || uint32_t(info.Length()) < m.required || all > 3 || !w->trust.IsEmpty()) return false;
  nt_v8_call call{rt, rt->user, w->group->page, w->id, m.op | NT_V8_QUICK, {}};
  // V8 has checked that the receiver is an object of ours.
  if (!quick_id(w, info.This(), &call.self.at)) return false;
  Waiting &q = rt->waiting;
  q.prepare();
  if (q.count && (!q.notes || q.world != w || Waiting::kRecords - q.count < 2 || Waiting::kText - q.text_len < QuickText::kMost)) nt_send_waiting(rt);
  nt_v8_arg *args = &q.records[q.count];
  args[0] = args[1] = {};
  QuickText text(q.text.get(), q.text_len);
  bool moves = false;
  if (all > argc && !info[2]->IsUndefined()) return false;
  for (size_t i = 0; i < argc; i++) {
    Local<Value> v = info[int(i)];
    switch (m.args[i]) {
      case 'S': case 's': case 'E': case 'T': case 'm': case 'M':
        if (!text.add(rt->iso, v, args[i])) return false;
        break;
      case 'N':
        if (!quick_node(w, v, &args[i].at)) return false;
        moves = true;
        break;
      case 'n':
        if (!v->IsNullOrUndefined() && !quick_node(w, v, &args[i].at)) return false;
        break;
      default:
        if (!v->IsUndefined()) return false;
    }
  }
  if (m.note >= NT_V8_NOTE_ELEMENT) {
    if (call.self.at == kDocument && make_noted(m, w, args, text, q, info.GetReturnValue())) return true;
  } else if (m.note && take_note(m, w, call.self.at, args, text, q)) {
    if (m.note == NT_V8_NOTE_APPEND) info.GetReturnValue().Set(info[0]);
    return true;
  }
  // What a node gets below it can be one of these.
  if (moves) rt->fresh.clear();
  else if (Fresh::One *one = rt->fresh.find(w, call.self.at)) one->changed = true;
  call.self.pad = uint32_t(q.count) | (q.mixed ? NT_V8_MIXED : 0);
  size_t records = q.count + argc;
  q.count = q.text_len = 0;
  q.notes = q.mixed = false;
  rt->short_world = w;
  rt->changed = 0;
  // None of these moves the focus or opens a dialog.
  Loan::States states = rt->loan.states;
  bool whole = rt->host(&call, q.records.get(), records, reinterpret_cast<const uint8_t *>(text.at), text.size);
  rt->short_world = nullptr;
  if (!whole) { stop_broken(w); return true; }
  rt->loan.states = states.of == w->group ? states : Loan::States();
  switch (rt->changed & ~uint32_t(NT_V8_MORE | NT_V8_PLAIN)) {
    case NT_V8_CHANGED: break;
    case NT_V8_CHANGED_FIRST: info.GetReturnValue().Set(info[0]); break;
    case NT_V8_MADE:
      // NULL when V8 is being stopped.
      {
        // An object whose constructor is still running is not for this node.
        Frame *outer = std::exchange(rt->frame, nullptr);
        if (Wrapper *made = wrap_alone(w, rt->made, rt->made_iface)) {
          info.GetReturnValue().SetNonEmpty(made->handle);
          // Only SVG comes back plain from createElementNS.
          if (rt->changed & NT_V8_PLAIN) {
            rt->fresh.add(w, made->id, m.note == NT_V8_NOTE_ELEMENT_NS);
            Tags::One wanted;
            if (Tags::One *tag = tag_place(rt, m, args + 0, text, &wanted)) *tag = wanted, tag->iface = rt->made_iface;
          } else if (m.note == NT_V8_NOTE_NEW_TEXT) {
            rt->fresh.add(w, made->id, false, true);
            rt->tags.text_iface = rt->made_iface;
          }
        }
        rt->frame = outer;
      }
      return true;
    default: return false;
  }
  if (rt->changed & NT_V8_MORE) {
    // It can run scripts, whose own answers don't concern this call.
    v8::HandleScope hs(rt->iso);
    v8::ReturnValue<Value> rv = info.GetReturnValue();
    call_host(w, nullptr, NT_V8_QUICK, v8::Undefined(rt->iso), &rv, {}, 0, nullptr, 0, Text());
  }
  return true;
}
void quick_called(const v8::FunctionCallbackInfo<Value> &info) {
  const Method &m = static_cast<nt_v8_rt *>(info.GetIsolate()->GetData(0))->methods[info.Data().As<v8::Uint32>()->Value()];
  if (!quick_answer(m, info)) called(m, info);
}

// ---- answers without the host

// A property of a node that follows from the tree. The host lends its nodes with an answer, and until
// something can change them the getters read them there, which takes a tenth of a call to the host.

inline const Loan &loan_of(nt_v8_rt *rt, Local<v8::Object> self);
// Answers with the node's wrapper. The host makes it if there is none.
template <class Info>
inline bool answer_node(const World &w, uint32_t id, const Info &info) {
  if (!id) { info.GetReturnValue().SetNull(); return true; }
  const auto &all = w.nodes;
  if (id >= all.size() || !all[id]) return false;
  info.GetReturnValue().SetNonEmpty(reinterpret_cast<const v8::Global<v8::Object> &>(all[id]));
  return true;
}
static_assert(sizeof(nt_v8_tree_node) == 32 && offsetof(nt_v8_tree_node, kind) == 28 && offsetof(nt_v8_tree_node, flags) == 30);
constexpr uint8_t kDocumentKind = 1, kElementKind = 3, kTextKind = 4;  // of nt.dom.Kind
constexpr uint16_t kCdata = 8, kClosed = 8, kSeen = 64, kPrefixed = 16384;  // of nt.dom
template <char What>
bool near_answer(const v8::FunctionCallbackInfo<Value> &info) {
  uint32_t self;
  if (!near(info.This(), &self)) return false;
  if (What == 'T') {
    info.GetReturnValue().Set(uint32_t(kTypes[self >> kIdBits & ((1u << kTypeBits) - 1)]));
    return true;
  }
  auto *rt = static_cast<nt_v8_rt *>(info.GetIsolate()->GetData(0));
  // Where a new element was put doesn't change whose it is.
  const Loan &t = What == 'D' && rt->waiting.notes ? rt->noted : loan_of(rt, info.This());
  uint32_t id = self & ((1u << kIdBits) - 1);
  if (rt->waiting.notes && rt->fresh.world->seat == self >> (kIdBits + kTypeBits)) {
    // Its node may not be there yet. React looks for a child before it sets a text.
    const Fresh::One *one = rt->fresh.find(rt->fresh.world, id);
    if (one && !one->changed) switch (What) {
      case 'C': info.GetReturnValue().Set(false); return true;
      case 'D': return answer_node(*rt->fresh.world, kDocument, info);
      case 'P': case 'E': return !one->placed && answer_node(*rt->fresh.world, 0, info);
      case 'F': case 'L': return !one->filled && answer_node(*rt->fresh.world, 0, info);
      default: return false;
    }
  }
  if (self >> (kIdBits + kTypeBits) != t.seat || id >= t.count) return false;
  const World &w = *t.owner;
  const nt_v8_tree_node &n = t.nodes[id];
  auto element = [&](uint32_t at, auto next) {
    while (at && t.nodes[at].kind != kElementKind) at = next(t.nodes[at]);
    return answer_node(w, at, info);
  };
  auto after = [](const nt_v8_tree_node &m) { return m.next; };
  auto before = [](const nt_v8_tree_node &m) { return m.prev; };
  switch (What) {
    case 'T': break;  // answered above
    // With several documents only the host knows to which one a node outside of the page belongs.
    case 'C':
      if (!(n.flags & kConnected) && t.rules & NT_V8_SEVERAL) return false;
      info.GetReturnValue().Set((n.flags & kConnected) != 0);
      return true;
    case 'D': {
      if (n.flags & kConnected) return answer_node(w, n.kind == kDocumentKind ? 0 : kDocument, info);
      if (t.rules & NT_V8_SEVERAL) return false;
      // What a template holds is below a fragment.
      const nt_v8_tree_node *top = &n;
      for (int i = 0; top->parent && i < 32; i++) top = &t.nodes[top->parent];
      return !top->parent && top->kind == kElementKind && answer_node(w, kDocument, info);
    }
    case 'P': return answer_node(w, n.parent, info);
    case 'E': return answer_node(w, t.nodes[n.parent].kind == kElementKind ? n.parent : 0, info);
    case 'F': return answer_node(w, n.first, info);
    case 'L': return answer_node(w, n.last, info);
    case 'B': return answer_node(w, n.prev, info);
    case 'A': return answer_node(w, n.next, info);
    case 'f': return element(n.first, after);
    case 'l': return element(n.last, before);
    case 'b': return element(n.prev, before);
    case 'a': return element(n.next, after);
  }
  return false;
}
template <char What>
void near_called(const v8::FunctionCallbackInfo<Value> &info) {
  if (!near_answer<What>(info)) member_called(info);
}
// Text of nodes and the members of lists, from the same loan. Names answer with the page's one string for
// their atom. Other values become a new string each time, in one copy: most are read once, and a string
// that is kept would have to follow the attribute.

constexpr uint8_t kDoctypeKind = 2, kInstructionKind = 6, kHtmlNs = 0, kSvgNs = 1;
constexpr size_t kMaxAsked = 1024;

inline bool answer_string(const std::vector<v8::Global<v8::String>> &all, uint32_t atom, v8::ReturnValue<Value> rv) {
  if (atom >= all.size() || all[atom].IsEmpty()) return false;
  rv.SetNonEmpty(all[atom]);
  return true;
}
Local<v8::String> keep_string(v8::Isolate *iso, std::vector<v8::Global<v8::String>> &all, uint32_t atom, const uint8_t *text, size_t len) {
  Local<v8::String> s;
  if (!nt_str(iso, text, len, v8::NewStringType::kInternalized).ToLocal(&s)) return s;
  if (atom >= all.size()) all.resize(std::max(size_t(atom) + 1, all.size() * 2));
  all[atom].Reset(iso, s);
  return s;
}
inline bool is_ascii(const uint8_t *s, size_t n) {
  uint64_t any = 0, w;
  if (n >= 8) {
    for (size_t i = 0; i + 8 < n; i += 8) { memcpy(&w, s + i, 8); any |= w; }
    memcpy(&w, s + n - 8, 8);
    any |= w;
  } else {
    for (size_t i = 0; i < n; i++) any |= s[i];
  }
  return !(any & 0x8080808080808080);
}
bool answer_text(v8::Isolate *iso, const uint8_t *s, size_t n, v8::ReturnValue<Value> rv) {
  if (!n) { rv.SetEmptyString(); return true; }
  Local<v8::String> r;
  if (n > size_t(v8::String::kMaxLength)) return false;
  if (!(is_ascii(s, n) ? v8::String::NewFromOneByte(iso, s, v8::NewStringType::kNormal, int(n)) : nt_str(iso, s, n)).ToLocal(&r)) return false;
  rv.SetNonEmpty(r);
  return true;
}
// The node that a getter or method was called on, or NULL when the host has to answer.
inline const nt_v8_tree_node *lent_node(const Loan &t, Local<v8::Object> self) {
  uint32_t v;
  if (!near(self, &v)) return nullptr;
  uint32_t id = v & ((1u << kIdBits) - 1);
  return v >> (kIdBits + kTypeBits) != t.seat || id >= t.count ? nullptr : &t.nodes[id];
}
// What was lent of a node. While notes wait that is the loan before them, unless they can concern the node.
inline const Loan &loan_of(nt_v8_rt *rt, Local<v8::Object> self) {
  uint32_t v;
  if (!rt->waiting.notes || rt->fresh.lost || !near(self, &v)) return rt->loan;
  return rt->fresh.find(rt->waiting.world, v & ((1u << kIdBits) - 1)) ? rt->loan : rt->noted;
}
static_assert(sizeof(nt_v8_element) == 32 && offsetof(nt_v8_element, style) == 28 && sizeof(nt_v8_attr) == 12);
// Whether the node may be in an XML document, whose HTML elements keep the case of names.
inline bool may_be_xml(const Loan &t, const nt_v8_tree_node &n) {
  return t.rules & (n.flags & kConnected ? NT_V8_XML_SHOWN : NT_V8_XML_APART);
}
inline const nt_v8_attr *attribute(const Loan &t, const nt_v8_tree_node &n, uint32_t name) {
  const nt_v8_element &e = t.elements[n.data];
  for (const nt_v8_attr *a = t.attrs + e.at, *end = a + e.count; a != end; a++)
    if (a->name == name) return a;
  return nullptr;
}
bool answer_attribute(nt_v8_rt *rt, const Loan &t, const nt_v8_tree_node &n, const nt_v8_attr &a, v8::ReturnValue<Value> rv) {
  // Many elements share few values of `class`, and scripts compare them.
  if (a.name == rt->class_name && a.len) {
    auto &all = t.owner->group->names.plain;
    uint32_t atom = t.elements[n.data].class_name;
    if (answer_string(all, atom, rv)) return true;
    Local<v8::String> s = keep_string(rt->iso, all, atom, t.values + a.at, a.len);
    if (s.IsEmpty()) return false;
    rv.SetNonEmpty(s);
    return true;
  }
  return answer_text(rt->iso, t.values + a.at, a.len, rv);
}
template <char What>
bool text_answer(const v8::FunctionCallbackInfo<Value> &info) {
  auto *rt = static_cast<nt_v8_rt *>(info.GetIsolate()->GetData(0));
  const Loan &t = loan_of(rt, info.This());
  const nt_v8_tree_node *n = lent_node(t, info.This());
  if (!n) return false;
  bool element = n->kind == kElementKind;
  switch (What) {
    case 'M':
      if (!element && n->kind != kDoctypeKind && n->kind != kInstructionKind) {
        static const char *const names[] = {"", "#document", "", "", "#text", "#comment", "", "#document-fragment", "#document-fragment"};
        static_assert(std::size(names) == std::extent_v<decltype(nt_v8_rt::node_names)>);
        if (n->kind >= std::size(names) || n->flags & kCdata) return false;
        v8::Global<v8::String> &name = rt->node_names[n->kind];
        if (name.IsEmpty()) name.Reset(rt->iso, literal(rt->iso, names[n->kind]));
        info.GetReturnValue().SetNonEmpty(name);
        return true;
      }
      [[fallthrough]];
    case 'G': case 'N': {
      const Names &all = t.owner->group->names;
      bool upper = What != 'N' && element && n->ns == kHtmlNs;
      if (What != 'N' && (n->flags & kPrefixed || (upper && may_be_xml(t, *n)))) return false;
      return answer_string(upper ? all.upper : all.plain, n->name, info.GetReturnValue());
    }
    case 'R': {
      if (!element) return false;
      const nt_v8_attr *a = attribute(t, *n, rt->methods[info.Data().As<v8::Uint32>()->Value()].op & 0xffff);
      if (a) return answer_attribute(rt, t, *n, *a, info.GetReturnValue());
      info.GetReturnValue().SetEmptyString();
      return true;
    }
  }
  return false;
}
template <char What>
void text_called(const v8::FunctionCallbackInfo<Value> &info) {
  if (!text_answer<What>(info)) member_called(info);
}

// The place of a name in the table, or of the free row where it belongs.
Names::Asked &asked_row(Names &all, Local<v8::String> name, int hash) {
  size_t mask = all.asked.size() - 1, i = uint32_t(hash) & mask;
  while (!all.asked[i].text.IsEmpty() && (all.asked[i].hash != hash || all.asked[i].text != name)) i = (i + 1) & mask;
  return all.asked[i];
}
// The atom of an attribute's name as a script gives it, or 0. Names in the source are internalized, so
// that two equal ones are one object, and others can be.
uint32_t atom_of(v8::Isolate *iso, Names &all, Local<v8::String> name, bool html) {
  if (all.asked.empty()) return 0;
  int hash = name->GetIdentityHash();
  Names::Asked *row = &asked_row(all, name, hash);
  if (row->text.IsEmpty()) row = &asked_row(all, name->InternalizeString(iso), hash);
  return row->atom[html];
}
// getAttribute and hasAttribute. The host never teaches the name `style`, whose text it may still have to
// write, and with namespaces a name can mean another attribute on each element.
template <bool Has>
void attribute_called(const v8::FunctionCallbackInfo<Value> &info) {
  v8::Isolate *iso = info.GetIsolate();
  auto *rt = static_cast<nt_v8_rt *>(iso->GetData(0));
  const Loan &t = rt->loan;
  const nt_v8_tree_node *n = lent_node(t, info.This());
  if (!info.Length() || !info[0]->IsString()) return member_called(info);
  Local<v8::String> name = info[0].As<v8::String>();
  if (n && n->kind == kElementKind && !(t.rules & NT_V8_SPACED) && !(n->ns == kHtmlNs && may_be_xml(t, *n))) {
    if (uint32_t atom = atom_of(iso, t.owner->group->names, name, n->ns == kHtmlNs)) {
      const nt_v8_attr *a = attribute(t, *n, atom);
      if (Has) return info.GetReturnValue().Set(a != nullptr);
      if (!a) return info.GetReturnValue().SetNull();
      if (answer_attribute(rt, t, *n, *a, info.GetReturnValue())) return;
    }
  }
  rt->asked_name = name;
  member_called(info);
  rt->asked_name = {};
}
// `matches` and `closest` of the name of a tag, in small letters as it is in the tree. Another selector is for the host.
bool is_tag_name(v8::Isolate *iso, Local<v8::String> s) {
  constexpr int kLongest = 16;
  uint8_t text[kLongest];
  int len = s->Length();
  if (!len || len > kLongest || !s->IsOneByte()) return false;
  s->WriteOneByte(iso, 0, uint32_t(len), text);
  for (int i = 0; i < len; i++)
    if (!(text[i] >= 'a' && text[i] <= 'z') && (!i || !((text[i] >= '0' && text[i] <= '9') || text[i] == '-'))) return false;
  return true;
}
bool has_word(const Loan &t, const nt_v8_attr *a, const uint8_t *word, size_t len);
// The same of one class or the presence of one attribute, `.a` or `[data-a]`.
template <bool Closest>
bool simple_answer(const v8::FunctionCallbackInfo<Value> &info) {
  constexpr size_t kLongest = 64;
  v8::Isolate *iso = info.GetIsolate();
  auto *rt = static_cast<nt_v8_rt *>(iso->GetData(0));
  const Loan &t = rt->loan;
  const nt_v8_tree_node *n = lent_node(t, info.This());
  Local<v8::String> text = info[0].As<v8::String>();
  size_t len = size_t(text->Length());
  if (!n || n->kind != kElementKind || rt->waiting.count || t.rules & NT_V8_SPACED || len < 2 || len > kLongest || !text->IsOneByte()) return false;
  uint8_t word[kLongest];
  text->WriteOneByte(iso, 0, uint32_t(len), word);
  if (!Closest && word[0] == ':' && t.states.bits) {
    std::string_view name(reinterpret_cast<char *>(word), len);
    bool on_top = name == ":modal" || name == ":popover-open";
    if (on_top ? !(t.states.bits & NT_V8_NOTHING_RAISED) : name != ":focus-visible") return false;
    if (!on_top && t.states.bits & NT_V8_FOCUS_ELSEWHERE) return false;
    info.GetReturnValue().Set(!on_top && t.states.bits & NT_V8_SHOWS_FOCUS && uint32_t(n - t.nodes) == t.states.focus);
    return true;
  }
  bool classes = word[0] == '.';
  if (!classes && (word[0] != '[' || word[len - 1] != ']')) return false;
  size_t end = classes ? len : len - 1;
  // Names without escapes. Capitals in the name of an attribute mean something else on each kind of element.
  for (size_t i = 1; i < end; i++)
    if (!(word[i] >= 'a' && word[i] <= 'z') && !(classes && word[i] >= 'A' && word[i] <= 'Z') && !(i > 1 && ((word[i] >= '0' && word[i] <= '9') || word[i] == '-' || word[i] == '_'))) return false;
  if (end < 2) return false;
  uint32_t atom = rt->class_name;
  // Each document has a mode, and in quirks mode classes ignore case.
  if (classes && t.rules & (NT_V8_SEVERAL | NT_V8_QUIRKS)) return false;
  if (!classes) {
    Local<v8::String> name;
    if (!v8::String::NewFromOneByte(iso, word + 1, v8::NewStringType::kInternalized, int(end - 1)).ToLocal(&name)) return false;
    atom = atom_of(iso, t.owner->group->names, name, false);
    if (!atom) return false;
  }
  while (true) {
    const nt_v8_attr *a = n->kind == kElementKind ? attribute(t, *n, atom) : nullptr;
    bool hit = classes ? has_word(t, a, word + 1, len - 1) : a != nullptr;
    if (!Closest) { info.GetReturnValue().Set(hit); return true; }
    if (hit) return answer_node(*t.owner, uint32_t(n - t.nodes), info);
    if (!n->parent) { info.GetReturnValue().SetNull(); return true; }
    n = &t.nodes[n->parent];
  }
}
template <bool Closest>
void tag_asked(const v8::FunctionCallbackInfo<Value> &info) {
  v8::Isolate *iso = info.GetIsolate();
  auto *rt = static_cast<nt_v8_rt *>(iso->GetData(0));
  if (!info.Length() || !info[0]->IsString()) return member_called(info);
  if (!is_tag_name(iso, info[0].As<v8::String>())) {
    if (!simple_answer<Closest>(info)) member_called(info);
    return;
  }
  Local<v8::String> name = info[0].As<v8::String>();
  const Loan &t = rt->loan;
  if (const nt_v8_tree_node *n = lent_node(t, info.This()); n && n->kind == kElementKind)
    if (uint32_t atom = atom_of(iso, t.owner->group->names, name, false)) {
      // A name with a prefix is more than what a selector compares.
      auto known = [](const nt_v8_tree_node *at) { return at->kind != kElementKind || !(at->flags & kPrefixed); };
      if (!Closest && known(n)) return info.GetReturnValue().Set(n->name == atom);
      while (known(n) && (n->kind != kElementKind || n->name != atom) && n->parent) n = &t.nodes[n->parent];
      if (known(n) && answer_node(*t.owner, n->kind == kElementKind && n->name == atom ? uint32_t(n - t.nodes) : 0, info)) return;
    }
  rt->asked_name = name;
  member_called(info);
  rt->asked_name = {};
}
// document.getElementById, once the host has a table of the ids and has seen this one before.
void id_called(const v8::FunctionCallbackInfo<Value> &info) {
  v8::Isolate *iso = info.GetIsolate();
  auto *rt = static_cast<nt_v8_rt *>(iso->GetData(0));
  const Loan &t = rt->loan;
  if (!info.Length() || !info[0]->IsString()) return member_called(info);
  Local<v8::String> id = info[0].As<v8::String>();
  if (t.id_count && lent_node(t, info.This()) == &t.nodes[kDocument])
    if (uint32_t atom = atom_of(iso, t.owner->group->names, id, false)) {
      uint32_t at = atom < t.id_count ? t.ids[atom] : 0;
      if (at != UINT32_MAX && answer_node(*t.owner, at, info)) return;
    }
  rt->asked_name = id;
  member_called(info);
  rt->asked_name = {};
}

// Whether the loan has the nodes of this list.
inline bool has_list(const Loan &t, Local<v8::Object> self) {
  if (!t.owner || !t.list) return false;
  uint32_t at;
  return field(self, kSelf, &at) && at == t.list_at;
}
// The only node of a list that own_list made, or null. Empty for other lists.
inline Local<Value> own_only(Local<v8::Object> self) {
  return is_wrapper(self) && is_own(self, kOwnList) ? self->GetInternalField(kNext).As<Value>() : Local<Value>();
}
void length_called(const v8::FunctionCallbackInfo<Value> &info) {
  const Loan &t = static_cast<nt_v8_rt *>(info.GetIsolate()->GetData(0))->loan;
  if (Local<Value> only = own_only(info.This()); !only.IsEmpty()) return info.GetReturnValue().Set(uint32_t(!only->IsNull()));
  if (!has_list(t, info.This())) return member_called(info);
  info.GetReturnValue().Set(uint32_t(t.list_count));
}
void item_called(const v8::FunctionCallbackInfo<Value> &info) {
  const Loan &t = static_cast<nt_v8_rt *>(info.GetIsolate()->GetData(0))->loan;
  if (Local<Value> only = own_only(info.This()); !only.IsEmpty() && info.Length()) {
    uint32_t i;
    if (!info[0]->Uint32Value(info.GetIsolate()->GetCurrentContext()).To(&i)) return;
    return i ? info.GetReturnValue().SetNull() : info.GetReturnValue().Set(only);
  }
  if (!info.Length() || !info[0]->IsUint32() || !has_list(t, info.This())) return member_called(info);
  uint32_t i = info[0].As<v8::Uint32>()->Value();
  if (!answer_node(*t.owner, i < t.list_count ? t.list[size_t(i) * t.step] : 0, info)) member_called(info);
}

// `addedNodes` or `removedNodes` with one node at most, which is all that most records have. Empty if the host has to make
// it, since the node has no wrapper yet or there are more.
Local<v8::Object> own_blank(World *, Own);
Local<v8::Object> own_list(World *w, const nt_v8_change &r, bool added) {
  v8::Isolate *iso = w->rt->iso;
  Local<Value> only = v8::Null(iso);
  if (uint32_t count = added ? r.came : r.went) {
    const Wrapper *known = count == 1 && r.only.id ? wrapper_at(w, r.only) : nullptr;
    if (!known) return {};
    only = known->handle.Get(iso);
  }
  Local<v8::Object> o = own_blank(w, kOwnList);
  if (!o.IsEmpty()) o->SetInternalField(kNext, only);
  return o;
}
// What a MutationRecord says for good, from nt_v8_records. An editor asks each for its target five times and more, and
// a question to the host would also end the loan, which the questions about the target need.
template <uint32_t Op>
void record_called(const v8::FunctionCallbackInfo<Value> &info) {
  v8::Isolate *iso = info.GetIsolate();
  auto *rt = static_cast<nt_v8_rt *>(iso->GetData(0));
  Local<v8::Object> self = info.This();
  const Identity *who = identity(iso, self);
  World *w = who ? rt->worlds[static_cast<const Wrapper *>(who)->world].get() : nullptr;
  if (!w || who->id >= w->records.size()) return member_called(info);
  constexpr bool is_list = Op == NT_V8_RECORD_ADDED || Op == NT_V8_RECORD_REMOVED;
  if constexpr (is_list) {
    constexpr int place = Op == NT_V8_RECORD_ADDED ? kNext : kNode;
    if (Local<Value> v = self->GetInternalField(place).As<Value>(); v->IsObject()) return info.GetReturnValue().Set(v);
    Local<v8::Object> made = own_list(w, w->records[who->id], Op == NT_V8_RECORD_ADDED);
    if (made.IsEmpty()) {
      member_called(info);
      if (Local<Value> v = info.GetReturnValue().Get(); v->IsObject()) made = v.As<v8::Object>(); else return;
    }
    self->SetInternalField(place, made);
    info.GetReturnValue().Set(made);
  } else if constexpr (Op == NT_V8_RECORD_TYPE) {
    uint32_t type = w->records[who->id].type;
    v8::Global<v8::String> &text = rt->record_types[type];
    if (text.IsEmpty()) text.Reset(iso, literal(iso, type == 0 ? "childList" : type == 1 ? "attributes" : "characterData"));
    info.GetReturnValue().SetNonEmpty(text);
  } else {
    const nt_v8_change &r = w->records[who->id];
    nt_v8_node n = Op == NT_V8_RECORD_TARGET ? r.target : Op == NT_V8_RECORD_PREVIOUS ? r.previous : r.next;
    if (!n.id) return info.GetReturnValue().SetNull();
    if (const Wrapper *known = wrapper_at(w, n)) return info.GetReturnValue().SetNonEmpty(known->handle);
    member_called(info);
  }
}

// The host needs no objects of its own for `style` and `classList`: the node says everything, so this makes the object
// alone, in the node's world. The two hold each other, and V8 drops them together. Empty for what is no node, or once
// the world is closed.
Local<v8::Object> own_blank(World *w, Own what) {
  nt_v8_rt *rt = w->rt;
  v8::Isolate *iso = rt->iso;
  v8::Global<v8::Object> &made = w->own[what - 1];
  if (made.IsEmpty()) {
    const char *name = what == kOwnRect ? "DOMRect" : what == kOwnList ? "NodeList" : what == kOwnClasses ? "DOMTokenList" : "CSSStyleDeclaration";
    uint32_t &iface = rt->own_iface[what - 1];
    for (uint32_t i = 0; iface == UINT32_MAX; i++) if (rt->interfaces[i].name == name) iface = i;
    Local<v8::Object> pattern = new_object(w, iface);
    if (pattern.IsEmpty()) return {};
    identify(rt, pattern, nullptr);
    pattern->SetInternalField(kOwn, v8::Integer::New(iso, what));
    if (!w->ready[iface]) return {};
    made.Reset(iso, pattern);
  }
  return made.Get(iso)->Clone(iso);
}
Local<v8::Object> own_object(v8::Isolate *iso, Local<v8::Object> node, Own what) {
  const Identity *who = identity(iso, node);
  if (!who || !who->is_node) return {};
  Local<v8::Object> o = own_blank(static_cast<nt_v8_rt *>(iso->GetData(0))->worlds[static_cast<const Wrapper *>(who)->world].get(), what);
  if (!o.IsEmpty()) o->SetInternalField(kHeld, node);
  return o;
}
using Sides = std::array<double, 4>;  // x, y, width and height
bool put_sides(v8::Isolate *iso, Local<v8::Object> o, const Sides &r) {
  Local<v8::String> s;
  if (!v8::String::NewFromOneByte(iso, reinterpret_cast<const uint8_t *>(r.data()), v8::NewStringType::kNormal, sizeof r).ToLocal(&s)) return false;
  o->SetInternalField(kNext, s);
  return true;
}
Sides sides_of(v8::Isolate *iso, Local<v8::Object> o) {
  Sides r;
  o->GetInternalField(kNext).As<Value>().As<v8::String>()->WriteOneByte(iso, 0, sizeof r, reinterpret_cast<uint8_t *>(r.data()));
  return r;
}
// A side of such a DOMRect. Those that scripts make are of the host.
void side_got(const v8::FunctionCallbackInfo<Value> &info) {
  v8::Isolate *iso = info.GetIsolate();
  if (!is_own(info.This(), kOwnRect)) return member_called(info);
  uint32_t side = static_cast<nt_v8_rt *>(iso->GetData(0))->methods[info.Data().As<v8::Uint32>()->Value()].op - NT_V8_RECT_X;
  Sides r = sides_of(iso, info.This());
  if (side < 4) return info.GetReturnValue().Set(r[side]);
  double from = r[side & 1], to = from + r[(side & 1) + 2];
  info.GetReturnValue().Set(std::isnan(to) ? to : side < 6 ? std::min(from, to) : std::max(from, to));
}
void side_set(const v8::FunctionCallbackInfo<Value> &info) {
  v8::Isolate *iso = info.GetIsolate();
  if (!is_own(info.This(), kOwnRect) || !info.Length()) return member_called(info);
  double v;
  if (!info[0]->NumberValue(iso->GetCurrentContext()).To(&v)) return;
  Sides r = sides_of(iso, info.This());
  r[(static_cast<nt_v8_rt *>(iso->GetData(0))->methods[info.Data().As<v8::Uint32>()->Value()].op - NT_V8_RECT_X) & 3] = v;
  put_sides(iso, info.This(), r);
}
// Sizes, positions and texts of a node, see NT_V8_SHORT.
void size_got(const v8::FunctionCallbackInfo<Value> &info) {
  v8::Isolate *iso = info.GetIsolate();
  auto *rt = static_cast<nt_v8_rt *>(iso->GetData(0));
  const Identity *who = identity(iso, info.This());
  if (!who || !who->is_node) return member_called(info);
  if (rt->waiting.count) nt_send_waiting(rt);
  World *w = rt->worlds[static_cast<const Wrapper *>(who)->world].get();
  v8::ReturnValue<Value> rv = info.GetReturnValue();
  uint32_t op = rt->methods[info.Data().As<v8::Uint32>()->Value()].op;
  // `if (n.nodeValue) use(n.nodeValue)` asks for the same text twice.
  bool is_text = op == NT_V8_NODE_VALUE || op == NT_V8_TEXT_CONTENT;
  const nt_v8_tree_node *n = is_text ? lent_node(rt->loan, info.This()) : nullptr;
  if (n) {
    if (rt->loan.said == uint32_t(n - rt->loan.nodes) && rt->loan.said_op == op) {
      rt->repeats = std::min(rt->repeats + 2, 8);
      if (rt->has_said) return rv.SetNonEmpty(rt->said);
    } else {
      rt->repeats = std::max(rt->repeats - 1, 0);
    }
  }
  Frame f{nullptr, w, &rv};
  f.outer = rt->frame;
  nt_v8_call call{rt, rt->user, w->group->page, w->id, op | NT_V8_SHORT,
                  {NT_V8_NODE, who->id, who->extra, rt->shares ? NT_V8_FRAMED : 0, 0, 0}};
  rt->frame = &f;
  Loan before = rt->loan;
  int32_t done = rt->host(&call, nullptr, 0, reinterpret_cast<const uint8_t *>(""), 0);
  rt->frame = f.outer;
  take_styled(rt, f.loan, before);
  if (done == NT_V8_STYLE_DONE) keep_styles(rt, before);
  constexpr int kLongest = 4096;
  if (n && done == NT_V8_STYLE_DONE && rt->loan.owner) {
    Local<Value> v = rv.Get();
    rt->has_said = rt->repeats > 0 && v->IsString() && v.As<v8::String>()->Length() <= kLongest;
    rt->loan.said = who->id;
    rt->loan.said_op = op;
    if (rt->has_said) rt->said.Reset(iso, v.As<v8::String>());
  }
  if (!done) return stop_broken(w);
  if (done != NT_V8_STYLE_DONE) member_called(info);
}
void visible_asked(const v8::FunctionCallbackInfo<Value> &info) {
  if (info.Length() && !info[0]->IsUndefined()) member_called(info); else size_got(info);
}
// `style` of a node, which is always the same object.
Local<v8::Object> style_of(v8::Isolate *iso, Local<v8::Object> node) {
  Local<Value> own = node->GetInternalField(kOwn).As<Value>();
  if (own->IsObject()) return own.As<v8::Object>();
  Local<v8::Object> o = own_object(iso, node, kOwnStyle);
  if (!o.IsEmpty()) node->SetInternalField(kOwn, o);
  return o;
}
void style_got(const v8::FunctionCallbackInfo<Value> &info) {
  Local<v8::Object> o = style_of(info.GetIsolate(), info.This());
  if (o.IsEmpty()) return member_called(info);
  info.GetReturnValue().Set(o);
}
// `length` of a style. A loop over a computed one asks for it at each step, and it stays as long as the loan.
void style_length_got(const v8::FunctionCallbackInfo<Value> &info) {
  auto *rt = static_cast<nt_v8_rt *>(info.GetIsolate()->GetData(0));
  if (!is_own(info.This(), kOwnComputed)) return member_called(info);
  Local<v8::Object> of = info.This()->GetInternalField(kHeld).As<Value>().As<v8::Object>();
  const nt_v8_tree_node *n = lent_node(rt->loan, of);
  uint32_t kind = style_kind(info.This());
  if (n && rt->loan.styled == uint32_t(n - rt->loan.nodes) && rt->loan.styled_kind == kind) return info.GetReturnValue().Set(rt->loan.styled_length);
  member_called(info);
  n = lent_node(rt->loan, of);
  Local<Value> v = info.GetReturnValue().Get();
  if (!n || !v->IsUint32()) return;
  rt->loan.styled = uint32_t(n - rt->loan.nodes);
  rt->loan.styled_kind = kind;
  rt->loan.styled_length = v.As<v8::Uint32>()->Value();
}
// `getComputedStyle` of an element, or of what is before or after its content, in the usual spelling. The object is of the window whose function this is.
void computed_got(const v8::FunctionCallbackInfo<Value> &info) {
  v8::Isolate *iso = info.GetIsolate();
  auto *rt = static_cast<nt_v8_rt *>(iso->GetData(0));
  World *w = calling_world(rt);
  uint32_t pseudo = 0;
  if (info.Length() == 2 && info[1]->IsString()) {
    Local<v8::String> s = info[1].As<v8::String>();
    uint8_t name[8];
    int len = s->Length();
    if (len > int(sizeof name) || !s->IsOneByte()) return member_called(info);
    s->WriteOneByte(iso, 0, uint32_t(len), name);
    std::string_view asked(reinterpret_cast<char *>(name), size_t(len));
    pseudo = asked == "::before" ? NT_V8_BEFORE : asked == "::after" ? NT_V8_AFTER : 0;
  }
  bool plain = info.Length() == 1 || (info.Length() == 2 && (pseudo || info[1]->IsNullOrUndefined()));
  if (!plain || !w || !info[0]->IsObject() || !is_wrapper(info[0].As<v8::Object>())) return member_called(info);
  Local<v8::Object> of = info[0].As<v8::Object>();
  const Identity *who = identity(iso, of);
  uint32_t n;
  if (!who || !who->is_node || !near(of, &n) || kTypes[n >> kIdBits & ((1u << kTypeBits) - 1)] != 1) return member_called(info);
  Local<v8::Object> o = own_blank(w, kOwnComputed);
  if (o.IsEmpty()) return member_called(info);
  o->SetInternalField(kHeld, of);
  if (pseudo) o->SetInternalField(kNext, v8::Integer::NewFromUnsigned(iso, pseudo));
  info.GetReturnValue().Set(o);
}
// `classList` of an element. The element has no field left for it, so its `style` keeps it.
void classes_got(const v8::FunctionCallbackInfo<Value> &info) {
  Local<v8::Object> keeper = style_of(info.GetIsolate(), info.This());
  if (keeper.IsEmpty()) return member_called(info);
  Local<Value> own = keeper->GetInternalField(kNext).As<Value>();
  if (own->IsObject()) return info.GetReturnValue().Set(own);
  Local<v8::Object> o = own_object(info.GetIsolate(), info.This(), kOwnClasses);
  if (o.IsEmpty()) return member_called(info);
  keeper->SetInternalField(kNext, o);
  info.GetReturnValue().Set(o);
}
// `classList.contains`, from the lent text of the attribute.
inline bool is_space(uint8_t c) { return c == ' ' || (c >= '\t' && c <= '\r' && c != '\v'); }
bool has_word(const Loan &t, const nt_v8_attr *a, const uint8_t *word, size_t len) {
  if (!a) return false;
  const uint8_t *at = t.values + a->at, *end = at + a->len;
  bool has = false;
  while (!has && size_t(end - at) >= len) {
    has = !memcmp(at, word, len) && (at + len == end || is_space(at[len]));
    while (at != end && !is_space(*at)) at++;
    while (at != end && is_space(*at)) at++;
  }
  return has;
}
bool class_answer(const v8::FunctionCallbackInfo<Value> &info) {
  auto *rt = static_cast<nt_v8_rt *>(info.GetIsolate()->GetData(0));
  const Loan &t = rt->loan;
  if (!is_own(info.This(), kOwnClasses) || !info.Length() || !info[0]->IsString() || t.rules & NT_V8_SPACED) return false;
  const nt_v8_tree_node *n = lent_node(t, info.This()->GetInternalField(kHeld).As<Value>().As<v8::Object>());
  if (!n || n->kind != kElementKind) return false;
  constexpr int kLongest = 128;
  Local<v8::String> s = info[0].As<v8::String>();
  size_t len = size_t(s->Length());
  if (len > kLongest || !s->IsOneByte()) return false;
  uint8_t word[kLongest];
  s->WriteOneByte(rt->iso, 0, uint32_t(len), word);
  bool plain = len > 0;
  for (size_t i = 0; i < len; i++) {
    if (word[i] >= 0x80) return false;
    plain = plain && !is_space(word[i]);
  }
  info.GetReturnValue().Set(plain && has_word(t, attribute(t, *n, rt->class_name), word, len));
  return true;
}
void class_asked(const v8::FunctionCallbackInfo<Value> &info) {
  if (!class_answer(info)) member_called(info);
}
// `querySelector` of a tag or a class, once the host knows it, where few nodes are below. Chart libraries ask each of their
// shapes for a label that is not there. For more nodes the host has lists.
// `teach`: the host should say what the text means.
bool query_answer(const v8::FunctionCallbackInfo<Value> &info, bool &teach) {
  constexpr int kMost = 32, kLongest = 64;
  auto *rt = static_cast<nt_v8_rt *>(info.GetIsolate()->GetData(0));
  const Loan &t = rt->loan;
  const nt_v8_tree_node *n = lent_node(t, info.This());
  if (!n || rt->waiting.count || t.rules & NT_V8_SPACED) return false;
  Local<v8::String> text = info[0].As<v8::String>();
  Names &all = t.owner->group->names;
  if (text->Length() > kLongest) return false;
  teach = all.asked.empty();
  if (teach) return false;
  int hash = text->GetIdentityHash();
  const Names::Asked *known = &asked_row(all, text, hash);
  // Plotly puts its selectors together anew for each call.
  if (known->text.IsEmpty()) known = &asked_row(all, text->InternalizeString(rt->iso), hash);
  const Names::Asked &row = *known;
  teach = !row.wanted;
  if (teach) return false;
  uint8_t word[kLongest];
  size_t len = size_t(text->Length());
  text->WriteOneByte(rt->iso, 0, uint32_t(len), word);
  bool classes = word[0] == '.';
  // Each document has a mode, and in quirks mode classes ignore case.
  if (classes && t.rules & (NT_V8_SEVERAL | NT_V8_QUIRKS)) return false;
  const nt_v8_tree_node *at = n;
  for (int i = 0; i < kMost; i++) {
    if (at->first) at = &t.nodes[at->first];
    else {
      while (at != n && !at->next) at = &t.nodes[at->parent];
      if (at == n) { info.GetReturnValue().SetNull(); return true; }
      at = &t.nodes[at->next];
    }
    if (at->kind != kElementKind) continue;
    bool hit;
    if (classes) {
      uint32_t whole = t.elements[at->data].class_name;
      hit = whole && (whole == row.wanted || has_word(t, attribute(t, *at, rt->class_name), word + 1, len - 1));
    } else {
      hit = at->name == row.wanted;
      if (at->flags & kPrefixed) return false;
      if (!hit && at->ns != kHtmlNs && at->name >= row.bound) { teach = row.bound; return false; }
    }
    if (hit) return answer_node(*t.owner, uint32_t(at - t.nodes), info);
  }
  return false;
}
void query_called(const v8::FunctionCallbackInfo<Value> &info) {
  auto *rt = static_cast<nt_v8_rt *>(info.GetIsolate()->GetData(0));
  if (!info.Length() || !info[0]->IsString()) return member_called(info);
  bool teach = false;
  if (query_answer(info, teach)) return;
  if (!teach) return member_called(info);
  rt->asked_name = info[0].As<v8::String>()->InternalizeString(rt->iso);
  member_called(info);
  rt->asked_name = {};
}
// `removeProperty` of an element without any inline style, which D3 does for each style that it sets to null.
void style_removed(const v8::FunctionCallbackInfo<Value> &info) {
  auto *rt = static_cast<nt_v8_rt *>(info.GetIsolate()->GetData(0));
  const Loan &t = rt->loan;
  if (is_own(info.This(), kOwnStyle) && info.Length() && info[0]->IsString() && !rt->waiting.count && !(t.rules & NT_V8_SPACED)) {
    const nt_v8_tree_node *n = lent_node(t, info.This()->GetInternalField(kHeld).As<Value>().As<v8::Object>());
    if (n && n->kind == kElementKind && !t.elements[n->data].style && !attribute(t, *n, NT_V8_STYLE_NAME)) return info.GetReturnValue().SetEmptyString();
  }
  member_called(info);
}
// Members that need a little more of the lent tree than near_answer has.
enum Word { kInherit, kVisible, kHidden, kStandards, kQuirks, kHtmlUri, kSvgUri };
Local<v8::String> word_of(nt_v8_rt *rt, Word w) {
  static constexpr const char *kTexts[] = {"inherit", "visible", "hidden", "CSS1Compat", "BackCompat", "http://www.w3.org/1999/xhtml", "http://www.w3.org/2000/svg"};
  if (rt->words[w].IsEmpty()) rt->words[w].Set(rt->iso, literal(rt->iso, kTexts[w]));
  return rt->words[w].Get(rt->iso);
}
// The bits of `compareDocumentPosition`.
uint32_t position_of(const nt_v8_tree_node *nodes, uint32_t a, uint32_t b) {
  if (a == b) return 0;
  auto depth = [&](uint32_t n) { uint32_t d = 0; while ((n = nodes[n].parent)) d++; return d; };
  uint32_t deep_a = depth(a), deep_b = depth(b), x = a, y = b;
  // Lift the deeper one as high as the other, and then both to siblings.
  for (uint32_t i = deep_b; i < deep_a; i++) x = nodes[x].parent;
  for (uint32_t i = deep_a; i < deep_b; i++) y = nodes[y].parent;
  if (x == y) return deep_a < deep_b ? 16 + 4 : 8 + 2;
  while (nodes[x].parent != nodes[y].parent) x = nodes[x].parent, y = nodes[y].parent;
  if (!nodes[x].parent) return a < b ? 1 + 32 + 4 : 1 + 32 + 2;
  for (uint32_t p = nodes[x].next, q = nodes[y].next;; p = nodes[p].next, q = nodes[q].next) {
    if (p == y || !q) return 4;
    if (q == x || !p) return 2;
  }
}
bool tree_answer(const v8::FunctionCallbackInfo<Value> &info, uint32_t op) {
  auto *rt = static_cast<nt_v8_rt *>(info.GetIsolate()->GetData(0));
  bool of_page = op == NT_V8_ACTIVE_ELEMENT || op == NT_V8_DOCUMENT_ELEMENT || op == NT_V8_HEAD || op == NT_V8_BODY || op == NT_V8_DEFAULT_VIEW || op == NT_V8_NAMESPACE_URI;
  bool is_editing = op == NT_V8_CONTENT_EDITABLE || op == NT_V8_IS_EDITABLE;
  const Loan &t = of_page && rt->waiting.notes ? rt->noted : is_editing ? loan_of(rt, info.This()) : rt->loan;
  bool may_differ = rt->waiting.count && !rt->waiting.notes;
  const nt_v8_tree_node *n = lent_node(t, info.This());
  if (!n) return false;
  switch (op) {
    case NT_V8_NODE_VALUE:
      if (n->kind != kElementKind && n->kind != kDocumentKind) return false;
      info.GetReturnValue().SetNull();
      return true;
    case NT_V8_CONTAINS: {
      if (!info.Length()) return false;
      if (info[0]->IsNullOrUndefined()) { info.GetReturnValue().Set(false); return true; }
      if (!info[0]->IsObject() || !is_wrapper(info[0].As<v8::Object>())) return false;
      const nt_v8_tree_node *at = lent_node(t, info[0].As<v8::Object>());
      if (!at) return false;
      while (at != n && at->parent) at = &t.nodes[at->parent];
      info.GetReturnValue().Set(at == n);
      return true;
    }
    case NT_V8_COMPARE_POSITION: {
      if (!info.Length() || !info[0]->IsObject() || !is_wrapper(info[0].As<v8::Object>())) return false;
      const nt_v8_tree_node *other = lent_node(t, info[0].As<v8::Object>());
      if (!other) return false;
      info.GetReturnValue().Set(position_of(t.nodes, uint32_t(n - t.nodes), uint32_t(other - t.nodes)));
      return true;
    }
    case NT_V8_COMPAT_MODE:
      if (n != &t.nodes[kDocument]) return false;
      info.GetReturnValue().SetNonEmpty(word_of(rt, t.rules & NT_V8_QUIRKS ? kQuirks : kStandards));
      return true;
    case NT_V8_VISIBILITY_STATE: case NT_V8_HIDDEN:
      if (n != &t.nodes[kDocument]) return false;
      if (op == NT_V8_HIDDEN) info.GetReturnValue().Set((t.rules & NT_V8_LEFT) != 0);
      else info.GetReturnValue().SetNonEmpty(word_of(rt, t.rules & NT_V8_LEFT ? kHidden : kVisible));
      return true;
    case NT_V8_CONTENT_EDITABLE:
      if (n->kind != kElementKind || may_differ || attribute(t, *n, NT_V8_EDITABLE_NAME)) return false;
      info.GetReturnValue().SetNonEmpty(word_of(rt, kInherit));
      return true;
    case NT_V8_IS_EDITABLE:
      if (!t.states.bits || t.states.bits & NT_V8_DESIGN || may_differ) return false;
      for (; n != t.nodes; n = &t.nodes[n->parent]) if (n->kind == kElementKind && attribute(t, *n, NT_V8_EDITABLE_NAME)) return false;
      info.GetReturnValue().Set(false);
      return true;
    case NT_V8_GET_ROOT_NODE: {
      if (info.Length() && !info[0]->IsNullOrUndefined()) return false;
      while (n->parent) n = &t.nodes[n->parent];
      return answer_node(*t.owner, uint32_t(n - t.nodes), info);
    }
    case NT_V8_SHADOW_ROOT: {
      if (n->kind != kElementKind) return false;
      uint32_t root = t.elements[n->data].shadow;
      return answer_node(*t.owner, root && t.nodes[root].flags & kClosed ? 0 : root, info);
    }
    case NT_V8_ASSIGNED_SLOT: {
      const nt_v8_tree_node &up = t.nodes[n->parent];
      if (n->parent && up.kind == kElementKind && t.elements[up.data].shadow) return false;
      info.GetReturnValue().SetNull();
      return true;
    }
    case NT_V8_NAMESPACE_URI:
      if (n->kind != kElementKind || n->ns > kSvgNs) return false;
      info.GetReturnValue().SetNonEmpty(word_of(rt, n->ns == kHtmlNs ? kHtmlUri : kSvgUri));
      return true;
    case NT_V8_ACTIVE_ELEMENT:
      if (n != &t.nodes[kDocument]) return false;
      if (t.states.bits && !(t.states.bits & (NT_V8_DESIGN | NT_V8_FOCUS_ELSEWHERE))) {
        if (!t.states.focus) return tree_answer(info, NT_V8_BODY);
        // In a shadow tree it is the host that has the focus.
        uint32_t top = t.states.focus;
        while (t.nodes[top].parent) top = t.nodes[top].parent;
        if (top == kDocument) return answer_node(*t.owner, t.states.focus, info);
      }
      return t.active != Loan::kNotAsked && answer_node(*t.owner, t.active, info);
    case NT_V8_DOCUMENT_ELEMENT: case NT_V8_HEAD: case NT_V8_BODY: {
      if (n != &t.nodes[kDocument]) return false;
      uint32_t at = n->first;
      while (at && t.nodes[at].kind != kElementKind) at = t.nodes[at].next;
      const nt_v8_tree_node &top = t.nodes[at];
      if (op == NT_V8_DOCUMENT_ELEMENT) return answer_node(*t.owner, at, info);
      if (!at || top.name != NT_V8_HTML_NAME || top.ns != kHtmlNs) return false;
      for (at = top.first; at; at = t.nodes[at].next) {
        const nt_v8_tree_node &c = t.nodes[at];
        if (c.kind == kElementKind && c.ns == kHtmlNs && (op == NT_V8_HEAD ? c.name == NT_V8_HEAD_NAME : c.name == NT_V8_BODY_NAME || c.name == NT_V8_FRAMESET_NAME)) return answer_node(*t.owner, at, info);
      }
      return false;
    }
    case NT_V8_DEFAULT_VIEW: {
      World *w = calling_world(rt);
      if (n != &t.nodes[kDocument] || w != t.owner || t.rules & NT_V8_LEFT) return false;
      if (w->window.IsEmpty()) w->window.Reset(rt->iso, w->context.Get(rt->iso)->Global());
      info.GetReturnValue().SetNonEmpty(w->window);
      return true;
    }
  }
  return false;
}
template <uint32_t Op>
void tree_called(const v8::FunctionCallbackInfo<Value> &info) {
  if (!tree_answer(info, Op)) member_called(info);
}
// `children`, the same object each time. It hangs on the `style` of the element, which has a place left.
void children_got(const v8::FunctionCallbackInfo<Value> &info) {
  uint32_t n;
  if (!near(info.This(), &n) || kTypes[n >> kIdBits & ((1u << kTypeBits) - 1)] != 1) return member_called(info);
  Local<v8::Object> keeper = style_of(info.GetIsolate(), info.This());
  if (keeper.IsEmpty()) return member_called(info);
  if (Local<Value> own = keeper->GetInternalField(kNode).As<Value>(); own->IsObject()) return info.GetReturnValue().SetNonEmpty(own);
  member_called(info);
  if (Local<Value> v = info.GetReturnValue().Get(); v->IsObject()) keeper->SetInternalField(kNode, v);
}
// `removeAttribute` of one that isn't there, which changes nothing. React does it for each property that it takes away.
bool lacks_attribute(const v8::FunctionCallbackInfo<Value> &info) {
  v8::Isolate *iso = info.GetIsolate();
  auto *rt = static_cast<nt_v8_rt *>(iso->GetData(0));
  const Loan &t = rt->loan;
  const nt_v8_tree_node *n = lent_node(t, info.This());
  if (!n || n->kind != kElementKind || rt->waiting.count || t.rules & NT_V8_SPACED || (n->ns == kHtmlNs && may_be_xml(t, *n)) || !info.Length() || !info[0]->IsString()) return false;
  uint32_t atom = atom_of(iso, t.owner->group->names, info[0].As<v8::String>(), n->ns == kHtmlNs);
  return atom && atom != NT_V8_STYLE_NAME && !attribute(t, *n, atom);
}
void attribute_removed(const v8::FunctionCallbackInfo<Value> &info) {
  if (lacks_attribute(info)) return;
  auto *rt = static_cast<nt_v8_rt *>(info.GetIsolate()->GetData(0));
  if (info.Length() && info[0]->IsString()) rt->asked_name = info[0].As<v8::String>();
  member_called(info);
  rt->asked_name = {};
}
// What `contains` does for a trace, see NT_V8_TRACED. False when the host can't, and then nothing is left as seen.
bool traced(const v8::FunctionCallbackInfo<Value> &info, uint32_t what) {
  v8::Isolate *iso = info.GetIsolate();
  auto *rt = static_cast<nt_v8_rt *>(iso->GetData(0));
  const Identity *who = is_wrapper(info.This()) ? identity(iso, info.This()) : nullptr;
  if (!who || !who->is_node) return false;
  if (what == NT_V8_TRACE_NUMBER) { info.GetReturnValue().Set(++rt->traces); return true; }
  if (what <= NT_V8_TRACE_LOSE)
    if (const nt_v8_tree_node *n = lent_node(rt->loan, info.This())) {
      bool seen = n->flags & kSeen && (n->kind == kElementKind || n->kind == kTextKind);
      if (what == NT_V8_TRACE_ASK || seen == (what == NT_V8_TRACE_KEEP)) { info.GetReturnValue().Set(seen); return true; }
    }
  if (rt->waiting.count) nt_send_waiting(rt);
  World *w = rt->worlds[static_cast<const Wrapper *>(who)->world].get();
  v8::ReturnValue<Value> rv = info.GetReturnValue();
  Frame f{nullptr, w, &rv};
  f.outer = rt->frame;
  double by = info.Length() > 1 && info[1]->IsUint32() ? info[1].As<v8::Uint32>()->Value() : 0;
  nt_v8_call call{rt, rt->user, w->group->page, w->id, NT_V8_TRACE | NT_V8_SHORT, {NT_V8_NODE, who->id, who->extra, what, by, 0}};
  rt->frame = &f;
  Loan before = rt->loan;
  int32_t done = rt->host(&call, nullptr, 0, reinterpret_cast<const uint8_t *>(""), 0);
  rt->frame = f.outer;
  take_styled(rt, f.loan, before);
  if (!done) stop_broken(w);
  return true;
}
void contains_called(const v8::FunctionCallbackInfo<Value> &info) {
  if (tree_answer(info, NT_V8_CONTAINS)) return;
  if (info.Length() && info[0]->IsInt32())
    if (uint32_t what = uint32_t(info[0].As<v8::Int32>()->Value()) - NT_V8_TRACED; what <= NT_V8_TRACE_BEGIN && traced(info, what)) return;
  member_called(info);
}
bool next_answer(const v8::FunctionCallbackInfo<Value> &info) {
  static constexpr uint8_t types[] = {0, 9, 10, 1, 3, 8, 7, 11, 11};  // by nt.dom.Kind
  const Loan &t = static_cast<nt_v8_rt *>(info.GetIsolate()->GetData(0))->loan;
  if (info.Length() < 4 || !info[0]->IsObject() || !info[1]->IsObject() || !info[2]->IsUint32()) return false;
  Local<v8::Object> from = info[0].As<v8::Object>(), below = info[1].As<v8::Object>();
  if (!is_wrapper(from) || !is_wrapper(below)) return false;
  const nt_v8_tree_node *at = lent_node(t, from), *root = lent_node(t, below);
  if (!at || !root) return false;
  uint32_t show = info[2].As<v8::Uint32>()->Value();
  bool past = info[3]->IsTrue();
  for (;; past = false) {
    if (!past && at->first) at = &t.nodes[at->first];
    else {
      while (at != root && !at->next && at->parent) at = &t.nodes[at->parent];
      if (at == root || !at->next) { info.GetReturnValue().SetNull(); return true; }
      at = &t.nodes[at->next];
    }
    uint32_t type = at->kind == kTextKind && at->flags & kCdata ? 4 : at->kind < std::size(types) ? types[at->kind] : 0;
    if (type && show >> (type - 1) & 1) return answer_node(*t.owner, uint32_t(at - t.nodes), info);
  }
}
void next_called(const v8::FunctionCallbackInfo<Value> &info) {
  if (!next_answer(info)) member_called(info);
}
// Texts lie apart from the tree, so the host has to say them, but the short way.
void value_got(const v8::FunctionCallbackInfo<Value> &info) {
  if (!tree_answer(info, NT_V8_NODE_VALUE)) size_got(info);
}
// Whether an element that no script gave a handler of this name lacks the attribute too. `<body>` and `<frameset>` have some
// of the window's.
bool lacks_handler(nt_v8_rt *rt, const Method &m, Local<v8::Object> self, const Identity &who) {
  if (!m.constant) return false;
  const Loan &t = loan_of(rt, self);
  const nt_v8_tree_node *n = lent_node(t, self);
  // Of a new one nothing is lent.
  if (!n) { const Fresh::One *one = rt->fresh.find(calling_world(rt), who.id); return one && !one->changed; }
  return n->kind == kElementKind && n->name != NT_V8_BODY_NAME && n->name != NT_V8_FRAMESET_NAME && !attribute(t, *n, uint32_t(m.constant));
}
// `onclick` and the like. React reads it on the root and on each portal that gets a new child.
void handler_got(const v8::FunctionCallbackInfo<Value> &info) {
  Local<v8::Object> self = info.This();
  auto *rt = static_cast<nt_v8_rt *>(info.GetIsolate()->GetData(0));
  const Method &m = rt->methods[info.Data().As<v8::Uint32>()->Value()];
  if (const Identity *who = is_wrapper(self) ? identity(info.GetIsolate(), self) : nullptr; who && who->is_node) {
    bool known;
    Local<Value> f = handler_on(rt, self, *who, m.op + (NT_V8_HANDLER_SET - NT_V8_HANDLER_GET), &known);
    if (!f.IsEmpty()) return info.GetReturnValue().Set(f);
    if (known && lacks_handler(rt, m, self, *who)) return info.GetReturnValue().SetNull();
  }
  member_called(info);
}
// `onclick = f`. Frameworks set the same function again on every render, which changes nothing: a node keeps its handler
// for as long as it is set. The first one waits, as listeners do.
void handler_called(const v8::FunctionCallbackInfo<Value> &info) {
  Local<v8::Object> self = info.This();
  v8::Isolate *iso = info.GetIsolate();
  auto *rt = static_cast<nt_v8_rt *>(iso->GetData(0));
  const Method &m = rt->methods[info.Data().As<v8::Uint32>()->Value()];
  const Identity *who = is_wrapper(self) ? identity(iso, self) : nullptr;
  if (!who || !who->is_node || !info[0]->IsFunction()) return member_called(info);
  bool known;
  Local<Value> old = handler_on(rt, self, *who, m.op, &known);
  if (!old.IsEmpty() && old == info[0]) return;
  World *w = calling_world(rt);
  Later call;
  if (!known || !old.IsEmpty() || !w || static_cast<const Wrapper *>(who)->world != w->id || !lacks_handler(rt, m, self, *who) ||
      !call.open(rt, self, m.name.size(), true))
    return member_called(info);
  call.put(0, m.name.data() + 2, m.name.size() - 2);
  call.put(1, NT_V8_LISTEN_HANDLER);
  nt_v8_val kept = keep_for_node(rt, iso->GetCurrentContext(), self, info[0], uint16_t(m.op));
  call.put(2, double(uint32_t(kept)));
  call.put(3, double(uint32_t(kept >> 32)));
  call.close(NT_V8_LISTEN, 4, NT_V8_VALUE_TEXT | NT_V8_VALUE_NUMBER << 2 | NT_V8_VALUE_NUMBER << 4 | NT_V8_VALUE_NUMBER << 6);
}
// What optimized code calls for nodeType, without entering V8's API at all.
uint32_t fast_type(Local<v8::Object> self) {
  uint32_t n;
  return near(self, &n) ? kTypes[n >> kIdBits & ((1u << kTypeBits) - 1)] : 0;
}
const v8::CFunction type_call = v8::CFunction::Make(fast_type);  // V8 keeps a pointer to it
// `performance.now()`, which React asks a hundred times for one mount.
World *timed(v8::Isolate *iso, Local<v8::Object> self) {
  const Identity *who = is_wrapper(self) ? identity(iso, self) : nullptr;
  return who ? static_cast<nt_v8_rt *>(iso->GetData(0))->worlds[static_cast<const Wrapper *>(who)->world].get() : nullptr;
}
// `addEventListener`. React adds 142 to each root that it mounts, and overlays add theirs with `{ passive: true }`.
bool listen_later(const v8::FunctionCallbackInfo<Value> &info) {
  int n = info.Length();
  if (n < 2 || !info[0]->IsString() || !info[1]->IsFunction()) return false;
  bool has_options = n > 2 && info[2]->IsObject() && !info[2]->IsProxy();
  if (n > 2 && !has_options && !info[2]->IsBoolean() && !info[2]->IsUndefined()) return false;
  Local<v8::Object> self = info.This();
  if (!is_wrapper(self)) return false;
  v8::Isolate *iso = info.GetIsolate();
  auto *rt = static_cast<nt_v8_rt *>(iso->GetData(0));
  Local<v8::Context> cx = iso->GetCurrentContext();
  auto owner = [&]() -> World * {
    World *w = calling_world(rt);
    const Identity *who = identity(iso, self);
    return w && who && who->is_node && static_cast<const Wrapper *>(who)->world == w->id ? w : nullptr;
  };
  if (!owner()) return false;
  Local<v8::String> name = info[0].As<v8::String>();
  constexpr size_t kLongest = 64;
  size_t len = size_t(name->Length());
  char ascii[kLongest];
  if (len > kLongest || !name->IsOneByte()) return false;
  name->WriteOneByte(iso, 0, uint32_t(len), reinterpret_cast<uint8_t *>(ascii));
  for (size_t i = 0; i < len; i++) if (static_cast<unsigned char>(ascii[i]) >= 0x80) return false;
  uint32_t how = n > 2 && info[2]->IsTrue() ? NT_V8_LISTEN_CAPTURE : 0;
  if (has_options) {
    Local<v8::Object> options = info[2].As<v8::Object>();
    static constexpr const char *kNames[] = {"capture", "once", "passive", "signal"};
    if (rt->listen_names[0].IsEmpty()) for (size_t i = 0; i < 4; i++) rt->listen_names[i].Set(iso, literal(iso, kNames[i]));
    bool has_signal;
    if (!options->Has(cx, rt->listen_names[3].Get(iso)).To(&has_signal)) return true;
    if (has_signal) return false;
    // Each may be a getter, so from here on nothing is left to the long way, which would read them again.
    Local<Value> v;
    if (!options->Get(cx, rt->listen_names[0].Get(iso)).ToLocal(&v)) return true;
    if (v->BooleanValue(iso)) how |= NT_V8_LISTEN_CAPTURE;
    if (!options->Get(cx, rt->listen_names[1].Get(iso)).ToLocal(&v)) return true;
    if (v->BooleanValue(iso)) how |= NT_V8_LISTEN_ONCE;
    if (!options->Get(cx, rt->listen_names[2].Get(iso)).ToLocal(&v)) return true;
    if (!v->IsUndefined()) how |= v->BooleanValue(iso) ? NT_V8_LISTEN_PASSIVE | NT_V8_LISTEN_TOLD : NT_V8_LISTEN_TOLD;
    // One that removed the page.
    if (!owner()) return true;
  }
  Later call;
  if (!call.open(rt, self, kLongest, true)) return has_options;
  call.put(0, ascii, len);
  call.put(1, how);
  nt_v8_val kept = keep_for_node(rt, cx, self, info[1]);
  call.put(2, double(uint32_t(kept)));
  call.put(3, double(uint32_t(kept >> 32)));
  call.close(NT_V8_LISTEN, 4, NT_V8_VALUE_TEXT | NT_V8_VALUE_NUMBER << 2 | NT_V8_VALUE_NUMBER << 4 | NT_V8_VALUE_NUMBER << 6);
  return true;
}
void listen_called(const v8::FunctionCallbackInfo<Value> &info) {
  if (!listen_later(info)) member_called(info);
}
void now_called(const v8::FunctionCallbackInfo<Value> &info) {
  if (World *w = timed(info.GetIsolate(), info.This())) info.GetReturnValue().Set(time_of(w, NT_V8_NOW));
  else member_called(info);
}
double fast_now(Local<v8::Object> self, v8::FastApiCallbackOptions &options) {
  World *w = timed(options.isolate, self);
  return w ? time_of(w, NT_V8_NOW) : 0;
}
const v8::CFunction now_call = v8::CFunction::Make(fast_now);
// Attributes of a window that are the same object for as long as it lives, but are made only when a script wants them.
// V8 has no cache for getters on the global object, so each use comes here.
bool is_same(std::string_view name) {
  return name == "performance" || name == "navigator" || name == "clientInformation" || name == "location" || name == "history" ||
         name == "screen" || name == "visualViewport" || name == "crypto";
}
void same_called(const v8::FunctionCallbackInfo<Value> &info) {
  v8::Isolate *iso = info.GetIsolate();
  auto *rt = static_cast<nt_v8_rt *>(iso->GetData(0));
  uint32_t at = info.Data().As<v8::Uint32>()->Value();
  World *w = calling_world(rt);
  // Another window's may be out of reach.
  if (!w || info.This() != iso->GetCurrentContext()->Global()) return member_called(info);
  for (const auto &[member, object] : w->same) if (member == at) return info.GetReturnValue().Set(object);
  member_called(info);
  if (Local<Value> v = info.GetReturnValue().Get(); v->IsObject()) w->same.emplace_back(at, v8::Global<Value>(iso, v));
}
// `getSelection` of the window or its document, which answers the same object each time.
void selection_called(const v8::FunctionCallbackInfo<Value> &info) {
  v8::Isolate *iso = info.GetIsolate();
  auto *rt = static_cast<nt_v8_rt *>(iso->GetData(0));
  World *w = calling_world(rt);
  Local<v8::Object> self = info.This();
  auto is_document = [&] {
    const Identity *who = is_wrapper(self) ? identity(iso, self) : nullptr;
    return who && who->is_node && who->id == kDocument && static_cast<const Wrapper *>(who)->world == w->id;
  };
  if (!w || (self != iso->GetCurrentContext()->Global() && !is_document())) return member_called(info);
  for (const auto &[member, object] : w->same) if (member == kSelection) return info.GetReturnValue().Set(object);
  member_called(info);
  if (Local<Value> v = info.GetReturnValue().Get(); v->IsObject()) w->same.emplace_back(kSelection, v8::Global<Value>(iso, v));
}
// `queueMicrotask`. Testing libraries and React queue one for each update.
void microtask_called(const v8::FunctionCallbackInfo<Value> &info) {
  v8::Isolate *iso = info.GetIsolate();
  World *w = calling_world(static_cast<nt_v8_rt *>(iso->GetData(0)));
  if (!w || !w->group->may_enqueue || !info.Length() || !info[0]->IsFunction() || info.This() != iso->GetCurrentContext()->Global()) return member_called(info);
  iso->EnqueueMicrotask(info[0].As<v8::Function>());
}
// `window.event`, by which React tells how urgent an update is.
void event_got(const v8::FunctionCallbackInfo<Value> &info) {
  if (static_cast<nt_v8_rt *>(info.GetIsolate()->GetData(0))->hearing) member_called(info);
}
// `parent`, `top` and `frameElement` of a window that is in no frame, until its document has left.
void around_got(const v8::FunctionCallbackInfo<Value> &info) {
  auto *rt = static_cast<nt_v8_rt *>(info.GetIsolate()->GetData(0));
  World *w = calling_world(rt);
  uint32_t op = rt->methods[info.Data().As<v8::Uint32>()->Value()].op;
  bool is_own = w && info.This() == info.GetIsolate()->GetCurrentContext()->Global();
  if (is_own && w->is_outermost && rt->loan.owner == w && !(rt->loan.rules & NT_V8_LEFT)) {
    if (op == NT_V8_FRAME_ELEMENT) info.GetReturnValue().SetNull();
    else info.GetReturnValue().Set(info.This());
    return;
  }
  member_called(info);
  if (is_own && op == NT_V8_PARENT && info.GetReturnValue().Get() == info.This()) w->is_outermost = true;
}
v8::FunctionCallback near_callback(char what) {
  switch (what) {
#define NT_NEAR(c) case c: return near_called<c>
    NT_NEAR('T'); NT_NEAR('C'); NT_NEAR('D'); NT_NEAR('P'); NT_NEAR('E'); NT_NEAR('F'); NT_NEAR('L'); NT_NEAR('B'); NT_NEAR('A');
    NT_NEAR('f'); NT_NEAR('l'); NT_NEAR('b'); NT_NEAR('a');
#undef NT_NEAR
#define NT_TEXT(c) case c: return text_called<c>
    NT_TEXT('G'); NT_TEXT('N'); NT_TEXT('M'); NT_TEXT('R');
#undef NT_TEXT
    case '@': return attribute_called<false>;
    case '?': return attribute_called<true>;
    case 'Q': return length_called;
    case '#': return item_called;
    case 'H': return handler_called;
    case 'q': return quick_called;
  }
  return nullptr;
}

v8::FunctionCallback callback_of(const Method &m) {
  if (m.op == NT_V8_STYLE && m.kind == NT_V8_GETTER) return style_got;
  if (m.op == NT_V8_CLASS_LIST && m.kind == NT_V8_GETTER) return classes_got;
  if (m.op == NT_V8_CLASS_CONTAINS && m.kind == NT_V8_METHOD) return class_asked;
  if (m.op == NT_V8_SET_PROPERTY && m.kind == NT_V8_METHOD) return style_called;
  if (m.op >= NT_V8_BOUNDING_RECT && m.op <= NT_V8_LAST_SIZE && m.op != NT_V8_OFFSET_PARENT && (m.kind == NT_V8_GETTER || m.op == NT_V8_BOUNDING_RECT)) return size_got;
  if (uint32_t side = m.op & ~0x40000000u; side >= NT_V8_RECT_X && side <= NT_V8_RECT_BOTTOM) return m.kind == NT_V8_SETTER ? side_set : side_got;
  if (m.op == NT_V8_STYLE_LENGTH && m.kind == NT_V8_GETTER) return style_length_got;
  if (m.op == NT_V8_STYLE_GET && m.kind == NT_V8_METHOD) return style_asked;
  if (m.op == NT_V8_STYLE_PRIORITY && m.kind == NT_V8_METHOD) return priority_asked;
  if (m.op == NT_V8_COMPUTED_STYLE && m.kind == NT_V8_METHOD) return computed_got;
  if (m.op == NT_V8_CHECK_VISIBILITY && m.kind == NT_V8_METHOD) return visible_asked;
  if (m.op == NT_V8_CONTAINS && m.kind == NT_V8_METHOD) return contains_called;
  if (m.op == NT_V8_GET_BY_ID && m.kind == NT_V8_METHOD) return id_called;
  if (m.op == NT_V8_QUERY && m.kind == NT_V8_METHOD) return query_called;
  if (m.op == NT_V8_STYLE_REMOVE && m.kind == NT_V8_METHOD) return style_removed;
  if (m.op == NT_V8_MATCHES && m.kind == NT_V8_METHOD) return tag_asked<false>;
  if (m.op == NT_V8_CLOSEST && m.kind == NT_V8_METHOD) return tag_asked<true>;
  if (m.op == NT_V8_GET_ROOT_NODE && m.kind == NT_V8_METHOD) return tree_called<NT_V8_GET_ROOT_NODE>;
  if (m.op == NT_V8_NEXT_NODE && m.kind == NT_V8_METHOD) return next_called;
  if (m.op == NT_V8_COMPARE_POSITION && m.kind == NT_V8_METHOD) return tree_called<NT_V8_COMPARE_POSITION>;
  if (m.op == NT_V8_REMOVE_ATTRIBUTE && m.kind == NT_V8_METHOD) return attribute_removed;
  if (m.op == NT_V8_NOW && m.kind == NT_V8_METHOD) return now_called;
  if (m.op == NT_V8_LISTEN && m.kind == NT_V8_METHOD) return listen_called;
  if (m.op == NT_V8_GET_SELECTION && m.kind == NT_V8_METHOD) return selection_called;
  if (m.op == NT_V8_QUEUE_MICROTASK && m.kind == NT_V8_METHOD) return microtask_called;
  if (m.op == NT_V8_CURRENT_EVENT && m.kind == NT_V8_GETTER) return event_got;
  if (m.kind == NT_V8_GETTER && m.op >= NT_V8_HANDLER_GET && m.op < NT_V8_HANDLER_SET) return handler_got;
  if (m.kind == NT_V8_GETTER) switch (m.op) {
    case NT_V8_RECORD_TYPE: return record_called<NT_V8_RECORD_TYPE>;
    case NT_V8_RECORD_TARGET: return record_called<NT_V8_RECORD_TARGET>;
    case NT_V8_RECORD_ADDED: return record_called<NT_V8_RECORD_ADDED>;
    case NT_V8_RECORD_REMOVED: return record_called<NT_V8_RECORD_REMOVED>;
    case NT_V8_RECORD_PREVIOUS: return record_called<NT_V8_RECORD_PREVIOUS>;
    case NT_V8_RECORD_NEXT: return record_called<NT_V8_RECORD_NEXT>;
    case NT_V8_NODE_VALUE: return value_got;
    case NT_V8_TEXT_CONTENT: return size_got;
    case NT_V8_SHADOW_ROOT: return tree_called<NT_V8_SHADOW_ROOT>;
    case NT_V8_DOCUMENT_ELEMENT: return tree_called<NT_V8_DOCUMENT_ELEMENT>;
    case NT_V8_HEAD: return tree_called<NT_V8_HEAD>;
    case NT_V8_BODY: return tree_called<NT_V8_BODY>;
    case NT_V8_ASSIGNED_SLOT: return tree_called<NT_V8_ASSIGNED_SLOT>;
    case NT_V8_ACTIVE_ELEMENT: return tree_called<NT_V8_ACTIVE_ELEMENT>;
    case NT_V8_DEFAULT_VIEW: return tree_called<NT_V8_DEFAULT_VIEW>;
    case NT_V8_PARENT: case NT_V8_TOP: case NT_V8_FRAME_ELEMENT: return around_got;
    case NT_V8_NAMESPACE_URI: return tree_called<NT_V8_NAMESPACE_URI>;
    case NT_V8_CHILDREN: return children_got;
    case NT_V8_COMPAT_MODE: return tree_called<NT_V8_COMPAT_MODE>;
    case NT_V8_VISIBILITY_STATE: return tree_called<NT_V8_VISIBILITY_STATE>;
    case NT_V8_HIDDEN: return tree_called<NT_V8_HIDDEN>;
    case NT_V8_CONTENT_EDITABLE: return tree_called<NT_V8_CONTENT_EDITABLE>;
    case NT_V8_IS_EDITABLE: return tree_called<NT_V8_IS_EDITABLE>;
  }
  return m.near ? near_callback(m.near) : member_called;
}

void interface_called(const v8::FunctionCallbackInfo<Value> &info) {
  auto *rt = static_cast<nt_v8_rt *>(info.GetIsolate()->GetData(0));
  Interface &k = rt->interfaces[info.Data().As<v8::Uint32>()->Value()];
  if (k.construct) called(*k.construct, info);
  else type_error(info.GetIsolate(), (info.IsConstructCall() ? "Failed to construct '" + k.name + "': " : "") + "Illegal constructor");
}

// A function of nt_v8_host_function: its data is [op, data].
void function_called(const v8::FunctionCallbackInfo<Value> &info) {
  v8::Isolate *iso = info.GetIsolate();
  Local<v8::Context> cx = iso->GetCurrentContext();
  World *w = world_of(cx);
  if (!w) return;
  Local<v8::Array> data = info.Data().As<v8::Array>();
  uint32_t op = data->Get(cx, 0).ToLocalChecked().As<v8::Uint32>()->Value();
  size_t argc = size_t(info.Length()) + 1;
  Borrowed borrowed(w->rt);
  Asked asked(w);
  Args args(argc);
  Text text;
  put_value(w->rt, data->Get(cx, 1).ToLocalChecked(), text, args.at[0]);
  for (size_t i = 1; i < argc; i++)
    if (!put_value(w->rt, info[int(i) - 1], text, args.at[i])) return;
  v8::ReturnValue<Value> rv = info.GetReturnValue();
  call_host(w, nullptr, op, info.This(), &rv, {}, 0, args.at, argc, text);
}

// ---- late members
//
// Some of what a page has is written in JavaScript. A stand-in takes the place of each such member until a
// script first touches one. Then the host runs the script that makes the whole group. So a page pays only for
// what it uses, and a new world has nothing to run. For a getter the stand-in is a getter and a setter. For all
// else it is V8's lazy property, which looks like the value to whoever asks for its descriptor, as spies do.

Method *late_of(nt_v8_rt *rt, Local<Value> data) { return &rt->methods[data.As<v8::Uint32>()->Value()]; }
Local<v8::Object> holder_of(World *w, const Method &m) {
  Local<v8::Context> cx = w->context.Get(w->rt->iso);
  if (int32_t(m.iface) == w->rt->window) return cx->Global();
  Local<v8::Function> type;
  Local<Value> proto;
  if (!template_of(w->rt, m.iface)->GetFunction(cx).ToLocal(&type) || !type->Get(cx, literal(w->rt->iso, "prototype")).ToLocal(&proto) || !proto->IsObject()) return {};
  return proto.As<v8::Object>();
}
// Whether a property is still the stand-in of `m`, given its descriptor.
bool is_stand_in(nt_v8_rt *rt, Local<v8::Context> cx, Local<Value> desc, const Method *m) {
  Local<Value> get;
  if (!desc->IsObject() || !desc.As<v8::Object>()->Get(cx, literal(rt->iso, "get")).ToLocal(&get) || !get->IsFunction()) return false;
  if (get.As<v8::Function>()->ScriptId() != v8::UnboundScript::kNoScriptId) return false;  // of a page
  rt->probe = true;
  rt->probed = nullptr;
  (void)get.As<v8::Function>()->Call(cx, cx->Global(), 0, nullptr);
  rt->probe = false;
  return rt->probed == m;
}
// Puts a property where it was, as Object.getOwnPropertyDescriptor described it.
void put_back(Local<v8::Context> cx, Local<v8::Object> holder, Local<v8::String> key, Local<Value> desc) {
  (void)holder->Delete(cx, key);
  if (!desc->IsObject()) return;
  v8::Isolate *iso = v8::Isolate::GetCurrent();
  Local<v8::Object> d = desc.As<v8::Object>();
  auto part = [&](const char *name) {
    Local<Value> v;
    return d->Get(cx, literal(iso, name)).ToLocal(&v) ? v : Local<Value>(v8::Undefined(iso));
  };
  auto define = [&](v8::PropertyDescriptor to) {
    to.set_enumerable(part("enumerable")->IsTrue());
    to.set_configurable(part("configurable")->IsTrue());
    (void)holder->DefineProperty(cx, key, to);
  };
  if (d->HasOwnProperty(cx, literal(iso, "get")).FromMaybe(false)) define(v8::PropertyDescriptor(part("get"), part("set")));
  else define(v8::PropertyDescriptor(part("value"), part("writable")->IsTrue()));
}
Local<v8::FunctionTemplate> member_function(nt_v8_rt *rt, const Method &m) {
  return v8::FunctionTemplate::New(rt->iso, callback_of(m), v8::Integer::NewFromUnsigned(rt->iso, m.at),
                                   v8::Signature::New(rt->iso, template_of(rt, m.iface)), int(m.required), v8::ConstructorBehavior::kThrow);
}
// Defines what the table says about a name of an interface, apart from late members.
void define_members(World *w, Local<v8::Object> holder, uint32_t iface, const std::string &name) {
  nt_v8_rt *rt = w->rt;
  v8::Isolate *iso = rt->iso;
  Local<v8::Context> cx = w->context.Get(iso);
  Local<v8::Function> get, set;
  for (const Method *m : rt->interfaces[iface].members) {
    if (m->kind == NT_V8_LATE || m->name != name) continue;
    Local<v8::Function> f;
    if (!member_function(rt, *m)->GetFunction(cx).ToLocal(&f)) return;
    if (m->kind == NT_V8_GETTER) get = f;
    else if (m->kind == NT_V8_SETTER) set = f;
    else (void)holder->DefineOwnProperty(cx, literal(iso, name), f);
  }
  if (!get.IsEmpty()) holder->SetAccessorProperty(literal(iso, name), get, set);
}
// Whether an object takes no new properties, as after Object.freeze. V8 has no call that says so.
bool is_closed(Local<v8::Context> cx, Local<v8::Object> o) {
  Local<v8::Symbol> probe = v8::Symbol::New(v8::Isolate::GetCurrent());
  if (!o->CreateDataProperty(cx, probe, v8::Undefined(v8::Isolate::GetCurrent())).FromMaybe(false)) return true;
  (void)o->Delete(cx, probe);
  return false;
}
// Takes a property that a part could not define: the object, the name and the descriptor. Those of late members stay here.
void take_unplaced(const v8::FunctionCallbackInfo<Value> &info) {
  v8::Isolate *iso = info.GetIsolate();
  World *w = world_of(iso->GetCurrentContext());
  info.GetReturnValue().Set(true);
  if (!w || info.Length() < 3 || !info[1]->IsString() || !info[2]->IsObject()) return;
  std::string name = utf8(iso, info[1].As<v8::String>());
  for (const auto &group : w->rt->late)
    for (const Method *m : group)
      if (m->name == name && holder_of(w, *m) == info[0]) w->unplaced[m->at].Reset(iso, info[2].As<v8::Object>());
}
// `Object` and `Reflect` for a part that loads after the page froze where its members belong.
constexpr char kShadows[] = R"((seen => {
  const O = Object, R = Reflect, own = v => O(v);
  // Even a try on a closed object would ask a stand-in for its value.
  const define = (to, name, how) => R.isExtensible(to) ? R.defineProperty(to, name, how) : seen(to, name, how);
  const put = (to, name, value) => R.defineProperty(to, name, { value, writable: true, configurable: true });
  R.setPrototypeOf(own, O);
  put(own, 'prototype', O.prototype);
  put(own, 'defineProperty', (to, name, how) => { define(to, name, how); return to; });
  put(own, 'defineProperties', (to, all) => { for (const name of R.ownKeys(all)) if (R.getOwnPropertyDescriptor(all, name).enumerable) define(to, name, all[name]); return to; });
  const reflect = { __proto__: R };
  put(reflect, 'defineProperty', define);
  put(reflect, 'deleteProperty', (from, name) => !R.isExtensible(from) || R.deleteProperty(from, name));
  return [own, reflect];
}))";
Local<v8::Object> shadows_of(Local<v8::Context> cx) {
  v8::Isolate *iso = v8::Isolate::GetCurrent();
  Local<v8::Script> script;
  Local<Value> f, made;
  Local<v8::Function> seen;
  if (!v8::Script::Compile(cx, literal(iso, kShadows)).ToLocal(&script) || !script->Run(cx).ToLocal(&f) || !v8::Function::New(cx, take_unplaced).ToLocal(&seen)) return {};
  Local<Value> args[] = {seen};
  return f.As<v8::Function>()->Call(cx, v8::Undefined(iso), 1, args).ToLocal(&made) && made->IsObject() ? made.As<v8::Object>() : Local<v8::Object>();
}
// The value of a late member that found no place. A getter is asked with `self`.
v8::MaybeLocal<Value> unplaced_value(World *w, Local<v8::Context> cx, const Method *m, Local<Value> self) {
  auto it = w->unplaced.find(m->at);
  if (it == w->unplaced.end()) return {};
  v8::Isolate *iso = w->rt->iso;
  Local<v8::Object> d = it->second.Get(iso);
  Local<Value> get;
  if (d->Get(cx, literal(iso, "get")).ToLocal(&get) && get->IsFunction()) return get.As<v8::Function>()->Call(cx, self, 0, nullptr);
  return d->Get(cx, literal(iso, "value"));
}
// V8 keeps the members of a prototype in a table once one of them was replaced, and gives up its short ways to all of
// its getters: each `tagName` on the page took ten times as long. It sorts them again when something gets the prototype,
// except where it remembers that from a like object, which it doesn't for one that is a table itself.
void fasten(v8::Isolate *iso, Local<v8::Context> cx, Local<v8::Object> prototype) {
  v8::TryCatch quiet(iso);
  (void)v8::Object::New(iso, v8::Null(iso), nullptr, nullptr, 0)->SetPrototype(cx, prototype);
}
// The same once the call is over in which V8 still has to replace one.
void fasten_soon(nt_v8_rt *rt, Local<v8::Object> prototype) {
  rt->loosened.emplace_back(rt->iso, prototype);
  if (rt->loosened.size() > 1) return;
  rt->iso->RequestInterrupt([](v8::Isolate *iso, void *data) {
    auto *rt = static_cast<nt_v8_rt *>(data);
    v8::HandleScope hs(iso);
    std::vector<v8::Global<v8::Object>> all;
    all.swap(rt->loosened);
    for (const auto &g : all) {
      Local<v8::Object> o = g.Get(iso);
      Local<v8::Context> cx;
      if (!o->GetCreationContext(iso).ToLocal(&cx)) continue;
      v8::Context::Scope cs(cx);
      fasten(iso, cx, o);
    }
  }, rt);
}
// Has the host make a group. What the page has put in place of a member meanwhile stays.
void load_late(World *w, uint32_t group) {
  if (w->loaded >> group & 1) return;
  w->loaded |= uint64_t(1) << group;
  nt_v8_rt *rt = w->rt;
  v8::Isolate *iso = rt->iso;
  v8::HandleScope hs(iso);
  Local<v8::Context> cx = w->context.Get(iso);
  v8::Context::Scope cs(cx);
  struct Name { Local<v8::Object> holder; Local<v8::String> key; Local<Value> desc; };
  std::vector<Name> theirs, empty;
  constexpr auto kNothing = v8::PropertyAttribute(v8::ReadOnly | v8::DontEnum);
  bool each = rt->late[group][0]->each, closed = false;
  Local<v8::Object> last;
  bool is_last_closed = false;
  for (Method *m : rt->late[group]) {
    if (each) break;
    Local<v8::Object> holder = holder_of(w, *m);
    Local<v8::String> key = literal(iso, m->name);
    Local<Value> desc;
    if (holder.IsEmpty()) continue;
    if (last.IsEmpty() || last != holder) is_last_closed = is_closed(cx, last = holder);
    // Here the stand-ins have to stay, since nothing can come in their place.
    if (is_last_closed) { closed = true; continue; }
    // Asks late_wanted, if that is still there.
    rt->probe = true;
    rt->probed = nullptr;
    bool is_there = holder->GetOwnPropertyDescriptor(cx, key).ToLocal(&desc);
    rt->probe = false;
    if (!is_there) continue;
    // V8 builds a whole prototype again for each member that it loses. So a stand-in becomes what a script can define
    // anything over as if nothing was there: whatever it leaves out has its default.
    if (rt->probed == m || is_stand_in(rt, cx, desc, m)) {
      (void)holder->DefineOwnProperty(cx, key, v8::Undefined(iso), kNothing);
      empty.push_back({holder, key, desc});
    } else {
      theirs.push_back({holder, key, desc});
      (void)holder->Delete(cx, key);
    }
    // The script can build on what the host has under the same name.
    define_members(w, holder, m->iface, m->name);
    if (int32_t(m->iface) != rt->window) continue;
    if (m->namesake == -2) {
      m->namesake = -1;
      for (size_t i = 0; i < rt->interfaces.size(); i++) if (rt->interfaces[i].name == m->name) m->namesake = int32_t(i);
    }
    if (m->namesake >= 0) (void)holder->SetLazyDataProperty(cx, key, interface_wanted, v8::Integer::New(iso, m->namesake), v8::DontEnum);
  }
  // A part can need another one meanwhile.
  if (closed) w->closed_groups |= uint64_t(1) << group;
  Local<v8::Object> around = w->shadows.Get(iso);
  w->shadows.Reset();
  if (closed) w->shadows.Reset(iso, shadows_of(cx));
  Local<Value> data[] = {v8::Integer::NewFromUnsigned(iso, rt->late[group][0]->op), v8::Number::New(iso, group)};
  Local<v8::Function> f;
  Local<Value> maker;
  if (v8::Function::New(cx, function_called, v8::Array::New(iso, data, 2), 0, v8::ConstructorBehavior::kThrow).ToLocal(&f) && f->Call(cx, v8::Undefined(iso), 0, nullptr).ToLocal(&maker) && maker->IsFunction())
    w->makers[group].Reset(iso, maker.As<v8::Function>());
  w->closed_groups &= ~(uint64_t(1) << group);
  w->shadows.Reset(iso, around);
  // What nobody made isn't there.
  for (const Name &t : empty) {
    Local<Value> v;
    v8::PropertyAttribute how;
    if (t.holder->GetRealNamedPropertyAttributes(cx, t.key).To(&how) && how == kNothing &&
        t.holder->GetRealNamedProperty(cx, t.key).ToLocal(&v) && v->IsUndefined())
      (void)t.holder->Delete(cx, t.key);
  }
  for (const Name &t : theirs) put_back(cx, t.holder, t.key, t.desc);
  last.Clear();
  for (Method *m : rt->late[group]) {
    if (int32_t(m->iface) == rt->window) continue;
    Local<v8::Object> holder = holder_of(w, *m);
    if (holder.IsEmpty() || (!last.IsEmpty() && last == holder)) continue;
    fasten(iso, cx, last = holder);
  }
}
void late_get(const v8::FunctionCallbackInfo<Value> &info) {
  v8::Isolate *iso = info.GetIsolate();
  auto *rt = static_cast<nt_v8_rt *>(iso->GetData(0));
  Method *m = late_of(rt, info.Data());
  if (rt->probe) { rt->probed = m; return; }
  Local<v8::Context> cx = iso->GetCurrentContext();
  World *w = world_of(cx);
  if (!w || rt->late_now == m) return;
  load_late(w, uint32_t(m->constant));
  Local<Value> v;
  if (m->each) {
    auto maker = w->makers.find(uint32_t(m->constant));
    Local<v8::String> key = literal(iso, m->name);
    Local<Value> args[] = {key}, desc;
    if (maker == w->makers.end() || !maker->second.Get(iso)->Call(cx, v8::Undefined(iso), 1, args).ToLocal(&v)) return;
    info.GetReturnValue().Set(v);
    Local<v8::Object> holder = holder_of(w, *m);
    if (!holder.IsEmpty() && holder->GetOwnPropertyDescriptor(cx, key).ToLocal(&desc) && is_stand_in(rt, cx, desc, m))
      (void)holder->DefineOwnProperty(cx, key, v, m->enumerable ? v8::None : v8::DontEnum), fasten(iso, cx, holder);
    return;
  }
  if (w->unplaced.contains(m->at)) {
    if (unplaced_value(w, cx, m, info.This()).ToLocal(&v)) info.GetReturnValue().Set(v);
    return;
  }
  const Method *outer = std::exchange(rt->late_now, m);
  if (info.This()->Get(cx, literal(iso, m->name)).ToLocal(&v)) info.GetReturnValue().Set(v);
  rt->late_now = outer;
}
// The value of a late member. V8 asks once, unless a page has put something in its place, and keeps the answer.
void late_wanted(Local<v8::Name> name, const v8::PropertyCallbackInfo<Value> &info) {
  v8::Isolate *iso = info.GetIsolate();
  auto *rt = static_cast<nt_v8_rt *>(iso->GetData(0));
  const Method *m = late_of(rt, info.Data());
  if (rt->probe) { rt->probed = m; return; }
  Local<v8::Context> cx;
  World *w = info.Holder()->GetCreationContext(iso).ToLocal(&cx) ? world_of(cx) : nullptr;
  if (!w) return;
  // Its part is loading, on a frozen object. V8 would keep any answer, and stop the program when the first call returns.
  if (!m->each && w->closed_groups >> uint32_t(m->constant) & 1) {
    iso->ThrowException(v8::Exception::TypeError(literal(iso, "Illegal invocation")));
    return;
  }
  load_late(w, uint32_t(m->constant));
  if (!m->each) {
    v8::Context::Scope cs(cx);
    Local<v8::Object> holder = holder_of(w, *m);
    Local<Value> v;
    if (holder.IsEmpty()) return;
    if (is_closed(cx, holder)) {
      // Without the property V8 would stop the program.
      if (!holder->HasOwnProperty(cx, name).FromMaybe(false)) iso->ThrowException(v8::Exception::TypeError(literal(iso, "Illegal invocation")));
      else if (unplaced_value(w, cx, m, holder).ToLocal(&v)) info.GetReturnValue().Set(v);
      return;
    }
    if (!holder->Get(cx, name).ToLocal(&v)) return;
    info.GetReturnValue().Set(v);
    // V8 puts the answer in place of the lazy property and stops the program if that is gone.
    (void)holder->Delete(cx, name);
    (void)holder->SetLazyDataProperty(cx, name, late_wanted, info.Data(), m->enumerable ? v8::None : v8::DontEnum);
    if (int32_t(m->iface) != rt->window) fasten_soon(rt, holder);
    return;
  }
  Local<Value> args[] = {name}, v;
  auto maker = w->makers.find(uint32_t(m->constant));
  if (maker != w->makers.end() && maker->second.Get(iso)->Call(cx, v8::Undefined(iso), 1, args).ToLocal(&v)) info.GetReturnValue().Set(v);
  if (int32_t(m->iface) != rt->window) fasten_soon(rt, info.Holder());
}
void late_set(const v8::FunctionCallbackInfo<Value> &info) {
  v8::Isolate *iso = info.GetIsolate();
  auto *rt = static_cast<nt_v8_rt *>(iso->GetData(0));
  Method *m = late_of(rt, info.Data());
  Local<v8::Context> cx = iso->GetCurrentContext();
  World *w = world_of(cx);
  if (!w || rt->late_now == m || !info.Length()) return;
  Local<v8::String> key = literal(iso, m->name);
  if (m->each || int32_t(m->iface) == rt->window) {
    // These are plain values, and the one that the page has now is all it will see.
    (void)info.This()->DefineOwnProperty(cx, key, info[0], m->enumerable ? v8::None : v8::DontEnum);
    return;
  }
  load_late(w, uint32_t(m->constant));
  if (auto it = w->unplaced.find(m->at); it != w->unplaced.end()) {
    Local<Value> set, args[] = {info[0]};
    if (it->second.Get(iso)->Get(cx, literal(iso, "set")).ToLocal(&set) && set->IsFunction()) (void)set.As<v8::Function>()->Call(cx, info.This(), 1, args);
    return;
  }
  const Method *outer = std::exchange(rt->late_now, m);
  (void)info.This()->Set(cx, key, info[0]);
  rt->late_now = outer;
}

// ---- indexed and named properties

// These run in the context of the script that reads, which can be another page's.
template <class T>
World *world_of(const v8::PropertyCallbackInfo<T> &info) {
  World *w = world_of(info.GetIsolate()->GetCurrentContext());
  if (!w || !w->rt->shares) return w;
  Local<v8::Context> cx;
  if (is_wrapper(info.Holder()) || !info.Holder()->GetCreationContext(w->rt->iso).ToLocal(&cx)) return owner_of(w, info.Holder());
  // The names of a window are no wrapper, but belong to its page.
  World *o = world_of(cx);
  return o && o->group == w->group ? w : o;
}
Method *trap_of(World *w, Local<Value> data, uint32_t kind) {
  return w ? w->rt->interfaces[data.As<v8::Uint32>()->Value()].traps[kind] : nullptr;
}
template <class T>
bool ask(World *w, const Method &m, const v8::PropertyCallbackInfo<T> &info, const nt_v8_arg *args, size_t argc, const Text &text) {
  v8::ReturnValue<T> slot = info.GetReturnValue();
  static_assert(sizeof slot == sizeof(v8::ReturnValue<Value>));
  return call_host(w, &m, m.op, info.Holder(), reinterpret_cast<v8::ReturnValue<Value> *>(&slot), {}, 0, args, argc, text);
}
// The name at `i` in the computed style of an element on the page. It is the same for all of them up to the custom
// properties, which come last.
bool computed_name(nt_v8_rt *rt, uint32_t i, Local<v8::Object> self, v8::ReturnValue<Value> rv) {
  if (i >= rt->computed_names.size() || rt->computed_names[i].IsEmpty()) return false;
  const nt_v8_tree_node *n = lent_node(rt->loan, self->GetInternalField(kHeld).As<Value>().As<v8::Object>());
  if (!n || !(n->flags & kConnected)) return false;
  rv.SetNonEmpty(rt->computed_names[i]);
  return true;
}
// Keeps what the host answered for that. The same string each time also lets StyleNames know it.
void keep_computed_name(nt_v8_rt *rt, uint32_t i, v8::ReturnValue<Value> rv) {
  constexpr uint32_t kMost = 1024;
  Local<Value> v = rv.Get();
  if (i >= kMost || !v->IsString()) return;
  std::string name = utf8(rt->iso, v.As<v8::String>());
  if (name.empty() || name.starts_with("--")) return;
  if (rt->computed_names.size() <= i) rt->computed_names.resize(i + 1);
  Local<v8::String> s = literal(rt->iso, name);
  rt->computed_names[i].Reset(rt->iso, s);
  rv.Set(s);
}
v8::Intercepted index_get(uint32_t i, const v8::PropertyCallbackInfo<Value> &info) {
  auto *rt = static_cast<nt_v8_rt *>(info.GetIsolate()->GetData(0));
  const Loan &t = rt->loan;
  bool computed = info.Data().As<v8::Uint32>()->Value() == rt->own_iface[kOwnComputed - 1] && is_own(info.Holder(), kOwnComputed);
  if (computed) {
    if (computed_name(rt, i, info.Holder(), info.GetReturnValue())) return v8::Intercepted::kYes;
  } else if (Local<Value> only = own_only(info.Holder()); !only.IsEmpty()) {
    if (i || only->IsNull()) return v8::Intercepted::kNo;
    info.GetReturnValue().Set(only);
    return v8::Intercepted::kYes;
  } else if (has_list(t, info.Holder())) {
    if (i >= t.list_count) return v8::Intercepted::kNo;
    if (answer_node(*t.owner, t.list[size_t(i) * t.step], info)) return v8::Intercepted::kYes;
  }
  World *w = world_of(info);
  Method *m = trap_of(w, info.Data(), NT_V8_INDEX);
  if (!m) return v8::Intercepted::kNo;
  Borrowed borrowed(w->rt);
  Text text;
  nt_v8_arg a{NT_V8_NUMBER, 0, 0, 0, double(i), 0};
  if (!ask(w, *m, info, &a, 1, text)) return v8::Intercepted::kNo;
  if (computed) keep_computed_name(rt, i, info.GetReturnValue());
  return v8::Intercepted::kYes;
}
v8::Intercepted index_put(uint32_t i, Local<Value> v, const v8::PropertyCallbackInfo<v8::Boolean> &info) {
  Local<v8::Context> cx = info.GetIsolate()->GetCurrentContext();
  World *w = world_of(info);
  Method *m = trap_of(w, info.Data(), NT_V8_INDEX_SET);
  if (!m) return v8::Intercepted::kNo;
  Borrowed borrowed(w->rt);
  Text text;
  nt_v8_arg a[2] = {{NT_V8_NUMBER, 0, 0, 0, double(i), 0}, {}};
  if (!convert(*m, cx, 0, m->args.empty() ? 'o' : m->args.back(), v, text, a[1])) return v8::Intercepted::kYes;
  ask(w, *m, info, a, 2, text);
  info.GetReturnValue().Set(true);
  return v8::Intercepted::kYes;
}
// `[...list]` and `Array.from(list)`, for which V8 asks as long as nobody changed how lists iterate.
void index_list(const v8::PropertyCallbackInfo<Value> &info) {
  v8::Isolate *iso = info.GetIsolate();
  Local<v8::Context> cx = iso->GetCurrentContext();
  Local<v8::Object> self = info.Holder();
  auto *rt = static_cast<nt_v8_rt *>(iso->GetData(0));
  if (Local<Value> only = own_only(self); !only.IsEmpty()) return info.GetReturnValue().Set(v8::Array::New(iso, &only, !only->IsNull()));
  std::vector<Local<Value>> all;
  // The first call of the host lends the list. Another follows for each node that has no wrapper yet.
  for (uint32_t i = 0;; i++) {
    const Loan &t = rt->loan;
    Local<Value> v;
    if (has_list(t, self)) {
      if (i >= t.list_count) break;
      uint32_t id = t.list[size_t(i) * t.step];
      const auto &nodes = t.owner->nodes;
      if (id && id < nodes.size() && nodes[id]) v = reinterpret_cast<const v8::Global<v8::Object> &>(nodes[id]).Get(iso);
      if (all.empty()) all.reserve(t.list_count);
    }
    if (v.IsEmpty() && !self->Get(cx, i).ToLocal(&v)) return;
    if (v->IsUndefined()) break;
    all.push_back(v);
  }
  info.GetReturnValue().Set(v8::Array::New(iso, all.data(), all.size()));
}
v8::Intercepted name_get(Local<v8::Name> name, const v8::PropertyCallbackInfo<Value> &info) {
  auto *rt = static_cast<nt_v8_rt *>(info.GetIsolate()->GetData(0));
  if (is_style(rt, info.Data().As<v8::Uint32>()->Value()) && style_read(rt, NT_V8_STYLE_READ, info.Holder(), name.As<v8::String>(), info.GetReturnValue())) return v8::Intercepted::kYes;
  World *w = world_of(info);
  Method *m = trap_of(w, info.Data(), NT_V8_NAMED);
  if (!m) return v8::Intercepted::kNo;
  Borrowed borrowed(w->rt);
  Text text;
  nt_v8_arg a{};
  if (!text.add(w->rt->iso, name.As<v8::String>(), a)) return v8::Intercepted::kYes;
  return ask(w, *m, info, &a, 1, text) ? v8::Intercepted::kYes : v8::Intercepted::kNo;
}
v8::Intercepted name_set(Local<v8::Name> name, Local<Value> v, const v8::PropertyCallbackInfo<v8::Boolean> &info) {
  auto *rt = static_cast<nt_v8_rt *>(info.GetIsolate()->GetData(0));
  if (info.Data().As<v8::Uint32>()->Value() == rt->own_iface[kOwnStyle - 1] && style_set(rt, NT_V8_STYLE_PUT, info.Holder(), name.As<v8::String>(), v)) {
    info.GetReturnValue().Set(true);
    return v8::Intercepted::kYes;
  }
  Local<v8::Context> cx = info.GetIsolate()->GetCurrentContext();
  World *w = world_of(info);
  Method *m = trap_of(w, info.Data(), NT_V8_NAMED_SET);
  if (!m) return v8::Intercepted::kNo;
  Asked asked(w);
  Borrowed borrowed(w->rt);
  Text text;
  nt_v8_arg a[2] = {};
  if (!text.add(w->rt->iso, name.As<v8::String>(), a[0])) return v8::Intercepted::kYes;
  if (!convert(*m, cx, 0, m->args.empty() ? 'o' : m->args.back(), v, text, a[1])) return v8::Intercepted::kYes;
  if (!ask(w, *m, info, a, 2, text)) return v8::Intercepted::kNo;
  // The slot must hold a boolean, whatever the host answered.
  info.GetReturnValue().Set(true);
  return v8::Intercepted::kYes;
}
v8::Intercepted name_delete(Local<v8::Name> name, const v8::PropertyCallbackInfo<v8::Boolean> &info) {
  World *w = world_of(info);
  Method *m = trap_of(w, info.Data(), NT_V8_NAMED_DELETE);
  if (!m) return v8::Intercepted::kNo;
  Borrowed borrowed(w->rt);
  Text text;
  nt_v8_arg a{};
  if (!text.add(w->rt->iso, name.As<v8::String>(), a)) return v8::Intercepted::kYes;
  if (!ask(w, *m, info, &a, 1, text)) return v8::Intercepted::kNo;
  info.GetReturnValue().Set(true);
  return v8::Intercepted::kYes;
}
// Of an object with names but no indexes, such as a Storage: 5 is a name like any other.
template <class T>
Local<v8::Name> digits(const v8::PropertyCallbackInfo<T> &info, uint32_t i) {
  v8::Isolate *iso = info.GetIsolate();
  return v8::Integer::NewFromUnsigned(iso, i)->ToString(iso->GetCurrentContext()).ToLocalChecked();
}
v8::Intercepted digits_get(uint32_t i, const v8::PropertyCallbackInfo<Value> &info) { return name_get(digits(info, i), info); }
v8::Intercepted digits_set(uint32_t i, Local<Value> v, const v8::PropertyCallbackInfo<v8::Boolean> &info) { return name_set(digits(info, i), v, info); }
v8::Intercepted digits_delete(uint32_t i, const v8::PropertyCallbackInfo<v8::Boolean> &info) { return name_delete(digits(info, i), info); }
void name_list(const v8::PropertyCallbackInfo<v8::Array> &info) {
  World *w = world_of(info);
  Method *m = trap_of(w, info.Data(), NT_V8_NAMED_KEYS);
  if (!m) return;
  Borrowed borrowed(w->rt);
  Text text;
  v8::ReturnValue<v8::Array> rv = info.GetReturnValue();
  if (!ask(w, *m, info, nullptr, 0, text) || !rv.Get()->IsArray()) rv.Set(v8::Array::New(w->rt->iso));
}

// ---- names and frames of a window

// What `window.preview` finds sits on an object between Window.prototype and EventTarget.prototype.
v8::Intercepted window_name_describe(Local<v8::Name> name, const v8::PropertyCallbackInfo<Value> &info) {
  v8::Isolate *iso = info.GetIsolate();
  if (name_get(name, info) == v8::Intercepted::kNo) return v8::Intercepted::kNo;
  Local<v8::Object> d = v8::Object::New(iso);
  Local<v8::Context> cx = iso->GetCurrentContext();
  (void)d->Set(cx, literal(iso, "value"), info.GetReturnValue().Get());
  (void)d->Set(cx, literal(iso, "writable"), v8::True(iso));
  (void)d->Set(cx, literal(iso, "enumerable"), v8::False(iso));
  (void)d->Set(cx, literal(iso, "configurable"), v8::True(iso));
  info.GetReturnValue().Set(d);
  return v8::Intercepted::kYes;
}
// Says no to a script, which only strict code and `Object.defineProperty` hear about.
v8::Intercepted refuse_change(const v8::PropertyCallbackInfo<v8::Boolean> &info, const std::string &what) {
  info.GetReturnValue().Set(false);
  if (info.ShouldThrowOnError()) type_error(info.GetIsolate(), what);
  return v8::Intercepted::kYes;
}
v8::Intercepted refuse_name(const v8::PropertyCallbackInfo<v8::Boolean> &info, bool deletes, const std::string &which) {
  return refuse_change(info, std::string("Failed to ") + (deletes ? "delete " : "set ") + which + (deletes ? " from" : " on") + " 'WindowProperties': Named property " +
                                 (deletes ? "deleter" : "setter") + " is not supported.");
}
std::string shown_name(v8::Isolate *iso, Local<v8::Name> name) { return "a named property '" + utf8(iso, name.As<v8::String>()) + "'"; }
v8::Intercepted window_name_set(Local<v8::Name> name, Local<Value>, const v8::PropertyCallbackInfo<v8::Boolean> &info) { return refuse_name(info, false, shown_name(info.GetIsolate(), name)); }
v8::Intercepted window_name_define(Local<v8::Name> name, const v8::PropertyDescriptor &, const v8::PropertyCallbackInfo<v8::Boolean> &info) {
  return refuse_name(info, false, shown_name(info.GetIsolate(), name));
}
v8::Intercepted window_name_delete(Local<v8::Name> name, const v8::PropertyCallbackInfo<v8::Boolean> &info) { return refuse_name(info, true, shown_name(info.GetIsolate(), name)); }
// Names that look like numbers, once no frame has that number.
Local<v8::Name> digits(v8::Isolate *iso, uint32_t i) { return literal(iso, std::to_string(i)); }
std::string shown_number(uint32_t i) { return "an indexed property [" + std::to_string(i) + "]"; }
v8::Intercepted window_number_get(uint32_t i, const v8::PropertyCallbackInfo<Value> &info) { return name_get(digits(info.GetIsolate(), i), info); }
v8::Intercepted window_number_describe(uint32_t i, const v8::PropertyCallbackInfo<Value> &info) { return window_name_describe(digits(info.GetIsolate(), i), info); }
v8::Intercepted window_number_set(uint32_t i, Local<Value>, const v8::PropertyCallbackInfo<v8::Boolean> &info) { return refuse_name(info, false, shown_number(i)); }
v8::Intercepted window_number_delete(uint32_t i, const v8::PropertyCallbackInfo<v8::Boolean> &info) { return refuse_name(info, true, shown_number(i)); }
v8::Intercepted window_number_define(uint32_t i, const v8::PropertyDescriptor &, const v8::PropertyCallbackInfo<v8::Boolean> &info) { return refuse_name(info, false, shown_number(i)); }
// How many frames a window has.
uint32_t frames_in(World *w) {
  if (!w) return 0;
  nt_v8_rt *rt = w->rt;
  for (const Method *m : rt->interfaces[size_t(rt->window)].members) {
    if (m->name != "length" || m->kind != NT_V8_GETTER) continue;
    double n = 0;
    Frame f{nullptr, w, nullptr};
    f.outer = rt->frame;
    f.number = &n;
    nt_v8_call call{rt, rt->user, w->group->page, w->id, m->op, {}};
    rt->frame = &f;
    rt->host(&call, nullptr, 0, reinterpret_cast<const uint8_t *>(""), 0);
    rt->frame = f.outer;
    return uint32_t(n);
  }
  return 0;
}
v8::Intercepted frame_query(uint32_t i, const v8::PropertyCallbackInfo<v8::Integer> &info) {
  if (i >= frames_in(world_of(info))) return v8::Intercepted::kNo;
  info.GetReturnValue().Set(int32_t(v8::ReadOnly));
  return v8::Intercepted::kYes;
}
v8::Intercepted frame_set(uint32_t i, Local<Value>, const v8::PropertyCallbackInfo<v8::Boolean> &info) {
  // As in Chromium, `Reflect.set` says that it worked.
  if (info.ShouldThrowOnError()) type_error(info.GetIsolate(), "Failed to set an indexed property [" + std::to_string(i) + "] on 'Window': Indexed property setter is not supported.");
  return v8::Intercepted::kYes;
}
v8::Intercepted frame_define(uint32_t i, const v8::PropertyDescriptor &, const v8::PropertyCallbackInfo<v8::Boolean> &info) {
  return refuse_change(info, "Failed to set an indexed property [" + std::to_string(i) + "] on 'Window': Indexed property setter is not supported.");
}
v8::Intercepted frame_delete(uint32_t i, const v8::PropertyCallbackInfo<v8::Boolean> &info) {
  if (i < frames_in(world_of(info)))
    return refuse_change(info, "Failed to delete an indexed property [" + std::to_string(i) + "] from 'Window': Indexed property deleter is not supported.");
  info.GetReturnValue().Set(true);
  return v8::Intercepted::kYes;
}
void frame_list(const v8::PropertyCallbackInfo<v8::Array> &info) {
  v8::Isolate *iso = info.GetIsolate();
  uint32_t n = frames_in(world_of(info));
  Local<v8::Array> all = v8::Array::New(iso, int(n));
  for (uint32_t i = 0; i < n; i++) (void)all->Set(iso->GetCurrentContext(), i, v8::Integer::NewFromUnsigned(iso, i));
  info.GetReturnValue().Set(all);
}

// ---- windows of other origins

// V8 asks when the pages have different origins. A driver's world may do what the page there may.
bool may_reach(Local<v8::Context> cx, Local<v8::Object> window, Local<Value>) {
  World *w = world_of(cx);
  Local<v8::Context> to;
  if (!w || !window->GetCreationContext(w->rt->iso).ToLocal(&to)) return false;
  // V8 compares these itself for a window, but not for its `location`.
  if (cx->GetSecurityToken() == to->GetSecurityToken()) return true;
  if (w->main) return false;
  for (auto &o : w->rt->worlds)
    if (o && o->main && o->group == w->group) return o->context.Get(w->rt->iso)->GetSecurityToken() == to->GetSecurityToken();
  return false;
}
// Asks the host for the object that answers for a window of another origin, or, without a group, to
// throw what Chromium throws at strangers. Empty with an exception pending.
Local<v8::Object> ask_for_window(v8::Isolate *iso, uint32_t group, bool location) {
  Local<v8::Context> cx = iso->GetCurrentContext();
  World *w = world_of(cx);
  if (!w) return type_error(iso, "no access"), Local<v8::Object>();
  Local<v8::Function> f;
  if (!w->stand_in.IsEmpty()) {
    f = w->stand_in.Get(iso);
  } else {
    Local<Value> parts[] = {v8::Integer::NewFromUnsigned(iso, NT_V8_STAND_IN), v8::Integer::New(iso, 0)};
    if (!v8::Function::New(cx, function_called, v8::Array::New(iso, parts, 2)).ToLocal(&f)) return {};
    w->stand_in.Reset(iso, f);
  }
  Local<Value> which[] = {v8::Integer::NewFromUnsigned(iso, group), v8::Boolean::New(iso, location)}, r;
  if (!f->Call(cx, v8::Undefined(iso), group == UINT32_MAX ? 0 : 2, which).ToLocal(&r)) return {};
  if (!r->IsObject()) return type_error(iso, "The page of this window is gone"), Local<v8::Object>();
  return r.As<v8::Object>();
}
void refuse_access(Local<v8::Object>, v8::AccessType, Local<Value>) { (void)ask_for_window(v8::Isolate::GetCurrent(), UINT32_MAX); }
bool is_location(nt_v8_rt *rt, Local<v8::Object> o) {
  const Identity *who = is_wrapper(o) ? identity(rt->iso, o) : nullptr;
  return who && !who->is_node && int32_t(who->iface) == rt->location;
}
template <class T>
Local<v8::Object> stand_in(const v8::PropertyCallbackInfo<T> &info) {
  auto *rt = static_cast<nt_v8_rt *>(info.GetIsolate()->GetData(0));
  Local<v8::Context> cx;
  World *to = info.Holder()->GetCreationContext(info.GetIsolate()).ToLocal(&cx) ? world_of(cx) : nullptr;
  // Of a page that is gone the host knows no group.
  return ask_for_window(info.GetIsolate(), to ? to->group->id : UINT32_MAX - 1, is_location(rt, info.Holder()));
}
Local<v8::Name> name_of(v8::Isolate *, Local<v8::Name> name) { return name; }
Local<v8::Name> name_of(v8::Isolate *iso, uint32_t i) { return literal(iso, std::to_string(i)); }

template <class K>
v8::Intercepted foreign_get(K key, const v8::PropertyCallbackInfo<Value> &info) {
  v8::Isolate *iso = info.GetIsolate();
  Local<v8::Object> o = stand_in(info);
  Local<Value> v;
  if (!o.IsEmpty() && o->Get(iso->GetCurrentContext(), name_of(iso, key)).ToLocal(&v)) info.GetReturnValue().Set(v);
  return v8::Intercepted::kYes;
}
template <class K>
v8::Intercepted foreign_set(K key, Local<Value> v, const v8::PropertyCallbackInfo<v8::Boolean> &info) {
  v8::Isolate *iso = info.GetIsolate();
  Local<v8::Object> o = stand_in(info);
  if (!o.IsEmpty() && o->Set(iso->GetCurrentContext(), name_of(iso, key), v).FromMaybe(false)) info.GetReturnValue().Set(true);
  return v8::Intercepted::kYes;
}
// `in` throws for what strangers don't see. The rest can't be listed.
template <class K>
v8::Intercepted foreign_query(K key, const v8::PropertyCallbackInfo<v8::Integer> &info) {
  v8::Isolate *iso = info.GetIsolate();
  Local<v8::Object> o = stand_in(info);
  if (!o.IsEmpty() && o->Has(iso->GetCurrentContext(), name_of(iso, key)).IsJust()) info.GetReturnValue().Set(int32_t(std::is_same_v<K, uint32_t> ? v8::ReadOnly : v8::ReadOnly | v8::DontEnum));
  return v8::Intercepted::kYes;
}
template <class K>
v8::Intercepted foreign_describe(K key, const v8::PropertyCallbackInfo<Value> &info) {
  v8::Isolate *iso = info.GetIsolate();
  Local<v8::Object> o = stand_in(info);
  Local<Value> d;
  if (!o.IsEmpty() && o->GetOwnPropertyDescriptor(iso->GetCurrentContext(), name_of(iso, key)).ToLocal(&d)) info.GetReturnValue().Set(d);
  return v8::Intercepted::kYes;
}
void foreign_list(const v8::PropertyCallbackInfo<v8::Array> &info) {
  Local<v8::Object> o = stand_in(info);
  Local<v8::Context> cx = info.GetIsolate()->GetCurrentContext();
  Local<v8::Array> all;
  if (o.IsEmpty() || !o->GetPropertyNames(cx, v8::KeyCollectionMode::kOwnOnly, v8::ALL_PROPERTIES, v8::IndexFilter::kIncludeIndices).ToLocal(&all)) return;
  // V8 asks for the frames on their own.
  std::vector<Local<Value>> names;
  for (uint32_t i = 0; i < all->Length(); i++)
    if (Local<Value> name; all->Get(cx, i).ToLocal(&name) && name->IsName()) names.push_back(name);
  info.GetReturnValue().Set(v8::Array::New(info.GetIsolate(), names.data(), names.size()));
}
void foreign_frames(const v8::PropertyCallbackInfo<v8::Array> &info) {
  v8::Isolate *iso = info.GetIsolate();
  Local<v8::Context> cx = iso->GetCurrentContext();
  Local<v8::Object> o = stand_in(info);
  Local<Value> n;
  if (o.IsEmpty() || is_location(static_cast<nt_v8_rt *>(iso->GetData(0)), info.Holder()) || !o->Get(cx, literal(iso, "length")).ToLocal(&n) || !n->IsUint32()) return;
  Local<v8::Array> all = v8::Array::New(iso);
  for (uint32_t i = 0; i < n.As<v8::Uint32>()->Value(); i++) (void)all->Set(cx, i, v8::Integer::NewFromUnsigned(iso, i));
  info.GetReturnValue().Set(all);
}

// What a list says about its own properties: an index that has an item, or a name, can't be written,
// defined or deleted, and names are not enumerable. For interfaces without setters of their own.
template <class T>
void refuse(const Method &m, const v8::PropertyCallbackInfo<T> &info, const std::string &what, const std::string &why) {
  if (info.ShouldThrowOnError()) type_error(info.GetIsolate(), "Failed to " + what + " '" + m.rt->interfaces[m.iface].name + "': " + why);
}
template <class T>
uint32_t list_length(World *w, const v8::PropertyCallbackInfo<T> &info) {
  if (Local<Value> only = own_only(info.Holder()); !only.IsEmpty()) return !only->IsNull();
  Method *length = nullptr;
  for (int32_t i = info.Data().template As<v8::Int32>()->Value(); i >= 0 && !length; i = w->rt->interfaces[size_t(i)].parent)
    for (Method *m : w->rt->interfaces[size_t(i)].members)
      if (m->kind == NT_V8_GETTER && m->name == "length") length = m;
  if (!length) return 0;
  Text text;
  double n = 0;
  if (!ask(w, *length, info, nullptr, 0, text)) return 0;
  v8::ReturnValue<T> rv = info.GetReturnValue();
  Local<Value> v = rv.Get();
  if (v->IsNumber()) n = v.As<v8::Number>()->Value();
  return n > 0 ? uint32_t(std::min(n, 4294967295.0)) : 0;
}
v8::Intercepted index_query(uint32_t i, const v8::PropertyCallbackInfo<v8::Integer> &info) {
  World *w = world_of(info);
  if (!w || i >= list_length(w, info)) return v8::Intercepted::kNo;
  info.GetReturnValue().Set(int32_t(v8::ReadOnly));
  return v8::Intercepted::kYes;
}
v8::Intercepted index_set(uint32_t, Local<Value>, const v8::PropertyCallbackInfo<v8::Boolean> &info) {
  World *w = world_of(info);
  Method *m = trap_of(w, info.Data(), NT_V8_INDEX);
  if (!m) return v8::Intercepted::kNo;
  refuse(*m, info, "set an indexed property on", "Indexed property setter is not supported.");
  return v8::Intercepted::kYes;
}
v8::Intercepted index_define(uint32_t, const v8::PropertyDescriptor &, const v8::PropertyCallbackInfo<v8::Boolean> &info) {
  return index_set(0, {}, info);
}
v8::Intercepted index_delete(uint32_t i, const v8::PropertyCallbackInfo<v8::Boolean> &info) {
  World *w = world_of(info);
  Method *m = trap_of(w, info.Data(), NT_V8_INDEX);
  if (!m) return v8::Intercepted::kNo;
  bool has = i < list_length(w, info);
  if (has) refuse(*m, info, "delete an indexed property from", "Index property deleter is not supported.");
  info.GetReturnValue().Set(!has);
  return v8::Intercepted::kYes;
}
// The indexes are own properties, so `for...in` and `Object.keys` of a list have them.
void index_keys(const v8::PropertyCallbackInfo<v8::Array> &info) {
  v8::Isolate *iso = info.GetIsolate();
  World *w = world_of(info);
  uint32_t n = w ? list_length(w, info) : 0;
  std::vector<Local<Value>> all;
  for (uint32_t i = 0; i < n; i++) all.push_back(v8::Integer::NewFromUnsigned(iso, i));
  info.GetReturnValue().Set(v8::Array::New(iso, all.data(), all.size()));
}
template <class T>
bool has_name(Local<v8::Name> name, Method *m, World *w, const v8::PropertyCallbackInfo<T> &info) {
  if (!m) return false;
  Borrowed borrowed(w->rt);
  Text text;
  nt_v8_arg a{};
  if (!text.add(w->rt->iso, name.As<v8::String>(), a)) return false;
  return ask(w, *m, info, &a, 1, text);
}
v8::Intercepted name_query(Local<v8::Name> name, const v8::PropertyCallbackInfo<v8::Integer> &info) {
  World *w = world_of(info);
  if (!has_name(name, trap_of(w, info.Data(), NT_V8_NAMED), w, info)) return v8::Intercepted::kNo;
  info.GetReturnValue().Set(int32_t(v8::ReadOnly | v8::DontEnum));
  return v8::Intercepted::kYes;
}
// Of names that scripts can set and delete, such as the items of a Storage.
v8::Intercepted item_query(Local<v8::Name> name, const v8::PropertyCallbackInfo<v8::Integer> &info) {
  World *w = world_of(info);
  if (!has_name(name, trap_of(w, info.Data(), NT_V8_NAMED), w, info)) return v8::Intercepted::kNo;
  info.GetReturnValue().Set(int32_t(v8::None));
  return v8::Intercepted::kYes;
}
v8::Intercepted digits_query(uint32_t i, const v8::PropertyCallbackInfo<v8::Integer> &info) { return item_query(digits(info, i), info); }
v8::Intercepted name_define(Local<v8::Name> name, const v8::PropertyDescriptor &, const v8::PropertyCallbackInfo<v8::Boolean> &info) {
  World *w = world_of(info);
  Method *m = trap_of(w, info.Data(), NT_V8_NAMED);
  if (!has_name(name, m, w, info)) return v8::Intercepted::kNo;
  refuse(*m, info, "set a named property on", "Named property setter is not supported.");
  info.GetReturnValue().Set(false);
  return v8::Intercepted::kYes;
}
v8::Intercepted name_keep(Local<v8::Name> name, const v8::PropertyCallbackInfo<v8::Boolean> &info) {
  World *w = world_of(info);
  Method *m = trap_of(w, info.Data(), NT_V8_NAMED);
  if (!has_name(name, m, w, info)) return v8::Intercepted::kNo;
  refuse(*m, info, "delete a named property from", "Named property deleter is not supported.");
  info.GetReturnValue().Set(false);
  return v8::Intercepted::kYes;
}
// The names of an interface with LegacyOverrideBuiltIns, which hide its own members.
v8::Intercepted name_set_over(Local<v8::Name> name, Local<Value>, const v8::PropertyCallbackInfo<v8::Boolean> &info) {
  // `form.action = x` sets the attribute also when a control is called `action`.
  Local<v8::Context> cx = info.GetIsolate()->GetCurrentContext();
  if (info.Holder()->GetRealNamedPropertyAttributesInPrototypeChain(cx, name).IsJust()) return v8::Intercepted::kNo;
  return name_define(name, {}, info);
}

// ---- failures

// Reads the first place in the text of a stack, "    at name (url:line:column)" or without a name. V8 has
// a function for this, but only if it notes the lines of every stack, also of errors that nobody looks
// at. For that it parses the functions around them again, which was 12% of the time a React app loads.
void place_of(const std::string &stack, Failure &f) {
  size_t from = stack.find("\n    at ");
  if (from == std::string::npos) return;
  from += 8;
  size_t end = std::min(stack.find('\n', from), stack.size());
  if (stack[end - 1] == ')') {
    end--;
    // In code of eval(), the place where that was called comes first.
    size_t name = stack.find(" (", from), last = stack.rfind(", ", end);
    if (name != std::string::npos && name < end) from = name + 2;
    if (stack.compare(from, 8, "eval at ") == 0 && last != std::string::npos && last > from) from = last + 2;
  }
  uint32_t numbers[2];
  for (uint32_t &n : numbers) {
    size_t colon = stack.rfind(':', end - 1);
    if (colon == std::string::npos || colon < from || colon + 1 == end) return;
    char *rest;
    n = uint32_t(strtoul(stack.c_str() + colon + 1, &rest, 10));
    if (rest != stack.c_str() + end) return;
    end = colon;
  }
  f.column = numbers[0];
  f.line = numbers[1];
  f.url = stack.substr(from, end - from);
  if (f.url == "<anonymous>") f.url.clear();
}

void describe_failure(nt_v8_rt *rt, Local<v8::Context> cx, Local<Value> thrown, Local<v8::Message> m, Failure &f) {
  v8::Isolate *iso = rt->iso;
  v8::TryCatch quiet(iso);
  f = Failure();
  f.value.Reset(iso, thrown);
  if (!m.IsEmpty()) {
    f.script = uint32_t(std::max(m->GetScriptOrigin().ScriptId(), 0));
    f.message = utf8(iso, m->Get());
    if (f.message.rfind("Uncaught ", 0) == 0) f.message.erase(0, 9);
    f.line = uint32_t(m->GetLineNumber(cx).FromMaybe(0));
    f.column = uint32_t(m->GetStartColumn(cx).FromMaybe(-1) + 1);
    Local<Value> url = m->GetScriptResourceName();
    if (!url.IsEmpty() && url->IsString()) f.url = utf8(iso, url.As<v8::String>());
  }
  rt->thrown_at.Reset();
  if (!m.IsEmpty() && !thrown->IsNativeError()) rt->thrown_at.Reset(iso, m->GetStackTrace());
  // What isn't an error is reported as `String()` writes it. That runs code of the page only if it has a `toString` of
  // its own, and then V8's own words stay.
  if (f.message.rfind("#<", 0) == 0 && thrown->IsObject() && !thrown->IsProxy()) {
    Local<Value> own, usual;
    Local<v8::String> text;
    if (thrown.As<v8::Object>()->Get(cx, literal(iso, "toString")).ToLocal(&own) && v8::Object::New(iso)->Get(cx, literal(iso, "toString")).ToLocal(&usual) &&
        own->StrictEquals(usual) && thrown.As<v8::Object>()->ObjectProtoToString(cx).ToLocal(&text))
      f.message = utf8(iso, text);
  }
  World *w = world_of(cx);
  bool ours;
  if (w && !w->dom_exception.IsEmpty() && thrown->IsObject() && thrown->InstanceOf(cx, w->dom_exception.Get(iso)).To(&ours) && ours) {
    // V8 describes errors without running getters, and those of a DOMException are getters.
    Local<Value> part[2];
    if (thrown.As<v8::Object>()->Get(cx, literal(iso, "name")).ToLocal(&part[0]) && part[0]->IsString() &&
        thrown.As<v8::Object>()->Get(cx, literal(iso, "message")).ToLocal(&part[1]) && part[1]->IsString())
      f.message = utf8(iso, part[0].As<v8::String>()) + ": " + utf8(iso, part[1].As<v8::String>());
  }
  Local<Value> stack;
  if (v8::TryCatch::StackTrace(cx, thrown).ToLocal(&stack) && stack->IsString()) f.stack = utf8(iso, stack.As<v8::String>());
  // An error object counts as thrown where it was made, as in Chromium.
  if (!m.IsEmpty() && thrown->IsNativeError() && f.message.rfind("SyntaxError", 0) != 0) place_of(f.stack, f);
}
void fail_with(nt_v8_rt *rt, const char *text) {
  rt->failure = Failure();
  rt->failure.message = text;
}
// Records what `tc` caught. Returns 0, so that a caller can write `return caught(..)`.
nt_v8_val caught(nt_v8_rt *rt, Local<v8::Context> cx, v8::TryCatch &tc) {
  if (tc.HasTerminated()) {
    fail_with(rt, "execution was terminated");
    // The outermost script has unwound, so later ones may run.
    if (!rt->frame) nt_go_on(rt);
  } else if (tc.HasCaught()) {
    describe_failure(rt, cx, tc.Exception(), tc.Message(), rt->failure);
  } else {
    fail_with(rt, "the operation failed without an exception");
  }
  return 0;
}
void lend_failure(nt_v8_rt *rt, Failure &f, nt_v8_failure *o) {
  Enter e(rt);
  *o = {f.value.IsEmpty() ? 0 : make(rt, f.value.Get(rt->iso)),
        {f.message.data(), f.message.size()}, {f.url.data(), f.url.size()}, {f.stack.data(), f.stack.size()}, f.line, f.column, f.script, 0};
  f.value.Reset();
}

// A script can fail without a pause, and nobody takes its reports before it ends. Those beyond this are lost.
constexpr size_t kReports = 100000, kImports = 100000;

// Without a TryCatch around it, only a microtask can end here.
void uncaught_error(Local<v8::Message> m, Local<Value> thrown) {
  v8::Isolate *iso = v8::Isolate::GetCurrent();
  auto *rt = static_cast<nt_v8_rt *>(iso->GetData(0));
  Local<v8::Context> cx = iso->GetCurrentContext();
  World *w = cx.IsEmpty() ? nullptr : world_of(cx);
  if (!w || w->group->reports.size() >= kReports) return;
  Report r;
  r.world = w->id;
  describe_failure(rt, cx, thrown, m, r.failure);
  w->group->reports.push_back(std::move(r));
}
void rejected(v8::PromiseRejectMessage m) {
  v8::PromiseRejectEvent e = m.GetEvent();
  if (e != v8::kPromiseRejectWithNoHandler && e != v8::kPromiseHandlerAddedAfterReject) return;
  v8::Isolate *iso = v8::Isolate::GetCurrent();
  v8::HandleScope hs(iso);
  Local<v8::Promise> p = m.GetPromise();
  Local<v8::Context> cx;
  if (!p->GetCreationContext(iso).ToLocal(&cx)) return;
  World *w = world_of(cx);
  if (!w) return;
  Report r;
  r.world = w->id;
  r.promise.Reset(iso, p);
  if (e == v8::kPromiseHandlerAddedAfterReject) {
    // Still in the queue: it never went unhandled.
    std::deque<Report> &all = w->group->reports;
    for (auto i = all.rbegin(); i != all.rend(); ++i)
      if (i->kind == 1 && i->promise == p) { all.erase(std::next(i).base()); return; }
    r.kind = 2;
    r.failure.value.Reset(iso, p->Result());
  } else {
    r.kind = 1;
    Local<Value> reason = m.GetValue();
    r.failure.value.Reset(iso, reason.IsEmpty() ? Local<Value>(v8::Undefined(iso)) : reason);
    // Only errors know where they are from, and by the time of the report the script has ended.
    if (reason.IsEmpty() || !reason->IsNativeError()) {
      Local<v8::StackTrace> at = v8::StackTrace::CurrentStackTrace(iso, 1);
      if (!at.IsEmpty() && at->GetFrameCount()) {
        Local<v8::StackFrame> f = at->GetFrame(iso, 0);
        if (!f->GetScriptName().IsEmpty()) r.failure.url = utf8(iso, f->GetScriptName());
        r.failure.line = uint32_t(f->GetLineNumber());
        r.failure.column = uint32_t(f->GetColumn());
      }
    }
  }
  if (w->group->reports.size() < kReports) w->group->reports.push_back(std::move(r));
}

// ---- modules

Module *module_info(nt_v8_rt *rt, Local<v8::Module> m) {
  auto range = rt->modules.equal_range(m->GetIdentityHash());
  for (auto i = range.first; i != range.second; ++i)
    if (i->second.handle == m) return &i->second;
  return nullptr;
}
v8::MaybeLocal<v8::Module> resolve(Local<v8::Context>, size_t index, Local<v8::Module> referrer) {
  v8::Isolate *iso = v8::Isolate::GetCurrent();
  Module *m = module_info(static_cast<nt_v8_rt *>(iso->GetData(0)), referrer);
  if (m && index < m->to.size() && !m->to[index].IsEmpty()) return m->to[index].Get(iso);
  type_error(iso, "A module request was not linked");
  return {};
}
// `import.meta.resolve()`. `data` is the module's base address.
void meta_resolve(const v8::FunctionCallbackInfo<Value> &info) {
  v8::Isolate *iso = info.GetIsolate();
  Local<v8::Context> cx = iso->GetCurrentContext();
  World *w = world_of(cx);
  Local<v8::String> name;
  if (!info[0]->ToString(cx).ToLocal(&name) || !w) return;
  Borrowed borrowed(w->rt);
  Asked asked(w);
  Args args(2);
  Text text;
  if (!put_value(w->rt, info.Data(), text, args.at[0]) || !put_value(w->rt, name, text, args.at[1])) return;
  v8::ReturnValue<Value> rv = info.GetReturnValue();
  call_host(w, nullptr, NT_V8_RESOLVE, info.This(), &rv, {}, 0, args.at, 2, text);
}
void import_meta(Local<v8::Context> cx, Local<v8::Module> module, Local<v8::Object> meta) {
  v8::Isolate *iso = v8::Isolate::GetCurrent();
  Local<v8::String> url;
  Module *m = module_info(static_cast<nt_v8_rt *>(iso->GetData(0)), module);
  if (m && nt_str(iso, m->url.data(), m->url.size()).ToLocal(&url)) {
    (void)meta->CreateDataProperty(cx, literal(iso, "url"), url);
    Local<v8::Function> f;
    if (!m->base.empty() && !nt_str(iso, m->base.data(), m->base.size()).ToLocal(&url)) return;
    if (!v8::Function::New(cx, meta_resolve, url, 1, v8::ConstructorBehavior::kThrow).ToLocal(&f)) return;
    f->SetName(literal(iso, "resolve"));
    (void)meta->CreateDataProperty(cx, literal(iso, "resolve"), f);
  }
}
// `import x from 'y' with {type: 'json'}`. `width` is how many entries V8 lists for each attribute.
Attributes attributes_of(v8::Isolate *iso, Local<v8::FixedArray> all, int width) {
  Attributes a;
  for (int i = 0; i + 1 < all->Length(); i += width) {
    std::string key = utf8(iso, all->Get(i).As<v8::String>());
    if (key == "type") a.type = utf8(iso, all->Get(i + 1).As<v8::String>());
    else if (a.unknown.empty()) a.unknown = key;
  }
  return a;
}
// A module whose only export is the value of a JSON text.
v8::MaybeLocal<v8::Promise> json_module(Local<v8::Context> cx, Local<v8::Module> module) {
  v8::Isolate *iso = v8::Isolate::GetCurrent();
  Module *m = module_info(static_cast<nt_v8_rt *>(iso->GetData(0)), module);
  Local<v8::Promise::Resolver> d;
  if (!m || !module->SetSyntheticModuleExport(iso, literal(iso, "default"), m->json.Get(iso)).FromMaybe(false)) return {};
  if (!v8::Promise::Resolver::New(cx).ToLocal(&d) || !d->Resolve(cx, v8::Undefined(iso)).FromMaybe(false)) return {};
  return d->GetPromise();
}
// What nt_v8_terms gave the script of this world that these are from, behind a zero byte. Text that the script
// compiles has it, too.
std::string terms_in(v8::Isolate *iso, const World *w, Local<v8::Data> options) {
  if (!w || options.IsEmpty() || !options->IsFixedArray()) return "";
  Local<v8::PrimitiveArray> a = options.As<v8::PrimitiveArray>();
  if (a->Length() != 1 || !a->Get(iso, 0)->IsNumber()) return "";
  double place = -a->Get(iso, 0).As<v8::Number>()->Value();
  auto at = std::find_if(w->terms.begin(), w->terms.end(), [&](const auto &t) { return t.first == place; });
  return at == w->terms.end() ? "" : std::string(1, '\0') + at->second;
}
constexpr uint32_t kTermPlaces = 256;
// The place of the terms for the script that is compiled next, see World::terms. 0 for most, which have none.
uint32_t next_terms(World *w) {
  std::string text = std::exchange(w->rt->terms, "");
  if (text.empty()) return 0;
  for (const auto &[place, known] : w->terms)
    if (known == text) return place;
  auto &places = w->rt->term_places;
  // A name for each address that a page writes into its `base` would fill the memory.
  if (places.size() >= kTermPlaces) places.clear();
  std::string kind = text.starts_with('\0') ? text : "nonce" + text.substr(std::min(text.find('\0'), text.size()));
  uint32_t place = places.emplace(std::move(kind), uint32_t(places.size()) + 1).first->second;
  auto is_taken = [&] { return std::any_of(w->terms.begin(), w->terms.end(), [&](const auto &t) { return t.first == place; }); };
  // Two nonces in one page.
  while (is_taken()) place += kTermPlaces;
  w->terms.emplace_back(place, std::move(text));
  return place;
}
// Below zero, as kOwnCode is above it.
Local<v8::Data> options_of(v8::Isolate *iso, uint32_t terms) {
  if (!terms) return {};
  Local<v8::PrimitiveArray> a = v8::PrimitiveArray::New(iso, 1);
  a->Set(iso, 0, v8::Number::New(iso, -double(terms)));
  return a;
}
v8::MaybeLocal<v8::Promise> import_dynamic(Local<v8::Context> cx, Local<v8::Data> options, Local<Value> referrer, Local<v8::String> specifier, Local<v8::FixedArray> attributes) {
  v8::Isolate *iso = v8::Isolate::GetCurrent();
  Local<v8::Promise::Resolver> d;
  if (!v8::Promise::Resolver::New(cx).ToLocal(&d)) return {};
  World *w = world_of(cx);
  if (w && w->group->imports.size() >= kImports)
    (void)d->Reject(cx, v8::Exception::TypeError(literal(iso, "Failed to fetch dynamically imported module: too many requests")));
  else if (w)
    w->group->imports.push_back({w->id, utf8(iso, specifier), (referrer->IsString() ? utf8(iso, referrer.As<v8::String>()) : "") + terms_in(iso, w, options), attributes_of(iso, attributes, 2), v8::Global<v8::Promise::Resolver>(iso, d)});
  else
    (void)d->Reject(cx, v8::Exception::TypeError(literal(iso, "The page of this script is gone")));
  return d->GetPromise();
}
// The end of a module that import() waits for. `data` is the resolver and the module's namespace.
void imported(const v8::FunctionCallbackInfo<Value> &info) {
  Local<v8::Context> cx = info.GetIsolate()->GetCurrentContext();
  Local<Value> d, space;
  if (info.Data().As<v8::Array>()->Get(cx, 0).ToLocal(&d) && info.Data().As<v8::Array>()->Get(cx, 1).ToLocal(&space)) (void)d.As<v8::Promise::Resolver>()->Resolve(cx, space);
}
void import_failed(const v8::FunctionCallbackInfo<Value> &info) {
  (void)info.Data().As<v8::Promise::Resolver>()->Reject(info.GetIsolate()->GetCurrentContext(), info[0]);
}
// Takes the request over. Empty when it is not one.
Local<v8::Promise::Resolver> request_of(nt_v8_rt *rt, nt_v8_val request) {
  Local<Value> v = value(rt, request);
  drop(rt, request);
  return v->IsPromise() ? v.As<v8::Promise::Resolver>() : Local<v8::Promise::Resolver>();
}

// ---- structured clone

v8::MaybeLocal<v8::Function> dom_exception(World *);
// The engine's own scripts carry this, and functions know the script that they come from.
constexpr double kOwnCode = 0x6e74;
v8::ScriptOrigin own_origin(v8::Isolate *iso) {
  Local<v8::PrimitiveArray> mark = v8::PrimitiveArray::New(iso, 1);
  mark->Set(iso, 0, v8::Number::New(iso, kOwnCode));
  return v8::ScriptOrigin(v8::String::Empty(iso), 0, 0, false, -1, {}, false, false, false, mark);
}
bool is_own_code(Local<v8::Function> f) {
  Local<v8::Data> mark = f->GetScriptOrigin().GetHostDefinedOptions();
  if (mark.IsEmpty() || !mark->IsFixedArray()) return false;
  Local<v8::PrimitiveArray> a = mark.As<v8::PrimitiveArray>();
  v8::Isolate *iso = v8::Isolate::GetCurrent();
  return a->Length() == 1 && a->Get(iso, 0)->IsNumber() && a->Get(iso, 0).As<v8::Number>()->Value() == kOwnCode;
}

v8::MaybeLocal<v8::Object> new_error(World *, Local<Value> name, Local<Value> message);
v8::MaybeLocal<v8::Object> error_object(World *, Local<Value> prototype, Local<Value> name, Local<Value> message);
v8::MaybeLocal<v8::Function> quota_error(World *);
// Makes the exception that Chromium throws, with the name of the running operation in front.
Local<Value> dom_error(nt_v8_rt *rt, World *w, const char *name, const std::string &what) {
  v8::Isolate *iso = rt->iso;
  std::string text = rt->frame && rt->frame->method ? failed_to(*rt->frame->method) + what : what;
  Local<v8::String> s;
  if (!nt_str(iso, text.data(), text.size()).ToLocal(&s)) s = v8::String::Empty(iso);
  Local<v8::Object> e;
  if (!new_error(w, literal(iso, name), s).ToLocal(&e)) return {};
  return e;
}
void throw_uncloneable(nt_v8_rt *rt, World *w, const std::string &what) {
  Local<Value> e = dom_error(rt, w, "DataCloneError", what);
  // When there is none, for example without stack left, that exception is already pending.
  if (!e.IsEmpty()) rt->iso->ThrowException(e);
}
constexpr uint32_t kIsRect = UINT32_MAX - 2, kIsClass = UINT32_MAX - 1, kDescribed = UINT32_MAX;
// The world that made an object, whose `clone` knows it.
World *maker_of(v8::Isolate *iso, Local<v8::Object> o) {
  Local<v8::Context> cx;
  return o->GetCreationContext(iso).ToLocal(&cx) ? world_of(cx) : nullptr;
}
// Whether an object is of a class that nt_v8_mark_hosted said can move.
bool can_move(v8::Isolate *iso, Local<v8::Object> o) {
  Local<v8::Context> cx = iso->GetCurrentContext();
  Local<Value> at = o->IsProxy() ? Local<Value>() : o->GetPrototype(), mark;
  for (int depth = 0; depth < 8 && !at.IsEmpty() && at->IsObject() && !at->IsProxy(); depth++, at = at.As<v8::Object>()->GetPrototype())
    if (at.As<v8::Object>()->GetPrivate(cx, constant_key(iso, "hosted")).ToLocal(&mark) && !mark->IsUndefined()) return mark->IsTrue();
  return false;
}
// Calls `clone`, see nt_v8_mark_hosted.
v8::MaybeLocal<Value> call_cloner(World *w, int argc, Local<Value> *args) {
  nt_v8_rt *rt = w->rt;
  Local<v8::Context> cx = rt->iso->GetCurrentContext();
  Local<Value> f;
  for (uint32_t group = 0; w->cloner.IsEmpty() && group < rt->late.size(); group++) {
    const auto &members = rt->late[group];
    if (std::none_of(members.begin(), members.end(), [](const Method *m) { return m->each && m->name == "Blob"; })) continue;
    load_late(w, group);
    Local<Value> name[] = {literal(rt->iso, "clone")};
    if (auto maker = w->makers.find(group); maker != w->makers.end() && maker->second.Get(rt->iso)->Call(cx, v8::Undefined(rt->iso), 1, name).ToLocal(&f) && f->IsFunction())
      w->cloner.Reset(rt->iso, f.As<v8::Function>());
    break;
  }
  if (w->cloner.IsEmpty()) return {};
  return w->cloner.Get(rt->iso)->Call(cx, v8::Undefined(rt->iso), argc, args);
}
std::unique_ptr<nt_v8_packet> describe(nt_v8_rt *rt, World *w, Local<v8::Object> o);
struct PacketWriter final : v8::ValueSerializer::Delegate {
  nt_v8_rt *rt;
  World *w;
  nt_v8_packet *to;
  v8::ValueSerializer *out = nullptr;
  std::vector<Local<v8::Object>> moving = {};  // wrappers, for each of which the reader has another
  const Clonable *kind = nullptr;  // of the object that V8 asked for last, and what stands for it
  Local<Value> state = {};
  PacketWriter(nt_v8_rt *r, World *in, nt_v8_packet *p) : rt(r), w(in), to(p) {}
  void ThrowDataCloneError(Local<v8::String> message) override { throw_uncloneable(rt, w, utf8(rt->iso, message)); }
  void write_text(Local<v8::Data> v) {
    std::string s = utf8(rt->iso, v.As<v8::String>());
    out->WriteUint32(uint32_t(s.size()));
    out->WriteRawBytes(s.data(), s.size());
  }
  // V8 only asks about each object when some class wants it.
  bool HasCustomHostObject(v8::Isolate *) override { return rt->hosted; }
  v8::Maybe<bool> IsHostObject(v8::Isolate *iso, Local<v8::Object> o) override {
    kind = nullptr;
    if (o->InternalFieldCount()) return v8::Just(true);
    if (o->IsProxy()) return v8::Just(false);
    Local<v8::Context> cx = iso->GetCurrentContext();
    Local<v8::Private> mark = constant_key(iso, "hosted");
    World *maker = maker_of(iso, o);
    Local<Value> at = o->GetPrototype();
    for (int depth = 0; depth < 8 && at->IsObject() && !at->IsProxy(); depth++, at = at.As<v8::Object>()->GetPrototype()) {
      if (at.As<v8::Object>()->HasPrivate(cx, mark).FromMaybe(false)) return v8::Just(true);
      if (!maker) continue;
      for (const Clonable &c : maker->clonable) {
        if (c.prototype != at) continue;
        v8::TryCatch tc(iso);
        Local<Value> args[] = {o};
        if (!c.save.Get(iso)->Call(cx, v8::Undefined(iso), 1, args).ToLocal(&state)) {
          if (tc.HasTerminated()) { tc.ReThrow(); return v8::Nothing<bool>(); }
          return v8::Just(false);
        }
        kind = &c;
        return v8::Just(true);
      }
    }
    return v8::Just(false);
  }
  // Wrappers and DOMExceptions have internal fields, so V8 asks here for them. The number written
  // first is the place among those that move, from 1, or 0 for an exception. Copies come after what moves.
  // Objects of a class of World::clonable have kIsClass there.
  v8::Maybe<bool> WriteHostObject(v8::Isolate *iso, Local<v8::Object> o) override {
    if (kind) {
      out->WriteUint32(kIsClass);
      out->WriteUint32(uint32_t(kind->name.size()));
      out->WriteRawBytes(kind->name.data(), kind->name.size());
      return out->WriteValue(iso->GetCurrentContext(), state);
    }
    auto place = std::find(moving.begin(), moving.end(), o);
    if (place != moving.end()) {
      out->WriteUint32(uint32_t(place - moving.begin()) + 1);
      return v8::Just(true);
    }
    if (o->InternalFieldCount() == kErrorFields) {
      Local<Value> stack;
      to->has_errors = true;
      out->WriteUint32(0);
      write_text(o->GetInternalField(kErrorName));
      write_text(o->GetInternalField(kErrorMessage));
      if (!o->Get(iso->GetCurrentContext(), literal(iso, "stack")).ToLocal(&stack)) return v8::Nothing<bool>();
      write_text(stack->IsString() ? stack.As<v8::String>() : v8::String::Empty(iso));
      out->WriteUint32(!o->GetInternalField(kErrorQuota).As<Value>()->IsUndefined());
      if (o->GetInternalField(kErrorQuota).As<Value>()->IsUndefined()) return v8::Just(true);
      for (int i : {kErrorQuota, kErrorRequested})
        if (!out->WriteValue(iso->GetCurrentContext(), o->GetInternalField(i).As<Value>()).FromMaybe(false)) return v8::Nothing<bool>();
      return v8::Just(true);
    }
    const Identity *who = is_wrapper(o) ? identity(iso, o) : nullptr;
    std::string name = who ? rt->interfaces[who->iface].name : is_wrapper(o) && is_own(o) ? rt->interfaces[own_iface(rt, o)].name : "Object";
    if (!o->InternalFieldCount()) {
      std::unique_ptr<nt_v8_packet> about = describe(rt, w, o);
      if (!about) return v8::Nothing<bool>();
      out->WriteUint32(kDescribed);
      out->WriteUint32(uint32_t(to->described.size()));
      to->described.push_back(std::move(about));
      return v8::Just(true);
    }
    if (name == "DOMRect" || name == "DOMRectReadOnly") {
      out->WriteUint32(kIsRect);
      out->WriteUint32(name == "DOMRect");
      for (const char *side : {"x", "y", "width", "height"}) {
        Local<Value> v;
        if (!o->Get(iso->GetCurrentContext(), literal(iso, side)).ToLocal(&v)) return v8::Nothing<bool>();
        out->WriteDouble(v->IsNumber() ? v.As<v8::Number>()->Value() : 0);
      }
      return v8::Just(true);
    }
    if (name == "ImageBitmap") {
      to->copied.push_back(who->id);
      out->WriteUint32(uint32_t(moving.size() + to->copied.size()));
      return v8::Just(true);
    }
    throw_uncloneable(rt, w, name == "MessagePort" || name == "OffscreenCanvas" ? (name == "MessagePort" ? "A " : "An ") + name + " could not be cloned because it was not transferred." : name + " object could not be cloned.");
    return v8::Nothing<bool>();
  }
  // V8 asks once for each buffer in a value. Both sides then have the same memory.
  v8::Maybe<uint32_t> GetSharedArrayBufferId(v8::Isolate *, Local<v8::SharedArrayBuffer> b) override {
    if (w->shares_memory) {
      to->shared.push_back(v8__SharedArrayBuffer__GetBackingStore(raw(b)));
      return v8::Just(uint32_t(to->shared.size() - 1));
    }
    throw_uncloneable(rt, w, "SharedArrayBuffer transfer requires self.crossOriginIsolated.");
    return v8::Nothing<uint32_t>();
  }
  v8::Maybe<uint32_t> GetWasmModuleTransferId(v8::Isolate *, Local<v8::WasmModuleObject> m) override {
    to->modules.push_back(v8__WasmModuleObject__GetCompiledModule(raw(m)));
    return v8::Just(uint32_t(to->modules.size() - 1));
  }
};
std::unique_ptr<nt_v8_packet> describe(nt_v8_rt *rt, World *w, Local<v8::Object> o) {
  v8::Isolate *iso = rt->iso;
  Local<v8::Context> cx = iso->GetCurrentContext();
  World *maker = maker_of(iso, o);
  Local<Value> given[] = {o}, about;
  if (maker && !call_cloner(maker, 1, given).ToLocal(&about)) return nullptr;
  if (about.IsEmpty() || !about->IsArray()) {
    std::string name = utf8(iso, o->GetConstructorName());
    throw_uncloneable(rt, w, can_move(iso, o) ? "A " + name + " could not be cloned because it was not transferred." : name + " object could not be cloned.");
    return nullptr;
  }
  auto packet = std::make_unique<nt_v8_packet>();
  PacketWriter writer(rt, w, packet.get());
  v8::ValueSerializer out(iso, &writer);
  writer.out = &out;
  out.WriteHeader();
  if (!out.WriteValue(cx, about).FromMaybe(false)) return nullptr;
  std::tie(packet->bytes, packet->len) = out.Release();
  return packet;
}
// V8 allows no JavaScript while it reads, except where this says so.
struct PacketReader final : v8::ValueDeserializer::Delegate {
  World *w;
  const nt_v8_packet *from;
  v8::ValueDeserializer *in = nullptr;
  Local<Value> error_prototype = {};
  std::vector<Local<v8::Object>> moved = {};
  std::vector<Local<v8::Object>> copies = {};  // of what the cloner described, made before V8 reads
  PacketReader(World *to, const nt_v8_packet *p) : w(to), from(p) {}
  v8::MaybeLocal<v8::Object> ReadHostObject(v8::Isolate *iso) override {
    uint32_t place;
    if (!in->ReadUint32(&place)) return {};
    if (place == kIsRect) {
      uint32_t is_writable;
      Local<v8::Context> cx = iso->GetCurrentContext();
      Local<Value> sides[4], f;
      if (!in->ReadUint32(&is_writable)) return {};
      for (Local<Value> &side : sides) {
        double d;
        if (!in->ReadDouble(&d)) return {};
        side = v8::Number::New(iso, d);
      }
      v8::Isolate::AllowJavascriptExecutionScope allow(iso);
      if (!cx->Global()->Get(cx, literal(iso, is_writable ? "DOMRect" : "DOMRectReadOnly")).ToLocal(&f) || !f->IsFunction()) return {};
      return f.As<v8::Function>()->NewInstance(cx, 4, sides);
    }
    if (place == kIsClass) {
      uint32_t n;
      const void *at;
      Local<Value> state, made;
      Local<v8::Context> cx = iso->GetCurrentContext();
      if (!in->ReadUint32(&n) || !in->ReadRawBytes(n, &at)) return {};
      std::string name(static_cast<const char *>(at), n);
      if (!in->ReadValue(cx).ToLocal(&state)) return {};
      v8::Isolate::AllowJavascriptExecutionScope allow(iso);
      auto find = [&] { return std::find_if(w->clonable.begin(), w->clonable.end(), [&](const Clonable &c) { return c.name == name; }); };
      auto c = find();
      if (c == w->clonable.end()) {  // it loads when something reads its name
        Local<v8::String> s;
        Local<Value> ignored;
        if (!nt_str(iso, name.data(), name.size()).ToLocal(&s) || !cx->Global()->Get(cx, s).ToLocal(&ignored)) return {};
        c = find();
      }
      if (c == w->clonable.end()) return {};
      Local<Value> args[] = {state};
      if (!c->make.Get(iso)->Call(cx, v8::Undefined(iso), 1, args).ToLocal(&made) || !made->IsObject()) return {};
      return made.As<v8::Object>();
    }
    if (place == kDescribed) return in->ReadUint32(&place) && place < copies.size() ? copies[place] : v8::MaybeLocal<v8::Object>();
    if (place) return place <= moved.size() ? moved[place - 1] : v8::MaybeLocal<v8::Object>();
    Local<Value> part[3];
    for (Local<Value> &p : part) {
      uint32_t n;
      const void *at;
      Local<v8::String> s;
      if (!in->ReadUint32(&n) || !in->ReadRawBytes(n, &at) || !nt_str(iso, at, n).ToLocal(&s)) return {};
      p = s;
    }
    Local<v8::Object> e;
    uint32_t is_quota;
    if (!in->ReadUint32(&is_quota)) return {};
    Local<Value> prototype = error_prototype;
    Local<v8::Function> quota;
    if (is_quota && (!quota_error(w).ToLocal(&quota) || !quota->Get(iso->GetCurrentContext(), literal(iso, "prototype")).ToLocal(&prototype))) return {};
    if (!error_object(w, prototype, part[0], part[1]).ToLocal(&e)) return {};
    for (int i : {kErrorQuota, kErrorRequested}) {
      Local<Value> number;
      if (!is_quota) break;
      if (!in->ReadValue(iso->GetCurrentContext()).ToLocal(&number)) return {};
      e->SetInternalField(i, number);
    }
    if (!e->DefineOwnProperty(iso->GetCurrentContext(), literal(iso, "stack"), part[2], v8::DontEnum).FromMaybe(false)) return {};
    return e;
  }
  v8::MaybeLocal<v8::SharedArrayBuffer> GetSharedArrayBufferFromId(v8::Isolate *iso, uint32_t i) override {
    if (i >= from->shared.size()) return {};
    return local<v8::SharedArrayBuffer>(v8__SharedArrayBuffer__New__with_backing_store(iso, from->shared[i]));
  }
  v8::MaybeLocal<v8::WasmModuleObject> GetWasmModuleFromId(v8::Isolate *iso, uint32_t i) override {
    if (i >= from->modules.size()) return {};
    return local<v8::WasmModuleObject>(v8__WasmModuleObject__FromCompiledModule(iso, from->modules[i]));
  }
};
// The memory of a buffer or a view of one. Bytes of a detached buffer are none.
bool memory_of(Local<Value> v, uint8_t **at, size_t *len) {
  size_t from = 0;
  if (v->IsArrayBufferView()) {
    Local<v8::ArrayBufferView> view = v.As<v8::ArrayBufferView>();
    from = view->ByteOffset();
    *len = view->ByteLength();
    Local<v8::ArrayBuffer> b = view->Buffer();  // moves the bytes of a small one out of V8's heap
    *at = static_cast<uint8_t *>(b->Data());
  } else if (v->IsArrayBuffer()) {
    *len = v.As<v8::ArrayBuffer>()->ByteLength();
    *at = static_cast<uint8_t *>(v.As<v8::ArrayBuffer>()->Data());
  } else if (v->IsSharedArrayBuffer()) {
    *len = v.As<v8::SharedArrayBuffer>()->ByteLength();
    *at = static_cast<uint8_t *>(v.As<v8::SharedArrayBuffer>()->Data());
  } else {
    return false;
  }
  if (*at) *at += from;
  else *len = 0;
  return true;
}

// ---- the global object

// DOMException is a real error with a stack, but its name, message and code are getters of the
// prototype. Internal fields put the state where no script can reach it, and where a clone finds it.
constexpr char kDomException[] = R"js(((blank, field, own) => {
const codes = {IndexSizeError: 1, HierarchyRequestError: 3, WrongDocumentError: 4, InvalidCharacterError: 5,
  NoModificationAllowedError: 7, NotFoundError: 8, NotSupportedError: 9, InUseAttributeError: 10, InvalidStateError: 11,
  SyntaxError: 12, InvalidModificationError: 13, NamespaceError: 14, InvalidAccessError: 15, TypeMismatchError: 17,
  SecurityError: 18, NetworkError: 19, AbortError: 20, URLMismatchError: 21, QuotaExceededError: 22, TimeoutError: 23,
  InvalidNodeTypeError: 24, DataCloneError: 25};
const legacy = ['INDEX_SIZE_ERR', 'DOMSTRING_SIZE_ERR', 'HIERARCHY_REQUEST_ERR', 'WRONG_DOCUMENT_ERR', 'INVALID_CHARACTER_ERR',
  'NO_DATA_ALLOWED_ERR', 'NO_MODIFICATION_ALLOWED_ERR', 'NOT_FOUND_ERR', 'NOT_SUPPORTED_ERR', 'INUSE_ATTRIBUTE_ERR',
  'INVALID_STATE_ERR', 'SYNTAX_ERR', 'INVALID_MODIFICATION_ERR', 'NAMESPACE_ERR', 'INVALID_ACCESS_ERR', 'VALIDATION_ERR',
  'TYPE_MISMATCH_ERR', 'SECURITY_ERR', 'NETWORK_ERR', 'ABORT_ERR', 'URL_MISMATCH_ERR', 'QUOTA_EXCEEDED_ERR', 'TIMEOUT_ERR',
  'INVALID_NODE_TYPE_ERR', 'DATA_CLONE_ERR'];
const {defineProperty, setPrototypeOf} = Reflect, {captureStackTrace} = Error, {hasOwn} = Object;
const illegal = () => { throw new TypeError('Illegal invocation'); };
const state = (o, i) => { const v = field(o, i); return v === undefined ? illegal() : v; };
class DOMException {
  constructor(message = '', name = 'Error') {
    message = `${message}`; name = `${name}`;
    const e = blank(Object(new.target.prototype), name, message);
    captureStackTrace(e, DOMException);
    return e;
  }
  get name() { return state(this, 0); }
  get message() { return state(this, 1); }
  get code() { const n = state(this, 0); return hasOwn(codes, n) ? codes[n] : 0; }
}
for (const key of ['name', 'message', 'code']) {
  defineProperty(DOMException.prototype, key, {enumerable: true});
}
for (let i = 0; i < legacy.length; i++) {
  const constant = {value: i + 1, enumerable: true};
  defineProperty(DOMException, legacy[i], constant);
  defineProperty(DOMException.prototype, legacy[i], constant);
}
defineProperty(DOMException.prototype, Symbol.toStringTag, {value: 'DOMException', configurable: true});
setPrototypeOf(DOMException.prototype, Error.prototype);
// Chromium takes negative numbers and a request below the quota, which the standard refuses.
const {isFinite} = Number, start = "Failed to construct 'QuotaExceededError': ";
const amount = (options, key) => {
  const v = options?.[key];
  if (v === undefined) return null;
  if (isFinite(+v)) return +v;
  throw new TypeError(`${start}Failed to read the '${key}' property from 'QuotaExceededErrorOptions': The provided double value is non-finite.`);
};
class QuotaExceededError extends DOMException {
  constructor(message = '', options = undefined) {
    if (options != null && typeof options !== 'object' && typeof options !== 'function') throw new TypeError(start + "The provided value is not of type 'QuotaExceededErrorOptions'.");
    message = `${message}`;
    const quota = amount(options, 'quota'), requested = amount(options, 'requested');
    own(super(message, 'QuotaExceededError'), quota, requested);
  }
  get quota() { return state(this, 2); }
  get requested() { return state(this, 3); }
}
for (const key of ['quota', 'requested']) defineProperty(QuotaExceededError.prototype, key, {enumerable: true});
defineProperty(QuotaExceededError.prototype, Symbol.toStringTag, {value: 'QuotaExceededError', configurable: true});
return [DOMException, QuotaExceededError];
}))js";

v8::MaybeLocal<v8::Object> error_object(World *w, Local<Value> prototype, Local<Value> name, Local<Value> message) {
  nt_v8_rt *rt = w->rt;
  Local<v8::Context> cx = w->context.Get(rt->iso);
  if (rt->error_object.IsEmpty()) {
    Local<v8::ObjectTemplate> t = v8::ObjectTemplate::New(rt->iso);
    t->SetInternalFieldCount(kErrorFields);
    rt->error_object.Reset(rt->iso, t);
  }
  Local<v8::Object> o;
  if (!rt->error_object.Get(rt->iso)->NewInstance(cx).ToLocal(&o) || !o->SetPrototype(cx, prototype).FromMaybe(false)) return {};
  o->SetInternalField(kErrorName, name);
  o->SetInternalField(kErrorMessage, message);
  o->SetInternalField(kErrorQuota, v8::Undefined(rt->iso));
  o->SetInternalField(kErrorRequested, v8::Undefined(rt->iso));
  return o;
}
// own(error, quota, requested) makes it a QuotaExceededError.
void quota_called(const v8::FunctionCallbackInfo<Value> &info) {
  Local<v8::Object> o = info[0].As<v8::Object>();
  o->SetInternalField(kErrorQuota, info[1]);
  o->SetInternalField(kErrorRequested, info[2]);
}
// blank(prototype, name, message)
void blank_called(const v8::FunctionCallbackInfo<Value> &info) {
  Local<v8::Object> o;
  World *w = world_of(info.GetIsolate()->GetCurrentContext());
  if (w && error_object(w, info[0], info[1], info[2]).ToLocal(&o)) info.GetReturnValue().Set(o);
}
// field(object, index): undefined for anything but a DOMException.
void field_called(const v8::FunctionCallbackInfo<Value> &info) {
  if (info[0]->IsObject() && info[0].As<v8::Object>()->InternalFieldCount() == kErrorFields)
    info.GetReturnValue().Set(info[0].As<v8::Object>()->GetInternalField(info[1].As<v8::Int32>()->Value()).As<Value>());
}
bool is_error_object(v8::Isolate *, Local<v8::Object> o) { return o->InternalFieldCount() == kErrorFields; }

// The class of quota errors belongs to that of the others, so that a snapshot has both.
Local<v8::Private> quota_key(v8::Isolate *iso) { return v8::Private::ForApi(iso, literal(iso, "nt.quota")); }

v8::MaybeLocal<v8::Function> dom_exception(World *w) {
  v8::Isolate *iso = w->rt->iso;
  if (!w->dom_exception.IsEmpty()) return w->dom_exception.Get(iso);
  Local<v8::Context> cx = w->context.Get(iso);
  v8::Context::Scope cs(cx);
  Local<v8::Script> script;
  Local<Value> make, f;
  Local<v8::Function> blank, field, own;
  v8::ScriptOrigin origin = own_origin(iso);
  if (!v8::Script::Compile(cx, literal(iso, kDomException), &origin).ToLocal(&script) || !script->Run(cx).ToLocal(&make)) return {};
  if (!v8::Function::New(cx, blank_called).ToLocal(&blank) || !v8::Function::New(cx, field_called).ToLocal(&field) || !v8::Function::New(cx, quota_called).ToLocal(&own)) return {};
  Local<Value> args[] = {blank, field, own}, quota;
  if (!make.As<v8::Function>()->Call(cx, v8::Undefined(iso), 3, args).ToLocal(&f)) return {};
  Local<v8::Object> both = f.As<v8::Object>();
  if (!both->Get(cx, 0).ToLocal(&f) || !both->Get(cx, 1).ToLocal(&quota) || !f.As<v8::Object>()->SetPrivate(cx, quota_key(iso), quota).FromMaybe(false)) return {};
  w->dom_exception.Reset(iso, f.As<v8::Function>());
  return f.As<v8::Function>();
}
v8::MaybeLocal<v8::Function> quota_error(World *w) {
  v8::Isolate *iso = w->rt->iso;
  Local<v8::Function> base;
  Local<Value> f;
  if (!dom_exception(w).ToLocal(&base) || !base->GetPrivate(w->context.Get(iso), quota_key(iso)).ToLocal(&f)) return {};
  return f.As<v8::Function>();
}
// The exception that the engine throws under this name. Scripts that make one with `new DOMException` get
// that class for every name.
v8::MaybeLocal<v8::Object> new_error(World *w, Local<Value> name, Local<Value> message) {
  v8::Isolate *iso = w->rt->iso;
  Local<v8::Function> make_one;
  Local<Value> args[] = {message, name};
  bool is_quota = name->StrictEquals(literal(iso, "QuotaExceededError"));
  if (!(is_quota ? quota_error(w) : dom_exception(w)).ToLocal(&make_one)) return {};
  return make_one->NewInstance(w->context.Get(iso), is_quota ? 1 : 2, args);
}
// Interfaces appear on the global object the first time that a script asks for them.
// ---- templates

// Attributes of the window that are always the same object. V8 reads them from a private property, which
// must be there before any script runs, and never calls their getters.
bool is_constant(const std::string &name) { return name == "document" || name == "window" || name == "self" || name == "frames"; }
Local<v8::Private> constant_key(v8::Isolate *iso, const std::string &name) { return v8::Private::ForApi(iso, literal(iso, "nt.constant." + name)); }

// Symbols never reach the host, and whatever has the name already wins.
constexpr auto kNamesOnly = static_cast<v8::PropertyHandlerFlags>(int(v8::PropertyHandlerFlags::kOnlyInterceptStrings) | int(v8::PropertyHandlerFlags::kNonMasking));

// Sends strangers to the stand-in.
void guard(Local<v8::ObjectTemplate> t) {
  t->SetAccessCheckCallbackAndHandler(
      may_reach, v8::NamedPropertyHandlerConfiguration(foreign_get, foreign_set, foreign_query, nullptr, foreign_list, nullptr, foreign_describe),
      v8::IndexedPropertyHandlerConfiguration(foreign_get, foreign_set, foreign_query, nullptr, foreign_frames, nullptr, foreign_describe));
}

// What Window.prototype inherits from: the object with the names of frames and elements.
Local<v8::FunctionTemplate> names_of_window(nt_v8_rt *rt, uint32_t iface) {
  v8::Isolate *iso = rt->iso;
  const Interface &k = rt->interfaces[iface];
  Local<v8::FunctionTemplate> t = v8::FunctionTemplate::New(iso);
  t->SetClassName(literal(iso, "WindowProperties"));
  if (k.parent >= 0) t->Inherit(template_of(rt, size_t(k.parent)));
  Local<v8::ObjectTemplate> names = t->PrototypeTemplate();
  names->Set(v8::Symbol::GetToStringTag(iso), literal(iso, "WindowProperties"), static_cast<v8::PropertyAttribute>(v8::ReadOnly | v8::DontEnum));
  names->SetImmutableProto();
  if (k.traps[NT_V8_NAMED]) {
    Local<v8::Integer> data = v8::Integer::NewFromUnsigned(iso, iface);
    names->SetHandler(v8::NamedPropertyHandlerConfiguration(name_get, window_name_set, nullptr, window_name_delete, nullptr, window_name_define, window_name_describe, data, kNamesOnly));
    names->SetHandler(v8::IndexedPropertyHandlerConfiguration(window_number_get, window_number_set, nullptr, window_number_delete, nullptr, window_number_define, window_number_describe, data));
  }
  return t;
}

// Attributes that become ordinary properties when a page sets them, such as its own `parent`.
bool is_replaceable(const std::string &name) {
  static const std::unordered_set<std::string> names = {"self", "frames", "length", "parent", "opener", "origin", "screen", "event", "external", "performance", "visualViewport",
    "clientInformation", "locationbar", "menubar", "personalbar", "scrollbars", "statusbar", "toolbar", "innerWidth", "innerHeight", "outerWidth", "outerHeight",
    "scrollX", "scrollY", "pageXOffset", "pageYOffset", "screenX", "screenY", "screenLeft", "screenTop", "devicePixelRatio"};
  return names.contains(name);
}
void replace_called(const v8::FunctionCallbackInfo<Value> &info) {
  v8::Isolate *iso = info.GetIsolate();
  Local<v8::Name> name = info.Data().As<v8::Name>();
  bool is_done = info.This()->CreateDataProperty(iso->GetCurrentContext(), name, info[0]).FromMaybe(true);
  // Only the setter of `opener` minds, as in Blink's V8Window::OpenerAttributeSetterCustom.
  if (!is_done && name->StrictEquals(literal(iso, "opener"))) type_error(iso, "Cannot redefine property: opener");
}
Local<v8::FunctionTemplate> replacing(v8::Isolate *iso, const std::string &name, Local<v8::FunctionTemplate> owner) {
  Local<v8::FunctionTemplate> f = v8::FunctionTemplate::New(iso, replace_called, literal(iso, name), v8::Signature::New(iso, owner), 1, v8::ConstructorBehavior::kThrow);
  f->SetClassName(literal(iso, "set " + name));
  return f;
}
// Web IDL's [LegacyUnforgeable] of a window.
bool is_unforgeable(const std::string &name) { return name == "window" || name == "document" || name == "location" || name == "top"; }
Local<v8::FunctionTemplate> member_template(nt_v8_rt *rt, Method &m, Local<v8::FunctionTemplate> owner, bool is_window) {
  v8::Isolate *iso = rt->iso;
  Local<v8::Signature> receiver;
  if (m.kind != NT_V8_STATIC) receiver = v8::Signature::New(iso, owner);
  if (m.waits) m.fast = fast_forms(m);
  Local<v8::Integer> self = v8::Integer::NewFromUnsigned(iso, m.at);
  if (is_window && m.kind == NT_V8_GETTER && is_constant(m.name)) return v8::FunctionTemplate::NewWithCache(iso, member_called, constant_key(iso, m.name), self, receiver);
  const v8::CFunction *quick = m.near == 'T' ? &type_call : m.op == NT_V8_NOW && m.kind == NT_V8_METHOD ? &now_call : nullptr;
  v8::FunctionCallback slow = is_window && m.kind == NT_V8_GETTER && is_same(m.name) ? same_called : callback_of(m);
  return local<v8::FunctionTemplate>(v8__FunctionTemplate__New(iso, slow, raw(self), raw(receiver), int(m.required),
                                                               v8::ConstructorBehavior::kThrow, v8::SideEffectType::kHasSideEffect, quick ? quick : m.fast.data(), quick ? 1 : m.fast.size()));
}
// See nt_v8_show_touch.
bool is_touch(const std::string &name) { return name.starts_with("ontouch"); }
// See "late members".
// With `loose` a script can copy its descriptor and move it elsewhere, as the setup of a worker does, without loading it.
void add_stand_in(nt_v8_rt *rt, const Method &m, Local<v8::ObjectTemplate> to, bool loose) {
  v8::Isolate *iso = rt->iso;
  Local<v8::Integer> self = v8::Integer::NewFromUnsigned(iso, m.at);
  if (!m.getter && !loose) return to->SetLazyDataProperty(literal(iso, m.name), late_wanted, self, m.enumerable ? v8::None : v8::DontEnum);
  auto half = [&](v8::FunctionCallback f, const char *what, int length) {
    Local<v8::FunctionTemplate> h = v8::FunctionTemplate::New(iso, f, self, {}, length, v8::ConstructorBehavior::kThrow);
    h->SetClassName(literal(iso, what + m.name));
    return h;
  };
  to->SetAccessorProperty(literal(iso, m.name), half(late_get, "get ", 0), half(late_set, "set ", 1), m.enumerable ? v8::None : v8::DontEnum);
}
// Puts members of an interface on the objects themselves, for templates that don't get them from it.
template <class F>
void own_members(nt_v8_rt *rt, size_t iface, Local<v8::ObjectTemplate> to, v8::PropertyAttribute how, F wanted) {
  v8::Isolate *iso = rt->iso;
  bool is_window = int32_t(iface) == rt->window;
  Local<v8::FunctionTemplate> owner = template_of(rt, iface);
  std::unordered_map<std::string, std::pair<Local<v8::FunctionTemplate>, Local<v8::FunctionTemplate>>> all;
  for (Method *m : rt->interfaces[iface].members) {
    if (m->kind == NT_V8_STATIC || m->kind == NT_V8_CONSTANT || is_touch(m->name) || !wanted(*m)) continue;
    if (m->kind == NT_V8_LATE) {
      add_stand_in(rt, *m, to, is_window);
      continue;
    }
    if (m->kind == NT_V8_METHOD) {
      to->Set(literal(iso, m->name), member_template(rt, *m, owner, is_window), how);
      continue;
    }
    // A template keeps only the last definition of a name, so both halves always go together.
    auto &[get, set] = all[m->name];
    Local<v8::FunctionTemplate> f = member_template(rt, *m, owner, is_window);
    f->SetClassName(literal(iso, (m->kind == NT_V8_GETTER ? "get " : "set ") + m->name));
    (m->kind == NT_V8_GETTER ? get : set) = f;
    to->SetAccessorProperty(literal(iso, m->name), get, set, how);
  }
}
bool tells_place(const Method &m) { return m.name == "location"; }
// What a template's interface is, once that of its parent is known.
void classify(nt_v8_rt *rt, size_t iface) {
  Interface &k = rt->interfaces[iface];
  for (int32_t i = rt->window; i >= 0 && !k.has_window; i = rt->interfaces[size_t(i)].parent) k.has_window = size_t(i) == iface;
  static const std::unordered_map<std::string, uint8_t> types = {{"Element", 1}, {"Attr", 2}, {"Text", 3}, {"CDATASection", 4}, {"ProcessingInstruction", 7}, {"Comment", 8},
                                                                {"Document", 9}, {"DocumentType", 10}, {"DocumentFragment", 11}};
  auto type = types.find(k.name);
  k.type = type != types.end() ? type->second : k.parent >= 0 ? rt->interfaces[size_t(k.parent)].type : 0;
}


// The template of an interface, made when a script or a node first needs it. A page touches a few of
// the hundreds of interfaces, and making them all takes longer than starting V8.
Local<v8::FunctionTemplate> template_of(nt_v8_rt *rt, size_t iface) {
  v8::Isolate *iso = rt->iso;
  Interface &k = rt->interfaces[iface];
  if (!k.tmpl.IsEmpty()) return k.tmpl.Get(iso);
  v8::EscapableHandleScope hs(iso);
  Local<v8::FunctionTemplate> t = v8::FunctionTemplate::New(iso, interface_called, v8::Integer::NewFromUnsigned(iso, uint32_t(iface)));
  Local<v8::ObjectTemplate> proto = t->PrototypeTemplate();
  // The members of a global object are its own properties, by Web IDL's [Global].
  Local<v8::String> title = literal(iso, k.name);
  t->SetClassName(title);
  bool is_window = rt->window >= 0 && iface == size_t(rt->window), is_location = int32_t(iface) == rt->location;
  // Those of a `Location` too, and nobody can change them there, by its [LegacyUnforgeable].
  Local<v8::ObjectTemplate> holder = is_window || is_location ? t->InstanceTemplate() : proto;
  if (is_window) t->Inherit(names_of_window(rt, uint32_t(iface)));
  else if (k.parent >= 0) t->Inherit(template_of(rt, size_t(k.parent)));  // parents come first in the table
  classify(rt, iface);
  t->ReadOnlyPrototype();
  t->InstanceTemplate()->SetInternalFieldCount(kFields);
  if (is_location) {
    auto hidden = static_cast<v8::PropertyAttribute>(v8::ReadOnly | v8::DontEnum | v8::DontDelete);
    holder->SetIntrinsicDataProperty(literal(iso, "valueOf"), v8::kObjProto_valueOf, hidden);
    holder->Set(v8::Symbol::GetToPrimitive(iso), v8::Undefined(iso), hidden);
    guard(holder);
  }
  proto->Set(v8::Symbol::GetToStringTag(iso), title, static_cast<v8::PropertyAttribute>(v8::ReadOnly | v8::DontEnum));
  if (k.construct) t->SetLength(int(k.construct->required));
  // As in Chromium, the window has its attributes itself. V8 can't remember where it found one on the
  // prototype of a global object, so each read there would start over.
  std::unordered_map<std::string, std::pair<Local<v8::FunctionTemplate>, Local<v8::FunctionTemplate>>> accessors;
  for (Method *m : k.members) {
    if (is_touch(m->name)) continue;
    Local<v8::String> key = literal(iso, m->name);
    if (m->kind == NT_V8_LATE) {
      add_stand_in(rt, *m, is_window ? t->InstanceTemplate() : proto, false);
      continue;
    }
    if (m->kind == NT_V8_CONSTANT) {
      auto attrs = static_cast<v8::PropertyAttribute>(v8::ReadOnly | v8::DontDelete);
      t->Set(key, v8::Number::New(iso, m->constant), attrs);
      holder->Set(key, v8::Number::New(iso, m->constant), attrs);
      continue;
    }
    Local<v8::FunctionTemplate> f = member_template(rt, *m, t, is_window);
    // Scripts can't replace what tells where a page is.
    bool is_fixed = is_location || (tells_place(*m) && k.name == "Document");
    if (m->kind == NT_V8_METHOD) {
      if (is_fixed) t->InstanceTemplate()->Set(key, f, static_cast<v8::PropertyAttribute>(v8::ReadOnly | v8::DontDelete)); else holder->Set(key, f);
      continue;
    }
    if (m->kind == NT_V8_STATIC) { t->Set(key, f); continue; }
    // A template keeps only the last definition of a name, so both halves always go together.
    auto &[get, set] = accessors[m->name];
    f->SetClassName(literal(iso, (m->kind == NT_V8_GETTER ? "get " : "set ") + m->name));
    (m->kind == NT_V8_GETTER ? get : set) = f;
    // `isTrusted` can't be forged: each event has it as its own, by Web IDL's [LegacyUnforgeable].
    if (m->name == "isTrusted") continue;
    (is_window || is_fixed ? t->InstanceTemplate() : proto)->SetAccessorProperty(key, get, set, is_fixed || (is_window && is_unforgeable(m->name)) ? v8::DontDelete : v8::None);
  }
  if (!is_window)
    for (int32_t i = k.parent; i >= 0; i = rt->interfaces[size_t(i)].parent)
      if (rt->interfaces[size_t(i)].name == "Document") own_members(rt, size_t(i), t->InstanceTemplate(), v8::DontDelete, tells_place);
  if (is_window || is_location) t->InstanceTemplate()->SetImmutableProto();
  if (is_window) proto->SetImmutableProto();
  if (is_window)
    for (auto &[name, both] : accessors)
      if (both.second.IsEmpty() && is_replaceable(name))
        t->InstanceTemplate()->SetAccessorProperty(literal(iso, name), both.first, replacing(iso, name, t), v8::None);
  for (int at = int(iface); at >= 0; at = rt->interfaces[size_t(at)].parent)
    for (const Method *m : rt->interfaces[size_t(at)].members) {
      if (m->name != "isTrusted" || m->kind != NT_V8_GETTER) continue;
      if (rt->trusted.IsEmpty()) {
        Local<v8::FunctionTemplate> get = v8::FunctionTemplate::New(iso, callback_of(*m), v8::Integer::NewFromUnsigned(iso, m->at),
                                                                    v8::Signature::New(iso, at == int(iface) ? t : template_of(rt, size_t(at))), 0, v8::ConstructorBehavior::kThrow);
        get->SetClassName(literal(iso, "get isTrusted"));
        rt->trusted.Reset(iso, get);
      }
      t->InstanceTemplate()->SetAccessorProperty(literal(iso, "isTrusted"), rt->trusted.Get(iso), {}, v8::DontDelete);
    }
  // Names that handler attributes don't find on elements, by Web IDL's [Unscopable].
  Local<v8::ObjectTemplate> hidden;
  for (Method *m : k.members) {
    if (m->kind == NT_V8_SETTER) continue;  // its getter counts
    static const char *const names[] = {"after", "append", "before", "fullscreen", "prepend", "remove", "replaceChildren", "replaceWith", "slot"};
    if (k.name != "Element" && k.name != "Document" && k.name != "DocumentFragment" && k.name != "CharacterData" && k.name != "DocumentType") break;
    if (std::none_of(std::begin(names), std::end(names), [&](const char *n) { return m->name == n; })) continue;
    if (hidden.IsEmpty()) hidden = v8::ObjectTemplate::New(iso);
    hidden->Set(literal(iso, m->name), v8::True(iso));
  }
  // Blink's has no prototype. This one must not find anything on it either.
  for (const char *n : {"constructor", "hasOwnProperty", "isPrototypeOf", "propertyIsEnumerable", "toLocaleString", "toString", "valueOf"})
    if (!hidden.IsEmpty()) hidden->Set(literal(iso, n), v8::Undefined(iso), v8::DontEnum);
  if (!hidden.IsEmpty()) proto->Set(v8::Symbol::GetUnscopables(iso), hidden, static_cast<v8::PropertyAttribute>(v8::ReadOnly | v8::DontEnum));
  Local<Value> data = v8::Integer::NewFromUnsigned(iso, uint32_t(iface));
  if (is_window) {
    if (k.traps[NT_V8_INDEX]) t->InstanceTemplate()->SetHandler(v8::IndexedPropertyHandlerConfiguration(index_get, frame_set, frame_query, frame_delete, frame_list, frame_define, nullptr, data));
  } else if (k.traps[NT_V8_INDEX]) {
    // `options[0] = option` has a meaning.
    if (k.traps[NT_V8_INDEX_SET]) t->InstanceTemplate()->SetHandler(v8::IndexedPropertyHandlerConfiguration(index_get, index_put, index_query, index_delete, index_keys, nullptr, nullptr, nullptr, index_list, data));
    else t->InstanceTemplate()->SetHandler(v8::IndexedPropertyHandlerConfiguration(index_get, index_set, index_query, index_delete, index_keys, index_define, nullptr, nullptr, index_list, data));
    proto->SetIntrinsicDataProperty(v8::Symbol::GetIterator(iso), v8::kArrayProto_values, v8::DontEnum);
    if (k.traps[NT_V8_INDEX]->constant != 0) {
      proto->SetIntrinsicDataProperty(literal(iso, "forEach"), v8::kArrayProto_forEach);
      proto->SetIntrinsicDataProperty(literal(iso, "keys"), v8::kArrayProto_keys);
      proto->SetIntrinsicDataProperty(literal(iso, "values"), v8::kArrayProto_values);
      proto->SetIntrinsicDataProperty(literal(iso, "entries"), v8::kArrayProto_entries);
    }
  } else if (k.traps[NT_V8_NAMED] && k.traps[NT_V8_NAMED_SET] && k.traps[NT_V8_NAMED_DELETE]) {
    t->InstanceTemplate()->SetHandler(v8::IndexedPropertyHandlerConfiguration(digits_get, digits_set, digits_query, digits_delete, nullptr, data));
  }
  if (is_window) {
    // Its names are on the prototype of its prototype.
  } else if (k.traps[NT_V8_NAMED] && k.traps[NT_V8_NAMED]->name == "override") {
    t->InstanceTemplate()->SetHandler(v8::NamedPropertyHandlerConfiguration(
        name_get, name_set_over, name_query, name_keep, nullptr, name_define, nullptr, data, v8::PropertyHandlerFlags::kOnlyInterceptStrings));
  } else if (k.traps[NT_V8_NAMED] || k.traps[NT_V8_NAMED_SET] || k.traps[NT_V8_NAMED_DELETE] || k.traps[NT_V8_NAMED_KEYS]) {
    // A list whose names can only be read.
    if (k.traps[NT_V8_INDEX] && k.traps[NT_V8_NAMED] && !k.traps[NT_V8_NAMED_SET])
      t->InstanceTemplate()->SetHandler(v8::NamedPropertyHandlerConfiguration(name_get, nullptr, name_query, name_keep, k.traps[NT_V8_NAMED_KEYS] ? name_list : nullptr, name_define, nullptr, data, kNamesOnly));
    else t->InstanceTemplate()->SetHandler(v8::NamedPropertyHandlerConfiguration(
        k.traps[NT_V8_NAMED] ? name_get : nullptr, k.traps[NT_V8_NAMED_SET] ? name_set : nullptr,
        k.traps[NT_V8_NAMED] && k.traps[NT_V8_NAMED_SET] && k.traps[NT_V8_NAMED_DELETE] ? item_query : nullptr,
        k.traps[NT_V8_NAMED_DELETE] ? name_delete : nullptr, k.traps[NT_V8_NAMED_KEYS] ? name_list : nullptr, data, kNamesOnly));
  }
  k.tmpl.Reset(iso, t);
  return hs.Escape(t);
}

// Those that no table has.
enum { kQuotaError = -2, kDomError = -1 };
void interface_wanted(Local<v8::Name>, const v8::PropertyCallbackInfo<Value> &info) {
  v8::Isolate *iso = info.GetIsolate();
  auto *rt = static_cast<nt_v8_rt *>(iso->GetData(0));
  // The page that has the name, not the one that asks for it.
  Local<v8::Context> cx;
  if (!info.Holder()->GetCreationContext(iso).ToLocal(&cx)) cx = iso->GetCurrentContext();
  int32_t i = info.Data().As<v8::Int32>()->Value();
  Local<v8::Function> f;
  World *w = world_of(cx);
  Local<Value> other;
  if (i >= 0 && w) other = prepare(w, uint32_t(i));
  if (!other.IsEmpty()) {
    info.GetReturnValue().Set(other);
  } else if (i < 0) {
    if (w && (i == kQuotaError ? quota_error(w) : dom_exception(w)).ToLocal(&f)) info.GetReturnValue().Set(f);
  } else if (template_of(rt, size_t(i))->GetFunction(cx).ToLocal(&f)) {
    info.GetReturnValue().Set(f);
    // V8 links only the prototypes of templates. The constructors inherit from each other too.
    Local<v8::Function> child = f, above;
    for (i = rt->interfaces[size_t(i)].parent; i >= 0; i = rt->interfaces[size_t(i)].parent, child = above) {
      if (!rt->interfaces[size_t(i)].tmpl.Get(iso)->GetFunction(cx).ToLocal(&above)) return;
      if (child->GetPrototype() == above || !child->SetPrototype(cx, above).FromMaybe(false)) return;
    }
  }
}
// Whether a script makes the global of this name, in place of the interface.
bool is_late(const nt_v8_rt *rt, const std::string &name) {
  for (const auto &group : rt->late)
    for (const Method *m : group)
      if (int32_t(m->iface) == rt->window && m->name == name) return true;
  return false;
}
// Every name of an interface, as a property that is made when a script reads it.
void add_interfaces(nt_v8_rt *rt, Local<v8::ObjectTemplate> t) {
  v8::Isolate *iso = rt->iso;
  bool has_dom_exception = false;
  for (size_t i = 0; i < rt->interfaces.size(); i++) {
    has_dom_exception |= rt->interfaces[i].name == "DOMException";
    if (!rt->interfaces[i].is_worker && !is_late(rt, rt->interfaces[i].name)) t->SetLazyDataProperty(literal(iso, rt->interfaces[i].name), interface_wanted, v8::Integer::New(iso, int32_t(i)), v8::DontEnum);
  }
  if (!has_dom_exception) t->SetLazyDataProperty(literal(iso, "DOMException"), interface_wanted, v8::Integer::New(iso, kDomError), v8::DontEnum);
  t->SetLazyDataProperty(literal(iso, "QuotaExceededError"), interface_wanted, v8::Integer::New(iso, kQuotaError), v8::DontEnum);
}
Local<v8::ObjectTemplate> global_template(nt_v8_rt *rt) {
  v8::Isolate *iso = rt->iso;
  Local<v8::ObjectTemplate> t = rt->window < 0 ? v8::ObjectTemplate::New(iso) : template_of(rt, size_t(rt->window))->InstanceTemplate();
  if (rt->has_global && rt->window >= 0) return t;
  rt->has_global = true;
  if (rt->window >= 0) {
    guard(t);
  }
  add_interfaces(rt, t);
  return t;
}
// A worker's global object has the members of a window, but may change its prototype while it is set up.
Local<v8::ObjectTemplate> worker_template(nt_v8_rt *rt) {
  if (rt->window < 0) return global_template(rt);
  if (rt->worker_scope.IsEmpty()) {
    global_template(rt);
    Local<v8::FunctionTemplate> t = v8::FunctionTemplate::New(rt->iso);
    t->Inherit(template_of(rt, size_t(rt->window)));
    t->InstanceTemplate()->SetInternalFieldCount(kFields);
    own_members(rt, size_t(rt->window), t->InstanceTemplate(), v8::None, [](const Method &) { return true; });
    add_interfaces(rt, t->InstanceTemplate());
    t->InstanceTemplate()->SetHandler(v8::NamedPropertyHandlerConfiguration(name_get, nullptr, nullptr, nullptr, nullptr, v8::Integer::New(rt->iso, rt->window), kNamesOnly));
    rt->worker_scope.Reset(rt->iso, t);
  }
  return rt->worker_scope.Get(rt->iso)->InstanceTemplate();
}

// ---- the snapshot

constexpr uint64_t kSnapshotMagic = 0x31706e7374627273;
v8::StartupData g_snapshot;

// The functions that V8 calls, whose addresses differ from process to process. The blob has places in
// this list instead.
const intptr_t *references() {
  static const std::vector<intptr_t> all = [] {
    std::vector<intptr_t> r;
    auto add = [&r](auto f) { r.push_back(reinterpret_cast<intptr_t>(f)); };
    add(member_called), add(interface_called), add(interface_wanted), add(function_called), add(add_clonable), add(task_state), add(interface_named), add(blank_called), add(field_called), add(quota_called), add(native_text);
    add(late_get), add(late_set), add(late_wanted), add(take_unplaced), add(index_get), add(name_get), add(name_set), add(name_delete), add(name_list);
    add(index_put), add(index_query), add(index_set), add(index_define), add(index_delete), add(index_keys), add(index_list);
    add(name_query), add(name_define), add(name_keep), add(name_set_over);
    add(replace_called), add(frame_set), add(frame_query), add(frame_delete), add(frame_list), add(frame_define);
    add(window_name_set), add(window_name_delete), add(window_name_define), add(window_name_describe);
    add(window_number_get), add(window_number_set), add(window_number_delete), add(window_number_define), add(window_number_describe);
    add(style_got), add(classes_got), add(style_called), add(style_asked), add(priority_asked), add(style_length_got), add(computed_got), add(class_asked), add(id_called), add(query_called), add(style_removed), add(tag_asked<false>), add(tag_asked<true>), add(value_got), add(tree_called<NT_V8_GET_ROOT_NODE>), add(contains_called), add(tree_called<NT_V8_SHADOW_ROOT>), add(tree_called<NT_V8_DOCUMENT_ELEMENT>), add(tree_called<NT_V8_HEAD>), add(tree_called<NT_V8_BODY>), add(tree_called<NT_V8_ASSIGNED_SLOT>), add(tree_called<NT_V8_ACTIVE_ELEMENT>), add(visible_asked), add(tree_called<NT_V8_DEFAULT_VIEW>),
        add(size_got), add(side_got), add(side_set), add(may_reach), add(foreign_list), add(foreign_frames);
    add(foreign_get<Local<v8::Name>>), add(foreign_set<Local<v8::Name>>), add(foreign_query<Local<v8::Name>>), add(foreign_describe<Local<v8::Name>>);
    add(foreign_get<uint32_t>), add(foreign_set<uint32_t>), add(foreign_query<uint32_t>), add(foreign_describe<uint32_t>);
    for (char c = '!'; c <= 'z'; c++)
      if (near_callback(c)) add(near_callback(c));
    for (const FastCall &f : fast_calls()) add(f.function.GetAddress()), add(f.function.GetTypeInfo());
    add(record_called<NT_V8_RECORD_TYPE>), add(record_called<NT_V8_RECORD_TARGET>), add(record_called<NT_V8_RECORD_ADDED>), add(record_called<NT_V8_RECORD_REMOVED>), add(record_called<NT_V8_RECORD_PREVIOUS>), add(record_called<NT_V8_RECORD_NEXT>);
    add(same_called), add(now_called), add(next_called), add(listen_called), add(selection_called), add(microtask_called), add(event_got);
    add(children_got), add(attribute_removed), add(tree_called<NT_V8_COMPARE_POSITION>), add(tree_called<NT_V8_COMPAT_MODE>), add(tree_called<NT_V8_VISIBILITY_STATE>), add(tree_called<NT_V8_HIDDEN>), add(tree_called<NT_V8_CONTENT_EDITABLE>), add(tree_called<NT_V8_IS_EDITABLE>), add(tree_called<NT_V8_NAMESPACE_URI>), add(handler_got), add(around_got);
    for (const v8::CFunction *f : {&type_call, &now_call}) add(f), add(f->GetAddress()), add(f->GetTypeInfo());
    r.push_back(0);
    return r;
  }();
  return all.data();
}
// A blob is of no use to another table of interfaces, since its functions know their members by number. So each entry of
// the table counts, as it comes: reading all of them once more at the first page took 0.4 ms.
void note_mix(uint64_t &h, uint64_t v) {
  h = (h ^ v) * 0x9e3779b97f4a7c15;
  h ^= h >> 32;
}
void note(nt_v8_rt *rt, const void *p, size_t n) {
  // Eight bytes at a time, since every start does this.
  auto *at = static_cast<const uint8_t *>(p);
  note_mix(rt->table, n);
  for (; n >= 8; at += 8, n -= 8) {
    uint64_t v;
    memcpy(&v, at, 8);
    note_mix(rt->table, v);
  }
  uint64_t rest = 0;
  if (n) memcpy(&rest, at, n), note_mix(rt->table, rest);
}
const Snapshot *usable_snapshot(const nt_v8_rt *rt) {
  if (g_snapshot.raw_size < int(sizeof(Snapshot))) return nullptr;
  auto *s = reinterpret_cast<const Snapshot *>(g_snapshot.data);
  return s->magic == kSnapshotMagic && s->interfaces == rt->interfaces.size() && s->table == rt->table ? s : nullptr;
}

constexpr const char *kOriginals[] = {"setTimeout", "clearTimeout", "error"};

// The global object of a worker is another one than that of the snapshot.
// Function.prototype.toString. Pages must not see that a script made `fetch`: some look for `[native code]`
// to tell a browser's own function from a replacement.
void native_text(const v8::FunctionCallbackInfo<Value> &info) {
  v8::Isolate *iso = info.GetIsolate();
  if (!info.This()->IsFunction()) return type_error(iso, "Function.prototype.toString requires that 'this' be a Function");
  Local<v8::Function> f = info.This().As<v8::Function>();
  Local<v8::String> text;
  if (!f->FunctionProtoToString(iso->GetCurrentContext()).ToLocal(&text)) return;
  if (!is_own_code(f)) return info.GetReturnValue().Set(text);
  char start[4] = {};
  text->WriteUtf8V2(iso, start, sizeof start);
  v8::String::Utf8Value name(iso, f->GetDebugName());
  std::string known(*name ? *name : "", size_t(name.length()));
  bool is_half = !memcmp(start, "get ", 4) || !memcmp(start, "set ", 4);
  if (is_half && known.compare(0, 4, start, 4)) known.insert(0, start, 4);
  info.GetReturnValue().Set(literal(iso, "function " + known + "() { [native code] }"));
}
void hide_sources(nt_v8_rt *rt, Local<v8::Context> cx) {
  v8::Isolate *iso = rt->iso;
  Local<Value> any, prototype;
  Local<v8::Function> f;
  Local<v8::FunctionTemplate> t = v8::FunctionTemplate::New(iso, native_text, {}, {}, 0, v8::ConstructorBehavior::kThrow);
  t->SetClassName(literal(iso, "toString"));
  if (!cx->Global()->Get(cx, literal(iso, "Function")).ToLocal(&any) || !any.As<v8::Object>()->Get(cx, literal(iso, "prototype")).ToLocal(&prototype)) return;
  if (t->GetFunction(cx).ToLocal(&f)) (void)prototype.As<v8::Object>()->DefineOwnProperty(cx, literal(iso, "toString"), f, v8::DontEnum);
}
Local<v8::Context> new_context(nt_v8_rt *rt, v8::MaybeLocal<Value> window = {}, bool worker = false) {
  if (rt->snapshot && !worker) {
    Local<v8::Context> cx;
    if (!v8::Context::FromSnapshot(rt->iso, 0, {}, nullptr, window).ToLocal(&cx)) nt_die("no memory for another world");
    return cx;
  }
  Local<v8::Context> cx = v8::Context::New(rt->iso, nullptr, worker ? worker_template(rt) : global_template(rt), window);
  if (cx.IsEmpty()) nt_die("no memory for another world");
  hide_sources(rt, cx);
  if (rt->window >= 0) {
    // The document's comes with its wrapper.
    for (const char *name : {"window", "self", "frames", "document"}) {
      Local<Value> v = cx->Global();
      if (!strcmp(name, "document")) v = v8::Undefined(rt->iso);
      (void)cx->Global()->SetPrivate(cx, constant_key(rt->iso, name), v);
    }
    Local<v8::Function> own;
    Local<Value> proto;
    if (!worker && template_of(rt, size_t(rt->window))->GetFunction(cx).ToLocal(&own) && own->Get(cx, literal(rt->iso, "prototype")).ToLocal(&proto) &&
        proto->IsObject() && proto.As<v8::Object>()->GetPrototype()->IsObject())
      (void)proto.As<v8::Object>()->GetPrototype().As<v8::Object>()->Delete(cx, literal(rt->iso, "constructor"));
    for (const char *name : kOriginals) {
      Local<Value> from = cx->Global(), v;
      if (!strcmp(name, "error") && !cx->Global()->Get(cx, literal(rt->iso, "console")).ToLocal(&from)) continue;
      if (from->IsObject() && from.As<v8::Object>()->Get(cx, literal(rt->iso, name)).ToLocal(&v)) (void)cx->Global()->SetPrivate(cx, constant_key(rt->iso, name), v);
    }
  }
  return cx;
}

}  // namespace

Local<Value> nt_value(nt_v8_rt *rt, nt_v8_val v) { return value(rt, v); }
nt_v8_val nt_make(nt_v8_rt *rt, Local<Value> v) { return make(rt, v); }
bool nt_is_dom_exception(Local<Value> v) { return v->IsObject() && !is_wrapper(v.As<v8::Object>()) && v.As<v8::Object>()->InternalFieldCount() == kErrorFields; }
bool nt_node_of(const Value *v, nt_v8_node *out) {
  if (!v) return false;
  Local<Value> l;
  memcpy(static_cast<void *>(&l), &v, sizeof v);
  if (!l->IsObject() || !is_wrapper(l.As<v8::Object>())) return false;
  Local<v8::Object> o = l.As<v8::Object>();
  const Identity *who = identity(v8::Isolate::GetCurrent(), o);
  if (!who || !who->is_node) return false;
  *out = {who->id, who->extra};
  return true;
}

void nt_describe(nt_v8_rt *rt, Local<v8::Context> cx, Local<Value> v, nt_v8_page *page, uint32_t *world, nt_v8_arg *o) {
  World *w = world_of(cx);
  if (!w || !v->IsObject() || !is_wrapper(v.As<v8::Object>())) return;
  *page = w->group->page;
  *world = w->id;
  *o = {NT_V8_UNDEFINED, 0, 0, 0, 0, make(rt, v)};
  describe_wrapper(rt->iso, v.As<v8::Object>(), *o);
}

void nt_die(const char *text) {
  fprintf(stderr, "nosferatab: v8 shim misused: %s\n", text);
  abort();
}
// What waits from now on are notes, if it isn't already. The loan stays right for all but the nodes of Fresh.
void nt_begin_notes(nt_v8_rt *rt, World *w) {
  Waiting &q = rt->waiting;
  if (!q.notes) rt->handed = 0;
  if (rt->loan.owner) rt->noted = rt->loan;
  else if (!q.notes) rt->noted = {};
  q.world = w;
  q.notes = true;
  // They move no focus either.
  Loan next;
  next.states = rt->loan.states;
  rt->loan = next;
}
void nt_send_waiting(nt_v8_rt *rt) {
  Waiting &q = rt->waiting;
  size_t n = q.count, text_len = q.text_len;
  // The host runs no script now, so nothing is added while it reads.
  q.count = q.text_len = 0;
  q.notes = q.mixed = false;
  nt_v8_call call{rt, rt->user, q.world->group->page, q.world->id, NT_V8_WAITING, {}};
  Frame *outer = rt->frame;
  rt->frame = nullptr;  // nobody waits for an answer
  if (!rt->host(&call, q.records.get(), n, reinterpret_cast<const uint8_t *>(q.text.get()), text_len)) {
    rt->broken = int64_t(q.world->group->id);
    rt->iso->TerminateExecution();  // scripts notice at their next loop or call
  }
  rt->frame = outer;
}
static void fill_world(nt_v8_rt *rt, World *w, World *heir = nullptr);
// Runtimes that have an isolate, on all threads.
static std::atomic<size_t> g_isolates{0};
World *nt_world(nt_v8_rt *rt, uint32_t id) {
  if (id >= rt->worlds.size() || !rt->worlds[id]) nt_die("the world is not open");
  World *w = rt->worlds[id].get();
  if (w->context.IsEmpty()) fill_world(rt, w);
  return w;
}
Group *group_at(nt_v8_rt *rt, uint32_t id) {
  auto g = rt->groups.find(id);
  return g == rt->groups.end() ? nullptr : g->second.get();
}

// What every operation that can throw starts with.
#define NT_TRY(rt, world)                       \
  Enter enter(rt);                              \
  v8::Isolate *iso = (rt)->iso;                 \
  World *w = nt_world(rt, world);               \
  Local<v8::Context> cx = w->context.Get(iso);  \
  v8::Context::Scope in_context(cx);            \
  v8::TryCatch tc(iso)

World *nt_running_world(v8::Isolate *iso) { return iso->InContext() ? world_of(iso->GetCurrentContext()) : nullptr; }
void nt_report_stop(nt_v8_rt *rt, uint32_t ms, const char *text) {
  v8::Isolate *iso = rt->iso;
  v8::HandleScope hs(iso);
  World *w = nt_running_world(iso);
  if (!w) return;
  Report r;
  r.kind = 3;
  r.world = ms;
  Failure &f = r.failure;
  f.message = text;
  Local<v8::StackTrace> trace = v8::StackTrace::CurrentStackTrace(iso, 1, v8::StackTrace::kDetailed);
  if (trace->GetFrameCount()) {
    Local<v8::StackFrame> top = trace->GetFrame(iso, 0);
    if (Local<v8::String> s = top->GetScriptNameOrSourceURL(); !s.IsEmpty()) f.url = utf8(iso, s);
    if (Local<v8::String> s = top->GetFunctionName(); !s.IsEmpty()) f.stack = utf8(iso, s);
    f.line = uint32_t(top->GetLineNumber());
    f.column = uint32_t(top->GetColumn());
  }
  w->group->reports.push_back(std::move(r));
}

static size_t heap_size(nt_v8_rt *rt) {
  v8::HeapStatistics h;
  rt->iso->GetHeapStatistics(&h);
  return h.used_heap_size() + h.external_memory();
}

// All sources together stay below the first number, or below the second while they are recorded.
static constexpr size_t kLongScript = NT_V8_LONG_SCRIPT, kKnownScripts = 16 << 20, kRecordedScripts = 256 << 20;
// What a short one costs besides its text, about, in the same measure.
static constexpr size_t kKnownCost = 1 << 10;

void KnownScripts::forget_first() {
  auto [i, end] = by_url.equal_range(all.front().url);
  while (i != end && i->second != all.begin()) ++i;
  by_url.erase(i);
  units -= all.front().units + kKnownCost;
  all.pop_front();
}
// `shared` is that of `text`, if it has one. `world` is where a module goes, and 0 for a script.
static Known *find_known(nt_v8_rt *rt, const std::shared_ptr<const SharedText> &shared, std::string_view text, std::string_view url, uint32_t line, uint32_t terms, bool module, uint32_t world) {
  // A debugger hears only of what is compiled. A recording has to compile modules, or they keep to themselves
  // which functions ran.
  if (rt->shows_sources || (module && nt_recording())) return nullptr;
  auto [i, end] = rt->known.by_url.equal_range(url);
  for (; i != end; ++i) {
    Known &k = *i->second;
    // Two equal modules of one page have nothing in common, not even the arrays of their template strings.
    if (k.script.IsEmpty() != module || k.line != line || k.terms != terms || k.text != shared || (!shared && k.own != text) || (module && k.world == world)) continue;
    k.world = world;
    rt->known.all.splice(rt->known.all.end(), rt->known.all, i->second);
    return &k;
  }
  return nullptr;
}
static void know(nt_v8_rt *rt, std::shared_ptr<const SharedText> shared, std::string_view text, Local<v8::String> source, std::string_view url, uint32_t line, uint32_t terms, Local<v8::UnboundScript> script, Local<v8::UnboundModuleScript> module, uint32_t world, bool is_saved) {
  size_t units = size_t(source->Length());
  // V8 finds short scripts by itself.
  if (units < kLongScript && (nt_recording() || module.IsEmpty())) return;
  KnownScripts &known = rt->known;
  std::string own(shared ? std::string_view() : text);
  known.all.push_back({std::move(shared), std::move(own), std::string(url), line, terms, world, units, {}, v8::Global<v8::UnboundScript>(rt->iso, script), v8::Global<v8::UnboundModuleScript>(rt->iso, module)});
  if (nt_recording()) known.all.back().source.Reset(rt->iso, source);
  known.all.back().is_saved = is_saved;
  known.by_url.emplace(known.all.back().url, std::prev(known.all.end()));
  known.units += units + kKnownCost;
  while (known.units > (nt_recording() ? kRecordedScripts : kKnownScripts)) known.forget_first();
}

#ifdef __linux__
static std::string small_file(const std::string &path) {
  char bytes[4096];
  int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
  ssize_t n = fd < 0 ? 0 : read(fd, bytes, sizeof bytes);
  if (fd >= 0) close(fd);
  return {bytes, size_t(std::max<ssize_t>(n, 0))};
}
#endif
// How many processors this process may keep busy: fewer than the machine has when it is bound to some, or when a
// container gives it a share of time. The first call reads files that the sandbox closes later.
int nt_cores() {
  static const int all = [] {
    int n = int(sysconf(_SC_NPROCESSORS_ONLN));
#ifdef __linux__
    cpu_set_t mine;
    if (!sched_getaffinity(0, sizeof mine, &mine)) n = std::min(n, CPU_COUNT(&mine));
    // Version 2 names one group, version 1 one for each kind of limit. A limit further up counts too. Inside a
    // container the name can be the one outside, of which only the top is there.
    std::string groups = small_file("/proc/self/cgroup");
    for (size_t from = 0, end; (end = groups.find('\n', from)) != groups.npos; from = end + 1) {
      std::string line = groups.substr(from, end - from);
      size_t a = line.find(':'), b = a == line.npos ? a : line.find(':', a + 1);
      if (b == line.npos) continue;
      std::string kinds = ',' + line.substr(a + 1, b - a - 1) + ',', at = line.substr(b + 1);
      bool is_new = kinds == ",,";
      if (!is_new && kinds.find(",cpu,") == kinds.npos) continue;
      for (;;) {
        std::string group = (is_new ? "/sys/fs/cgroup" : "/sys/fs/cgroup/cpu") + at + '/';
        std::string limit = is_new ? small_file(group + "cpu.max") : small_file(group + "cpu.cfs_quota_us") + ' ' + small_file(group + "cpu.cfs_period_us");
        // Without a limit it says "max" or -1.
        char *rest = nullptr;
        long quota = strtol(limit.c_str(), &rest, 10), period = strtol(rest, nullptr, 10);
        if (quota > 0 && period > 0) n = std::min(n, int(std::min((quota + period - 1) / period, 4096L)));
        if (at.empty()) break;
        at.resize(std::min(at.rfind('/'), at.size() - 1));
      }
    }
#endif
    return std::max(n, 1);
  }();
  return all;
}

#if defined __linux__ && defined __x86_64__
// Abseil's own measures the processor's clock in the first isolate's start, where V8's profiler asks for it to have it
// ready for a signal: it sleeps for 1 ms, then 2 ms, until two results agree. Nothing needs the exact number: V8 throws it
// away, and a lock that waits for long looks at its thread's priority again after about so many ticks.
// native/deps/build.sh makes this one win.
namespace absl::base_internal {
double NominalCPUFrequency();
double NominalCPUFrequency() { return 2.5e9; }
}  // namespace absl::base_internal
#endif

// ICU's, which V8 has inside. The number is that of its version.
const char *nt_own_locale() NT_SYMBOL("uloc_getDefault_78");

#ifdef __GLIBC__
// V8's compilers take and free whole megabytes of 8 to 32 KB on threads of their own. glibc would give each of up to
// 8 threads for a core a heap that keeps them. Superset's tests need 1.4 GB at the peak with three heaps and 1.1 with one, and
// three save Base UI's, which keep three pages busy, 3% of the time at most: small blocks come from a store of each thread.
static void share_heaps() {
  mallopt(M_ARENA_MAX, 1);
  mallopt(M_TRIM_THRESHOLD, 256 << 10);
}
#endif

extern "C" {

int32_t nt_v8_cores(void) { return nt_cores(); }
void nt_v8_init(const uint8_t *flags, size_t flags_len, int32_t workers) {
  static std::once_flag once;
  std::call_once(once, [&] {
#ifdef __GLIBC__
    share_heaps();
#endif
    // Scripts see no SharedArrayBuffer until nt_v8_share_memory.
    v8::V8::SetFlagsFromString("--enable-sharedarraybuffer-per-context");
    // V8 leaves line numbers out when it compiles, and compiles again to find them for the stack of an error.
    // For a function that spans a whole bundle that is the bundle, and frameworks make errors that nobody reads.
    v8::V8::SetFlagsFromString("--no-enable-lazy-source-positions");
    // Here for every way to start V8, since bytecode is only good for the settings that it was made with.
    // V8 begins with half a megabyte for new objects, so a page's own were copied by some small
    // collections before it closed. With 4 MB they are garbage by then. V8 takes the memory as it fills.
    // Objects whose like all lived go straight to the old generation, but only after three collections in a row
    // that found garbage: see native/deps/v8/patches/pretenure-later.patch.
    // Pages that a collection empties go back to the system after 2 to 4 s, not 8 to 16. A busy page
    // collects every few seconds and would hold as many empty pages as full ones. See also nt_v8_empty_pool.
    // V8's threads would run a task each to free what they compiled with. The page's own thread does it as cheaply.
    // V8 remembers which functions it optimized, and does so again after 30 calls in each new frame, although code and
    // feedback of the last one are gone. A suite with a frame per file compiled the same functions 11 times over. So a
    // frame earns it anew, after 1,000 calls as on Android, not 400. Loops still count for themselves.
    v8::V8::SetFlagsFromString("--min-semi-space-size=4 --pretenuring-scavenges=3 --memory-pool-timeout=2 --no-maglev-destroy-on-background "
                               "--no-profile-guided-optimization --invocation-count-for-maglev=1000");
    if (flags_len) v8::V8::SetFlagsFromString(reinterpret_cast<const char *>(flags), flags_len);
#ifdef __linux__
    // Threads take over how their maker is scheduled. A batch thread doesn't push another off its core when it wakes up,
    // so V8's helpers don't interrupt pages. Where that isn't allowed, all stays as it is.
    sched_param none{};
    bool is_batch = sched_getscheduler(0) == SCHED_OTHER && sched_setscheduler(0, SCHED_BATCH, &none) == 0;
#endif
    g_platform = v8__Platform__NewUnprotectedDefaultPlatform(workers ? workers : std::min(nt_cores(), 16), false);
#ifdef __linux__
    if (is_batch) sched_setscheduler(0, SCHED_OTHER, &none);
#endif
    take_over_clock(g_platform);
#ifdef __linux__
    // Else V8 opens /dev/urandom over a hundred times at every start.
    v8::V8::SetEntropySource([](unsigned char *out, size_t len) { return getrandom(out, len, 0) == static_cast<ssize_t>(len); });
#endif
    v8::V8::InitializePlatform(g_platform);
    v8::V8::Initialize();
    g_allocator = new Buffers(v8__ArrayBuffer__Allocator__NewDefaultAllocator());
  });
}

void nt_v8_init_early(void) {
  // What V8 needs once in a process takes 1 ms, and the first runtime waits for whatever is left of it.
  std::thread([] { nt_v8_init(nullptr, 0, 0); }).detach();
}

static uint64_t steady_ns() {
  return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}
static uint64_t used_bytes(v8::Isolate *iso) {
  v8::HeapStatistics h;
  iso->GetHeapStatistics(&h);
  return h.used_heap_size();
}
static const v8::GCType kStops = v8::GCType(v8::kGCTypeScavenge | v8::kGCTypeMinorMarkSweep | v8::kGCTypeMarkSweepCompact);
// Enough for a very long task. The engine takes them after every task.
static const size_t kMaxCollections = 4096;
// The nodes and styles that go with so many objects leave malloc with several times as much.
static constexpr uint64_t kMuch = 16 << 20;
// So much more outside of V8 is worth a collection.
static constexpr int64_t kHeavy = 32 << 20;
static void collection_begins(v8::Isolate *iso, v8::GCType type, v8::GCCallbackFlags, void *data) {
  auto *rt = static_cast<nt_v8_rt *>(data);
  rt->collecting = {steady_ns(), 0, used_bytes(iso), 0, type == v8::kGCTypeMarkSweepCompact, 0};
}
static constexpr size_t kSmallHeap = 40 << 20;
// After a collection for closed worlds that left `size`. V8's threads may have held one of them, and where that kept
// more than `enough`, the next pause or the next world that closes tries once more. `clean` was the size before.
static void judge_worlds(nt_v8_rt *rt, size_t size, size_t enough, size_t clean) {
  // Which V8 held twice, it holds for good or for long.
  std::erase_if(rt->closed, [](auto &c) { return c.context.IsEmpty() || std::exchange(c.tried, true); });
  rt->litter = !rt->closed.empty();
  rt->is_held = rt->litter && size >= enough && !rt->is_held;
  rt->unlittered = rt->is_held ? clean : size;
  // Pages that opened together, before their scripts were compiled, would each seem to have left those.
  bool is_poor = rt->collecting.after > rt->collecting.before / 4 * 3;
  rt->kept = is_poor && size < kSmallHeap ? size : 0;
  rt->bare = std::min(rt->bare, size);
}
// A frugal V8 collects the old generation each time that it has grown by a tenth to a third. With 12 MB that is after
// every 2 to 4 MB, twice a second for a page of small tests, and saves next to nothing. So only large heaps are frugal.
static constexpr uint64_t kLargeHeap = 16 << 20;
static void save_if_large(nt_v8_rt *rt, uint64_t used) { rt->iso->SetMemorySaverMode(rt->saves_memory && used > kLargeHeap); }
#ifdef __GLIBC__
// glibc keeps what is freed between blocks in use. V8's parsers and compilers and a closed page leave 50 to 100 MB of that
// in a large app, which go back here a moment after a collection, once V8's threads have swept. No page waits for it.
static std::atomic<bool> g_trims;
static constexpr size_t kLoose = 8 << 20;
static void *trim_later(void *) {
  sched_param none{};
  sched_setscheduler(0, SCHED_BATCH, &none);
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  g_trims = false;
  if (mallinfo2().fordblks > kLoose) malloc_trim(0);
  return nullptr;
}
static void trim_soon() {
  if (g_trims.exchange(true)) return;
  pthread_attr_t how;
  pthread_attr_init(&how);
  pthread_attr_setdetachstate(&how, PTHREAD_CREATE_DETACHED);
  pthread_t t;
  if (pthread_create(&t, &how, trim_later, nullptr)) g_trims = false;
  pthread_attr_destroy(&how);
}
#endif
// V8 lets a large heap grow to four times what was alive, hundreds of MB, before it collects all of it. An app that makes its
// rows anew for each view gets there with most of it garbage. So a collection begins once as much as was alive has come on
// top, and at least kPile. React holds the rows that it has replaced until it renders again, and one that began at once
// found them alive in half of all runs, so it waits for kSettled. And it costs the page some 100 ms of marking, which one
// that makes as much all the time would pay for again and again: so each load of a page has one such collection, and then
// there is one in kEarly at most. Marking takes as long as what is alive is large: TanStack Table with 900 MB alive paid 1.5 s of
// processor time for a quarter less. So none of this happens once more than kLight is alive. V8's own go on as before.
static constexpr size_t kPile = 128 << 20, kLight = 256 << 20;
// With up to kFew alive marking takes 5 to 20 ms, mostly on other threads, so there it may come after every kLitter and
// in the middle of a driver's commands. An agent's snapshots of a long document leave that much once V8 has learned to
// make their objects in the old generation, and its own first collection came after 110 MB of them. But a chart with 5,000
// points is as large and all alive, and marking it takes 240 ms. So this needs a collection since the load that found most
// of the heap dead, and no more than kSmall.
static constexpr size_t kFew = 32 << 20, kLitter = 16 << 20, kSmall = 64 << 20;
static constexpr uint64_t kSettled = 250'000'000, kEarly = 5'000'000'000;
static void marking_begins(v8::Isolate *, v8::GCType, v8::GCCallbackFlags, void *data) {
  auto *rt = static_cast<nt_v8_rt *>(data);
  rt->is_marking = true;
  rt->piled_at = 0;
}
static void collection_ends(v8::Isolate *iso, v8::GCType type, v8::GCCallbackFlags, void *data) {
  auto *rt = static_cast<nt_v8_rt *>(data);
  if (type == v8::kGCTypeMarkSweepCompact) rt->patient_until = 0;
  rt->collecting.after = used_bytes(iso);
  save_if_large(rt, rt->collecting.after);
  if (type == v8::kGCTypeMarkSweepCompact) {
    rt->is_marking = false;
    rt->is_littered = false;
    rt->is_messy = rt->is_emptied = rt->collecting.before > std::max(rt->collecting.after + kLitter, 3 * rt->collecting.after);
    rt->has_collected = true;
    rt->left = heap_size(rt);
    rt->kept = std::min(rt->kept, rt->left);
    rt->piled_at = 0;
#ifdef __GLIBC__
    trim_soon();
#endif
    if (size_t enough = std::exchange(rt->clears, 0)) judge_worlds(rt, rt->left, enough, rt->unlittered);
  } else if (!rt->is_marking) {
    rt->piled_at = rt->left <= kLight && rt->collecting.after > rt->left + std::max(kPile, rt->left) ? steady_ns() : 0;
    rt->is_littered = rt->is_messy && rt->left <= kFew && rt->collecting.after <= kSmall && rt->collecting.after > rt->left + std::max(kLitter, rt->left);
  }
  if (rt->collecting.before >= rt->collecting.after + kMuch) rt->dropped_much = true;
  // What went lay there before the open worlds came. A full one takes closed worlds along too, whose heap was `unlittered`.
  size_t rest = heap_size(rt);
  if (type == v8::kGCTypeMarkSweepCompact) rest = std::min(rest, rt->unlittered);
  for (auto &[id, g] : rt->groups)
    for (World *w : g->worlds) w->born = std::min(w->born, rest);
  rt->has_pool = true;
  if (rt->collections.size() >= kMaxCollections) return;
  rt->collecting.ended = steady_ns();
  rt->collections.push_back(rt->collecting);
}
int32_t nt_v8_take_collection(nt_v8_rt *rt, nt_v8_collection *o) {
  if (rt->collections.empty()) return 0;
  uint64_t now = steady_ns();
  *o = rt->collections.front();
  rt->collections.pop_front();
  o->began = now - o->began;
  o->ended = now - o->ended;
  return 1;
}

nt_v8_rt *nt_v8_rt_new(nt_v8_host host, uint64_t user, uint64_t heap_limit) {
  auto *rt = new nt_v8_rt;
  rt->host = host;
  rt->user = user;
  rt->heap_limit = heap_limit;
  return rt;
}
}  // extern "C"

// Notes who gave code to a world that watches for it. `what` says which kind it was.
static void note_tried(v8::Isolate *iso, World *w, std::string what) {
  if (!w || w->barred.size() >= 100) return;
  Local<v8::StackTrace> trace = v8::StackTrace::CurrentStackTrace(iso, 1, v8::StackTrace::kDetailed);
  Tried p;
  if (trace->GetFrameCount()) {
    Local<v8::StackFrame> f = trace->GetFrame(iso, 0);
    Local<v8::String> url = f->GetScriptNameOrSourceURL();
    p = {url.IsEmpty() ? "" : utf8(iso, url), f->GetLineNumber(), f->GetColumn(), {}};
  }
  p.what = std::move(what);
  w->barred.push_back(std::move(p));
}
static bool wasm_allowed(Local<v8::Context> cx, Local<v8::String>) {
  World *w = world_of(cx);
  if (!w) return true;
  if (w->bars_wasm || w->watches_wasm) note_tried(v8::Isolate::GetCurrent(), w, "wasm");
  return !w->bars_wasm;
}

// `WebAssembly.compileStreaming` and `instantiateStreaming`. V8 has them only for embedders that share its C++
// library, so these read the whole answer first. The messages are those of Blink's v8_wasm_response_extensions.cc.
static const char kWasmStreams[] = R"js((name) => {
  const { compile, instantiate } = WebAssembly, start = `Failed to execute '${name === 'compileStreaming' ? 'compile' : 'instantiate'}' on 'WebAssembly': `;
  const read = async source => {
    const r = await source;
    if (!(r instanceof Response)) throw new TypeError(start + 'An argument must be provided, which must be a Response or Promise<Response> object');
    if (!r.ok) throw new TypeError(start + 'HTTP status code is not ok');
    if ((r.headers.get('content-type') ?? '').toLowerCase() !== 'application/wasm') throw new TypeError(start + "Incorrect response MIME type. Expected 'application/wasm'.");
    if (r.bodyUsed || r.body?.locked) throw new TypeError(start + 'Cannot compile WebAssembly.Module from an already read Response');
    return r.arrayBuffer();
  };
  return name === 'compileStreaming' ? { async compileStreaming(source) { return compile(await read(source)); } }[name]
    : { async instantiateStreaming(source, imports = undefined) { return instantiate(await read(source), imports); } }[name];
})js";
static void wasm_stream(Local<v8::Name> name, const v8::PropertyCallbackInfo<Value> &info) {
  v8::Isolate *iso = info.GetIsolate();
  Local<v8::Context> cx = iso->GetCurrentContext();
  Local<v8::Script> script;
  Local<Value> make, made, args[] = {name};
  if (v8::Script::Compile(cx, v8::String::NewFromUtf8Literal(iso, kWasmStreams)).ToLocal(&script) && script->Run(cx).ToLocal(&make) &&
      make.As<v8::Function>()->Call(cx, v8::Undefined(iso), 1, args).ToLocal(&made))
    info.GetReturnValue().Set(made);
}
static void add_wasm_streams(v8::Isolate *iso, Local<v8::Context> cx) {
  Local<Value> wasm;
  if (!cx->Global()->Get(cx, v8::String::NewFromUtf8Literal(iso, "WebAssembly")).ToLocal(&wasm) || !wasm->IsObject()) return;
  (void)wasm.As<v8::Object>()->SetLazyDataProperty(cx, v8::String::NewFromUtf8Literal(iso, "compileStreaming"), wasm_stream);
  (void)wasm.As<v8::Object>()->SetLazyDataProperty(cx, v8::String::NewFromUtf8Literal(iso, "instantiateStreaming"), wasm_stream);
}

// V8 asks this only about what is no string. After Blink's CodeGenerationCheckCallbackInMainThread.
static Local<v8::Private> code_key(v8::Isolate *iso) { return v8::Private::ForApi(iso, v8::String::NewFromUtf8Literal(iso, "nt.code")); }
static v8::ModifyCodeGenerationFromStringsResult code_of(Local<v8::Context> cx, Local<Value> source, bool code_like) {
  v8::Isolate *iso = v8::Isolate::GetCurrent();
  Local<Value> text;
  bool marked = source->IsObject() && source.As<v8::Object>()->GetPrivate(cx, code_key(iso)).ToLocal(&text) && text->IsString();
  if (!cx->IsCodeGenerationFromStringsAllowed() && (marked || source->IsString())) {
    World *w = world_of(cx);
    if (w && !w->trust.IsEmpty() && !marked && !code_like) {
      // Asks what `nt_v8_code_trust` left. Whatever its policy throws, the caller gets an EvalError.
      v8::TryCatch tries(iso);
      Local<Value> args[] = {v8::String::NewFromUtf8Literal(iso, "code"), source}, vetted;
      if (!w->trust.Get(iso)->Call(cx, v8::Undefined(iso), 2, args).ToLocal(&vetted) || !vetted->StrictEquals(source)) return {false, {}};
    }
    // The longest sample that a report can have.
    Local<v8::String> whole = marked ? text.As<v8::String>() : source.As<v8::String>();
    uint16_t start[40];
    uint32_t n = std::min(whole->Length(), 40);
    whole->WriteV2(iso, 0, n, start);
    if (n && (start[n - 1] & 0xfc00) == 0xd800) n--;
    Local<v8::String> sample;
    if (!v8::String::NewFromTwoByte(iso, start, v8::NewStringType::kNormal, int(n)).ToLocal(&sample)) sample = v8::String::Empty(iso);
    note_tried(iso, w, "text " + utf8(iso, sample));
    if (w && w->bars_code) return {false, {}};
  }
  if (marked) return {true, text.As<v8::String>()};
  return {true, {}};
}

static bool shares_memory(Local<v8::Context> cx) {
  const World *w = world_of(cx);
  return w && w->shares_memory;
}
void nt_wake(nt_v8_rt *rt) {
  nt_v8_init(nullptr, 0, 0);
  v8::Isolate::CreateParams params;
  params.array_buffer_allocator = g_allocator;
  // As in Chromium. V8's own defaults are for small machines: they end a page at 1.4 GB, and collect
  // a heavy one twice as often.
  params.constraints.ConfigureDefaults(uint64_t(sysconf(_SC_PHYS_PAGES)) * uint64_t(sysconf(_SC_PAGESIZE)), 0);
  // Objects that two updates of a heavy dashboard make, 40 MB, fit in 64 MB for new ones but not in V8's
  // 32, so they die before they are moved to the old. It grows from 4 MB only while much survives. The
  // number counts both halves, and large objects as a third.
  params.constraints.set_max_young_generation_size_in_bytes(size_t(3 * 64) << 20);
  if (rt->heap_limit) params.constraints.ConfigureDefaultsFromHeapSize(0, size_t(rt->heap_limit));
  // Compressed pointers reach 4 GB. The rest is for a script that has to be stopped, see `near_limit`.
  params.constraints.set_max_old_generation_size_in_bytes(std::min(params.constraints.max_old_generation_size_in_bytes(), size_t(3) << 30));
  params.external_references = references();
  const Kept *kept = nullptr;
  if (const Snapshot *s = rt->recorder ? nullptr : usable_snapshot(rt)) {
    kept = reinterpret_cast<const Kept *>(s + 1);
    size_t head = sizeof *s + s->interfaces * sizeof *kept;
    rt->blob = {g_snapshot.data + head, int(size_t(g_snapshot.raw_size) - head)};
    params.snapshot_blob = &rt->blob;
    rt->snapshot = s;
  }
  g_isolates++;
  if (rt->recorder) {
    rt->recorder = new v8::SnapshotCreator(params);
    rt->iso = rt->recorder->GetIsolate();
  } else {
    rt->iso = v8::Isolate::New(params);
  }
  v8::Isolate::Scope is(rt->iso);
  v8::HandleScope hs(rt->iso);
  rt->iso->SetData(0, rt);
  for (size_t i = 0; kept && i < rt->interfaces.size(); i++) {
    if (!kept[i].tmpl) continue;
    rt->interfaces[i].tmpl.Reset(rt->iso, rt->iso->GetDataFromSnapshotOnce<v8::FunctionTemplate>(kept[i].tmpl - 1).ToLocalChecked());
    classify(rt, i);
  }
  rt->has_global = kept;
  rt->iso->SetMicrotasksPolicy(v8::MicrotasksPolicy::kExplicit);
  rt->iso->SetPromiseRejectCallback(rejected);
  rt->iso->SetFailedAccessCheckCallbackFunction(refuse_access);
  // V8 can't write a listener down.
  if (!rt->recorder) rt->iso->AddMessageListener(uncaught_error);
  // No page may block, nor a worker on the thread of its page.
  rt->iso->SetAllowAtomicsWait(rt->may_wait);
  rt->iso->SetSharedArrayBufferConstructorEnabledCallback(shares_memory);
  rt->iso->SetHostImportModuleDynamicallyCallback(import_dynamic);
  rt->iso->SetModifyCodeGenerationFromStringsCallback(code_of);
  rt->iso->SetAllowWasmCodeGenerationCallback(wasm_allowed);
  rt->iso->SetHostInitializeImportMetaObjectCallback(import_meta);
  rt->iso->SetIsJSApiWrapperNativeErrorCallback(is_error_object);
  nt_watch_add(rt);
  if (!rt->recorder) {
    rt->iso->AddGCPrologueCallback(collection_begins, rt, kStops);
    rt->iso->AddGCEpilogueCallback(collection_ends, rt, kStops);
    rt->iso->AddGCPrologueCallback(marking_begins, rt, v8::kGCTypeIncrementalMarking);
  }
}

extern "C" {

void nt_v8_rt_free(nt_v8_rt *rt) {
  if (!rt) return;
  if (rt->frame) nt_die("a runtime was freed inside a host call");
  nt_watch_remove(rt);
  rt->ends = true;  // nothing is worth collecting any more
  for (size_t i = 0; i < rt->worlds.size(); i++) nt_v8_world_close(rt, uint32_t(i));
  nt_ahead_end(rt);
  nt_inspector_free(rt);
  nt_sources_end(rt);
  // Every handle goes before the isolate.
  v8::Isolate *iso = rt->iso;
  if (iso) {
    iso->RemoveGCPrologueCallback(collection_begins, rt);
    iso->RemoveGCEpilogueCallback(collection_ends, rt);
    iso->RemoveGCPrologueCallback(marking_begins, rt);
  }
  // V8's threads may still optimize a script, and read Method::fast for that until Dispose has ended them.
  std::deque<Method> methods = std::move(rt->methods);
  bool is_in = rt->is_in;
  delete rt;
  if (!iso) return;
  if (is_in) iso->Exit();
  v8__Platform__NotifyIsolateShutdown(g_platform, iso);
  iso->Dispose();
  g_isolates--;
}
void nt_v8_set_user(nt_v8_rt *rt, uint64_t user) { rt->user = user; }
void nt_v8_stay(nt_v8_rt *rt) { rt->stays = true; }
void nt_v8_give_way(nt_v8_rt *rt, uint64_t ns) { rt->quiet_until = steady_ns() + ns; }
uint64_t nt_v8_gives_way(nt_v8_rt *rt) {
  uint64_t until = std::min(rt->patient_until, rt->quiet_until);
  if (!until) return 0;
  uint64_t now = steady_ns();
  return now < until ? until - now : 0;
}
void nt_forget_tenured(void *heap, uint8_t is_old)
    NT_SYMBOL("_ZN2v88internal4Heap36ResetAllAllocationSitesDependentCodeENS0_14AllocationTypeE");
// V8 takes its decision to make objects in the old generation back where it finds less than a tenth of that alive. An agent's
// snapshot is alive while it is made, garbage right after, and a small page beside it keeps more than a tenth. So here a third
// is enough. The heap lies in the isolate, and its second field leads back. NT_V8_BUILD's next version may move it.
int32_t nt_v8_forget_tenured(nt_v8_rt *rt) {
  static constexpr size_t kHeap = 0xfca0;
  if (!rt->iso) return 0;
  v8::Isolate::Scope is(rt->iso);
  char *heap = reinterpret_cast<char *>(rt->iso) + kHeap;
  if (*reinterpret_cast<v8::Isolate **>(heap + sizeof(void *)) != rt->iso) return 0;
  nt_forget_tenured(heap, 1);
  return 1;
}
int32_t nt_v8_pump(nt_v8_rt *rt, int32_t max) {
  if (!rt->iso) return 0;
  if (std::exchange(rt->is_emptied, false) && rt->left <= kFew) {
    nt_v8_forget_tenured(rt);
    // V8 keeps the pages for new objects, of which a page with so little alive needs few.
    nt_v8_empty_pool(rt);
  }
  if (rt->is_littered && !rt->is_loading && !rt->is_marking && steady_ns() >= rt->next_sweep) {
    rt->next_sweep = steady_ns() + kSettled;
    nt_v8_start_marking(rt);
  }
  if (nt_v8_gives_way(rt)) return 0;
  if (rt->piled_at && !rt->is_loading && nt_cores() > 1 && steady_ns() >= std::max(rt->piled_at + kSettled, rt->next_early)) {
    rt->piled_at = 0;
    rt->next_early = steady_ns() + kEarly;
    nt_v8_start_marking(rt);
  }
  int32_t n = 0;
  // Each task is a turn of its own for the watcher, since it can run scripts: those of a FinalizationRegistry.
  for (bool more = true; more && n < max;) {
    Enter e(rt);
    more = v8__Platform__PumpMessageLoop(g_platform, rt->iso, false);
    n += more;
    if (rt->watch.stopped) return n;
  }
  // WebAssembly compiles on other threads, and nothing says when they are done.
  if (!n && rt->iso->HasPendingBackgroundTasks()) {
    std::this_thread::sleep_for(std::chrono::microseconds(200));
    n = 1;
  }
  return n;
}
int32_t nt_v8_run_task(nt_v8_rt *rt) {
  if (!rt->iso) return 0;
  Enter e(rt);
  return v8__Platform__PumpMessageLoop(g_platform, rt->iso, false);
}
int64_t nt_v8_take_broken(nt_v8_rt *rt) { return std::exchange(rt->broken, -1); }
void nt_v8_terminate(nt_v8_rt *rt) { if (rt->iso) rt->iso->TerminateExecution(); }
void nt_v8_save_memory(nt_v8_rt *rt, int32_t on) {
  rt->saves_memory = on != 0;
  if (rt->iso) save_if_large(rt, used_bytes(rt->iso));
}
void nt_v8_collect(nt_v8_rt *rt) {
  if (!rt->iso) return;
  v8::Isolate::Scope is(rt->iso);
  rt->iso->LowMemoryNotification();
  rt->has_collected = false;
  rt->live = rt->cleaned = rt->unlittered = heap_size(rt);
  // Its host asks for this once a page has been drawn or closed. Loading leaves malloc with more than twice
  // what is still in use, even where V8's own heap shrinks little.
  rt->dropped_much = true;
}
// LowMemoryNotification collects until nothing more is found, and throws away compiled code. Once is half the
// work, and what only a second time finds can wait for that.
static void collect_once(nt_v8_rt *rt) {
  rt->iso->MemoryPressureNotification(v8::MemoryPressureLevel::kCritical);
  // V8 does nothing when it is told the same again, and is frugal until it is told otherwise.
  rt->iso->MemoryPressureNotification(v8::MemoryPressureLevel::kNone);
  rt->has_collected = false;
  rt->live = rt->unlittered = heap_size(rt);
}
// Under memory pressure V8 also drops the shapes of objects that no object has just now, and with them all optimized code
// that knows them. Plotly's next resize then took 29 ms instead of 24. So where V8 has collected by itself since the last
// one here, this waits until as much as that left has come on top. A longer silence takes the rest.
int32_t nt_v8_collect_once(nt_v8_rt *rt) {
  if (!rt->iso) return 0;
  v8::Isolate::Scope is(rt->iso);
  if (rt->has_collected && heap_size(rt) < 2 * rt->left) return 0;
  collect_once(rt);
  rt->dropped_much = true;
  return 1;
}
// A collection takes as long as marking what is alive, so there has to be enough to gain. The one of
// nt_v8_collect repeats that until nothing more is found, and drops what V8 had learned about the running code:
// on a heavy page a second of processor time, and a quarter more for the next steps. So for a short pause V8
// marks on its other threads and tidies up in its own tasks.
// In a gap between two commands the next one comes before that is done, so there it has to be quick. V8's threads
// mark about 1 MB per ms, and the next command is slower by as much as 80 ms when it takes longer than the gap.
void nt_v8_tidy(nt_v8_rt *rt, int32_t how) {
  bool fully = how == NT_V8_TIDY_FULLY;
  if (!rt->iso) return;
  v8::Isolate::Scope is(rt->iso);
  size_t now = heap_size(rt), before = fully ? rt->cleaned : rt->left;
  if (now <= 64 << 20 || now <= before + before / 2) return;
  if (how == NT_V8_TIDY_GAP && rt->left > kLight) return;
  if (fully) return nt_v8_collect(rt);
  rt->iso->MemoryPressureNotification(v8::MemoryPressureLevel::kModerate);
  rt->live = rt->left = now;
  // Its end stops the page for 20 to 60 ms, which a command that runs shouldn't wait for.
  if (how == NT_V8_TIDY_GAP) rt->patient_until = steady_ns() + 300'000'000;
}
// V8 starts to mark for three reasons that an embedder can give. A test's needs a flag. Memory pressure also
// makes V8 frugal, which sets the next limit so low that a second collection follows within the next step. So
// this is the third, a lot of external memory. V8 begins once that takes the heap to its limit, which nobody tells
// us, and stops everything when it is far above. So it grows until V8 has begun.
void nt_v8_start_marking(nt_v8_rt *rt) {
  if (!rt->iso) return;
  v8::Isolate::Scope is(rt->iso);
  const int64_t more = 16 << 20, most = 1 << 30;
  int64_t added = 0;
  for (; !rt->is_marking && added < most; added += more) rt->iso->AdjustAmountOfExternalAllocatedMemory(more);
  rt->iso->AdjustAmountOfExternalAllocatedMemory(-added);
  rt->live = rt->left = heap_size(rt);
  // What scripts make while V8 marks counts as alive, so it must not take long.
  rt->patient_until = steady_ns() + 400'000'000;
}
void nt_v8_set_loading(nt_v8_rt *rt, int32_t on) {
  rt->is_loading = on != 0;
  if (on) rt->next_early = 0, rt->is_messy = rt->is_littered = false;
  if (rt->iso) rt->iso->SetIsLoading(on != 0);
}
void nt_v8_empty_pool(nt_v8_rt *rt) {
  if (rt->iso && std::exchange(rt->has_pool, false)) v8::ReleasePooledMemoryInBackground(rt->iso);
}
static void (*g_reserve)(void);
void nt_v8_use_reserve(void (*give_back)(void)) { g_reserve = give_back; }
void nt_v8_give_back(nt_v8_rt *rt) {
  if (g_reserve) g_reserve();
  if (!std::exchange(rt->dropped_much, false)) return;
#ifdef __APPLE__
  malloc_zone_pressure_relief(nullptr, 0);
#elif defined(__GLIBC__)
  // malloc_trim leaves out the end of each thread's heap. A call to free gives that of this thread back
  // while the limit is low. The limits after it are those of nt_sk_rest_end.
  mallopt(M_TRIM_THRESHOLD, 64 << 10);
  void *volatile p = malloc(100 << 10);
  free(p);
  mallopt(M_TRIM_THRESHOLD, 8 << 20);
  mallopt(M_MMAP_THRESHOLD, 4 << 20);
  malloc_trim(0);
#endif
}
uint64_t nt_v8_malloced(void) {
#ifdef __APPLE__
  malloc_statistics_t s;
  malloc_zone_statistics(nullptr, &s);
  return s.size_in_use;
#else
  struct mallinfo2 m = mallinfo2();
  return uint64_t(m.uordblks) + m.hblkhd;
#endif
}
void nt_v8_weigh(nt_v8_rt *rt, int64_t bytes) {
  Enter e(rt);
  rt->weight += bytes;
  if (bytes < 0) {
    rt->outside.Decrease(rt->iso, size_t(-bytes));
    rt->light = std::min(rt->light, rt->weight);
    return;
  }
  rt->outside.Increase(rt->iso, size_t(bytes));
  // V8 only counts this towards the limit of its whole heap, some hundred MB, and a page that draws its
  // patterns on canvases of its own is through with 40 MB of them at once. A collection takes as long as
  // marking the heap, so a large heap waits for more.
  if (rt->weight < rt->light + std::max(kHeavy, int64_t(used_bytes(rt->iso)))) return;
  rt->light = rt->weight;
  rt->iso->MemoryPressureNotification(v8::MemoryPressureLevel::kModerate);
}
void nt_v8_heap_stats(nt_v8_rt *rt, nt_v8_heap *o) {
  *o = {0, 0, 0};
  if (!rt->iso) return;
  v8::Isolate::Scope is(rt->iso);
  v8::HeapStatistics h;
  rt->iso->GetHeapStatistics(&h);
  *o = {h.used_heap_size(), h.total_physical_size(), h.external_memory()};
}
static void lend_place(nt_v8_rt *rt, int i, Local<Value> url, Local<Value> name, int line, int column, nt_v8_site *o) {
  Place &p = rt->places[i];
  p.url = !url.IsEmpty() && url->IsString() ? utf8(rt->iso, url.As<v8::String>()) : "";
  p.function = !name.IsEmpty() && name->IsString() ? utf8(rt->iso, name.As<v8::String>()) : "";
  *o = {{p.url.data(), p.url.size()}, {p.function.data(), p.function.size()}, line > 0 ? uint32_t(line) : 0, column > 0 ? uint32_t(column) : 0, -1, 0};
}
int32_t nt_v8_caller(nt_v8_rt *rt, nt_v8_text *member, nt_v8_site *at, nt_v8_site *from) {
  *member = {}; *at = {}; *from = {};
  if (!rt->frame) return 0;
  Enter e(rt);
  if (const Method *m = rt->frame->method) *member = {m->name.data(), m->name.size()};
  Local<v8::StackTrace> trace = v8::StackTrace::CurrentStackTrace(rt->iso, 16, v8::StackTrace::kDetailed);
  int n = trace->GetFrameCount();
  if (!n) return 0;
  // Code of our own has an empty name. What it does is done by the script that called it.
  int first = 0;
  auto is_ours = [&](int i) {
    Local<v8::String> name = trace->GetFrame(rt->iso, uint32_t(i))->GetScriptName();
    return !name.IsEmpty() && name->Length() == 0;
  };
  while (first < n && is_ours(first)) first++;
  // Or a driver's, which has no name either.
  if (first == n) first = 0;
  Local<v8::StackFrame> top = trace->GetFrame(rt->iso, uint32_t(first));
  int file = top->GetScriptId();
  lend_place(rt, 0, top->GetScriptNameOrSourceURL(), top->GetFunctionName(), top->GetLineNumber(), top->GetColumn(), at);
  for (int i = first + 1; i < n; i++) {
    Local<v8::StackFrame> f = trace->GetFrame(rt->iso, uint32_t(i));
    if (f->GetScriptId() == file || !f->IsUserJavaScript()) continue;
    lend_place(rt, 1, f->GetScriptNameOrSourceURL(), f->GetFunctionName(), f->GetLineNumber(), f->GetColumn(), from);
    break;
  }
  return 1;
}
// The function of a script behind `v`, which can be bound. Empty for all else.
static Local<v8::Function> script_function(nt_v8_rt *rt, nt_v8_val function) {
  Local<Value> v = value(rt, function);
  while (v->IsFunction()) {
    Local<v8::Function> f = v.As<v8::Function>();
    Local<Value> inner = f->GetBoundFunction();
    if (!inner->IsFunction()) return f->ScriptId() <= 0 ? Local<v8::Function>() : f;
    v = inner;
  }
  return {};
}
// The line and column of a position in a long file. V8 notes the end of each line first, which takes 7 ms for 3 MB.
// False for a text that it has to look at.
static bool quick_line(nt_v8_rt *rt, int script, size_t position, int *line, int *column) {
  for (Known &k : rt->known.all) {
    if (!k.text || k.line > 1) continue;
    Local<v8::UnboundScript> all;
    if (!k.script.IsEmpty()) all = k.script.Get(rt->iso);
    else {
      Local<v8::UnboundModuleScript> m = k.module.Get(rt->iso);  // both are a function without a page inside V8
      memcpy(&all, &m, sizeof all);
    }
    if (all->GetId() != script) continue;
    std::string_view text = k.text->bytes;
    return nt_line_of(text, &k.marks, position, line, column);
  }
  return false;
}
int32_t nt_v8_site_of(nt_v8_rt *rt, nt_v8_val function, nt_v8_site *o) {
  *o = {};
  Enter e(rt);
  Local<v8::Function> f = script_function(rt, function);
  if (f.IsEmpty()) return 0;
  int position = f->GetScriptStartPosition(), line = 0, column = 0;
  if (position < 0 || !quick_line(rt, f->ScriptId(), size_t(position), &line, &column)) line = f->GetScriptLineNumber() + 1, column = f->GetScriptColumnNumber() + 1;
  lend_place(rt, 0, f->GetScriptOrigin().ResourceName(), f->GetName(), line, column, o);
  o->position = position;
  return 1;
}
void nt_v8_map_of(nt_v8_rt *rt, nt_v8_val function, nt_v8_text *o) {
  *o = {};
  Enter e(rt);
  Local<v8::Function> f = script_function(rt, function);
  if (f.IsEmpty()) return;
  Local<Value> map = f->GetScriptOrigin().SourceMapUrl();
  rt->places[0].url = !map.IsEmpty() && map->IsString() ? utf8(rt->iso, map.As<v8::String>()) : "";
  *o = {rt->places[0].url.data(), rt->places[0].url.size()};
}
size_t nt_v8_copy(const nt_v8_text *from, uint8_t *o, size_t cap) {
  size_t n = std::min(from->len, cap);
  if (n) memcpy(o, from->data, n);
  return n;
}
void nt_v8_error(nt_v8_rt *rt, nt_v8_failure *o) { lend_failure(rt, rt->failure, o); }

// ---- interfaces

int32_t nt_v8_interface(nt_v8_rt *rt, const uint8_t *name, size_t len, int32_t parent) {
  if (!rt->worlds.empty() || parent >= int32_t(rt->interfaces.size()) || rt->interfaces.size() >= 1 << 14) return -1;
  int32_t id = int32_t(rt->interfaces.size());
  rt->interfaces.emplace_back();
  Interface &k = rt->interfaces.back();
  k.name.assign(reinterpret_cast<const char *>(name), len);
  k.parent = parent;
  note(rt, name, len), note(rt, &parent, sizeof parent);
  if (k.name == "Window") rt->window = id;
  if (k.name == "Location") rt->location = id;
  return id;
}
// Most setups are texts in the program itself, 650 KB of them. Those need no copy.
#ifdef __linux__
extern "C" const char kProgram[] __asm__("__executable_start"), kProgramEnd[] __asm__("etext");
static bool is_in_program(const void *p) { return p >= kProgram && p < kProgramEnd; }
#else
static bool is_in_program(const void *) { return false; }
#endif
void nt_v8_interface_setup(nt_v8_rt *rt, uint32_t iface, const uint8_t *source, size_t len) {
  if (iface >= rt->interfaces.size()) return;
  Interface &k = rt->interfaces[iface];
  k.setup = {reinterpret_cast<const char *>(source), len};
  if (!is_in_program(source)) k.setup = k.setup_kept = k.setup;
  // Both ends stand for the rest, since a snapshot is always made by a build of the same sources.
  size_t end = std::min<size_t>(len, 64);
  note(rt, &iface, sizeof iface), note(rt, &len, sizeof len), note(rt, source, end), note(rt, source + len - end, end);
}
void nt_v8_interface_worker(nt_v8_rt *rt, uint32_t iface) {
  if (iface >= rt->interfaces.size()) return;
  rt->interfaces[iface].is_worker = true;
  note(rt, &iface, sizeof iface);
}
int32_t nt_v8_member(nt_v8_rt *rt, uint32_t iface, uint32_t kind, uint32_t op, const uint8_t *name, size_t len, const uint8_t *args, size_t args_len, double constant) {
  if (!rt->worlds.empty() || iface >= rt->interfaces.size() || kind > NT_V8_LATE) return -1;
  uint32_t what[] = {kind, op, iface};
  note(rt, what, sizeof what), note(rt, name, len), note(rt, args, args_len), note(rt, &constant, sizeof constant);
  Method m{rt, uint32_t(rt->methods.size()), kind, op, iface, std::string(reinterpret_cast<const char *>(name), len), {}, 0, false, constant, false, 0, {}, 0, false, 0, false, false};
  m.follows = args_len && args[0] == 'N' && (m.name == "getComputedStyle" || m.name == "createTreeWalker" || m.name == "createNodeIterator" || m.name == "serializeToString");
  if (kind == NT_V8_LATE) {
    if (!(constant >= 0 && constant < 64)) return -1;
    std::string_view how(reinterpret_cast<const char *>(args), args_len);
    m.enumerable = how.find('e') != how.npos;
    m.each = how.find('f') != how.npos;
    m.getter = how.find('g') != how.npos;
    args_len = 0;
  }
  if (kind == NT_V8_GETTER && args_len) {
    m.near = char(args[0]);
    if (args_len != 1 || strchr("H@?#q", m.near) || !near_callback(m.near)) return -1;
    args_len = 0;
    if (m.near == 'R' && m.name == "className") rt->class_name = op & 0xffff;
  } else if (kind == NT_V8_SETTER && args_len == 1 && args[0] == 'H') {
    m.near = 'H';
    args = reinterpret_cast<const uint8_t *>("o");
  }
  if (kind == NT_V8_METHOD && args_len && strchr("@?#", args[0])) {
    m.near = char(*args++);
    args_len--;
  }
  bool optional = false;
  for (size_t i = 0; i < args_len && kind != NT_V8_CONSTANT; i++) {
    char c = char(args[i]);
    if (c == '~' && i == 0) { m.waits = true; continue; }
    if (c == '|' && !optional) { optional = true; continue; }
    if (c == '*' && !m.args.empty() && i + 1 == args_len) {
      m.rest = true;
      if (!optional) m.required--;
      continue;
    }
    if (!c || !strchr("SsETmMNncfgdrlbotP", c)) return -1;
    if (c == 'r') m.radii |= 1u << m.args.size();
    m.args += c;
    if (!optional) m.required++;
  }
  rt->quick.push_back({m.op, m.radii});
  rt->methods.push_back(std::move(m));
  Method *kept = &rt->methods.back();
  Interface &k = rt->interfaces[iface];
  if (kind == NT_V8_LATE) {
    if (rt->late.size() <= size_t(constant)) rt->late.resize(size_t(constant) + 1);
    rt->late[size_t(constant)].push_back(kept);
  }
  if (kind == NT_V8_CONSTRUCTOR) k.construct = kept;
  else if (kind >= NT_V8_INDEX && kind <= NT_V8_INDEX_SET) k.traps[kind] = kept;
  else k.members.push_back(kept);
  return 0;
}
void nt_v8_quicken(nt_v8_rt *rt, uint32_t note) {
  Method &m = rt->methods.back();
  m.note = note;
  if (!m.near && (m.kind == NT_V8_METHOD || m.kind == NT_V8_SETTER)) m.near = 'q';
}

// ---- worlds

// How much closed worlds may pile up while nobody waits. All isolates together keep to 8 MB, down to 1 MB
// for each, so that a browser with many threads stays small. Less costs more time than it saves memory.
static constexpr size_t kMuchLitter = 128 << 20;
static constexpr size_t kMuchCode = 128 << 20;
// V8 keeps what it compiled for 3 minutes, since the next page often has the same scripts. Where they differ on each
// load, as with a page's data or names in them, that would come to gigabytes. Whether a heap of `size` has too much.
static bool has_old_code(const nt_v8_rt *rt, size_t size) { return size > rt->bare + std::max(kMuchCode, rt->bare / 2); }
static size_t litter_limit() { return std::clamp((size_t(8) << 20) / std::max<size_t>(g_isolates, 1), size_t(1) << 20, size_t(4) << 20); }
// Whether closed worlds may have left what `clean` has to grow by. Each page begins with an empty document that closes
// at once, and after that the growth of the page itself, which lives, looked like litter: a third of the full collections
// in Grafana's tests freed less than a fifth. Half is enough, since small collections hide some of a weight.
static bool has_litter(const nt_v8_rt *rt, size_t enough, size_t clean) {
  size_t weight = 0;
  if (has_old_code(rt, clean)) return true;  // which no world holds
  for (const auto &c : rt->closed)
    if (!c.context.IsEmpty()) weight += c.weight;
  return weight >= (enough - clean) / 2;
}
// V8 lets closed worlds pile up to some 50 MB. This collects them once the heap has grown by `most` or
// doubled, whichever is more, which takes 1 to 3 ms with a few pages open. A large heap needs less than that,
// kMuchLitter. It has grown since the last collection here: others keep the pages that were open then.
static bool collect_worlds(nt_v8_rt *rt, size_t most) {
  if (!rt->litter) return false;
  size_t enough = rt->unlittered + std::max(most, std::min(rt->unlittered, kMuchLitter));
  if (heap_size(rt) < enough || !has_litter(rt, enough, rt->unlittered)) return false;
  size_t before = rt->unlittered;
  rt->clears = 0;
  // V8 may have been marking since before the world closed, and then the first collection only ends this and keeps what
  // was alive when it began. What V8's threads optimize holds its function too, and with that the whole page: the notice
  // drops what waits or is done, but not what a thread is at. `judge_worlds` leaves that to the next pause.
  const int most_times = rt->is_marking ? 2 : 1;
  for (int i = 0; i < most_times && (!i || rt->live >= enough); i++) {
    rt->iso->ContextDisposedNotification(v8::ContextDependants::kSomeDependants);
    collect_once(rt);
  }
  rt->bare = std::min(rt->bare, rt->live);
  if (has_old_code(rt, rt->live)) {
    rt->iso->ClearCachesForTesting();
    collect_once(rt);
    rt->bare = rt->live;
  }
  judge_worlds(rt, rt->live, enough, before);
  return true;
}
// The same while the next page waits for its turn. Marking takes 50 to 150 ms after a heavy page, so V8 does that on its
// other threads and stops for the end alone. It has to keep up: once that much more has piled up, all else waits.
static constexpr size_t kTooMuchLitter = 192 << 20;
static bool clear_worlds(nt_v8_rt *rt, size_t most) {
  if (!rt->litter) return false;
  size_t now = heap_size(rt), clean = rt->unlittered, enough = clean + std::max(most, std::min(clean, kMuchLitter));
  // Below this a whole collection is over sooner than V8's threads would be.
  // And only a whole one drops old code.
  if (now < kSmallHeap || now >= clean + kTooMuchLitter || has_old_code(rt, clean)) return collect_worlds(rt, most);
  // What V8 marks already counts the closed world as alive. The next pause comes back to it.
  if (rt->is_marking || now < enough || !has_litter(rt, enough, clean)) return false;
  rt->iso->ContextDisposedNotification(v8::ContextDependants::kSomeDependants);
  nt_v8_start_marking(rt);
  rt->clears = enough;
  return true;
}
// `sure`: a script will need the next world, as far as the caller knows.
int32_t nt_v8_prepare(nt_v8_rt *rt, int32_t sure, int32_t has_time) {
  if (rt->recorder) return 0;
  Enter e(rt);
  if (!rt->spare.IsEmpty()) return has_time && clear_worlds(rt, litter_limit());
  for (auto &[id, g] : rt->groups)
    for (World *w : g->worlds) sure |= w->context.IsEmpty();
  if (!sure) return 0;
  rt->spare.Reset(rt->iso, new_context(rt));
  return 1;
}
uint32_t nt_v8_world_open(nt_v8_rt *rt, const nt_v8_page *page, const uint8_t *name, size_t len, uint32_t heir) {
  uint32_t id = uint32_t(rt->worlds.size());
  rt->worlds.push_back(std::make_unique<World>());
  World *w = rt->worlds.back().get();
  std::unique_ptr<Group> &g = rt->groups[page->group];
  if (!g) {
    g = std::make_unique<Group>();
    g->id = page->group;
  }
  if (g->page.page != page->page) g->names = {};  // another page has other atoms
  g->page = *page;
  w->rt = rt;
  w->group = g.get();
  w->id = id;
  if (rt->iso) w->born = heap_size(rt);
  w->main = !g->open++;
  g->worlds.push_back(w);
  w->name.assign(reinterpret_cast<const char *>(name), len);
  w->worker = w->name == NT_V8_WORKER;
  if (w->worker) w->name.clear();
  // Most worlds are noted only, since no script ever runs in them. A driver that listens hears of each, also of these.
  // Scripts can only hold a window that has globals.
  World *old = heir == UINT32_MAX || !rt->worlds[heir] || rt->worlds[heir]->context.IsEmpty() ? nullptr : rt->worlds[heir].get();
  if (old || (nt_inspected(rt, page->group) && !nt_inspector_tell(rt, w))) fill_world(rt, w, old);
  return id;
}
static bool is_word(v8::Isolate *iso, Local<v8::String> s) {
  v8::String::Utf8Value text(iso, s);
  for (size_t i = 0; i < text.length(); i++) {
    char c = (*text)[i];
    if (!(isalpha(static_cast<unsigned char>(c)) || c == '_' || c == '$' || (i > 0 && isdigit(static_cast<unsigned char>(c))))) return false;
  }
  return text.length() > 0;
}
static void make_friends(nt_v8_rt *rt, World *w) {
  Enter e(rt);
  Local<Value> token = w->friend_of ? nt_world(rt, w->friend_of->id)->context.Get(rt->iso)->GetSecurityToken() : w->friend_token.Get(rt->iso);
  w->context.Get(rt->iso)->SetSecurityToken(token);
  w->friend_of = nullptr;
  w->friend_token.Reset();
}
// Those who wait for the globals of a world that closes still belong together.
static void leave_friends(nt_v8_rt *rt, World *w) {
  for (auto &o : rt->worlds) {
    if (!o || o.get() == w || o->friend_of != w) continue;
    o->friend_of = w->friend_of == w ? nullptr : w->friend_of;
    if (w->context.IsEmpty() && w->friend_token.IsEmpty()) continue;
    Enter e(rt);
    o->friend_of = nullptr;
    o->friend_token.Reset(rt->iso, w->context.IsEmpty() ? w->friend_token.Get(rt->iso) : w->context.Get(rt->iso)->GetSecurityToken());
  }
}
// Gives a world its globals, when something needs them for the first time.
static void fill_world(nt_v8_rt *rt, World *w, World *heir) {
  Enter e(rt);
  // V8 numbers contexts in this order, and drivers expect the page's own first.
  if (!w->told_as)
    for (World *o : w->group->worlds)
      if (o->main && o != w) nt_world(rt, o->id);
  // Clients know the numbers of these already, and later V8 would give them others.
  if (rt->inspector) {
    std::vector<World *> before;
    for (auto &o : rt->worlds)
      if (o && o.get() != w && o->told_as && o->context.IsEmpty() && (!w->told_as || o->told_as < w->told_as)) before.push_back(o.get());
    std::sort(before.begin(), before.end(), [](World *a, World *b) { return a->told_as < b->told_as; });
    for (World *o : before) nt_world(rt, o->id);
  }
  // One of these may share its windows with a later world, which had all before it filled, and so this one.
  if (!w->context.IsEmpty()) return;
  v8::Isolate *iso = rt->iso;
  uint32_t id = w->id;
  w->seat = uint32_t(std::countr_zero(~(rt->seats & ~(1u << kNoSeat))));
  rt->seats |= 1u << w->seat;
  Local<v8::Context> cx;
  // What the window of the page before has of its own.
  std::vector<Local<v8::String>> left;
  if (heir) {
    Local<v8::Context> old = heir->context.Get(iso);
    Local<v8::Object> window = old->Global();
    if (heir->bequeaths) {
      v8::Context::Scope cs(old);
      Local<v8::Array> names;
      if (window->GetOwnPropertyNames(old, v8::ALL_PROPERTIES, v8::KeyConversionMode::kConvertToString).ToLocal(&names))
        for (uint32_t i = 0; i < names->Length(); i++) {
          Local<Value> key;
          // Names that are no word in a script are rare enough to be left out.
          if (names->Get(old, i).ToLocal(&key) && key->IsString() && is_word(iso, key.As<v8::String>())) left.push_back(key.As<v8::String>());
        }
    }
    heir->window.Reset();
    old->DetachGlobal();
    cx = new_context(rt, window);
    // Unless told otherwise the token is the window itself, which pages of the old origin may have.
    cx->SetSecurityToken(v8::Symbol::New(iso));
  } else {
    bool fits = !rt->spare.IsEmpty() && !w->worker;
    cx = fits ? rt->spare.Get(iso) : new_context(rt, {}, w->worker);
    if (fits) rt->spare.Reset();
  }
  w->context.Reset(iso, cx);
  cx->SetAlignedPointerInEmbedderData(kWorldSlot, w, kTag);
  v8::Context::Scope cs(cx);
  // A snapshot can't hold these.
  if (!rt->recorder) add_wasm_streams(iso, cx);
  if (rt->snapshot && !w->worker) {
    auto *kept = reinterpret_cast<const Kept *>(rt->snapshot + 1);
    for (size_t i = 0; i < rt->interfaces.size(); i++) w->ready.push_back(kept[i].ready);
    if (uint32_t at = rt->snapshot->dom_exception) w->dom_exception.Reset(iso, cx->GetDataFromSnapshotOnce<v8::Function>(at - 1).ToLocalChecked());
  }
  if (rt->window >= 0) {
    // Both the proxy that scripts see and the object behind it carry the identity.
    Local<v8::Object> g = cx->Global();
    // It is never given back, because a global object can outlive its world.
    Wrapper *own = rt->wrappers.take();
    own->iface = uint16_t(rt->window);
    own->id = id;
    own->extra = uint32_t(rt->window);
    if (is_wrapper(g)) identify(rt, g, own);
    Local<Value> inner = g->GetPrototype();
    if (inner->IsObject() && is_wrapper(inner.As<v8::Object>())) identify(rt, inner.As<v8::Object>(), own);
  }
  // Before the rest, which can give globals to a world with a higher number.
  nt_inspector_world(rt, w, true);
  for (Local<v8::String> key : left) {
    if (cx->Global()->HasOwnProperty(cx, key).FromMaybe(true)) continue;
    Local<v8::Context> old = heir->context.Get(iso);
    // V8 gives nobody the object behind a window that is detached, but the names of its scripts still lead to it.
    v8::TryCatch quiet(iso);
    Local<v8::Script> read;
    Local<Value> value;
    {
      v8::Context::Scope os(old);
      if (!v8::Script::Compile(old, key).ToLocal(&read) || !read->Run(old).ToLocal(&value)) continue;
    }
    (void)cx->Global()->CreateDataProperty(cx, key, value);
  }
  if (w->friend_of || !w->friend_token.IsEmpty()) make_friends(rt, w);
}
void nt_v8_share(nt_v8_rt *rt, uint32_t from, uint32_t to) {
  rt->shares = true;
  World *w = rt->worlds[to].get();
  w->friend_of = rt->worlds[from].get();
  w->friend_token.Reset();
  if (!w->context.IsEmpty()) make_friends(rt, w);
}
int32_t nt_v8_speaks(nt_v8_rt *rt, const uint8_t *name, size_t len) {
  nt_awake(rt);
  // As Isolate::DefaultLocale has it. That returns a string of V8's own C++ library.
  std::string own = nt_own_locale();
  if (own == "en_US_POSIX" || own == "c") own = "en_US";
  std::replace(own.begin(), own.end(), '_', '-');
  return own == std::string_view(reinterpret_cast<const char *>(name), len);
}
void nt_v8_share_memory(nt_v8_rt *rt, uint32_t world) {
  Enter e(rt);
  World *w = nt_world(rt, world);
  if (w->shares_memory) return;
  w->shares_memory = true;
  Local<v8::Context> cx = w->context.Get(rt->iso);
  v8::Context::Scope cs(cx);
  rt->iso->InstallConditionalFeatures(cx);
}
void nt_v8_may_wait(nt_v8_rt *rt) {
  rt->may_wait = true;
  if (rt->iso) rt->iso->SetAllowAtomicsWait(true);
}
void nt_v8_bequeath(nt_v8_rt *rt, uint32_t world) { rt->worlds[world]->bequeaths = true; }
void nt_v8_set_token(nt_v8_rt *rt, uint32_t world, const uint8_t *token, size_t len) {
  rt->shares = true;
  Enter e(rt);
  nt_world(rt, world)->context.Get(rt->iso)->SetSecurityToken(literal(rt->iso, std::string(reinterpret_cast<const char *>(token), len)));
}
int32_t nt_v8_incumbent(nt_v8_rt *rt, int32_t first, nt_v8_page *o) {
  if (!rt->shares || !rt->frame) return 0;
  Enter e(rt);
  Local<v8::Context> cx = first ? rt->iso->GetEnteredOrMicrotaskContext() : rt->iso->GetIncumbentContext();
  World *w = cx.IsEmpty() ? nullptr : world_of(cx);
  if (w) *o = w->group->page;
  return w != nullptr;
}
void nt_v8_terms(nt_v8_rt *rt, const uint8_t *text, size_t len) { rt->terms.assign(reinterpret_cast<const char *>(text), len); }
void nt_v8_running_terms(nt_v8_rt *rt, nt_v8_text *o) {
  *o = {nullptr, 0};
  if (!rt->frame) return;
  Enter e(rt);
  Local<v8::Data> options;
  if (!rt->iso->GetCurrentHostDefinedOptions().ToLocal(&options)) return;
  // The script's own window, while the function that it calls may be another's.
  Local<v8::Context> cx = rt->iso->GetIncumbentContext();
  rt->lent = terms_in(rt->iso, cx.IsEmpty() ? nullptr : world_of(cx), options);
  if (!rt->lent.empty()) *o = {rt->lent.data() + 1, rt->lent.size() - 1};
}
// Objects that a page still held when it closed. A handle carries its slot's use count, so whoever
// drops one later does no harm.
static void drop_values(nt_v8_rt *rt, World *w) {
  Local<v8::Context> own = w->context.Get(rt->iso);
  for (uint32_t i = 0; i < rt->slots.size(); i++) {
    if (!rt->slots[i].live) continue;
    v8::HandleScope hs(rt->iso);
    Local<v8::Data> d = held_in(rt, rt->slots[i]);
    Local<v8::Context> cx;
    bool dead = d.IsEmpty();
    if (!dead && d->IsModule()) {
      Module *m = module_info(rt, d.As<v8::Module>());
      dead = m && m->world == w->id;
    } else if (!dead && d->IsValue() && d.As<Value>()->IsObject()) {
      dead = d.As<v8::Object>()->GetCreationContext(rt->iso).ToLocal(&cx) && cx == own;
    }
    if (!dead) continue;
    if (rt->slots[i].keeper) take_off(rt, rt->slots[i]);
    free_slot(rt, i);
  }
}
static void close_world(nt_v8_rt *rt, uint32_t id) {
  World *w = rt->worlds[id].get();
  leave_friends(rt, w);
  if (w->context.IsEmpty()) {
    if (w->told_as) nt_inspector_untell(rt, w);
    std::erase(w->group->worlds, w);
    if (!--w->group->open) rt->groups.erase(w->group->id);
    rt->worlds[id].reset();
    return;
  }
  Enter e(rt);
  rt->loan = {};
  for (Frame *f = rt->frame; f; f = f->outer)
    if (f->world == w) nt_die("a world was closed inside one of its host calls");
  nt_inspector_world(rt, w, false);
  uint32_t group = w->group->id;
  drop_values(rt, w);
  // The last failures may be of this world, and one of its values keeps all of it.
  rt->failure.value.Reset();
  rt->taken.failure.value.Reset();
  rt->taken.promise.Reset();
  rt->thrown_at.Reset();
  // Its functions can still run, for example when V8 finishes a promise of theirs.
  if (rt->last_world == w) {
    rt->last_world = nullptr;
    rt->last_context.Reset();
  }
  // Scripts of another world may still hold functions of this one. They then find no host.
  w->context.Get(rt->iso)->SetAlignedPointerInEmbedderData(kWorldSlot, nullptr, kTag);
  for (auto &slot : w->nodes) {
    if (!slot) continue;
    Wrapper *n = wrapper_in(rt, std::exchange(slot, nullptr));
    w->group->dead_nodes.push_back({n->id, n->extra});
    disown(rt, n);
  }
  for (uint32_t at : w->objects.places()) {
    Wrapper *o = &rt->wrappers[at];
    forget(rt, o);
    disown(rt, o);
  }
  // No wrapper names the seat any more.
  if (w->seat != kNoSeat) rt->seats &= ~(1u << w->seat);
  std::erase_if(rt->modules, [&](const auto &m) { return m.second.world == id; });
  std::erase_if(w->group->imports, [&](const auto &m) { return m.world == id; });
  std::erase(w->group->worlds, w);
  if (!--w->group->open) rt->groups.erase(group);
  // The last collection may have come while this world was full, and then its size says nothing of what is litter now.
  rt->unlittered = std::max(std::min(rt->unlittered, w->born), rt->kept);
  std::erase_if(rt->closed, [](const auto &c) { return c.context.IsEmpty(); });
  if (!rt->recorder) {
    size_t now = heap_size(rt);
    rt->closed.push_back({v8::Global<v8::Context>(rt->iso, w->context.Get(rt->iso)), now - std::min(now, w->born), false});
    rt->closed.back().context.SetWeak();
  }
  rt->worlds[id].reset();
  nt_inspector_forget(rt, group);
  rt->litter = true;
}
void nt_v8_world_close(nt_v8_rt *rt, uint32_t id) {
  if (id >= rt->worlds.size() || !rt->worlds[id]) return;
  // A driver's world of the same document closes next, and V8 would mark that as alive.
  bool is_last = rt->worlds[id]->group->open == 1;
  close_world(rt, id);
  if (!rt->iso || rt->frame) return;
  // Usually nt_v8_prepare collects, when nobody waits. This is for a program that is never idle. The
  // handles of `close_world` have to be gone, or the world survives.
  v8::Isolate::Scope is(rt->iso);
  if (!rt->ahead.empty()) {
    v8::HandleScope hs(rt->iso);
    nt_ahead_forget(rt, std::any_of(rt->worlds.begin(), rt->worlds.end(), [](const auto &w) { return w != nullptr; }));
  }
  if (is_last && !rt->ends) clear_worlds(rt, 4 * litter_limit());
}

void nt_v8_expose(nt_v8_rt *rt, uint32_t world, uint32_t iface) {
  NT_TRY(rt, world);
  (void)w;
  (void)cx->Global()->SetLazyDataProperty(cx, literal(iso, rt->interfaces[iface].name), interface_wanted, v8::Integer::New(iso, int32_t(iface)), v8::DontEnum);
}
void nt_v8_show_touch(nt_v8_rt *rt, uint32_t world) {
  NT_TRY(rt, world);
  for (const Interface &k : rt->interfaces)
    for (const Method *m : k.members)
      if (m->kind == NT_V8_GETTER && is_touch(m->name))
        if (Local<v8::Object> holder = holder_of(w, *m); !holder.IsEmpty()) define_members(w, holder, m->iface, m->name);
}
nt_v8_val nt_v8_original(nt_v8_rt *rt, uint32_t world, const uint8_t *name, size_t len) {
  NT_TRY(rt, world);
  (void)w;
  Local<Value> v;
  if (!cx->Global()->GetPrivate(cx, constant_key(iso, std::string(reinterpret_cast<const char *>(name), len))).ToLocal(&v)) return nt_v8_undefined(rt);
  return make(rt, v);
}

// ---- the snapshot

// The bytecode of the engine's own scripts: how many, and for each where it is. All of it stands at multiples of 8.
struct OwnCode { uint64_t hash, source_len, at, len; };
static std::string_view g_own_code;
// FNV-1a by words. No page chooses these texts.
static uint64_t own_hash(std::string_view s) {
  uint64_t h = 0xcbf29ce484222325;
  for (size_t i = 0; i < s.size(); i += 8) {
    uint64_t w = 0;
    memcpy(&w, s.data() + i, std::min<size_t>(8, s.size() - i));
    h = (h ^ w) * 0x100000001b3;
    h ^= h >> 29;
  }
  return h;
}
static std::pair<const uint8_t *, size_t> own_code(std::string_view text) {
  uint64_t count = 0;
  if (g_own_code.size() >= 8) memcpy(&count, g_own_code.data(), 8);
  auto *all = reinterpret_cast<const OwnCode *>(g_own_code.data() + 8);
  uint64_t hash = 0;
  for (uint64_t i = 0; i < count; i++) {
    if (all[i].source_len != text.size() || all[i].hash != (hash ? hash : hash = own_hash(text))) continue;
    return {reinterpret_cast<const uint8_t *>(g_own_code.data() + all[i].at), all[i].len};
  }
  return {nullptr, 0};
}
static constexpr size_t kOwnScripts = 256;
static void keep_own(nt_v8_rt *rt, std::string_view text, Local<v8::Script> script) {
  if (rt->own_scripts.size() < kOwnScripts) rt->own_scripts.push_back({std::string(text), v8::Global<v8::UnboundScript>(rt->iso, script->GetUnboundScript())});
}
extern "C++" Local<v8::Script> nt_own_script(nt_v8_rt *rt, Local<v8::Context> cx, Local<v8::String> source, std::string_view text) {
  auto [code, len] = own_code(text);
  v8::ScriptCompiler::Source from(source, nt_saved_code(code, len));
  Local<v8::Script> script;
  if (!v8::ScriptCompiler::Compile(cx, &from, len ? v8::ScriptCompiler::kConsumeCodeCache : v8::ScriptCompiler::kNoCompileOptions).ToLocal(&script)) return {};
  // V8 finds it again by itself. This is for who writes the bytecode.
  if (g_own_code.empty()) keep_own(rt, text, script);
  return script;
}
void nt_v8_use_own_code(const uint8_t *data, size_t len) { g_own_code = {reinterpret_cast<const char *>(data), len}; }
void nt_v8_own_code(nt_v8_rt *rt, nt_v8_text *o) {
  Enter e(rt);
  uint64_t count = rt->own_scripts.size();
  std::vector<OwnCode> all;
  std::string codes;
  size_t head = 8 + count * sizeof(OwnCode);
  for (const OwnScript &s : rt->own_scripts) {
    std::unique_ptr<v8::ScriptCompiler::CachedData> c(v8::ScriptCompiler::CreateCodeCache(s.script.Get(rt->iso)));
    all.push_back({own_hash(s.source), s.source.size(), head + codes.size(), uint64_t(c->length)});
    codes.append(reinterpret_cast<const char *>(c->data), size_t(c->length));
    codes.resize((codes.size() + 7) / 8 * 8);
  }
  rt->lent.assign(reinterpret_cast<const char *>(&count), 8);
  rt->lent.append(reinterpret_cast<const char *>(all.data()), all.size() * sizeof(OwnCode));
  rt->lent += codes;
  *o = {rt->lent.data(), rt->lent.size()};
}
void nt_v8_use_snapshot(const uint8_t *data, size_t len) { g_snapshot = {reinterpret_cast<const char *>(data), int(len)}; }
void nt_v8_record(nt_v8_rt *rt) {
  if (rt->iso) nt_die("V8 runs already");
  rt->recorder = reinterpret_cast<v8::SnapshotCreator *>(1);  // until nt_wake makes it
}
void nt_v8_snapshot(nt_v8_rt *rt, uint32_t id, nt_v8_text *o) {
  nt_awake(rt);
  World *w = nt_world(rt, id);
  v8::SnapshotCreator *recorder = rt->recorder;
  if (!recorder || !rt->iso) nt_die("nothing was recorded");
  for (auto *n : w->nodes)
    if (n) nt_die("a node can't go into a snapshot");
  if (!w->objects.empty()) nt_die("an object can't go into a snapshot");
  nt_inspector_free(rt);
  Snapshot head{kSnapshotMagic, rt->table, uint32_t(rt->interfaces.size()), 0};
  std::vector<Kept> kept(rt->interfaces.size());
  {
    v8::HandleScope hs(rt->iso);
    Local<v8::Context> cx = w->context.Get(rt->iso);
    Local<v8::Object> g = cx->Global();
    // What nearly every page with a script comes to use: its document, elements and their styles, and the event of
    // a click, each with its parents. Any more would make every page's copy larger. V8 keeps the methods of a new
    // class in a hash table, until the first use of one sorts them into the layout of a class. That use is here.
    static constexpr std::string_view usual[] = {"HTMLDocument", "HTMLDivElement", "PointerEvent", "CSSStyleDeclaration"};
    v8::Context::Scope in_context(cx);
    for (size_t i = 0; i < rt->interfaces.size(); i++) {
      if (std::ranges::find(usual, std::string_view(rt->interfaces[i].name)) == std::end(usual)) continue;
      Local<v8::Function> made;
      Local<Value> prototype, none;
      if (!template_of(rt, i)->GetFunction(cx).ToLocal(&made) || !made->Get(cx, literal(rt->iso, "prototype")).ToLocal(&prototype)) nt_die("no prototypes for the snapshot");
      Local<v8::String> source = literal(rt->iso, "(p => { Object.create(p).none = 1 })");
      if (!v8::Script::Compile(cx, source).ToLocalChecked()->Run(cx).ToLocal(&none) || !none.As<v8::Function>()->Call(cx, cx->Global(), 1, &prototype).ToLocal(&none)) nt_die("a prototype can't be used");
      // V8 copies the first object of a template for all others. An event has an accessor of its own, `isTrusted`.
      Local<v8::Object> first;
      if (rt->interfaces[i].name != "HTMLDocument" && !template_of(rt, i)->InstanceTemplate()->NewInstance(cx).ToLocal(&first)) nt_die("no first object for the snapshot");
    }
    // V8 lays a prototype out for quick reads at the first read that goes through a cache, which a function
    // has once it ran often. The copies keep that layout.
    {
      v8::Context::Scope scope(cx);
      Local<v8::Script> reads;
      const char *text = "((d, read) => { for (let i = 0; i < 1000; i++) read(d); })(Object.create(HTMLDocument.prototype), d => d.toString)";
      if (!v8::Script::Compile(cx, literal(rt->iso, text)).ToLocal(&reads) || reads->Run(cx).IsEmpty()) nt_die("no reads through the prototypes");
    }
    if (is_wrapper(g)) identify(rt, g, nullptr);
    Local<Value> inner = g->GetPrototype();
    if (inner->IsObject() && is_wrapper(inner.As<v8::Object>())) identify(rt, inner.As<v8::Object>(), nullptr);
    cx->SetAlignedPointerInEmbedderData(kWorldSlot, nullptr, kTag);
    // V8 wants one that has nothing of ours. No world starts from it.
    recorder->SetDefaultContext(v8::Context::New(rt->iso));
    recorder->AddContext(cx);
    if (!w->dom_exception.IsEmpty()) head.dom_exception = uint32_t(recorder->AddData(cx, w->dom_exception.Get(rt->iso))) + 1;
    for (size_t i = 0; i < kept.size(); i++) {
      Interface &k = rt->interfaces[i];
      kept[i].ready = i < w->ready.size() && w->ready[i];
      if (!k.tmpl.IsEmpty()) kept[i].tmpl = uint32_t(recorder->AddData(k.tmpl.Get(rt->iso))) + 1;
      k.tmpl.Reset();
    }
  }
  // V8 refuses while anyone still holds a handle.
  for (uint32_t i = 0; i < rt->slots.size(); i++)
    if (rt->slots[i].live) free_slot(rt, i);
  rt->keys = {};
  rt->own_scripts.clear();
  rt->shelf.Reset();
  for (Shelf &b : rt->shelves) b.it.Reset();
  rt->error_object.Reset();
  rt->trusted.Reset();
  rt->thrown_at.Reset();
  rt->last_context.Reset();
  rt->failure = {};
  rt->taken = {};
  std::erase(w->group->worlds, w);
  rt->groups.erase(w->group->id);
  rt->worlds[id].reset();
  v8::StartupData blob = recorder->CreateBlob(v8::SnapshotCreator::FunctionCodeHandling::kKeep);
  if (!blob.raw_size) nt_die("V8 made no snapshot");
  rt->lent.assign(reinterpret_cast<const char *>(&head), sizeof head);
  rt->lent.append(reinterpret_cast<const char *>(kept.data()), kept.size() * sizeof kept[0]);
  rt->lent.append(blob.data, size_t(blob.raw_size));
  *o = {rt->lent.data(), rt->lent.size()};
  delete[] blob.data;
  nt_watch_remove(rt);
  v8__Platform__NotifyIsolateShutdown(g_platform, rt->iso);
  delete recorder;
  rt->iso = nullptr;
  rt->stack_limit = 0;
  g_isolates--;
}

// ---- code

// As many as the engine has.
nt_v8_val nt_v8_run(nt_v8_rt *rt, uint32_t world, const uint8_t *source, size_t len, const uint8_t *url, size_t url_len, uint32_t line) {
  NT_TRY(rt, world);
  Local<Value> r;
  // The engine's own scripts run in every world, so they are compiled once.
  bool own = !url_len && len >= 256 && len < 1 << 20;
  std::string_view text(reinterpret_cast<const char *>(source), len);
  if (own && !w->shadows.IsEmpty()) {
    Local<v8::String> around;
    Local<v8::Script> shadowed;
    Local<Value> f, args[2];
    std::string whole = "((Object, Reflect) => (" + std::string(text) + "\n))";
    Local<v8::Object> both = w->shadows.Get(iso);
    if (nt_str(iso, reinterpret_cast<const uint8_t *>(whole.data()), whole.size()).ToLocal(&around) && !(shadowed = nt_own_script(rt, cx, around, whole)).IsEmpty() && shadowed->Run(cx).ToLocal(&f) &&
        both->Get(cx, 0).ToLocal(&args[0]) && both->Get(cx, 1).ToLocal(&args[1]))
      return f.As<v8::Function>()->Call(cx, v8::Undefined(iso), 2, args).ToLocal(&r) ? make(rt, r) : caught(rt, cx, tc);
    // It isn't an expression, so it runs as it is.
    tc.Reset();
  }
  for (const OwnScript &o : rt->own_scripts)
    if (own && o.source == text) return o.script.Get(iso)->BindToCurrentContext()->Run(cx).ToLocal(&r) ? make(rt, r) : caught(rt, cx, tc);
  Local<v8::String> s, n;
  std::shared_ptr<const SharedText> shared = own || !url_len ? nullptr : nt_share_text(rt, source, len);
  uint32_t terms = own ? 0 : next_terms(w);
  Local<v8::Data> options = options_of(iso, terms);
  std::string_view from(reinterpret_cast<const char *>(url), url_len);
  Known *k = own || len < kLongScript ? nullptr : find_known(rt, shared, text, from, line, terms, false, 0);
  if (!k && !nt_source(rt, shared, source, len).ToLocal(&s)) { fail_with(rt, "RangeError: the script is too large"); return 0; }
  if (!nt_str(iso, url, url_len).ToLocal(&n)) { fail_with(rt, "RangeError: the script is too large"); return 0; }
  v8::ScriptOrigin origin = own ? own_origin(iso) : v8::ScriptOrigin(n, line ? int(line) - 1 : 0, 0, kOpen, -1, k ? Local<Value>() : nt_source_map(rt, shared), false, false, false, options);
  Local<v8::Script> script;
  if (k) {
    script = k->script.Get(iso)->BindToCurrentContext();
  } else {
    Bytecode saved;
    bool is_ahead = !own && nt_ahead_take(rt, shared, text, false, [&](auto *from_ahead) { (void)v8::ScriptCompiler::Compile(cx, from_ahead, s, origin).ToLocal(&script); }, &saved);
    if (is_ahead && script.IsEmpty()) return caught(rt, cx, tc);
    if (!own && !is_ahead && !saved.was_asked) saved = nt_find_code(text, false);
    auto [code, code_len] = own ? own_code(text) : std::pair<const uint8_t *, size_t>(saved.bytes.get(), saved.len);
    bool (*ask)(int, void *);
    std::shared_ptr<void> hints;
    if (!is_ahead && !own && !code_len && len >= NT_V8_LONG_SCRIPT && !nt_recording()) hints = nt_bundle_hints(rt, shared ? std::string_view(shared->bytes).substr(0, shared->code) : text, shared && shared->is_ascii, &ask);
    if (hints) {
      v8::ScriptCompiler::Source src(s, origin, ask, hints.get());
      if (!v8::ScriptCompiler::Compile(cx, &src, v8::ScriptCompiler::kConsumeCompileHints).ToLocal(&script)) return caught(rt, cx, tc);
    }
    v8::ScriptCompiler::Source src(s, origin, nt_saved_code(code, code_len), saved.task);
    if (!is_ahead && !hints && !v8::ScriptCompiler::Compile(cx, &src, code_len ? v8::ScriptCompiler::kConsumeCodeCache : nt_recording() || nt_is_noted(from) ? v8::ScriptCompiler::kProduceCompileHints : v8::ScriptCompiler::kNoCompileOptions).ToLocal(&script)) return caught(rt, cx, tc);
    if (!own) nt_count_code(src.GetCachedData());
    if (!own) know(rt, shared, text, s, from, line, terms, script->GetUnboundScript(), {}, 0, code_len);
  }
  if (!script->Run(cx).ToLocal(&r)) return caught(rt, cx, tc);
  if (own) keep_own(rt, text, script);
  return make(rt, r);
}
nt_v8_val nt_v8_compile_handler(nt_v8_rt *rt, uint32_t world, const uint8_t *name, size_t name_len, int32_t on_error, const uint8_t *body, size_t len, const uint8_t *url, size_t url_len, const nt_v8_val *scopes, size_t scope_count) {
  NT_TRY(rt, world);
  Local<v8::String> s, n, title;
  if (!nt_str(iso, body, len).ToLocal(&s) || !nt_str(iso, url, url_len).ToLocal(&n) || !nt_str(iso, name, name_len).ToLocal(&title)) { fail_with(rt, "RangeError: the script is too large"); return 0; }
  Local<v8::String> params[] = {literal(iso, "event"), literal(iso, "source"), literal(iso, "lineno"), literal(iso, "colno"), literal(iso, "error")};
  Local<v8::Object> around[4];
  size_t count = 0;
  for (size_t i = 0; i < scope_count && count < 4; i++)
    if (Local<Value> v = value(rt, scopes[i]); v->IsObject()) around[count++] = v.As<v8::Object>();
  v8::ScriptCompiler::Source source(s, v8::ScriptOrigin(n, 0, 0, kOpen));
  Local<v8::Function> f;
  if (!v8::ScriptCompiler::CompileFunction(cx, &source, on_error ? 5 : 1, params, count, around).ToLocal(&f)) return caught(rt, cx, tc);
  f->SetName(title);
  return make(rt, f);
}
nt_v8_val nt_v8_invoke(nt_v8_rt *rt, uint32_t world, nt_v8_val function, nt_v8_val self, const nt_v8_val *args, size_t argc) {
  NT_TRY(rt, world);
  if (find(rt, function).IsEmpty()) return nt_v8_undefined(rt);
  Local<Value> f = value(rt, function), r;
  if (!f->IsFunction()) { fail_with(rt, "TypeError: the value is not a function"); return 0; }
  std::vector<Local<Value>> list(argc);
  for (size_t i = 0; i < argc; i++) list[i] = value(rt, args[i]);
  if (!f.As<v8::Function>()->Call(cx, value(rt, self), int(argc), list.data()).ToLocal(&r)) return caught(rt, cx, tc);
  return make(rt, r);
}
void nt_v8_checkpoint(nt_v8_rt *rt) {
  if (!rt->iso) return;
  Enter e(rt);
  // A task that `scheduler.yield()` asked about keeps nothing for the next.
  if (rt->keeps_state) rt->iso->SetContinuationPreservedEmbedderData(v8::Undefined(rt->iso));
  rt->iso->PerformMicrotaskCheckpoint();
  if (!rt->frame && rt->iso->IsExecutionTerminating()) nt_go_on(rt);
}
void nt_v8_enqueue(nt_v8_rt *rt, uint32_t world, nt_v8_val function) {
  Enter e(rt);
  v8::Context::Scope cs(nt_world(rt, world)->context.Get(rt->iso));
  Local<Value> f = value(rt, function);
  if (f->IsFunction()) rt->iso->EnqueueMicrotask(f.As<v8::Function>());
}
void nt_v8_let_enqueue(nt_v8_rt *rt, uint32_t world, int32_t on) {
  // A page without any script has no world yet.
  if (world < rt->worlds.size() && rt->worlds[world]) rt->worlds[world]->group->may_enqueue = on;
}
void nt_v8_hear(nt_v8_rt *rt, int32_t begins) {
  if (begins) rt->hearing++;
  else if (rt->hearing) rt->hearing--;
}
int32_t nt_v8_take_uncaught(nt_v8_rt *rt, uint32_t group, nt_v8_uncaught *o) {
  Group *g = group_at(rt, group);
  if (!g || g->reports.empty()) return -rt->stops;
  Enter e(rt);
  rt->taken = std::move(g->reports.front());
  g->reports.pop_front();
  Report &r = rt->taken;
  if (r.kind && r.kind != 3 && r.world < rt->worlds.size() && rt->worlds[r.world]) {
    Local<v8::Context> cx = rt->worlds[r.world]->context.Get(rt->iso);
    v8::Context::Scope cs(cx);
    Local<Value> reason = r.failure.value.Get(rt->iso);
    std::string url = std::move(r.failure.url);
    uint32_t line = r.failure.line, column = r.failure.column;
    describe_failure(rt, cx, reason, v8::Exception::CreateMessage(rt->iso, reason), r.failure);
    if (r.failure.url.empty() && !url.empty()) {
      r.failure.url = std::move(url);
      r.failure.line = line;
      r.failure.column = column;
    }
  }
  o->kind = r.kind;
  o->world = r.world;
  o->promise = r.promise.IsEmpty() ? nt_v8_undefined(rt) : make(rt, r.promise.Get(rt->iso));
  lend_failure(rt, r.failure, &o->failure);
  return 1;
}
nt_v8_val nt_v8_host_function(nt_v8_rt *rt, uint32_t world, uint32_t op, double data) {
  NT_TRY(rt, world);
  Local<Value> pair[] = {v8::Integer::NewFromUnsigned(iso, op), v8::Number::New(iso, data)};
  Local<v8::Function> f;
  if (!v8::Function::New(cx, function_called, v8::Array::New(iso, pair, 2), 0, v8::ConstructorBehavior::kThrow).ToLocal(&f)) return nt_v8_undefined(rt);
  return make(rt, f);
}
int32_t nt_v8_to_json(nt_v8_rt *rt, uint32_t world, nt_v8_val v, nt_v8_text *o) {
  NT_TRY(rt, world);
  *o = {nullptr, 0};
  Local<v8::String> s;
  if (!v8::JSON::Stringify(cx, value(rt, v)).ToLocal(&s)) { caught(rt, cx, tc); return -1; }
  rt->lent = utf8(iso, s);
  *o = {rt->lent.data(), rt->lent.size()};
  return 0;
}
// The names the host asks for are nearly all constants of its program, so where one stands tells which it is.
// To find a string in V8's table takes longer than to read the property.
static Local<v8::String> key_named(nt_v8_rt *rt, const uint8_t *name, size_t len) {
  Key &k = rt->keys[(reinterpret_cast<uintptr_t>(name) >> 2 ^ len) % rt->keys.size()];
  std::string_view text(reinterpret_cast<const char *>(name), len);
  if (k.name.IsEmpty() || k.text != text) {
    k.name.Reset(rt->iso, nt_str(rt->iso, name, len, v8::NewStringType::kInternalized).ToLocalChecked());
    k.text = text;
  }
  return k.name.Get(rt->iso);
}
int32_t nt_v8_get(nt_v8_rt *rt, uint32_t world, nt_v8_val object, const uint8_t *name, size_t len, nt_v8_arg *o, nt_v8_text *text) {
  NT_TRY(rt, world);
  *o = {};
  *text = {nullptr, 0};
  Local<Value> from = value(rt, object), v;
  Local<v8::Object> target;
  if (!from->ToObject(cx).ToLocal(&target)) { caught(rt, cx, tc); return -1; }
  if (!target->Get(cx, key_named(rt, name, len)).ToLocal(&v)) { caught(rt, cx, tc); return -1; }
  // Its ids are those of this world's page, whichever window's member is running.
  Asked asked(w);
  if (describe(iso, v, *o)) {
    o->handle = make(rt, v);
    if (rt->frame) rt->frame->read.push_back(o->handle);
  } else if (o->kind == NT_V8_TEXT) {
    rt->lent = utf8(iso, v.As<v8::String>());
    o->len = uint32_t(rt->lent.size());
    *text = {rt->lent.data(), rt->lent.size()};
  }
  return 0;
}
void nt_v8_name_list(nt_v8_rt *rt, uint32_t list, const uint8_t *names, size_t len) {
  Enter enter(rt);
  auto &all = rt->name_lists[list];
  all.clear();
  for (size_t at = 0; at < len;) {
    size_t end = at;
    while (end < len && names[end] != ' ') end++;
    all.emplace_back(rt->iso, literal(rt->iso, std::string(reinterpret_cast<const char *>(names) + at, end - at)));
    at = end + 1;
  }
}
uint64_t nt_v8_names_in(nt_v8_rt *rt, uint32_t world, nt_v8_val object, uint32_t list) {
  constexpr uint64_t kNoList = uint64_t(1) << 63;
  auto found = rt->name_lists.find(list);
  if (found == rt->name_lists.end()) return kNoList;
  NT_TRY(rt, world);
  Local<Value> from = value(rt, object);
  // Only plain objects can be asked without a script or the host hearing of it.
  for (Local<Value> at = from; !at->IsNull(); at = at.As<v8::Object>()->GetPrototype())
    if (!at->IsObject() || at->IsProxy() || at.As<v8::Object>()->InternalFieldCount()) return kNoList - 1;
  uint64_t there = 0, bit = 1;
  for (const auto &name : found->second) {
    if (from.As<v8::Object>()->Has(cx, name.Get(iso)).FromMaybe(true)) {
      there |= bit;
      // A getter can give the object more names.
      for (Local<Value> at = from; at->IsObject(); at = at.As<v8::Object>()->GetPrototype())
        if (at.As<v8::Object>()->HasRealNamedCallbackProperty(cx, name.Get(iso)).FromMaybe(true)) return kNoList - 1;
    }
    bit <<= 1;
  }
  return there;
}

// ---- modules

static nt_v8_val compile_module(nt_v8_rt *rt, uint32_t world, const std::shared_ptr<const SharedText> &shared, const uint8_t *source, size_t len, const uint8_t *url, size_t url_len) {
  NT_TRY(rt, world);
  Local<v8::String> s, n;
  // The terms are a nonce, the base address and more, with zero bytes between them.
  size_t gap = rt->terms.find('\0');
  std::string base = gap == std::string::npos ? "" : rt->terms.substr(gap + 1, rt->terms.find('\0', gap + 1) - gap - 1);
  std::string_view from(reinterpret_cast<const char *>(url), url_len);
  uint32_t terms = next_terms(w);
  Local<v8::Data> options = options_of(iso, terms);
  std::string_view text(reinterpret_cast<const char *>(source), len);
  Known *k = find_known(rt, shared, text, from, 0, terms, true, world);
  if (!k && (!nt_source(rt, shared, source, len).ToLocal(&s) || !nt_str(iso, url, url_len).ToLocal(&n))) { fail_with(rt, "RangeError: the module is too large"); return 0; }
  auto keep = [&](Local<v8::Module> m) {
    rt->modules.emplace(m->GetIdentityHash(), Module{v8::Global<v8::Module>(iso, m), world, std::string(from), base, {}, {}});
    return make(rt, m);
  };
  if (k) return keep(nt_new_module(iso, k->module.Get(iso)));
  v8::ScriptOrigin origin(n, 0, 0, kOpen, -1, nt_source_map(rt, shared), false, false, true, options);
  Local<v8::Module> m;
  Bytecode saved;
  bool is_ahead = nt_ahead_take(rt, shared, text, true, [&](auto *from_ahead) { (void)v8::ScriptCompiler::CompileModule(cx, from_ahead, s, origin).ToLocal(&m); }, &saved);
  if (is_ahead && m.IsEmpty()) return caught(rt, cx, tc);
  if (!is_ahead && !saved.was_asked) saved = nt_find_code(text, true);
  v8::ScriptCompiler::CachedData *code = nt_saved_code(saved.bytes.get(), saved.len);  // V8 deletes it
  v8::ScriptCompiler::Source src(s, origin, code, saved.task);
  if (!is_ahead && !v8::ScriptCompiler::CompileModule(iso, &src, code ? v8::ScriptCompiler::kConsumeCodeCache : nt_recording() || nt_is_noted(from) ? v8::ScriptCompiler::kProduceCompileHints : v8::ScriptCompiler::kNoCompileOptions).ToLocal(&m)) return caught(rt, cx, tc);
  nt_count_code(code);
  know(rt, shared, text, s, from, 0, terms, {}, m->GetUnboundModuleScript(), world, code);
  return keep(m);
}
nt_v8_val nt_v8_module(nt_v8_rt *rt, uint32_t world, const uint8_t *source, size_t len, const uint8_t *url, size_t url_len) {
  return compile_module(rt, world, nt_share_text(rt, source, len), source, len, url, url_len);
}
nt_v8_val nt_v8_module_kept(nt_v8_rt *rt, uint32_t world, uint64_t name, const uint8_t *url, size_t url_len) {
  std::shared_ptr<const SharedText> text = nt_kept_text(rt, name);
  if (!text) nt_die("a module was named that is no text");
  return compile_module(rt, world, text, reinterpret_cast<const uint8_t *>(text->bytes.data()), text->bytes.size(), url, url_len);
}
uint32_t nt_v8_module_requests(nt_v8_rt *rt, nt_v8_val v) {
  Enter e(rt);
  Local<v8::Module> m = module_at(rt, v);
  return m.IsEmpty() ? 0 : uint32_t(m->GetModuleRequests()->Length());
}
void nt_v8_module_request(nt_v8_rt *rt, nt_v8_val v, uint32_t i, nt_v8_request *o) {
  Enter e(rt);
  *o = {};
  Local<v8::Module> m = module_at(rt, v);
  if (m.IsEmpty() || i >= uint32_t(m->GetModuleRequests()->Length())) return;
  Local<v8::ModuleRequest> r = m->GetModuleRequests()->Get(int(i)).As<v8::ModuleRequest>();
  rt->lent = utf8(rt->iso, r->GetSpecifier());
  rt->lent_attributes = attributes_of(rt->iso, r->GetImportAttributes(), 3);
  const Attributes &a = rt->lent_attributes;
  *o = {{rt->lent.data(), rt->lent.size()}, {a.type.data(), a.type.size()}, {a.unknown.data(), a.unknown.size()}};
}
int32_t nt_v8_module_link(nt_v8_rt *rt, nt_v8_val v, const nt_v8_val *resolved, size_t len) {
  Enter e(rt);
  Local<v8::Module> m = module_at(rt, v);
  Module *info = m.IsEmpty() ? nullptr : module_info(rt, m);
  if (!info || len != size_t(m->GetModuleRequests()->Length())) return -1;
  std::vector<v8::Global<v8::Module>> to;
  for (size_t i = 0; i < len; i++) {
    Local<v8::Module> d = module_at(rt, resolved[i]);
    if (d.IsEmpty()) return -1;
    to.emplace_back(rt->iso, d);
  }
  info->to = std::move(to);
  return 0;
}
nt_v8_val nt_v8_module_evaluate(nt_v8_rt *rt, uint32_t world, nt_v8_val v) {
  NT_TRY(rt, world);
  Local<v8::Module> m = module_at(rt, v);
  if (m.IsEmpty()) { fail_with(rt, "TypeError: the value is not a module"); return 0; }
  if (m->GetStatus() == v8::Module::kUninstantiated && !m->InstantiateModule(cx, resolve).FromMaybe(false)) return caught(rt, cx, tc);
  Local<Value> r;
  if (!m->Evaluate(cx).ToLocal(&r)) return caught(rt, cx, tc);
  return make(rt, r);
}

nt_v8_val nt_v8_json_module(nt_v8_rt *rt, uint32_t world, const uint8_t *source, size_t len, const uint8_t *url, size_t url_len) {
  NT_TRY(rt, world);
  Local<v8::String> s, n;
  Local<Value> json;
  if (!nt_str(iso, source, len).ToLocal(&s) || !nt_str(iso, url, url_len).ToLocal(&n)) { fail_with(rt, "RangeError: the module is too large"); return 0; }
  json = local<Value>(v8__JSON__Parse(raw(cx), raw(s)));
  if (json.IsEmpty()) return caught(rt, cx, tc);
  const void *names[] = {raw(literal(iso, "default"))};
  Local<v8::Module> m = local<v8::Module>(v8__Module__CreateSyntheticModule(iso, raw(n), 1, names, json_module));
  Module info{v8::Global<v8::Module>(iso, m), world, std::string(reinterpret_cast<const char *>(url), url_len), {}, {}, {}};
  info.json.Reset(iso, json);
  rt->modules.emplace(m->GetIdentityHash(), std::move(info));
  return make(rt, m);
}

int32_t nt_v8_has_left(nt_v8_rt *rt, uint32_t group) {
  Group *g = group_at(rt, group);
  return g && !(g->imports.empty() && g->reports.empty());
}
int32_t nt_v8_take_import(nt_v8_rt *rt, uint32_t group, nt_v8_import *o) {
  Group *g = group_at(rt, group);
  if (!g || g->imports.empty()) return 0;
  Enter e(rt);
  rt->import = std::move(g->imports.front());
  g->imports.pop_front();
  Import &i = rt->import;
  *o = {i.world, 0, make(rt, i.promise.Get(rt->iso)), {i.referrer.data(), i.referrer.size()},
        {{i.specifier.data(), i.specifier.size()}, {i.with.type.data(), i.with.type.size()}, {i.with.unknown.data(), i.with.unknown.size()}}};
  i.promise.Reset();
  return 1;
}
void nt_v8_finish_import(nt_v8_rt *rt, nt_v8_val request, nt_v8_val module) {
  Enter e(rt);
  v8::Isolate *iso = rt->iso;
  Local<v8::Promise::Resolver> d = request_of(rt, request);
  Local<v8::Context> cx;
  if (d.IsEmpty() || !d.As<v8::Object>()->GetCreationContext(iso).ToLocal(&cx) || !world_of(cx)) return;
  v8::Context::Scope cs(cx);
  v8::TryCatch tc(iso);
  Local<v8::Module> m = module_at(rt, module);
  Local<Value> done;
  if (m.IsEmpty()) {
    (void)d->Reject(cx, v8::Exception::TypeError(literal(iso, "The value is not a module")));
    return;
  }
  if ((m->GetStatus() != v8::Module::kUninstantiated || m->InstantiateModule(cx, resolve).FromMaybe(false)) && m->Evaluate(cx).ToLocal(&done)) {
    Local<Value> pair[] = {d, m->GetModuleNamespace()};
    Local<v8::Function> good, bad;
    if (v8::Function::New(cx, imported, v8::Array::New(iso, pair, 2)).ToLocal(&good) && v8::Function::New(cx, import_failed, d).ToLocal(&bad))
      (void)done.As<v8::Promise>()->Then(cx, good, bad);
  } else if (tc.HasTerminated()) {
    if (!rt->frame) nt_go_on(rt);
  } else if (tc.HasCaught()) {
    (void)d->Reject(cx, tc.Exception());
  }
}
void nt_v8_fail_import(nt_v8_rt *rt, nt_v8_val request, nt_v8_val error) {
  Enter e(rt);
  Local<v8::Promise::Resolver> d = request_of(rt, request);
  Local<v8::Context> cx;
  if (d.IsEmpty() || !d.As<v8::Object>()->GetCreationContext(rt->iso).ToLocal(&cx) || !world_of(cx)) return;
  v8::Context::Scope cs(cx);
  (void)d->Reject(cx, value(rt, error));
}

// ---- data

nt_v8_packet *nt_v8_pack(nt_v8_rt *rt, uint32_t world, nt_v8_val v, const nt_v8_val *transfer, size_t count) {
  NT_TRY(rt, world);
  auto packet = std::make_unique<nt_v8_packet>();
  PacketWriter writer(rt, w, packet.get());
  v8::ValueSerializer out(iso, &writer);
  writer.out = &out;
  std::vector<Local<v8::ArrayBuffer>> moved;
  for (size_t i = 0; i < count; i++) {
    Local<Value> from = value(rt, transfer[i]);
    std::string at = std::to_string(i);
    std::string problem;
    if (from->IsObject() && (is_wrapper(from.As<v8::Object>()) || (!from->IsArrayBuffer() && can_move(iso, from.As<v8::Object>())))) {
      writer.moving.push_back(from.As<v8::Object>());
      continue;
    }
    if (!from->IsArrayBuffer()) problem = "Value at index " + at + " does not have a transferable type.";
    else if (std::find(moved.begin(), moved.end(), from) != moved.end()) problem = "ArrayBuffer at index " + at + " is a duplicate of an earlier ArrayBuffer.";
    else if (from.As<v8::ArrayBuffer>()->WasDetached()) problem = "ArrayBuffer at index " + at + " is already detached.";
    else if (!from.As<v8::ArrayBuffer>()->IsDetachable()) problem = "ArrayBuffer at index " + at + " is not detachable and could not be transferred.";
    if (!problem.empty()) {
      throw_uncloneable(rt, w, problem);
      caught(rt, cx, tc);
      return nullptr;
    }
    out.TransferArrayBuffer(uint32_t(moved.size()), from.As<v8::ArrayBuffer>());
    moved.push_back(from.As<v8::ArrayBuffer>());
  }
  out.WriteHeader();
  bool ok = out.WriteValue(cx, value(rt, v)).FromMaybe(false);
  // The memory itself moves, however large it is.
  for (size_t i = 0; ok && i < moved.size(); i++) {
    packet->buffers.push_back(v8__ArrayBuffer__GetBackingStore(raw(moved[i])));
    ok = !moved[i]->Detach(Local<Value>()).IsNothing();
  }
  if (!ok) {
    caught(rt, cx, tc);
    return nullptr;
  }
  std::tie(packet->bytes, packet->len) = out.Release();
  return packet.release();
}
nt_v8_val nt_v8_unpack(nt_v8_rt *rt, uint32_t world, nt_v8_packet *taken, const nt_v8_val *wrappers, size_t count) {
  std::unique_ptr<nt_v8_packet> packet(taken);
  NT_TRY(rt, world);
  PacketReader reader(w, packet.get());
  if (packet->has_errors) {
    Local<v8::Function> f;
    if (!dom_exception(w).ToLocal(&f) || !f->Get(cx, literal(iso, "prototype")).ToLocal(&reader.error_prototype)) return caught(rt, cx, tc);
  }
  for (size_t i = 0; i < count; i++) {
    Local<Value> v = value(rt, wrappers[i]);
    if (!v->IsObject()) { fail_with(rt, "TypeError: there is no wrapper for an object that moved"); return 0; }
    reader.moved.push_back(v.As<v8::Object>());
  }
  for (auto &about : packet->described) {
    PacketReader plain(w, about.get());
    v8::ValueDeserializer in(iso, about->bytes, about->len, &plain);
    plain.in = &in;
    Local<Value> given[] = {v8::Undefined(iso), v8::Undefined(iso)}, copy;
    if (!in.ReadHeader(cx).FromMaybe(false) || !in.ReadValue(cx).ToLocal(&given[1])) return caught(rt, cx, tc);
    if (!call_cloner(w, 2, given).ToLocal(&copy) || !copy->IsObject()) return caught(rt, cx, tc);
    reader.copies.push_back(copy.As<v8::Object>());
  }
  v8::ValueDeserializer in(iso, packet->bytes, packet->len, &reader);
  reader.in = &in;
  for (size_t i = 0; i < packet->buffers.size(); i++)
    in.TransferArrayBuffer(uint32_t(i), local<v8::ArrayBuffer>(v8__ArrayBuffer__New__with_backing_store(iso, packet->buffers[i])));
  Local<Value> r;
  if (!in.ReadHeader(cx).FromMaybe(false) || !in.ReadValue(cx).ToLocal(&r)) return caught(rt, cx, tc);
  return make(rt, r);
}
nt_v8_val nt_v8_packet_text(nt_v8_rt *rt, const nt_v8_packet *p) {
  nt_v8_text all;
  if (!nt_v8_packet_bytes(p, &all) || all.len > size_t(v8::String::kMaxLength)) return 0;
  Enter e(rt);
  Local<v8::String> s;
  if (!v8::String::NewFromOneByte(rt->iso, reinterpret_cast<const uint8_t *>(all.data), v8::NewStringType::kNormal, int(all.len)).ToLocal(&s)) return 0;
  return make(rt, s);
}
nt_v8_packet *nt_v8_packet_of_text(nt_v8_rt *rt, nt_v8_val text) {
  Enter e(rt);
  Local<Value> v = value(rt, text);
  if (!v->IsString()) return nt_v8_packet_of(nullptr, 0);
  std::vector<uint8_t> bytes(size_t(v.As<v8::String>()->Length()));
  v.As<v8::String>()->WriteOneByte(rt->iso, 0, uint32_t(bytes.size()), bytes.data());
  return nt_v8_packet_of(bytes.data(), bytes.size());
}
nt_v8_val nt_v8_clone_maker(nt_v8_rt *rt, uint32_t world) {
  Enter e(rt);
  Local<v8::Context> cx = nt_world(rt, world)->context.Get(rt->iso);
  v8::Context::Scope cs(cx);
  Local<v8::Function> f;
  return v8::Function::New(cx, add_clonable).ToLocal(&f) ? make(rt, f) : nt_v8_undefined(rt);
}
nt_v8_val nt_v8_task_state(nt_v8_rt *rt, uint32_t world) {
  Enter e(rt);
  Local<v8::Context> cx = nt_world(rt, world)->context.Get(rt->iso);
  v8::Context::Scope cs(cx);
  Local<v8::Function> f;
  rt->keeps_state = true;
  return v8::Function::New(cx, task_state).ToLocal(&f) ? make(rt, f) : nt_v8_undefined(rt);
}
nt_v8_packet::~nt_v8_packet() {
  free(bytes);
  for (SharedStore &b : buffers) std__shared_ptr__v8__BackingStore__reset(&b);
  for (SharedStore &b : shared) std__shared_ptr__v8__BackingStore__reset(&b);
  for (v8::CompiledWasmModule *m : modules) v8__CompiledWasmModule__DELETE(m);
}
void nt_v8_packet_free(nt_v8_packet *p) { delete p; }
void nt_v8_mark_hosted(nt_v8_rt *rt, uint32_t world, nt_v8_val prototypes, int32_t moves) {
  NT_TRY(rt, world);
  Local<Value> list = value(rt, prototypes), one;
  if (!list->IsArray()) return;
  rt->hosted = true;
  for (uint32_t i = 0; i < list.As<v8::Array>()->Length(); i++)
    if (list.As<v8::Array>()->Get(cx, i).ToLocal(&one) && one->IsObject()) (void)one.As<v8::Object>()->SetPrivate(cx, constant_key(iso, "hosted"), v8::Boolean::New(iso, moves != 0));
}
size_t nt_v8_packet_copied(const nt_v8_packet *p, uint32_t *out, size_t cap) {
  std::copy_n(p->copied.begin(), std::min(cap, p->copied.size()), out);
  return p->copied.size();
}
int32_t nt_v8_packet_bytes(const nt_v8_packet *p, nt_v8_text *o) {
  auto is_plain = [](const nt_v8_packet *q) { return q->buffers.empty() && q->shared.empty() && q->modules.empty() && q->copied.empty(); };
  if (!is_plain(p)) return 0;
  *o = {reinterpret_cast<const char *>(p->bytes), p->len};
  if (p->described.empty()) return 1;
  // V8's own bytes begin with 0xff. After a 0 come the number of described objects, their sizes,
  // their bytes, and then the value's own.
  std::vector<uint8_t> &all = p->bundle;
  auto add = [&](const void *at, size_t n) { all.insert(all.end(), static_cast<const uint8_t *>(at), static_cast<const uint8_t *>(at) + n); };
  auto add_size = [&](uint64_t n) { add(&n, sizeof n); };
  size_t total = 1 + 8 * (1 + p->described.size()) + p->len;
  for (auto &d : p->described) {
    if (!is_plain(d.get()) || !d->described.empty()) return 0;
    total += d->len;
  }
  all.clear();
  all.reserve(total);
  all.push_back(0);
  add_size(p->described.size());
  for (auto &d : p->described) add_size(d->len);
  for (auto &d : p->described) add(d->bytes, d->len);
  add(p->bytes, p->len);
  *o = {reinterpret_cast<const char *>(all.data()), all.size()};
  return 1;
}
nt_v8_packet *nt_v8_packet_copy(const nt_v8_packet *p) {
  if (!p->buffers.empty() || !p->shared.empty() || !p->modules.empty() || !p->copied.empty()) return nullptr;
  std::unique_ptr<nt_v8_packet> to(nt_v8_packet_of(p->bytes, p->len));
  if (!to) return nullptr;
  to->has_errors = p->has_errors;
  for (auto &d : p->described) {
    to->described.emplace_back(nt_v8_packet_copy(d.get()));
    if (!to->described.back()) return nullptr;
  }
  return to.release();
}
nt_v8_packet *nt_v8_packet_of(const uint8_t *bytes, size_t n) {
  auto packet = std::make_unique<nt_v8_packet>();
  if (n > 9 && !bytes[0]) {  // see nt_v8_packet_bytes
    auto size_at = [&](size_t i) { uint64_t v; memcpy(&v, bytes + 1 + 8 * i, 8); return v; };
    uint64_t count = size_at(0);
    size_t left = n - 9;
    if (count <= left / 8) {
      const uint8_t *at = bytes + 9 + 8 * count;
      left -= 8 * count;
      uint64_t i = 0;
      for (; i < count && size_at(i + 1) <= left; i++) {
        size_t size = size_at(i + 1);
        auto one = std::make_unique<nt_v8_packet>();
        one->bytes = static_cast<uint8_t *>(malloc(size ? size : 1));
        if (!one->bytes) abort();
        if (size) memcpy(one->bytes, at, size);
        one->len = size;
        packet->described.push_back(std::move(one));
        at += size;
        left -= size;
      }
      if (i == count) {
        bytes = at;
        n = left;
      } else {
        packet->described.clear();
      }
    }
  }
  // V8 would take bytes without its mark for some of its oldest format. It refuses a mark without a version.
  static const uint8_t bad = 0xff;
  if (!n || bytes[0] != bad) {
    packet->described.clear();
    bytes = &bad;
    n = 1;
  }
  packet->bytes = static_cast<uint8_t *>(malloc(n));
  if (!packet->bytes) abort();
  memcpy(packet->bytes, bytes, n);
  packet->len = n;
  // Only the reader knows whether there are any.
  packet->has_errors = true;
  return packet.release();
}
int32_t nt_v8_buffer(nt_v8_rt *rt, nt_v8_val v, nt_v8_text *o) {
  Enter e(rt);
  uint8_t *at = nullptr;
  size_t len = 0;
  *o = {nullptr, 0};
  if (!memory_of(value(rt, v), &at, &len)) return 0;
  *o = {reinterpret_cast<const char *>(at), len};
  return 1;
}
int32_t nt_v8_view_kind(nt_v8_rt *rt, nt_v8_val v) {
  Enter e(rt);
  Local<Value> o = value(rt, v);
  if (!o->IsArrayBufferView()) return 0;
  if (Local<Value>(o.As<v8::ArrayBufferView>()->Buffer())->IsSharedArrayBuffer()) return 1;
  bool kinds[] = {o->IsDataView(), o->IsInt8Array(), o->IsUint8Array(), o->IsUint8ClampedArray(), o->IsInt16Array(), o->IsUint16Array(), o->IsInt32Array(),
    o->IsUint32Array(), o->IsBigInt64Array(), o->IsBigUint64Array(), o->IsFloat16Array(), o->IsFloat32Array(), o->IsFloat64Array()};
  for (int i = 0; i < int(std::size(kinds)); i++)
    if (kinds[i]) return i + 2;
  return 0;
}
int32_t nt_v8_write_bytes(nt_v8_rt *rt, nt_v8_val v, const uint8_t *bytes, size_t n) {
  Enter e(rt);
  uint8_t *at = nullptr;
  size_t len = 0;
  if (!memory_of(value(rt, v), &at, &len) || n > len) return 0;
  if (n) memcpy(at, bytes, n);
  return 1;
}
nt_v8_val nt_v8_from_bytes(nt_v8_rt *rt, uint32_t world, const uint8_t *bytes, size_t n) {
  Enter e(rt);
  v8::Context::Scope cs(nt_world(rt, world)->context.Get(rt->iso));
  if (n > v8::TypedArray::kMaxByteLength) return nt_v8_undefined(rt);
  Local<v8::ArrayBuffer> b;
  if (!v8::ArrayBuffer::MaybeNew(rt->iso, n).ToLocal(&b)) return nt_v8_undefined(rt);
  if (n) memcpy(b->Data(), bytes, n);
  return make(rt, v8::Uint8Array::New(b, 0, n));
}
nt_v8_val nt_v8_new_bytes(nt_v8_rt *rt, uint32_t world, size_t n, nt_v8_text *out) {
  Enter e(rt);
  *out = {nullptr, 0};
  v8::Context::Scope cs(nt_world(rt, world)->context.Get(rt->iso));
  Local<v8::ArrayBuffer> b;
  if (n > v8::TypedArray::kMaxByteLength || !v8::ArrayBuffer::MaybeNew(rt->iso, n).ToLocal(&b)) return nt_v8_undefined(rt);
  *out = {static_cast<const char *>(b->Data()), n};
  return make(rt, v8::Uint8Array::New(b, 0, n));
}

// ---- values

nt_v8_val nt_v8_from_text(nt_v8_rt *rt, const uint8_t *text, size_t len) {
  Enter e(rt);
  Local<v8::String> s;
  return nt_str(rt->iso, text, len).ToLocal(&s) ? make(rt, s) : nt_v8_undefined(rt);
}
static void mark_called(const v8::FunctionCallbackInfo<Value> &info) {
  v8::Isolate *iso = info.GetIsolate();
  Local<v8::Context> cx = iso->GetCurrentContext();
  if (info.Length() < 2 || !info[0]->IsUint32() || !info[1]->IsObject()) return;
  uint32_t kind = info[0].As<v8::Uint32>()->Value();
  Local<v8::Private> key = kind ? v8::Private::ForApi(iso, literal(iso, kind == 1 ? "nt.markup" : "nt.address")) : code_key(iso);
  Local<v8::Object> o = info[1].As<v8::Object>();
  // A window of another origin has nothing to say.
  v8::TryCatch tries(iso);
  Local<Value> text;
  if (info.Length() > 2) {
    if (info[2]->IsString() && o->SetPrivate(cx, key, info[2]).IsJust()) info.GetReturnValue().Set(o);
  } else if (o->GetPrivate(cx, key).ToLocal(&text) && text->IsString()) info.GetReturnValue().Set(text);
}
nt_v8_val nt_v8_marker(nt_v8_rt *rt, uint32_t world) {
  NT_TRY(rt, world);
  Local<v8::Function> f;
  if (!v8::Function::New(cx, mark_called, Local<Value>(), 0, v8::ConstructorBehavior::kThrow).ToLocal(&f)) return nt_v8_undefined(rt);
  return make(rt, f);
}
void nt_v8_code_limit(nt_v8_rt *rt, uint32_t world, const uint8_t *error, size_t len, int32_t watched) {
  NT_TRY(rt, world);
  w->bars_code = len > 0;
  cx->AllowCodeGenerationFromStrings(!len && !watched && w->trust.IsEmpty());
  Local<v8::String> s;
  if (len && nt_str(iso, error, len).ToLocal(&s)) cx->SetErrorMessageForCodeGenerationFromStrings(s);
}
void nt_v8_code_trust(nt_v8_rt *rt, uint32_t world, nt_v8_val check) {
  NT_TRY(rt, world);
  Local<Value> f = value(rt, check);
  if (!f->IsFunction()) return;
  w->trust.Reset(iso, f.As<v8::Function>());
  cx->AllowCodeGenerationFromStrings(false);
  if (!w->bars_code) cx->SetErrorMessageForCodeGenerationFromStrings(v8::String::NewFromUtf8Literal(iso, "Evaluating a string as JavaScript violates this document's Trusted Type assignment requirements."));
}
void nt_v8_act_for(nt_v8_rt *rt, int64_t group) { rt->acts_for = group; }
void nt_v8_wasm_limit(nt_v8_rt *rt, uint32_t world, const uint8_t *error, size_t len, int32_t watched) {
  NT_TRY(rt, world);
  w->bars_wasm = len > 0;
  w->watches_wasm = watched;
  Local<v8::String> s;
  if (len && nt_str(iso, error, len).ToLocal(&s)) cx->SetErrorMessageForWasmCodeGeneration(s);
}
int32_t nt_v8_code_tried(nt_v8_rt *rt, uint32_t world, nt_v8_site *o) {
  *o = {};
  // Asked after every task, also of a page that ran no script yet or is just being replaced.
  World *w = world < rt->worlds.size() ? rt->worlds[world].get() : nullptr;
  if (!w || w->barred.empty()) return 0;
  Tried t = std::move(w->barred.front());
  w->barred.erase(w->barred.begin());
  Place &p = rt->places[0] = {std::move(t.url), std::move(t.what)};
  *o = {{p.url.data(), p.url.size()}, {p.function.data(), p.function.size()}, uint32_t(t.line), uint32_t(t.column), -1, 0};
  return 1;
}
nt_v8_val nt_v8_from_number(nt_v8_rt *rt, double d) { Enter e(rt); return make(rt, v8::Number::New(rt->iso, d)); }
nt_v8_val nt_v8_from_bool(nt_v8_rt *rt, int32_t b) { Enter e(rt); return make(rt, v8::Boolean::New(rt->iso, b != 0)); }
nt_v8_val nt_v8_undefined(nt_v8_rt *rt) { Enter e(rt); return make(rt, v8::Undefined(rt->iso)); }
nt_v8_val nt_v8_null(nt_v8_rt *rt) { Enter e(rt); return make(rt, v8::Null(rt->iso)); }
nt_v8_val nt_v8_array(nt_v8_rt *rt, uint32_t world, const nt_v8_val *items, size_t len) {
  NT_TRY(rt, world);
  std::vector<Local<Value>> list(len);
  for (size_t i = 0; i < len; i++) list[i] = value(rt, items[i]);
  return make(rt, v8::Array::New(iso, list.data(), len));
}
nt_v8_val nt_v8_records(nt_v8_rt *rt, uint32_t world, uint32_t iface, const nt_v8_change *records, size_t len) {
  NT_TRY(rt, world);
  std::vector<Local<Value>> list(len);
  for (size_t i = 0; i < len; i++) {
    const nt_v8_change &r = records[i];
    if (r.id >= w->records.size()) w->records.resize(std::max(size_t(r.id) + 1, w->records.size() + w->records.size() / 2));
    w->records[r.id] = r;
    Local<v8::Object> o = wrap(w, nt_v8_object{iface, r.id});
    // V8 is being stopped.
    if (o.IsEmpty()) return nt_v8_undefined(rt);
    list[i] = o;
  }
  return make(rt, v8::Array::New(iso, list.data(), len));
}
int32_t nt_v8_same(nt_v8_rt *rt, nt_v8_val a, nt_v8_val b) { Enter e(rt); return value(rt, a)->SameValue(value(rt, b)); }
uint32_t nt_v8_hash(nt_v8_rt *rt, nt_v8_val v) {
  Enter e(rt);
  Local<Value> o = value(rt, v);
  return o->IsObject() ? uint32_t(o.As<v8::Object>()->GetIdentityHash()) : 0;
}

// ---- wrappers

nt_v8_val nt_v8_wrap_node(nt_v8_rt *rt, uint32_t world, nt_v8_node node, uint32_t iface, nt_v8_node root, uint32_t root_iface) {
  NT_TRY(rt, world);
  Local<v8::Object> o = wrap(w, node, iface, root, root_iface);
  return o.IsEmpty() ? nt_v8_undefined(rt) : make(rt, o);
}
nt_v8_val nt_v8_wrap_object(nt_v8_rt *rt, uint32_t world, nt_v8_object object) {
  NT_TRY(rt, world);
  if (int32_t(object.iface) == rt->window && rt->window >= 0) return make(rt, nt_world(rt, object.id)->context.Get(iso)->Global());
  Local<v8::Object> o = wrap(w, object);
  return o.IsEmpty() ? nt_v8_undefined(rt) : make(rt, o);
}
static Group *calling_group(nt_v8_rt *rt) {
  if (rt->short_world) return rt->short_world->group;
  if (!rt->frame && rt->acts_for >= 0) return group_at(rt, uint32_t(rt->acts_for));
  if (!rt->frame) nt_die("a tree moved outside of a host call");
  return rt->frame->world->group;
}
void nt_v8_tree_joined(nt_v8_rt *rt, int64_t group, nt_v8_node top, nt_v8_node root, uint32_t root_iface) {
  Group *g = group < 0 ? calling_group(rt) : group_at(rt, uint32_t(group));
  if (!g) return;
  // A change in short form comes from inside of V8, and what it had lent is taken back already.
  std::optional<Enter> e;
  if (!rt->short_world) e.emplace(rt);
  for (World *w : g->worlds) {
    v8::HandleScope hs(rt->iso);
    Wrapper *moved = wrapper_at(w, top);
    if (!moved) continue;
    // In another world than the caller's nothing else may hold it while the root gets its wrapper.
    [[maybe_unused]] Local<v8::Object> alive = moved->handle.Get(rt->iso);
    Wrapper *to = wrapper_at(w, root);
    if (!to) to = wrap_alone(w, root, root_iface);
    if (to) join(rt, to, moved);
  }
}
void nt_v8_tree_left(nt_v8_rt *rt, int64_t group, const nt_v8_node *nodes, size_t len, nt_v8_node top, uint32_t top_iface) {
  Group *g = group < 0 ? calling_group(rt) : group_at(rt, uint32_t(group));
  if (!g) return;
  Enter e(rt);
  for (World *w : g->worlds) {
    Wrapper *of = nullptr;
    for (size_t i = 0; i < len; i++)
      if (Wrapper *n = wrapper_at(w, nodes[i])) (of = n)->leaves = true;
    if (!of) continue;
    v8::HandleScope hs(rt->iso);
    [[maybe_unused]] Local<v8::Object> alive = of->handle.Get(rt->iso);  // while `top` gets its wrapper
    split(rt, len, [&](size_t i) { return wrapper_at(w, nodes[i]); });
    if (wrapper_at(w, top)) continue;
    if (Wrapper *to = wrap_alone(w, top, top_iface)) join(rt, to, of);
  }
}
int32_t nt_v8_home(nt_v8_rt *rt, nt_v8_val v, nt_v8_page *page, uint32_t *world, nt_v8_arg *a) {
  if (!rt->shares) return 0;
  Enter e(rt);
  Local<Value> o = value(rt, v);
  if (!o->IsObject() || !is_wrapper(o.As<v8::Object>())) return 0;
  const Identity *who = identity(rt->iso, o.As<v8::Object>());
  World *w = home_of(rt, who);
  if (!w && who && int32_t(who->iface) == rt->window && who->id < rt->worlds.size()) w = rt->worlds[who->id].get();
  if (!w) return 0;
  *page = w->group->page;
  *world = w->id;
  *a = {NT_V8_UNDEFINED, 0, 0, 0, 0, v};
  describe_wrapper(rt->iso, o.As<v8::Object>(), *a);
  return 1;
}
// Lists by node id have room for this one afterwards.
static void make_room(World *w, uint32_t id) {
  if (id >= w->nodes.size()) w->nodes.resize(std::max(size_t(id) + 1, w->nodes.size() + w->nodes.size() / 2));
}
void nt_v8_tree_moved(nt_v8_rt *rt, uint32_t group, uint32_t world, const nt_v8_node *nodes, size_t len) {
  Group *g = group_at(rt, group);
  if (!g) return;
  Enter e(rt);
  v8::HandleScope hs(rt->iso);
  World *target = nt_world(rt, world);
  // What was lent names nodes that are gone.
  rt->loan = {};
  for (World *w : g->worlds)
    for (size_t i = 0; i + 1 < len; i += 2) {
      const nt_v8_node &to = nodes[i + 1];
      Wrapper *n = wrapper_at(w, nodes[i]);
      if (!n) continue;
      w->nodes[nodes[i].id] = nullptr;
      w->ended++;
      if (!w->main) {
        // Those of a driver's world end here. Their neighbors do too, since the whole tree moves.
        disown(rt, n);
        continue;
      }
      n->id = to.id;
      n->extra = to.generation;
      n->world = target->id;
      make_room(target, n->id);
      target->nodes[n->id] = slot_of(*n);
      Local<v8::Object> o = n->handle.Get(rt->iso);
      set_near(rt, o, near_of(rt, *n, target->seat));
      // Its `children` were a list of the page that it left.
      if (Local<Value> style = o->GetInternalField(kOwn).As<Value>(); style->IsObject()) style.As<v8::Object>()->SetInternalField(kNode, v8::Undefined(rt->iso));
    }
}
void nt_v8_object_moved(nt_v8_rt *rt, nt_v8_val v, uint32_t world, nt_v8_object to) {
  Enter e(rt);
  Local<Value> o = value(rt, v);
  if (!o->IsObject() || !is_wrapper(o.As<v8::Object>())) return;
  auto *who = static_cast<Wrapper *>(identity(rt->iso, o.As<v8::Object>()));
  World *target = nt_world(rt, world);
  if (!home_of(rt, who) || who->is_node) return;
  forget(rt, who);
  who->id = to.id;
  who->world = target->id;
  note_object(target, who);
}
size_t nt_v8_take_dead_nodes(nt_v8_rt *rt, uint32_t group, nt_v8_node *o, size_t cap) {
  Group *g = group_at(rt, group);
  if (!g) return 0;
  size_t n = 0;
  while (n < cap && !g->dead_nodes.empty()) {
    nt_v8_node d = g->dead_nodes.back();
    g->dead_nodes.pop_back();
    // Another world may hold it, or this one again.
    if (std::none_of(g->worlds.begin(), g->worlds.end(), [&](World *w) { return wrapper_at(w, d); })) o[n++] = d;
  }
  if (g->dead_nodes.empty()) {
    settle(g->dead_nodes);
    give_back(rt);
  }
  return n;
}
size_t nt_v8_take_dead_objects(nt_v8_rt *rt, uint32_t group, nt_v8_object *o, size_t cap) {
  Group *g = group_at(rt, group);
  if (!g || g->dead_objects.empty()) return 0;
  std::vector<nt_v8_object> &dead = g->dead_objects;
  if (std::exchange(g->may_repeat, false)) {
    // Something can be wrapped again after its death was queued, and is queued again when that wrapper goes.
    size_t room = std::bit_ceil(dead.size() * 2);
    std::vector<uint64_t> seen(room);
    std::erase_if(dead, [&](const nt_v8_object &x) {
      uint64_t key = (uint64_t(x.iface) << 32 | x.id) + 1;
      size_t i = key * 0x9e3779b97f4a7c15u >> 32 & (room - 1);
      while (seen[i] && seen[i] != key) i = (i + 1) & (room - 1);
      return std::exchange(seen[i], key) == key || is_held(rt, g, x);
    });
  }
  size_t n = 0;
  for (; n < cap && !dead.empty(); dead.pop_back()) o[n++] = dead.back();
  if (dead.empty()) settle(dead);
  return n;
}

nt_v8_val nt_v8_keep(nt_v8_rt *rt, nt_v8_val v) {
  Enter e(rt);
  Local<v8::Data> d = find(rt, v);
  return d.IsEmpty() ? nt_v8_undefined(rt) : make(rt, d);
}
nt_v8_val nt_v8_keep_on(nt_v8_rt *rt, nt_v8_val owner, nt_v8_val v) {
  Enter e(rt);
  Local<Value> held_by = value(rt, owner);
  Local<v8::Context> cx;
  if (!held_by->IsObject() || !held_by.As<v8::Object>()->GetCreationContext(rt->iso).ToLocal(&cx)) return nt_v8_keep(rt, v);
  v8::Context::Scope cs(cx);
  return keep_for(rt, cx, held_by.As<v8::Object>(), value(rt, v), rt->frame);
}
int32_t nt_v8_is_alive(nt_v8_rt *rt, nt_v8_val v) {
  if (!rt->iso) return 0;
  Enter e(rt);
  return !find(rt, v).IsEmpty();
}
int32_t nt_v8_promise_state(nt_v8_rt *rt, nt_v8_val v, int32_t tell) {
  Enter e(rt);
  Local<Value> value = find(rt, v).As<Value>();
  if (value.IsEmpty() || !value->IsPromise()) return 0;
  Local<v8::Promise> p = value.As<v8::Promise>();
  Local<v8::Context> cx;
  if (!p->GetCreationContext(rt->iso).ToLocal(&cx)) return 0;
  Local<v8::Private> told = v8::Private::ForApi(rt->iso, literal(rt->iso, "nt.told"));
  if (tell && !p->HasHandler()) (void)p->SetPrivate(cx, told, v8::True(rt->iso));
  return (p->HasHandler() ? 0 : 1) | (p->HasPrivate(cx, told).FromMaybe(false) ? 2 : 0);
}
void nt_v8_drop(nt_v8_rt *rt, nt_v8_val v) { drop(rt, v); }
uint64_t nt_v8_roots(nt_v8_rt *rt) { return rt->roots; }

// ---- answers

#define NT_ANSWER(rt)        \
  Frame *f = (rt)->frame;    \
  if (!f || f->number) return; \
  f->answered = true
void nt_v8_promise(nt_v8_rt *rt) { if (rt->frame) rt->frame->promises = true; }
static void nt_keep_scroll(v8::Isolate *iso, Local<v8::Context> cx, Local<v8::Promise::Resolver> d, bool was_interrupted) {
  Local<v8::Object> result = v8::Object::New(iso);
  (void)result->CreateDataProperty(cx, literal(iso, "interrupted"), v8::Boolean::New(iso, was_interrupted));
  (void)d->Resolve(cx, result);
}
nt_v8_val nt_v8_ret_scroll(nt_v8_rt *rt, int32_t is_there) {
  Frame *f = rt->frame;
  if (!f || f->number) return 0;
  f->answered = true;
  v8::HandleScope hs(rt->iso);
  Local<v8::Context> cx = f->world->context.Get(rt->iso);
  Local<v8::Promise::Resolver> d;
  if (!v8::Promise::Resolver::New(cx).ToLocal(&d)) return 0;
  f->rv->Set(d->GetPromise());
  if (!is_there) return make(rt, d);
  nt_keep_scroll(rt->iso, cx, d, false);
  return 0;
}
void nt_v8_end_scroll(nt_v8_rt *rt, nt_v8_val promise, int32_t was_interrupted) {
  Enter e(rt);
  Local<v8::Promise::Resolver> d = request_of(rt, promise);
  Local<v8::Context> cx;
  if (!d.IsEmpty() && d.As<v8::Object>()->GetCreationContext(rt->iso).ToLocal(&cx)) {
    v8::Context::Scope cs(cx);
    nt_keep_scroll(rt->iso, cx, d, was_interrupted != 0);
  }
}
void nt_v8_ret_undefined(nt_v8_rt *rt) { NT_ANSWER(rt); f->rv->SetUndefined(); }
void nt_v8_ret_null(nt_v8_rt *rt) { NT_ANSWER(rt); f->rv->SetNull(); }
void nt_v8_ret_bool(nt_v8_rt *rt, int32_t b) { NT_ANSWER(rt); f->rv->Set(b != 0); }
void nt_v8_ret_number(nt_v8_rt *rt, double d) {
  if (rt->frame && rt->frame->number) { *rt->frame->number = d; return; }
  NT_ANSWER(rt);
  f->rv->Set(d);
}
void nt_v8_ret_rect(nt_v8_rt *rt, double x, double y, double width, double height) {
  NT_ANSWER(rt);
  v8::HandleScope hs(rt->iso);
  Local<v8::Object> o = own_blank(f->world, kOwnRect);
  if (!o.IsEmpty() && put_sides(rt->iso, o, {x, y, width, height})) f->rv->Set(o);
}
void nt_v8_ret_text(nt_v8_rt *rt, const uint8_t *text, size_t len) {
  NT_ANSWER(rt);
  if (!len) return f->rv->SetEmptyString();
  v8::HandleScope hs(rt->iso);
  Local<v8::String> s;
  if (nt_str(rt->iso, text, len).ToLocal(&s)) f->rv->Set(s);
}
void nt_v8_ret_value(nt_v8_rt *rt, nt_v8_val v) {
  NT_ANSWER(rt);
  v8::HandleScope hs(rt->iso);
  f->rv->Set(value(rt, v));
}
static void answer_object(nt_v8_rt *rt, Local<v8::Object> o) {
  if (o.IsEmpty()) rt->frame->rv->SetNull(); else rt->frame->rv->Set(o);
}
void nt_v8_ret_node(nt_v8_rt *rt, nt_v8_node node, uint32_t iface, nt_v8_node root, uint32_t root_iface) {
  NT_ANSWER(rt);
  v8::HandleScope hs(rt->iso);
  answer_object(rt, wrap(f->world, node, iface, root, root_iface));
}
void nt_v8_ret_object(nt_v8_rt *rt, nt_v8_object object) {
  NT_ANSWER(rt);
  v8::HandleScope hs(rt->iso);
  answer_object(rt, wrap(f->world, object));
}
int32_t Host::operator()(const nt_v8_call *call, const nt_v8_arg *args, size_t argc, const uint8_t *text, size_t text_len) {
  calls++;
  call->rt->loan = {};
  return f(call, args, argc, text, text_len);
}
static void lend(nt_v8_rt *rt, Loan &t, World *w, const nt_v8_tree_node *nodes, size_t count, const nt_v8_element *elements,
                 const nt_v8_attr *attrs, const uint8_t *values, uint32_t rules) {
  t.call = rt->host.call();
  t.nodes = nodes;
  t.count = count;
  t.elements = elements;
  t.attrs = attrs;
  t.values = values;
  t.rules = rules;
  t.owner = w;
  t.seat = w->seat != kNoSeat ? w->seat : UINT32_MAX;
}
void nt_v8_lend_tree(nt_v8_rt *rt, const nt_v8_tree_node *nodes, size_t count, const nt_v8_element *elements, size_t,
                     const nt_v8_attr *attrs, size_t, const uint8_t *values, size_t, const uint32_t *ids, size_t id_count, uint32_t rules) {
  if (!rt->short_world && !rt->frame) return;
  Loan &t = rt->short_world ? rt->loan : rt->frame->loan;
  lend(rt, t, rt->short_world ? rt->short_world : rt->frame->world, nodes, count, elements, attrs, values, rules);
  t.ids = ids;
  t.id_count = id_count;
}
void nt_v8_lend_styles(nt_v8_rt *rt, const uint32_t *styles, size_t count, uint32_t stamp, const uint64_t *bare, size_t bare_count) {
  if (!rt->frame) return;
  Loan &t = rt->frame->loan;
  t.styles = styles;
  t.style_count = count;
  t.style_stamp = stamp;
  t.bare = bare;
  t.bare_count = bare_count;
}
void nt_v8_lend_states(nt_v8_rt *rt, uint32_t states, uint32_t focus) {
  if (!rt->frame) return;
  rt->frame->loan.states = {states | NT_V8_STATES_KNOWN, focus, rt->frame->world->group};
}
static void lend_list(nt_v8_rt *rt, const uint32_t *ids, size_t count, uint32_t step) {
  Frame *f = rt->frame;
  if (!f || f->self.IsEmpty() || !f->self->IsObject() || !is_wrapper(f->self.As<v8::Object>())) return;
  uint32_t at;
  if (!field(f->self.As<v8::Object>(), kSelf, &at) || !at) return;
  static const uint32_t none = 0;
  f->loan.list = ids ? ids : &none;
  f->loan.step = step;
  f->loan.list_count = count;
  f->loan.list_at = at;
}
void nt_v8_lend_list(nt_v8_rt *rt, const uint32_t *ids, size_t count) { lend_list(rt, ids, count, 1); }
void nt_v8_lend_refs(nt_v8_rt *rt, const nt_v8_node *nodes, size_t count) {
  static_assert(sizeof *nodes == 8 && offsetof(nt_v8_node, id) == 0);
  lend_list(rt, nodes ? &nodes->id : nullptr, count, 2);
}
void nt_v8_ret_name(nt_v8_rt *rt, uint32_t atom, int32_t upper, const uint8_t *text, size_t len) {
  NT_ANSWER(rt);
  if (!atom) return f->rv->SetEmptyString();
  v8::HandleScope hs(rt->iso);
  Names &all = f->world->group->names;
  Local<v8::String> s = keep_string(rt->iso, upper ? all.upper : all.plain, atom, text, len);
  if (!s.IsEmpty()) f->rv->Set(s);
}
int32_t nt_v8_wants_name(nt_v8_rt *rt) {
  if (rt->asked_name.IsEmpty() || rt->frame->world->group->names.asked_count >= kMaxAsked) return 0;
  // A name that a script put together may never come again.
  return rt->asked_name->InternalizeString(rt->iso) == rt->asked_name;
}
// The row of the name that the call now asks for, or NULL.
static Names::Asked *learn(nt_v8_rt *rt) {
  if (rt->asked_name.IsEmpty()) return nullptr;
  Names &all = rt->frame->world->group->names;
  if (all.asked_count >= kMaxAsked) return nullptr;
  if (all.asked_count * 2 >= all.asked.size()) {
    std::vector<Names::Asked> old(std::max(size_t(32), all.asked.size() * 2));
    old.swap(all.asked);
    for (Names::Asked &a : old)
      if (!a.text.IsEmpty()) { v8::HandleScope hs(rt->iso); asked_row(all, a.text.Get(rt->iso), a.hash) = std::move(a); }
  }
  v8::HandleScope hs(rt->iso);
  Local<v8::String> name = rt->asked_name->InternalizeString(rt->iso);
  int hash = name->GetIdentityHash();
  Names::Asked &row = asked_row(all, name, hash);
  if (row.text.IsEmpty()) {
    row.text.Reset(rt->iso, name);
    row.hash = hash;
    all.asked_count++;
  }
  return &row;
}
void nt_v8_learn_name(nt_v8_rt *rt, uint32_t atom, int32_t html) {
  if (Names::Asked *row = learn(rt)) row->atom[html != 0] = atom;
}
void nt_v8_learn_selector(nt_v8_rt *rt, uint32_t atom, uint32_t bound) {
  Names::Asked *row = learn(rt);
  if (row) row->wanted = atom, row->bound = bound;
}
void nt_v8_ret_changed(nt_v8_rt *rt, uint32_t answer, nt_v8_node node, uint32_t iface, const nt_v8_tree_node *nodes, size_t count,
                          const nt_v8_element *elements, size_t, const nt_v8_attr *attrs, size_t, const uint8_t *values, size_t, uint32_t rules) {
  if (!rt->short_world) return;
  rt->changed = answer;
  rt->made = node;
  rt->made_iface = iface;
  lend(rt, rt->loan, rt->short_world, nodes, count, elements, attrs, values, rules);
}
void nt_v8_lend_room(nt_v8_rt *rt, const uint32_t *free, size_t free_count, const uint32_t *generations, size_t slot_count, uint32_t floor) {
  if (!rt->short_world && !rt->frame) return;
  (rt->short_world ? rt->loan : rt->frame->loan).room = {free, generations, free_count, slot_count, floor};
}
void nt_v8_ret_missing(nt_v8_rt *rt) { if (rt->frame) rt->frame->answered = false; }
void nt_v8_throw_type(nt_v8_rt *rt, const uint8_t *message, size_t len) {
  NT_ANSWER(rt);
  v8::EscapableHandleScope hs(rt->iso);
  std::string text(reinterpret_cast<const char *>(message), len);
  if (f->method) text = failed_to(*f->method) + text;
  Local<v8::String> s;
  if (!nt_str(rt->iso, text.data(), text.size()).ToLocal(&s)) s = v8::String::Empty(rt->iso);
  f->thrown = hs.Escape(v8::Exception::TypeError(s));
}
void nt_v8_throw_value(nt_v8_rt *rt, nt_v8_val v) {
  NT_ANSWER(rt);
  v8::EscapableHandleScope hs(rt->iso);
  f->thrown = hs.Escape(value(rt, v));
}
void nt_v8_throw_dom(nt_v8_rt *rt, const uint8_t *name, size_t len, const uint8_t *message, size_t message_len) {
  NT_ANSWER(rt);
  v8::Isolate *iso = rt->iso;
  v8::EscapableHandleScope hs(iso);
  Local<v8::Object> e;
  Local<Value> args[2];
  Local<v8::String> s;
  args[0] = args[1] = v8::String::Empty(iso);
  std::string text(reinterpret_cast<const char *>(message), message_len);
  if (f->method) text = failed_to(*f->method) + text;
  if (nt_str(iso, text.data(), text.size()).ToLocal(&s)) args[0] = s;
  if (nt_str(iso, name, len).ToLocal(&s)) args[1] = s;
  // When this fails, for example by running out of stack, that exception is already pending.
  if (new_error(f->world, args[1], args[0]).ToLocal(&e)) f->thrown = hs.Escape(e.As<Value>());
}

}  // extern "C"
