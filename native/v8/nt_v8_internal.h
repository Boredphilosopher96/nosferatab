#pragma once
// The shim is compiled against V8's headers and the platform's own C++ library, while the V8
// archive carries Chromium's libc++ under the inline namespace std::__Cr. A V8 function whose
// signature names a std type therefore does not link here (it never links wrongly). For those, the
// shim uses the C functions that rusty_v8 compiles into the archive (v8__*).
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "nt_v8.h"
#include "v8.h"

using v8::Local;
using v8::Value;

template <class T>
inline nt_v8_val out(Local<T> v) {
  static_assert(sizeof(Local<T>) == sizeof(nt_v8_val));
  nt_v8_val p;
  memcpy(&p, &v, sizeof p);
  return p;
}
template <class T>
inline nt_v8_val out(v8::MaybeLocal<T> v) {
  Local<T> l;
  return v.ToLocal(&l) ? out(l) : nullptr;
}
template <class T = Value>
inline Local<T> in(nt_v8_val p) {
  Local<T> v;
  memcpy(static_cast<void *>(&v), &p, sizeof p);
  return v;
}

struct Wrapper {
  v8::Global<v8::Object> handle;
  nt_v8_ctx *ctx;
  uint64_t self;
  uint32_t cls;
};
struct Tree {
  v8::Global<v8::Set> members;  // weak unless pinned
  nt_v8_ctx *ctx;
  uint64_t id;
  bool pinned;
};
struct Method {
  nt_v8_rt *rt;
  uint32_t op;
  uint32_t cls;  // the class constructed, or 0
  uint64_t self;
  std::string name;
  std::vector<uint8_t> params;
  uint32_t required;
};
struct Accessor {
  std::string name;
  bool is_static;
  v8::Global<v8::FunctionTemplate> get, set;
};
struct Class {
  v8::Global<v8::FunctionTemplate> tmpl;
  std::vector<Accessor> accessors;
  uint32_t traps[NT_V8_TRAPS] = {};
};
struct ScopeSlot;

struct nt_v8_rt {
  v8::Isolate *iso;
  nt_v8_host host;
  int depth = 0;
  std::unique_ptr<ScopeSlot[]> scopes;
  std::deque<Method> methods;  // stable addresses
  std::deque<Class> classes;   // class id - 1
  std::vector<nt_v8_dead> dead;
  size_t contexts = 0;
  uint32_t rejection_op = 0, import_op = 0;
  std::string text, stack, source;  // the last failure
  uint32_t line = 0, column = 0;
  bool terminated = false;
};
struct nt_v8_ctx {
  nt_v8_rt *rt;
  uint64_t user;
  v8::Global<v8::Context> handle;
  std::unordered_map<uint64_t, Wrapper *> wrappers;
  std::unordered_map<uint64_t, Tree *> trees;
};

std::string nt_utf8(v8::Isolate *, Local<Value>);
nt_v8_val nt_fail(nt_v8_rt *, v8::TryCatch &);
void nt_fail_text(nt_v8_rt *, const char *);
[[noreturn]] void nt_die(const char *);
inline v8::MaybeLocal<v8::String> nt_str(v8::Isolate *iso, const char *s, size_t n, v8::NewStringType t = v8::NewStringType::kNormal) {
  if (n > size_t(v8::String::kMaxLength)) return {};
  return v8::String::NewFromUtf8(iso, n ? s : "", t, int(n));
}
