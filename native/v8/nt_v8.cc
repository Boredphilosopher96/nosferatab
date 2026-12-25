#include "nt_v8_internal.h"

#include <mutex>
#include <new>

extern "C" {
v8::Platform *v8__Platform__NewUnprotectedDefaultPlatform(int workers, bool idle_tasks);
bool v8__Platform__PumpMessageLoop(v8::Platform *, v8::Isolate *, bool wait);
void v8__Platform__NotifyIsolateShutdown(v8::Platform *, v8::Isolate *);
v8::ArrayBuffer::Allocator *v8__ArrayBuffer__Allocator__NewDefaultAllocator();
v8::BackingStore *v8__ArrayBuffer__NewBackingStore__with_data(void *, size_t, void (*)(void *, size_t, void *), void *);
struct nt_two_pointers { void *a, *b; };
nt_two_pointers std__shared_ptr__v8__BackingStore__CONVERT__std__unique_ptr(v8::BackingStore *);
void std__shared_ptr__v8__BackingStore__reset(nt_two_pointers *);
const v8::ArrayBuffer *v8__ArrayBuffer__New__with_backing_store(v8::Isolate *, const nt_two_pointers &);
}

namespace {

// A wrapper has four internal fields: its number in two halves (V8 stores 2-byte-aligned pointers
// there, so each half is shifted left by one), its class, and the member set of its tree.
enum { kLow, kHigh, kClass, kTree, kFields };
constexpr v8::EmbedderDataTypeTag kTag = 1;
constexpr v8::ExternalPointerTypeTag kMethodTag = 1;
constexpr int kMaxScopes = 256;
constexpr int kCtxSlot = 1;

v8::Platform *g_platform;
v8::ArrayBuffer::Allocator *g_allocator;

struct Scope {
  v8::Isolate::Scope isolate;
  v8::HandleScope handles;
  v8::Context::Scope context;
  explicit Scope(nt_v8_ctx *c) : isolate(c->rt->iso), handles(c->rt->iso), context(c->handle.Get(c->rt->iso)) {}
  // V8 deletes operator new for scopes; the slots below are LIFO like a stack.
  static void *operator new(size_t, void *p) { return p; }
};

Local<v8::Context> current(nt_v8_ctx *c) { return c->handle.Get(c->rt->iso); }
nt_v8_ctx *ctx_of(Local<v8::Context> c) {
  if (c->GetNumberOfEmbedderDataFields() <= kCtxSlot) return nullptr;
  return static_cast<nt_v8_ctx *>(c->GetAlignedPointerFromEmbedderData(kCtxSlot, kTag));
}
Local<v8::String> member_name(v8::Isolate *iso, const char *s, size_t n) {
  Local<v8::String> r;
  if (!nt_str(iso, s, n, v8::NewStringType::kInternalized).ToLocal(&r)) nt_die("a member name is too long");
  return r;
}

void *half(uint64_t v) { return reinterpret_cast<void *>(uintptr_t(v & 0xffffffff) << 1); }
uint64_t field(Local<v8::Object> o, int i) { return uint64_t(uintptr_t(o->GetAlignedPointerFromInternalField(i, kTag))) >> 1; }
uint64_t number_of(Local<v8::Object> o) {
  return o->InternalFieldCount() == kFields ? field(o, kHigh) << 32 | field(o, kLow) : 0;
}

// ---- trees and wrappers

void tree_died(const v8::WeakCallbackInfo<Tree> &info) {
  Tree *t = info.GetParameter();
  t->members.Reset();
  t->ctx->trees.erase(t->id);
  delete t;
}
Tree *tree_at(nt_v8_ctx *c, uint64_t id) {
  Tree *&t = c->trees[id];
  if (t) return t;
  t = new Tree{v8::Global<v8::Set>(c->rt->iso, v8::Set::New(c->rt->iso)), c, id, false};
  t->members.SetWeak(t, tree_died, v8::WeakCallbackType::kParameter);
  return t;
}
// The set holds the wrapper and the wrapper's field holds the set, so they live and die together.
void join(nt_v8_ctx *c, Local<v8::Object> o, uint64_t tree) {
  v8::Isolate *iso = c->rt->iso;
  Local<v8::Data> old = o->GetInternalField(kTree);
  if (old->IsValue() && old.As<Value>()->IsSet()) (void)old.As<v8::Set>()->Delete(current(c), o);
  if (!tree) return o->SetInternalField(kTree, v8::Undefined(iso));
  Local<v8::Set> set = tree_at(c, tree)->members.Get(iso);
  (void)set->Add(current(c), o);
  o->SetInternalField(kTree, set);
}
void wrapper_died(const v8::WeakCallbackInfo<Wrapper> &info) {
  Wrapper *w = info.GetParameter();
  w->handle.Reset();
  w->ctx->wrappers.erase(w->self);
  w->ctx->rt->dead.push_back({w->self, w->ctx->user, w->cls, 0});
  delete w;
}
void set_number(Local<v8::Object> o, uint32_t cls, uint64_t self) {
  o->SetAlignedPointerInInternalField(kLow, half(self), kTag);
  o->SetAlignedPointerInInternalField(kHigh, half(self >> 32), kTag);
  o->SetAlignedPointerInInternalField(kClass, half(cls), kTag);
}
void bind(nt_v8_ctx *c, Local<v8::Object> o, uint32_t cls, uint64_t self, uint64_t tree) {
  set_number(o, cls, self);
  auto *w = new Wrapper{v8::Global<v8::Object>(c->rt->iso, o), c, self, cls};
  w->handle.SetWeak(w, wrapper_died, v8::WeakCallbackType::kParameter);
  c->wrappers[self] = w;
  if (tree) join(c, o, tree);
}
Local<v8::Object> wrap(nt_v8_ctx *c, uint32_t cls, uint64_t self, uint64_t tree) {
  v8::Isolate *iso = c->rt->iso;
  auto found = c->wrappers.find(self);
  if (found != c->wrappers.end()) return found->second->handle.Get(iso);
  if (!self || !cls || cls > c->rt->classes.size()) return {};
  v8::EscapableHandleScope hs(iso);
  Local<v8::Object> o;
  if (!c->rt->classes[cls - 1].tmpl.Get(iso)->InstanceTemplate()->NewInstance(current(c)).ToLocal(&o)) return {};
  bind(c, o, cls, self, tree);
  return hs.Escape(o);
}

}  // namespace

// One host call. `rv` points at the result slot that V8 gave the callback.
struct nt_v8_call {
  nt_v8_ctx *ctx;
  v8::ReturnValue<Value> rv;
  nt_v8_val self;
  uint32_t construct;  // class id under construction, or 0
  bool answered;
  bool event;  // started by V8, so there is no result slot
};

namespace {

// Text of converted arguments: a buffer on the C stack first, then heap blocks.
class Text {
 public:
  char *take(size_t n) {
    if (n <= sizeof inline_ - used_) { char *p = inline_ + used_; used_ += n; return p; }
    blocks_.emplace_back(new char[n]);
    return blocks_.back().get();
  }
 private:
  char inline_[512];
  size_t used_ = 0;
  std::vector<std::unique_ptr<char[]>> blocks_;
};

bool type_error(v8::Isolate *iso, const std::string &text) {
  iso->ThrowException(v8::Exception::TypeError(nt_str(iso, text.data(), text.size()).ToLocalChecked()));
  return false;
}
void text_arg(v8::Isolate *iso, Local<v8::String> s, Text &text, nt_v8_arg &a) {
  size_t cap = s->Utf8Length(iso);
  char *p = text.take(cap);
  a.kind = NT_V8_P_STR;
  a.a = uint64_t(uintptr_t(p));
  a.b = s->WriteUtf8(iso, p, cap, v8::String::WriteFlags::kReplaceInvalidUtf8);
}

// False means an exception is pending.
bool convert(nt_v8_ctx *c, Local<v8::Context> cx, const Method &m, uint32_t i, uint8_t spec, Local<Value> v, Text &text, nt_v8_arg &a) {
  v8::Isolate *iso = c->rt->iso;
  uint32_t kind = spec & 15;
  a = {kind, 0, 0, 0};
  if (((spec & NT_V8_P_OPT) && v->IsUndefined()) || ((spec & NT_V8_P_NULL) && v->IsNullOrUndefined())) {
    a.kind = NT_V8_NONE;
    return true;
  }
  auto wrong = [&](const char *what) {
    return type_error(iso, "Failed to execute '" + m.name + "': parameter " + std::to_string(i + 1) + " is not " + what + ".");
  };
  switch (kind) {
    case NT_V8_P_STR_NULL:
      if (v->IsNull()) { a.kind = NT_V8_P_STR; return true; }
      [[fallthrough]];
    case NT_V8_P_STR: {
      Local<v8::String> s;
      if (!v->ToString(cx).ToLocal(&s)) return false;
      text_arg(iso, s, text, a);
      return true;
    }
    case NT_V8_P_NUM: {
      double d;
      if (!v->NumberValue(cx).To(&d)) return false;
      memcpy(&a.a, &d, sizeof d);
      return true;
    }
    case NT_V8_P_I32: {
      int32_t n;
      if (!v->Int32Value(cx).To(&n)) return false;
      a.a = uint64_t(int64_t(n));
      return true;
    }
    case NT_V8_P_U32: {
      uint32_t n;
      if (!v->Uint32Value(cx).To(&n)) return false;
      a.a = n;
      return true;
    }
    case NT_V8_P_BOOL: a.a = v->BooleanValue(iso); return true;
    case NT_V8_P_WRAP: {
      uint32_t cls = 0;
      a.a = nt_v8_unwrap(c, out(v), &cls);
      a.b = cls;
      return a.a ? true : wrong("of the expected type");
    }
    case NT_V8_P_FUNC:
      if (!v->IsFunction()) return wrong("a function");
      [[fallthrough]];
    default: a.a = uint64_t(uintptr_t(out(v))); return true;
  }
}

void trampoline(const v8::FunctionCallbackInfo<Value> &info) {
  v8::Isolate *iso = info.GetIsolate();
  auto &m = *static_cast<Method *>(info.Data().As<v8::External>()->Value(kMethodTag));
  if (m.cls && !info.IsConstructCall()) {
    type_error(iso, "Class constructor " + m.name + " cannot be invoked without 'new'");
    return;
  }
  Local<v8::Context> cx = iso->GetCurrentContext();
  nt_v8_ctx *c = ctx_of(cx);
  if (!c) return;
  uint32_t given = uint32_t(info.Length()), declared = uint32_t(m.params.size());
  if (given < m.required) {
    type_error(iso, "Failed to execute '" + m.name + "': " + std::to_string(m.required) + " argument" +
                        (m.required == 1 ? "" : "s") + " required, but only " + std::to_string(given) + " present.");
    return;
  }
  bool rest = declared && (m.params.back() & NT_V8_P_REST);
  uint32_t argc = rest ? std::max(given, declared - 1) : declared;
  nt_v8_arg few[8];
  std::unique_ptr<nt_v8_arg[]> many;
  nt_v8_arg *args = few;
  if (argc > 8) { many.reset(new nt_v8_arg[argc]); args = many.get(); }
  Text text;
  for (uint32_t i = 0; i < argc; i++)
    if (!convert(c, cx, m, i, m.params[std::min(i, declared - 1)], info[int(i)], text, args[i])) return;
  uint64_t self = m.self ? m.self : m.cls ? 0 : number_of(info.This());
  nt_v8_call call{c, info.GetReturnValue(), out(info.This()), m.cls, false, false};
  c->rt->host(c->user, m.op, self, args, argc, &call);
}

void illegal(const v8::FunctionCallbackInfo<Value> &info) {
  type_error(info.GetIsolate(), "Illegal constructor");
}

Method &add_method(nt_v8_rt *rt, uint32_t op, uint32_t cls, uint64_t self, const char *name, size_t len, const uint8_t *params, size_t n) {
  rt->methods.push_back({rt, op, cls, self, std::string(name, len), std::vector<uint8_t>(params, params + n), 0});
  Method &m = rt->methods.back();
  for (uint8_t p : m.params) {
    if (p & (NT_V8_P_OPT | NT_V8_P_REST)) break;
    m.required++;
  }
  return m;
}
Local<v8::External> external(Method &m) { return v8::External::New(m.rt->iso, &m, kMethodTag); }

// ---- indexed and named property traps

template <class T>
v8::Intercepted trap(const v8::PropertyCallbackInfo<T> &info, uint32_t which, const nt_v8_arg *args, size_t argc, bool *answered = nullptr) {
  Local<v8::Object> self = info.Holder();
  nt_v8_ctx *c = ctx_of(info.GetIsolate()->GetCurrentContext());
  uint64_t cls = self->InternalFieldCount() == kFields ? field(self, kClass) : 0;
  if (!c || !cls) return v8::Intercepted::kNo;
  uint32_t op = 0;
  // Traps are inherited, so the class that owns this one travels in the callback's data.
  op = c->rt->classes[info.Data().template As<v8::Uint32>()->Value() - 1].traps[which];
  if (!op) return v8::Intercepted::kNo;
  v8::ReturnValue<T> slot = info.GetReturnValue();
  static_assert(sizeof slot == sizeof(v8::ReturnValue<Value>));
  nt_v8_call call{c, *reinterpret_cast<v8::ReturnValue<Value> *>(&slot), out(self), 0, false, false};
  c->rt->host(c->user, op, number_of(self), args, argc, &call);
  if (answered) *answered = call.answered;
  return call.answered ? v8::Intercepted::kYes : v8::Intercepted::kNo;
}
v8::Intercepted index_get(uint32_t i, const v8::PropertyCallbackInfo<Value> &info) {
  nt_v8_arg a{NT_V8_P_U32, 0, i, 0};
  return trap(info, NT_V8_INDEX_GET, &a, 1);
}
v8::Intercepted name_get(Local<v8::Name> name, const v8::PropertyCallbackInfo<Value> &info) {
  Text text;
  nt_v8_arg a;
  text_arg(info.GetIsolate(), name.As<v8::String>(), text, a);
  return trap(info, NT_V8_NAME_GET, &a, 1);
}
v8::Intercepted name_set(Local<v8::Name> name, Local<Value> v, const v8::PropertyCallbackInfo<v8::Boolean> &info) {
  Text text;
  nt_v8_arg a[2];
  text_arg(info.GetIsolate(), name.As<v8::String>(), text, a[0]);
  a[1] = {NT_V8_P_ANY, 0, uint64_t(uintptr_t(out(v))), 0};
  v8::Intercepted r = trap(info, NT_V8_NAME_SET, a, 2);
  // The slot must hold a boolean, whatever the host answered.
  if (r == v8::Intercepted::kYes) info.GetReturnValue().Set(true);
  return r;
}
v8::Intercepted name_delete(Local<v8::Name> name, const v8::PropertyCallbackInfo<v8::Boolean> &info) {
  Text text;
  nt_v8_arg a;
  text_arg(info.GetIsolate(), name.As<v8::String>(), text, a);
  v8::Intercepted r = trap(info, NT_V8_NAME_DELETE, &a, 1);
  if (r == v8::Intercepted::kYes) info.GetReturnValue().Set(true);
  return r;
}
void name_list(const v8::PropertyCallbackInfo<v8::Array> &info) {
  bool answered;
  trap(info, NT_V8_NAME_LIST, nullptr, 0, &answered);
}

// ---- events

void rejected(v8::PromiseRejectMessage m) {
  v8::PromiseRejectEvent e = m.GetEvent();
  if (e != v8::kPromiseRejectWithNoHandler && e != v8::kPromiseHandlerAddedAfterReject) return;
  v8::Isolate *iso = v8::Isolate::GetCurrent();
  v8::HandleScope hs(iso);
  Local<v8::Object> p = m.GetPromise();
  Local<v8::Context> cx;
  if (!p->GetCreationContext(iso).ToLocal(&cx)) return;
  nt_v8_ctx *c = ctx_of(cx);
  if (!c || !c->rt->rejection_op) return;
  Local<Value> reason = m.GetValue();
  if (reason.IsEmpty()) reason = v8::Undefined(iso);
  nt_v8_arg a[3] = {{NT_V8_P_I32, 0, e == v8::kPromiseHandlerAddedAfterReject, 0},
                    {NT_V8_P_ANY, 0, uint64_t(uintptr_t(out(p))), 0},
                    {NT_V8_P_ANY, 0, uint64_t(uintptr_t(out(reason))), 0}};
  void *where = nullptr;
  nt_v8_call call{c, *reinterpret_cast<v8::ReturnValue<Value> *>(&where), nullptr, 0, false, true};
  c->rt->host(c->user, c->rt->rejection_op, 0, a, 3, &call);
}

v8::MaybeLocal<v8::Promise> import_dynamic(Local<v8::Context> cx, Local<v8::Data>, Local<Value> referrer, Local<v8::String> specifier, Local<v8::FixedArray>) {
  nt_v8_ctx *c = ctx_of(cx);
  v8::Isolate *iso = c->rt->iso;
  v8::EscapableHandleScope hs(iso);
  Local<v8::Promise::Resolver> d;
  if (!v8::Promise::Resolver::New(cx).ToLocal(&d)) return {};
  if (!c->rt->import_op) {
    (void)d->Reject(cx, v8::Exception::TypeError(v8::String::NewFromUtf8Literal(iso, "import() is not available")));
    return hs.Escape(d->GetPromise());
  }
  Text text;
  nt_v8_arg a[3];
  text_arg(iso, specifier, text, a[0]);
  text_arg(iso, referrer->IsString() ? referrer.As<v8::String>() : v8::String::Empty(iso), text, a[1]);
  a[2] = {NT_V8_P_ANY, 0, uint64_t(uintptr_t(out(d))), 0};
  void *where = nullptr;
  nt_v8_call call{c, *reinterpret_cast<v8::ReturnValue<Value> *>(&where), nullptr, 0, false, true};
  c->rt->host(c->user, c->rt->import_op, 0, a, 3, &call);
  return hs.Escape(d->GetPromise());
}

struct LentText final : v8::String::ExternalOneByteStringResource {
  const char *bytes;
  size_t len;
  nt_v8_release fn;
  uint64_t arg;
  LentText(const char *b, size_t n, nt_v8_release f, uint64_t a) : bytes(b), len(n), fn(f), arg(a) {}
  ~LentText() override { if (fn) fn(arg); }
  const char *data() const override { return bytes; }
  size_t length() const override { return len; }
};
struct LentBytes { nt_v8_release fn; uint64_t arg; };

}  // namespace

struct ScopeSlot { alignas(Scope) unsigned char bytes[sizeof(Scope)]; nt_v8_ctx *ctx; };
struct nt_v8_ref { nt_v8_rt *rt; v8::Global<Value> handle; };
struct nt_v8_module { nt_v8_ctx *ctx; v8::Global<v8::Module> handle; std::vector<nt_v8_module *> links; int hash; };

void nt_die(const char *text) {
  fprintf(stderr, "nosferatab: v8 shim misused: %s\n", text);
  abort();
}
std::string nt_utf8(v8::Isolate *iso, Local<Value> v) {
  v8::HandleScope hs(iso);
  v8::TryCatch quiet(iso);
  Local<v8::String> s;
  if (v.IsEmpty() || !v->ToString(iso->GetCurrentContext()).ToLocal(&s)) return {};
  std::string r(s->Utf8Length(iso), '\0');
  r.resize(s->WriteUtf8(iso, r.data(), r.size(), v8::String::WriteFlags::kReplaceInvalidUtf8));
  return r;
}
void nt_fail_text(nt_v8_rt *rt, const char *text) {
  rt->text = text;
  rt->stack.clear();
  rt->source.clear();
  rt->line = rt->column = 0;
  rt->terminated = false;
}
// Always returns NULL, so that a caller can write `return nt_fail(..)`.
nt_v8_val nt_fail(nt_v8_rt *rt, v8::TryCatch &tc) {
  v8::Isolate *iso = rt->iso;
  nt_fail_text(rt, "the operation failed without an exception");
  if (tc.HasTerminated()) {
    rt->text = "execution was terminated";
    rt->terminated = true;
    return nullptr;
  }
  if (!tc.HasCaught()) return nullptr;
  v8::HandleScope hs(iso);
  Local<v8::Context> cx = iso->GetCurrentContext();
  rt->text = nt_utf8(iso, tc.Exception());
  Local<Value> stack;
  if (tc.StackTrace(cx).ToLocal(&stack) && stack->IsString()) rt->stack = nt_utf8(iso, stack);
  Local<v8::Message> m = tc.Message();
  if (m.IsEmpty()) return nullptr;
  rt->line = uint32_t(m->GetLineNumber(cx).FromMaybe(0));
  rt->column = uint32_t(m->GetStartColumn(cx).FromMaybe(-1) + 1);
  Local<Value> name = m->GetScriptResourceName();
  if (!name.IsEmpty() && name->IsString()) rt->source = nt_utf8(iso, name);
  return nullptr;
}

extern "C" {

void nt_v8_init(const char *flags, size_t flags_len, int32_t workers) {
  static std::once_flag once;
  std::call_once(once, [&] {
    if (flags_len) v8::V8::SetFlagsFromString(flags, flags_len);
    g_platform = v8__Platform__NewUnprotectedDefaultPlatform(workers, false);
    v8::V8::InitializePlatform(g_platform);
    v8::V8::Initialize();
    g_allocator = v8__ArrayBuffer__Allocator__NewDefaultAllocator();
  });
}
const char *nt_v8_version(void) { return v8::V8::GetVersion(); }

nt_v8_rt *nt_v8_rt_new(nt_v8_host host, size_t heap_limit) {
  if (!g_platform || !host) return nullptr;
  v8::Isolate::CreateParams params;
  params.array_buffer_allocator = g_allocator;
  if (heap_limit) params.constraints.ConfigureDefaultsFromHeapSize(0, heap_limit);
  auto *rt = new nt_v8_rt;
  rt->host = host;
  rt->scopes.reset(new ScopeSlot[kMaxScopes]);
  rt->iso = v8::Isolate::New(params);
  rt->iso->SetMicrotasksPolicy(v8::MicrotasksPolicy::kExplicit);
  rt->iso->SetCaptureStackTraceForUncaughtExceptions(true, 32);
  rt->iso->SetPromiseRejectCallback(rejected);
  rt->iso->SetHostImportModuleDynamicallyCallback(import_dynamic);
  return rt;
}
void nt_v8_rt_free(nt_v8_rt *rt) {
  if (!rt) return;
  if (rt->depth || rt->contexts) nt_die("a runtime was freed while a scope or context was open");
  rt->classes.clear();
  v8__Platform__NotifyIsolateShutdown(g_platform, rt->iso);
  rt->iso->Dispose();
  delete rt;
}
void nt_v8_microtasks(nt_v8_rt *rt) {
  v8::Isolate::Scope is(rt->iso);
  rt->iso->PerformMicrotaskCheckpoint();
}
int32_t nt_v8_pump(nt_v8_rt *rt, int32_t max) {
  v8::Isolate::Scope is(rt->iso);
  v8::HandleScope hs(rt->iso);
  int32_t n = 0;
  while (n < max && v8__Platform__PumpMessageLoop(g_platform, rt->iso, false)) n++;
  return n;
}
void nt_v8_terminate(nt_v8_rt *rt) { rt->iso->TerminateExecution(); }
void nt_v8_resume(nt_v8_rt *rt) { rt->iso->CancelTerminateExecution(); }
void nt_v8_collect(nt_v8_rt *rt) {
  v8::Isolate::Scope is(rt->iso);
  rt->iso->LowMemoryNotification();
}
void nt_v8_heap_stats(nt_v8_rt *rt, nt_v8_heap *o) {
  v8::Isolate::Scope is(rt->iso);
  v8::HeapStatistics h;
  rt->iso->GetHeapStatistics(&h);
  *o = {h.used_heap_size(), h.total_heap_size(), h.heap_size_limit(), h.external_memory(), h.malloced_memory()};
}
void nt_v8_error(nt_v8_rt *rt, nt_v8_failure *o) {
  *o = {rt->text.data(), rt->text.size(), rt->stack.data(), rt->stack.size(), rt->source.data(), rt->source.size(),
        rt->line, rt->column, rt->terminated, 0};
}
size_t nt_v8_drain_dead(nt_v8_rt *rt, nt_v8_dead *o, size_t cap) {
  size_t n = std::min(cap, rt->dead.size());
  std::copy(rt->dead.end() - n, rt->dead.end(), o);
  rt->dead.resize(rt->dead.size() - n);
  return n;
}
void nt_v8_events(nt_v8_rt *rt, uint32_t rejection_op, uint32_t import_op) {
  rt->rejection_op = rejection_op;
  rt->import_op = import_op;
}

// ---- classes

uint32_t nt_v8_class_new(nt_v8_rt *rt, const char *name, size_t len, uint32_t parent, uint32_t op, const uint8_t *params, size_t n) {
  if (parent > rt->classes.size()) return 0;
  v8::Isolate *iso = rt->iso;
  v8::Isolate::Scope is(iso);
  v8::HandleScope hs(iso);
  uint32_t id = uint32_t(rt->classes.size()) + 1;
  Local<v8::FunctionTemplate> t;
  if (op) {
    Method &m = add_method(rt, op, id, 0, name, len, params, n);
    t = v8::FunctionTemplate::New(iso, trampoline, external(m), {}, int(m.required));
  } else {
    t = v8::FunctionTemplate::New(iso, illegal);
  }
  Local<v8::String> title = member_name(iso, name, len);
  t->SetClassName(title);
  if (parent) t->Inherit(rt->classes[parent - 1].tmpl.Get(iso));
  t->ReadOnlyPrototype();
  t->InstanceTemplate()->SetInternalFieldCount(kFields);
  t->PrototypeTemplate()->Set(v8::Symbol::GetToStringTag(iso), title,
                              static_cast<v8::PropertyAttribute>(v8::ReadOnly | v8::DontEnum));
  rt->classes.emplace_back();
  Class &k = rt->classes.back();
  k.tmpl.Reset(iso, t);
  return id;
}
int32_t nt_v8_class_member(nt_v8_rt *rt, uint32_t cls, const char *name, size_t len, uint32_t kind, uint32_t op, const uint8_t *params, size_t n) {
  if (!cls || cls > rt->classes.size() || !op || kind > NT_V8_STATIC_SETTER) return -1;
  v8::Isolate *iso = rt->iso;
  v8::Isolate::Scope is(iso);
  v8::HandleScope hs(iso);
  Local<v8::FunctionTemplate> t = rt->classes[cls - 1].tmpl.Get(iso);
  Method &m = add_method(rt, op, 0, 0, name, len, params, n);
  bool is_static = kind == NT_V8_STATIC || kind == NT_V8_STATIC_GETTER || kind == NT_V8_STATIC_SETTER;
  Local<v8::Signature> sig;
  if (!is_static) sig = v8::Signature::New(iso, t);
  Local<v8::FunctionTemplate> f = v8::FunctionTemplate::New(iso, trampoline, external(m), sig, int(m.required), v8::ConstructorBehavior::kThrow);
  Local<v8::String> key = member_name(iso, name, len);
  Local<v8::Template> where = is_static ? t.As<v8::Template>() : t->PrototypeTemplate().As<v8::Template>();
  if (kind == NT_V8_METHOD || kind == NT_V8_STATIC) {
    where->Set(key, f);
    return 0;
  }
  // A template keeps only the last definition of a name, so both halves are always given together.
  std::vector<Accessor> &all = rt->classes[cls - 1].accessors;
  size_t i = 0;
  while (i < all.size() && (all[i].name != m.name || all[i].is_static != is_static)) i++;
  if (i == all.size()) all.push_back({m.name, is_static, {}, {}});
  (kind == NT_V8_GETTER || kind == NT_V8_STATIC_GETTER ? all[i].get : all[i].set).Reset(iso, f);
  where->SetAccessorProperty(key, all[i].get.Get(iso), all[i].set.Get(iso));
  return 0;
}
int32_t nt_v8_class_const(nt_v8_rt *rt, uint32_t cls, const char *name, size_t len, double value) {
  if (!cls || cls > rt->classes.size()) return -1;
  v8::Isolate *iso = rt->iso;
  v8::Isolate::Scope is(iso);
  v8::HandleScope hs(iso);
  Local<v8::FunctionTemplate> t = rt->classes[cls - 1].tmpl.Get(iso);
  auto attrs = static_cast<v8::PropertyAttribute>(v8::ReadOnly | v8::DontDelete);
  Local<v8::String> key = member_name(iso, name, len);
  t->Set(key, v8::Number::New(iso, value), attrs);
  t->PrototypeTemplate()->Set(key, v8::Number::New(iso, value), attrs);
  return 0;
}
int32_t nt_v8_class_trap(nt_v8_rt *rt, uint32_t cls, uint32_t which, uint32_t op) {
  if (!cls || cls > rt->classes.size() || which >= NT_V8_TRAPS) return -1;
  v8::Isolate *iso = rt->iso;
  v8::Isolate::Scope is(iso);
  v8::HandleScope hs(iso);
  Class &k = rt->classes[cls - 1];
  k.traps[which] = op;
  Local<v8::ObjectTemplate> t = k.tmpl.Get(iso)->InstanceTemplate();
  Local<Value> data = v8::Integer::NewFromUnsigned(iso, cls);
  if (which == NT_V8_INDEX_GET) {
    t->SetHandler(v8::IndexedPropertyHandlerConfiguration(index_get, nullptr, nullptr, nullptr, nullptr, data));
  } else {
    // Ordinary properties (methods, attributes) win over named ones, and symbols never reach the host.
    auto flags = static_cast<v8::PropertyHandlerFlags>(int(v8::PropertyHandlerFlags::kOnlyInterceptStrings) |
                                                       int(v8::PropertyHandlerFlags::kNonMasking));
    t->SetHandler(v8::NamedPropertyHandlerConfiguration(
        k.traps[NT_V8_NAME_GET] ? name_get : nullptr, k.traps[NT_V8_NAME_SET] ? name_set : nullptr, nullptr,
        k.traps[NT_V8_NAME_DELETE] ? name_delete : nullptr, k.traps[NT_V8_NAME_LIST] ? name_list : nullptr, data, flags));
  }
  return 0;
}

// ---- contexts and scopes

nt_v8_ctx *nt_v8_ctx_new(nt_v8_rt *rt, uint32_t cls, uint64_t user, uint64_t self) {
  if (cls > rt->classes.size()) return nullptr;
  v8::Isolate *iso = rt->iso;
  v8::Isolate::Scope is(iso);
  v8::HandleScope hs(iso);
  Local<v8::ObjectTemplate> t;
  if (cls) t = rt->classes[cls - 1].tmpl.Get(iso)->InstanceTemplate();
  Local<v8::Context> cx = v8::Context::New(iso, nullptr, t);
  if (cx.IsEmpty()) return nullptr;
  auto *c = new nt_v8_ctx{rt, user, v8::Global<v8::Context>(iso, cx), {}, {}};
  cx->SetAlignedPointerInEmbedderData(kCtxSlot, c, kTag);
  rt->contexts++;
  v8::Context::Scope cs(cx);
  if (cls) {
    // Both the proxy that scripts see and the object behind it carry the number.
    Local<v8::Object> g = cx->Global();
    if (g->InternalFieldCount() == kFields) set_number(g, cls, self);
    Local<Value> inner = g->GetPrototype();
    if (inner->IsObject() && inner.As<v8::Object>()->InternalFieldCount() == kFields) set_number(inner.As<v8::Object>(), cls, self);
  }
  for (Class &k : rt->classes) {
    Local<v8::Function> f;
    if (k.tmpl.Get(iso)->GetFunction(cx).ToLocal(&f)) (void)cx->Global()->DefineOwnProperty(cx, f->GetName().As<v8::Name>(), f, v8::DontEnum);
  }
  return c;
}
void nt_v8_ctx_free(nt_v8_ctx *c) {
  if (!c) return;
  for (int i = 0; i < c->rt->depth; i++)
    if (c->rt->scopes[i].ctx == c) nt_die("a context was freed while one of its scopes was open");
  {
    // Scripts of another context may still hold functions of this one. They then find no host.
    v8::Isolate::Scope is(c->rt->iso);
    v8::HandleScope hs(c->rt->iso);
    current(c)->SetAlignedPointerInEmbedderData(kCtxSlot, nullptr, kTag);
  }
  for (auto &[self, w] : c->wrappers) { c->rt->dead.push_back({self, c->user, w->cls, 0}); delete w; }
  for (auto &[id, t] : c->trees) delete t;
  c->rt->contexts--;
  delete c;
}
nt_v8_val nt_v8_global(nt_v8_ctx *c) { return out(current(c)->Global()); }

int32_t nt_v8_scope_open(nt_v8_ctx *c) {
  nt_v8_rt *rt = c->rt;
  if (rt->depth == kMaxScopes) nt_die("too many nested scopes");
  ScopeSlot &s = rt->scopes[rt->depth];
  s.ctx = c;
  new (static_cast<void *>(s.bytes)) Scope(c);
  return ++rt->depth;
}
int32_t nt_v8_scope_close(nt_v8_ctx *c, int32_t depth) {
  nt_v8_rt *rt = c->rt;
  if (depth < 1 || depth != rt->depth || rt->scopes[depth - 1].ctx != c) return -1;
  rt->depth--;
  reinterpret_cast<Scope *>(rt->scopes[depth - 1].bytes)->~Scope();
  return 0;
}

// ---- code

#define NT_TRY(c)                              \
  v8::Isolate *iso = (c)->rt->iso;             \
  v8::EscapableHandleScope hs(iso);            \
  v8::TryCatch tc(iso);                        \
  Local<v8::Context> cx = current(c)

nt_v8_val nt_v8_eval(nt_v8_ctx *c, const char *src, size_t len, const char *name, size_t name_len) {
  NT_TRY(c);
  Local<v8::String> s, n;
  if (!nt_str(iso, src, len).ToLocal(&s) || !nt_str(iso, name, name_len).ToLocal(&n)) {
    nt_fail_text(c->rt, "RangeError: the script is too large");
    return nullptr;
  }
  v8::ScriptOrigin origin(n);
  Local<v8::Script> script;
  Local<Value> r;
  if (!v8::Script::Compile(cx, s, &origin).ToLocal(&script) || !script->Run(cx).ToLocal(&r)) return nt_fail(c->rt, tc);
  return out(hs.Escape(r));
}
nt_v8_val nt_v8_invoke(nt_v8_ctx *c, nt_v8_val fn, nt_v8_val self, const nt_v8_val *argv, size_t argc) {
  NT_TRY(c);
  if (!in(fn)->IsFunction()) { nt_fail_text(c->rt, "TypeError: the value is not a function"); return nullptr; }
  Local<Value> recv = self ? in(self) : Local<Value>(v8::Undefined(iso)), r;
  auto *args = reinterpret_cast<Local<Value> *>(const_cast<nt_v8_val *>(argv));
  if (!in<v8::Function>(fn)->Call(cx, recv, int(argc), args).ToLocal(&r)) return nt_fail(c->rt, tc);
  return out(hs.Escape(r));
}

nt_v8_module *nt_v8_module_new(nt_v8_ctx *c, const char *src, size_t len, const char *name, size_t name_len) {
  v8::Isolate *iso = c->rt->iso;
  v8::HandleScope hs(iso);
  v8::TryCatch tc(iso);
  Local<v8::String> s, n;
  if (!nt_str(iso, src, len).ToLocal(&s) || !nt_str(iso, name, name_len).ToLocal(&n)) {
    nt_fail_text(c->rt, "RangeError: the module is too large");
    return nullptr;
  }
  v8::ScriptOrigin origin(n, 0, 0, false, -1, {}, false, false, true);
  v8::ScriptCompiler::Source source(s, origin);
  Local<v8::Module> m;
  if (!v8::ScriptCompiler::CompileModule(iso, &source).ToLocal(&m)) { nt_fail(c->rt, tc); return nullptr; }
  return new nt_v8_module{c, v8::Global<v8::Module>(iso, m), std::vector<nt_v8_module *>(size_t(m->GetModuleRequests()->Length())), m->GetIdentityHash()};
}
void nt_v8_module_free(nt_v8_module *m) { delete m; }
uint32_t nt_v8_module_requests(nt_v8_module *m) { return uint32_t(m->links.size()); }
nt_v8_val nt_v8_module_request(nt_v8_ctx *c, nt_v8_module *m, uint32_t i) {
  if (i >= m->links.size()) return nullptr;
  return out(m->handle.Get(c->rt->iso)->GetModuleRequests()->Get(int(i)).As<v8::ModuleRequest>()->GetSpecifier());
}
int32_t nt_v8_module_link(nt_v8_module *m, uint32_t i, nt_v8_module *dep) {
  if (i >= m->links.size() || dep->ctx != m->ctx) return -1;
  m->links[i] = dep;
  return 0;
}
// V8 asks for dependencies by referrer, so the graph under evaluation is indexed by module.
static thread_local std::unordered_multimap<int, nt_v8_module *> *linking;
static void index_graph(nt_v8_module *m) {
  std::vector<nt_v8_module *> todo{m};
  std::unordered_map<nt_v8_module *, bool> seen;
  while (!todo.empty()) {
    nt_v8_module *x = todo.back();
    todo.pop_back();
    if (!x || seen[x]) continue;
    seen[x] = true;
    linking->emplace(x->hash, x);
    todo.insert(todo.end(), x->links.begin(), x->links.end());
  }
}
static v8::MaybeLocal<v8::Module> resolve(Local<v8::Context>, size_t index, Local<v8::Module> referrer) {
  v8::Isolate *iso = v8::Isolate::GetCurrent();
  auto range = linking->equal_range(referrer->GetIdentityHash());
  for (auto it = range.first; it != range.second; ++it)
    if (it->second->handle.Get(iso) == referrer && index < it->second->links.size() && it->second->links[index])
      return it->second->links[index]->handle.Get(iso);
  iso->ThrowException(v8::Exception::TypeError(v8::String::NewFromUtf8Literal(iso, "A module request was not linked")));
  return {};
}
nt_v8_val nt_v8_module_eval(nt_v8_ctx *c, nt_v8_module *m) {
  NT_TRY(c);
  Local<v8::Module> mod = m->handle.Get(iso);
  if (mod->GetStatus() == v8::Module::kUninstantiated) {
    std::unordered_multimap<int, nt_v8_module *> graph;
    linking = &graph;
    index_graph(m);
    bool ok = mod->InstantiateModule(cx, resolve).FromMaybe(false);
    linking = nullptr;
    if (!ok) return nt_fail(c->rt, tc);
  }
  Local<Value> r;
  if (!mod->Evaluate(cx).ToLocal(&r)) return nt_fail(c->rt, tc);
  return out(hs.Escape(r));
}
nt_v8_val nt_v8_module_namespace(nt_v8_ctx *c, nt_v8_module *m) {
  Local<v8::Module> mod = m->handle.Get(c->rt->iso);
  if (mod->GetStatus() < v8::Module::kInstantiated) { nt_fail_text(c->rt, "the module was not evaluated"); return nullptr; }
  return out(mod->GetModuleNamespace());
}

// ---- values

int32_t nt_v8_kind_of(nt_v8_val p) {
  Local<Value> v = in(p);
  if (v->IsString()) return NT_V8_STRING;
  if (v->IsNumber()) return NT_V8_NUMBER;
  if (v->IsUndefined()) return NT_V8_UNDEFINED;
  if (v->IsNull()) return NT_V8_NULL;
  if (v->IsBoolean()) return NT_V8_BOOL;
  if (v->IsSymbol()) return NT_V8_SYMBOL;
  if (v->IsBigInt()) return NT_V8_BIGINT;
  if (v->IsFunction()) return NT_V8_FUNCTION;
  if (v->IsArray()) return NT_V8_ARRAY;
  if (v->IsArrayBuffer()) return NT_V8_BUFFER;
  if (v->IsArrayBufferView()) return NT_V8_VIEW;
  if (v->IsPromise()) return NT_V8_PROMISE;
  if (v->IsDate()) return NT_V8_DATE;
  if (v->IsRegExp()) return NT_V8_REGEXP;
  if (v->IsNativeError()) return NT_V8_ERROR;
  return NT_V8_OBJECT;
}
int32_t nt_v8_same(nt_v8_val a, nt_v8_val b) { return in(a)->StrictEquals(in(b)); }
nt_v8_val nt_v8_undefined(nt_v8_ctx *c) { return out(v8::Undefined(c->rt->iso)); }
nt_v8_val nt_v8_null(nt_v8_ctx *c) { return out(v8::Null(c->rt->iso)); }
nt_v8_val nt_v8_bool(nt_v8_ctx *c, int32_t b) { return out(v8::Boolean::New(c->rt->iso, b != 0)); }
nt_v8_val nt_v8_num(nt_v8_ctx *c, double d) { return out(v8::Number::New(c->rt->iso, d)); }
nt_v8_val nt_v8_str(nt_v8_ctx *c, const char *s, size_t n) { return out(nt_str(c->rt->iso, s, n)); }
nt_v8_val nt_v8_str_lend(nt_v8_ctx *c, const char *s, size_t n, nt_v8_release fn, uint64_t arg) {
  if (n > size_t(v8::String::kMaxLength)) return nullptr;
  auto *lent = new LentText(s, n, fn, arg);
  nt_v8_val v = out(v8::String::NewExternalOneByte(c->rt->iso, lent));
  if (!v) { lent->fn = nullptr; delete lent; }
  return v;
}
int32_t nt_v8_to_bool(nt_v8_ctx *c, nt_v8_val v) { return in(v)->BooleanValue(c->rt->iso); }
int32_t nt_v8_to_num(nt_v8_ctx *c, nt_v8_val v, double *o) {
  if (in(v)->IsNumber()) { *o = in<v8::Number>(v)->Value(); return 0; }
  NT_TRY(c);
  if (in(v)->NumberValue(cx).To(o)) return 0;
  *o = 0;
  nt_fail(c->rt, tc);
  return -1;
}
nt_v8_val nt_v8_to_str(nt_v8_ctx *c, nt_v8_val v) {
  if (in(v)->IsString()) return v;
  NT_TRY(c);
  Local<v8::String> s;
  if (!in(v)->ToString(cx).ToLocal(&s)) return nt_fail(c->rt, tc);
  return out(hs.Escape(s));
}
size_t nt_v8_str_len(nt_v8_ctx *c, nt_v8_val v) { return in(v)->IsString() ? in<v8::String>(v)->Utf8Length(c->rt->iso) : 0; }
size_t nt_v8_str_read(nt_v8_ctx *c, nt_v8_val v, uint8_t *o, size_t cap) {
  if (!in(v)->IsString()) return 0;
  return in<v8::String>(v)->WriteUtf8(c->rt->iso, reinterpret_cast<char *>(o), cap, v8::String::WriteFlags::kReplaceInvalidUtf8);
}
nt_v8_val nt_v8_json(nt_v8_ctx *c, nt_v8_val v) {
  NT_TRY(c);
  Local<v8::String> s;
  if (!v8::JSON::Stringify(cx, in(v)).ToLocal(&s)) return nt_fail(c->rt, tc);
  return out(hs.Escape(s));
}
nt_v8_val nt_v8_json_parse(nt_v8_ctx *c, const char *p, size_t n) {
  NT_TRY(c);
  Local<v8::String> s;
  Local<Value> v;
  if (!nt_str(iso, p, n).ToLocal(&s) || !v8::JSON::Parse(cx, s).ToLocal(&v)) return nt_fail(c->rt, tc);
  return out(hs.Escape(v));
}

// ---- objects

nt_v8_val nt_v8_object(nt_v8_ctx *c) { return out(v8::Object::New(c->rt->iso)); }
nt_v8_val nt_v8_array(nt_v8_ctx *c, const nt_v8_val *items, size_t n) {
  return out(v8::Array::New(c->rt->iso, reinterpret_cast<Local<Value> *>(const_cast<nt_v8_val *>(items)), n));
}
uint32_t nt_v8_array_len(nt_v8_val v) { return in(v)->IsArray() ? in<v8::Array>(v)->Length() : 0; }

#define NT_OBJECT(o, r) \
  if (!in(o)->IsObject()) { nt_fail_text(c->rt, "TypeError: the value is not an object"); return r; }
nt_v8_val nt_v8_get(nt_v8_ctx *c, nt_v8_val o, nt_v8_val k) {
  NT_OBJECT(o, nullptr)
  NT_TRY(c);
  Local<Value> v;
  if (!in<v8::Object>(o)->Get(cx, in(k)).ToLocal(&v)) return nt_fail(c->rt, tc);
  return out(hs.Escape(v));
}
int32_t nt_v8_set(nt_v8_ctx *c, nt_v8_val o, nt_v8_val k, nt_v8_val v) {
  NT_OBJECT(o, -1)
  NT_TRY(c);
  if (in<v8::Object>(o)->Set(cx, in(k), in(v)).IsJust()) return 0;
  nt_fail(c->rt, tc);
  return -1;
}
nt_v8_val nt_v8_at(nt_v8_ctx *c, nt_v8_val o, uint32_t i) {
  NT_OBJECT(o, nullptr)
  NT_TRY(c);
  Local<Value> v;
  if (!in<v8::Object>(o)->Get(cx, i).ToLocal(&v)) return nt_fail(c->rt, tc);
  return out(hs.Escape(v));
}
int32_t nt_v8_put(nt_v8_ctx *c, nt_v8_val o, uint32_t i, nt_v8_val v) {
  NT_OBJECT(o, -1)
  NT_TRY(c);
  if (in<v8::Object>(o)->Set(cx, i, in(v)).IsJust()) return 0;
  nt_fail(c->rt, tc);
  return -1;
}
nt_v8_val nt_v8_func(nt_v8_ctx *c, const char *name, size_t len, uint32_t op, uint64_t self, const uint8_t *params, size_t n) {
  v8::EscapableHandleScope hs(c->rt->iso);
  Method &m = add_method(c->rt, op, 0, self, name, len, params, n);
  Local<v8::Function> f;
  if (!v8::Function::New(current(c), trampoline, external(m), int(m.required), v8::ConstructorBehavior::kThrow).ToLocal(&f)) return nullptr;
  f->SetName(member_name(c->rt->iso, name, len));
  return out(hs.Escape(f));
}

nt_v8_val nt_v8_buffer(nt_v8_ctx *c, const uint8_t *p, size_t n) {
  Local<v8::ArrayBuffer> b;
  if (!v8::ArrayBuffer::MaybeNew(c->rt->iso, n).ToLocal(&b)) { nt_fail_text(c->rt, "RangeError: out of memory"); return nullptr; }
  if (n) memcpy(b->Data(), p, n);
  return out(b);
}
nt_v8_val nt_v8_buffer_lend(nt_v8_ctx *c, uint8_t *p, size_t n, nt_v8_release fn, uint64_t arg) {
  auto done = [](void *, size_t, void *raw) {
    auto *l = static_cast<LentBytes *>(raw);
    l->fn(l->arg);
    delete l;
  };
  nt_two_pointers shared = std__shared_ptr__v8__BackingStore__CONVERT__std__unique_ptr(
      v8__ArrayBuffer__NewBackingStore__with_data(p, n, done, new LentBytes{fn, arg}));
  nt_v8_val v = v8__ArrayBuffer__New__with_backing_store(c->rt->iso, shared);
  std__shared_ptr__v8__BackingStore__reset(&shared);
  return v;
}
int32_t nt_v8_bytes(nt_v8_val p, const uint8_t **o, size_t *n) {
  Local<Value> v = in(p);
  *o = nullptr;
  *n = 0;
  if (v->IsArrayBuffer()) {
    auto b = v.As<v8::ArrayBuffer>();
    *o = static_cast<const uint8_t *>(b->Data());
    *n = b->ByteLength();
    return 0;
  }
  if (!v->IsArrayBufferView()) return -1;
  auto view = v.As<v8::ArrayBufferView>();
  *n = view->ByteLength();  // 0 once the buffer is detached
  if (*n) *o = static_cast<const uint8_t *>(view->Buffer()->Data()) + view->ByteOffset();
  return 0;
}

nt_v8_val nt_v8_deferred(nt_v8_ctx *c) { return out(v8::Promise::Resolver::New(current(c))); }
nt_v8_val nt_v8_deferred_promise(nt_v8_val d) { return out(in<v8::Promise::Resolver>(d)->GetPromise()); }
int32_t nt_v8_deferred_settle(nt_v8_ctx *c, nt_v8_val d, int32_t ok, nt_v8_val v) {
  NT_TRY(c);
  auto r = in<v8::Promise::Resolver>(d);
  if ((ok ? r->Resolve(cx, in(v)) : r->Reject(cx, in(v))).IsJust()) return 0;
  nt_fail(c->rt, tc);
  return -1;
}
int32_t nt_v8_promise_state(nt_v8_val p) { return in(p)->IsPromise() ? int32_t(in<v8::Promise>(p)->State()) : -1; }
nt_v8_val nt_v8_promise_result(nt_v8_ctx *c, nt_v8_val p) {
  return nt_v8_promise_state(p) < 1 ? nt_v8_undefined(c) : out(in<v8::Promise>(p)->Result());
}

nt_v8_ref *nt_v8_ref_new(nt_v8_ctx *c, nt_v8_val v) { return new nt_v8_ref{c->rt, v8::Global<Value>(c->rt->iso, in(v))}; }
nt_v8_val nt_v8_ref_get(nt_v8_ctx *c, nt_v8_ref *r) { return out(r->handle.Get(c->rt->iso)); }
void nt_v8_ref_free(nt_v8_ref *r) { delete r; }

// ---- wrappers and answers

nt_v8_val nt_v8_wrap(nt_v8_ctx *c, uint32_t cls, uint64_t self, uint64_t tree) { return out(wrap(c, cls, self, tree)); }
void nt_v8_retree(nt_v8_ctx *c, uint64_t self, uint64_t tree) {
  auto found = c->wrappers.find(self);
  if (found == c->wrappers.end()) return;
  v8::Isolate::Scope is(c->rt->iso);
  v8::HandleScope hs(c->rt->iso);
  join(c, found->second->handle.Get(c->rt->iso), tree);
}
void nt_v8_pin_tree(nt_v8_ctx *c, uint64_t tree, int32_t pinned) {
  v8::Isolate::Scope is(c->rt->iso);
  v8::HandleScope hs(c->rt->iso);
  if (!tree || (!pinned && !c->trees.count(tree))) return;
  Tree *t = tree_at(c, tree);
  if (t->pinned == bool(pinned)) return;
  t->pinned = pinned;
  if (pinned) t->members.ClearWeak(); else t->members.SetWeak(t, tree_died, v8::WeakCallbackType::kParameter);
}
uint64_t nt_v8_unwrap(nt_v8_ctx *, nt_v8_val v, uint32_t *cls) {
  if (cls) *cls = 0;
  // Only objects made from a class have exactly these fields, so the count identifies them.
  if (!in(v)->IsObject() || in<v8::Object>(v)->InternalFieldCount() != kFields) return 0;
  if (cls) *cls = uint32_t(field(in<v8::Object>(v), kClass));
  return number_of(in<v8::Object>(v));
}

nt_v8_ctx *nt_v8_call_ctx(const nt_v8_call *k) { return k->ctx; }
nt_v8_val nt_v8_call_this(const nt_v8_call *k) { return k->self; }
int32_t nt_v8_call_is_new(const nt_v8_call *k) { return k->construct != 0; }
int32_t nt_v8_adopt(nt_v8_call *k, uint64_t self, uint64_t tree) {
  if (!k->construct || !self || k->ctx->wrappers.count(self)) return -1;
  bind(k->ctx, in<v8::Object>(k->self), k->construct, self, tree);
  k->construct = 0;
  return 0;
}
#define NT_ANSWER(k) if ((k)->event) return; (k)->answered = true
void nt_v8_ret_value(nt_v8_call *k, nt_v8_val v) { NT_ANSWER(k); k->rv.Set(in(v)); }
void nt_v8_ret_num(nt_v8_call *k, double d) { NT_ANSWER(k); k->rv.Set(d); }
void nt_v8_ret_i32(nt_v8_call *k, int32_t i) { NT_ANSWER(k); k->rv.Set(i); }
void nt_v8_ret_bool(nt_v8_call *k, int32_t b) { NT_ANSWER(k); k->rv.Set(b != 0); }
void nt_v8_ret_null(nt_v8_call *k) { NT_ANSWER(k); k->rv.SetNull(); }
void nt_v8_ret_undefined(nt_v8_call *k) { NT_ANSWER(k); k->rv.SetUndefined(); }
void nt_v8_ret_str(nt_v8_call *k, const char *s, size_t n) {
  NT_ANSWER(k);
  if (!n) return k->rv.SetEmptyString();
  Local<v8::String> v;
  if (nt_str(k->ctx->rt->iso, s, n).ToLocal(&v)) k->rv.Set(v);
}
void nt_v8_ret_wrap(nt_v8_call *k, uint32_t cls, uint64_t self, uint64_t tree) {
  NT_ANSWER(k);
  Local<v8::Object> o = wrap(k->ctx, cls, self, tree);
  if (o.IsEmpty()) k->rv.SetNull(); else k->rv.Set(o);
}
void nt_v8_throw(nt_v8_call *k, uint32_t kind, const char *s, size_t n) {
  v8::Isolate *iso = k->ctx->rt->iso;
  v8::HandleScope hs(iso);
  Local<v8::String> m;
  if (!nt_str(iso, s, n).ToLocal(&m)) m = v8::String::Empty(iso);
  Local<Value> e;
  switch (kind) {
    case NT_V8_TYPE_ERROR: e = v8::Exception::TypeError(m); break;
    case NT_V8_RANGE_ERROR: e = v8::Exception::RangeError(m); break;
    case NT_V8_SYNTAX_ERROR: e = v8::Exception::SyntaxError(m); break;
    case NT_V8_REFERENCE_ERROR: e = v8::Exception::ReferenceError(m); break;
    default: e = v8::Exception::Error(m);
  }
  nt_v8_throw_value(k, out(e));
}
void nt_v8_throw_value(nt_v8_call *k, nt_v8_val v) {
  k->answered = true;
  k->ctx->rt->iso->ThrowException(in(v));
}

}  // extern "C"
