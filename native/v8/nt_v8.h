/* C ABI over V8 for Nosferatab.
 *
 * Handles
 *   nt_v8_val  a V8 local handle. Valid until the enclosing scope closes, or until the host call
 *              that received or made it returns. Never store one.
 *   nt_v8_ref  an owned persistent handle. Free it with nt_v8_ref_free before its runtime.
 *   nt_v8_rt   an isolate. nt_v8_ctx is one world (global object) of a runtime.
 *
 * A runtime belongs to one thread at a time. Only nt_v8_terminate may be called from another one.
 * A function that can throw returns NULL or -1, and nt_v8_error then describes the failure. */
#ifndef NT_V8_H
#define NT_V8_H
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif
#define NT_API __attribute__((visibility("default")))

typedef struct nt_v8_rt nt_v8_rt;
typedef struct nt_v8_ctx nt_v8_ctx;
typedef struct nt_v8_ref nt_v8_ref;
typedef struct nt_v8_module nt_v8_module;
typedef struct nt_v8_inspector nt_v8_inspector;
typedef struct nt_v8_call nt_v8_call;
typedef const void *nt_v8_val;

enum nt_v8_kind {
  NT_V8_UNDEFINED, NT_V8_NULL, NT_V8_BOOL, NT_V8_NUMBER, NT_V8_STRING, NT_V8_SYMBOL, NT_V8_BIGINT,
  NT_V8_FUNCTION, NT_V8_ARRAY, NT_V8_BUFFER, NT_V8_VIEW, NT_V8_PROMISE, NT_V8_DATE, NT_V8_REGEXP,
  NT_V8_ERROR, NT_V8_OBJECT
};
enum nt_v8_error_kind { NT_V8_PLAIN_ERROR, NT_V8_TYPE_ERROR, NT_V8_RANGE_ERROR, NT_V8_SYNTAX_ERROR, NT_V8_REFERENCE_ERROR };

/* How one declared argument is converted before the host sees it (WebIDL rules). */
enum nt_v8_param {
  NT_V8_P_ANY = 0,      /* a = the value handle */
  NT_V8_P_STR = 1,      /* a = UTF-8 pointer, b = length */
  NT_V8_P_STR_NULL = 2, /* the same, but null becomes "" */
  NT_V8_P_NUM = 3,      /* a = the bits of a double */
  NT_V8_P_I32 = 4,      /* a = the value, sign-extended (ToInt32) */
  NT_V8_P_U32 = 5,
  NT_V8_P_BOOL = 6,
  NT_V8_P_WRAP = 7,     /* a = the wrapper's number, b = its class. Anything else throws TypeError */
  NT_V8_P_FUNC = 8,     /* a = the function's handle. Anything else throws TypeError */
  NT_V8_P_OPT = 0x10,   /* flag: may be absent or undefined, and then arrives as NONE */
  NT_V8_P_NULL = 0x20,  /* flag: null (or undefined) arrives as NONE */
  NT_V8_P_REST = 0x40   /* flag on the last one: repeats for every remaining argument */
};
#define NT_V8_NONE 0xffu

/* One converted argument. `kind` is an nt_v8_param without its flags, or NT_V8_NONE. Pointers are
 * valid until the host returns. */
typedef struct { uint32_t kind; uint32_t reserved; uint64_t a; uint64_t b; } nt_v8_arg;

/* The one entry into the host. `user` is the number of the context that was called, `op` the
 * number the member was registered with, and `self` the number of the receiver (0 for statics
 * and constructors). Answer with nt_v8_ret_* or nt_v8_throw; no answer means undefined. The
 * nt_v8_ret_* functions never run JavaScript. */
typedef void (*nt_v8_host)(uint64_t user, uint32_t op, uint64_t self, const nt_v8_arg *args, size_t argc, nt_v8_call *call);

enum nt_v8_member { NT_V8_METHOD, NT_V8_STATIC, NT_V8_GETTER, NT_V8_SETTER, NT_V8_STATIC_GETTER, NT_V8_STATIC_SETTER };
enum nt_v8_trap {
  NT_V8_INDEX_GET,    /* args: U32 index. No answer: the property does not exist */
  NT_V8_NAME_GET,     /* args: STR name */
  NT_V8_NAME_SET,     /* args: STR name, ANY value. No answer: an ordinary property is set */
  NT_V8_NAME_DELETE,  /* args: STR name */
  NT_V8_NAME_LIST,    /* answer with an array of strings */
  NT_V8_TRAPS
};

typedef struct { uint64_t heap_used, heap_total, heap_limit, external, malloced; } nt_v8_heap;
/* A wrapper that the collector freed. */
typedef struct { uint64_t self; uint64_t user; uint32_t cls; uint32_t reserved; } nt_v8_dead;
/* The text belongs to the runtime until its next failure. */
typedef struct {
  const char *text; size_t text_len;      /* "TypeError: x is not a function" */
  const char *stack; size_t stack_len;    /* the JavaScript stack, or empty */
  const char *source; size_t source_len;  /* the script's name */
  uint32_t line, column;                  /* 1-based, or 0 when unknown */
  uint32_t terminated, reserved;
} nt_v8_failure;

/* Process. Later calls do nothing. `workers` <= 0 picks one per core. */
NT_API void nt_v8_init(const char *flags, size_t flags_len, int32_t workers);
NT_API const char *nt_v8_version(void);

/* Runtime */
NT_API nt_v8_rt *nt_v8_rt_new(nt_v8_host host, size_t heap_limit);
NT_API void nt_v8_rt_free(nt_v8_rt *);
NT_API void nt_v8_microtasks(nt_v8_rt *);
/* Runs V8's own foreground tasks, at most `max`, and returns how many ran. */
NT_API int32_t nt_v8_pump(nt_v8_rt *, int32_t max);
NT_API void nt_v8_terminate(nt_v8_rt *);
NT_API void nt_v8_resume(nt_v8_rt *);
NT_API void nt_v8_collect(nt_v8_rt *);
NT_API void nt_v8_heap_stats(nt_v8_rt *, nt_v8_heap *out);
NT_API void nt_v8_error(nt_v8_rt *, nt_v8_failure *out);
/* Moves up to `cap` freed wrappers into `out`. Call until it returns 0. */
NT_API size_t nt_v8_drain_dead(nt_v8_rt *, nt_v8_dead *out, size_t cap);
/* Host operations for events that no member starts. 0 leaves an event unhandled.
 *   rejection: args I32 (0 unhandled, 1 handled later), ANY promise, ANY reason
 *   import():  args STR specifier, STR referrer, ANY deferred to settle with the namespace */
NT_API void nt_v8_events(nt_v8_rt *, uint32_t rejection_op, uint32_t import_op);

/* Classes. `parent` 0 means none, and ids start at 1. `construct_op` 0 makes `new X()` throw
 * "Illegal constructor". Register everything before the first context. Receivers are checked, so
 * `self` always belongs to the class or to one that extends it. Each returns -1 for a bad id. */
NT_API uint32_t nt_v8_class_new(nt_v8_rt *, const char *name, size_t len, uint32_t parent, uint32_t construct_op, const uint8_t *params, size_t nparams);
NT_API int32_t nt_v8_class_member(nt_v8_rt *, uint32_t cls, const char *name, size_t len, uint32_t member, uint32_t op, const uint8_t *params, size_t nparams);
NT_API int32_t nt_v8_class_const(nt_v8_rt *, uint32_t cls, const char *name, size_t len, double value);
NT_API int32_t nt_v8_class_trap(nt_v8_rt *, uint32_t cls, uint32_t trap, uint32_t op);

/* Contexts. `global_cls` 0 gives a plain global. `user` is what the host receives, and
 * `global_self` the global object's own number. */
NT_API nt_v8_ctx *nt_v8_ctx_new(nt_v8_rt *, uint32_t global_cls, uint64_t user, uint64_t global_self);
NT_API void nt_v8_ctx_free(nt_v8_ctx *);
NT_API nt_v8_val nt_v8_global(nt_v8_ctx *);

/* Everything below needs an open scope of the context, or a running host call. Scopes nest
 * strictly: close returns -1 when `depth` is not the innermost one. */
NT_API int32_t nt_v8_scope_open(nt_v8_ctx *);
NT_API int32_t nt_v8_scope_close(nt_v8_ctx *, int32_t depth);

/* Code */
NT_API nt_v8_val nt_v8_eval(nt_v8_ctx *, const char *src, size_t len, const char *name, size_t name_len);
NT_API nt_v8_val nt_v8_invoke(nt_v8_ctx *, nt_v8_val fn, nt_v8_val self, const nt_v8_val *argv, size_t argc);
NT_API nt_v8_module *nt_v8_module_new(nt_v8_ctx *, const char *src, size_t len, const char *name, size_t name_len);
NT_API void nt_v8_module_free(nt_v8_module *);
NT_API uint32_t nt_v8_module_requests(nt_v8_module *);
NT_API nt_v8_val nt_v8_module_request(nt_v8_ctx *, nt_v8_module *, uint32_t index);
/* Fetch every request, link each to its module, and then evaluate. The dependency may be freed
 * after its importers were evaluated. */
NT_API int32_t nt_v8_module_link(nt_v8_module *, uint32_t index, nt_v8_module *dependency);
/* Returns the promise of the evaluation. */
NT_API nt_v8_val nt_v8_module_eval(nt_v8_ctx *, nt_v8_module *);
NT_API nt_v8_val nt_v8_module_namespace(nt_v8_ctx *, nt_v8_module *);

/* Values */
NT_API int32_t nt_v8_kind_of(nt_v8_val);
NT_API int32_t nt_v8_same(nt_v8_val, nt_v8_val);
NT_API nt_v8_val nt_v8_undefined(nt_v8_ctx *);
NT_API nt_v8_val nt_v8_null(nt_v8_ctx *);
NT_API nt_v8_val nt_v8_bool(nt_v8_ctx *, int32_t);
NT_API nt_v8_val nt_v8_num(nt_v8_ctx *, double);
/* NULL only when the text is longer than V8 allows. */
NT_API nt_v8_val nt_v8_str(nt_v8_ctx *, const char *utf8, size_t len);
/* Lends ASCII or Latin-1 text without a copy. `release(data)` runs once V8 drops the string, on
 * the runtime's thread, and must not call V8. On failure: NULL, and `release` is not called. */
typedef void (*nt_v8_release)(uint64_t data);
NT_API nt_v8_val nt_v8_str_lend(nt_v8_ctx *, const char *latin1, size_t len, nt_v8_release release, uint64_t data);
NT_API int32_t nt_v8_to_bool(nt_v8_ctx *, nt_v8_val);
NT_API int32_t nt_v8_to_num(nt_v8_ctx *, nt_v8_val, double *out);
NT_API nt_v8_val nt_v8_to_str(nt_v8_ctx *, nt_v8_val);
NT_API size_t nt_v8_str_len(nt_v8_ctx *, nt_v8_val str);
/* Writes UTF-8, with lone surrogates as U+FFFD, and returns the bytes written. */
NT_API size_t nt_v8_str_read(nt_v8_ctx *, nt_v8_val str, uint8_t *out, size_t cap);
NT_API nt_v8_val nt_v8_json(nt_v8_ctx *, nt_v8_val);
NT_API nt_v8_val nt_v8_json_parse(nt_v8_ctx *, const char *utf8, size_t len);

/* Objects */
NT_API nt_v8_val nt_v8_object(nt_v8_ctx *);
NT_API nt_v8_val nt_v8_array(nt_v8_ctx *, const nt_v8_val *items, size_t len);
NT_API uint32_t nt_v8_array_len(nt_v8_val);
NT_API nt_v8_val nt_v8_get(nt_v8_ctx *, nt_v8_val obj, nt_v8_val key);
NT_API int32_t nt_v8_set(nt_v8_ctx *, nt_v8_val obj, nt_v8_val key, nt_v8_val value);
NT_API nt_v8_val nt_v8_at(nt_v8_ctx *, nt_v8_val obj, uint32_t index);
NT_API int32_t nt_v8_put(nt_v8_ctx *, nt_v8_val obj, uint32_t index, nt_v8_val value);
/* A function outside any class. The host receives `op`, and `self` as its number. */
NT_API nt_v8_val nt_v8_func(nt_v8_ctx *, const char *name, size_t len, uint32_t op, uint64_t self, const uint8_t *params, size_t nparams);

/* Bytes. nt_v8_bytes lends the memory of an ArrayBuffer or a view until the next call. */
NT_API nt_v8_val nt_v8_buffer(nt_v8_ctx *, const uint8_t *bytes, size_t len);
/* `release` may run on any thread. */
NT_API nt_v8_val nt_v8_buffer_lend(nt_v8_ctx *, uint8_t *bytes, size_t len, nt_v8_release release, uint64_t data);
NT_API int32_t nt_v8_bytes(nt_v8_val, const uint8_t **out, size_t *len);

/* Promises. State: 0 pending, 1 fulfilled, 2 rejected, -1 not a promise. */
NT_API nt_v8_val nt_v8_deferred(nt_v8_ctx *);
NT_API nt_v8_val nt_v8_deferred_promise(nt_v8_val deferred);
NT_API int32_t nt_v8_deferred_settle(nt_v8_ctx *, nt_v8_val deferred, int32_t ok, nt_v8_val value);
NT_API int32_t nt_v8_promise_state(nt_v8_val promise);
NT_API nt_v8_val nt_v8_promise_result(nt_v8_ctx *, nt_v8_val promise);

/* Persistent handles */
NT_API nt_v8_ref *nt_v8_ref_new(nt_v8_ctx *, nt_v8_val);
NT_API nt_v8_val nt_v8_ref_get(nt_v8_ctx *, nt_v8_ref *);
NT_API void nt_v8_ref_free(nt_v8_ref *);

/* Wrappers. A context keeps one wrapper per number, so asking again returns the same object while
 * any script can still reach it. `tree` 0 means none; otherwise the wrappers of a tree keep each
 * other alive, and the collector frees them together. */
NT_API nt_v8_val nt_v8_wrap(nt_v8_ctx *, uint32_t cls, uint64_t self, uint64_t tree);
/* Moves an existing wrapper to another tree. Does nothing when `self` has no wrapper. */
NT_API void nt_v8_retree(nt_v8_ctx *, uint64_t self, uint64_t tree);
/* Keeps a whole tree alive (the document of a page), or lets it go. */
NT_API void nt_v8_pin_tree(nt_v8_ctx *, uint64_t tree, int32_t pinned);
/* The number of a wrapper, or 0 for anything else. `cls` receives its class when not NULL. */
NT_API uint64_t nt_v8_unwrap(nt_v8_ctx *, nt_v8_val, uint32_t *cls);

/* Answers, inside a host call */
NT_API nt_v8_ctx *nt_v8_call_ctx(const nt_v8_call *);
NT_API nt_v8_val nt_v8_call_this(const nt_v8_call *);
NT_API int32_t nt_v8_call_is_new(const nt_v8_call *);
/* Gives the object under construction its number. */
NT_API int32_t nt_v8_adopt(nt_v8_call *, uint64_t self, uint64_t tree);
NT_API void nt_v8_ret_value(nt_v8_call *, nt_v8_val);
NT_API void nt_v8_ret_num(nt_v8_call *, double);
NT_API void nt_v8_ret_i32(nt_v8_call *, int32_t);
NT_API void nt_v8_ret_bool(nt_v8_call *, int32_t);
NT_API void nt_v8_ret_null(nt_v8_call *);
NT_API void nt_v8_ret_undefined(nt_v8_call *);
NT_API void nt_v8_ret_str(nt_v8_call *, const char *utf8, size_t len);
NT_API void nt_v8_ret_wrap(nt_v8_call *, uint32_t cls, uint64_t self, uint64_t tree);
NT_API void nt_v8_throw(nt_v8_call *, uint32_t kind, const char *text, size_t len);
NT_API void nt_v8_throw_value(nt_v8_call *, nt_v8_val);

/* Inspector: the Chrome DevTools Protocol's Runtime, Debugger, Profiler, HeapProfiler and
 * Console domains, as JSON. `out` receives every response and notification, and `pause` is called
 * with 1 when a breakpoint stops the script: keep sending messages from inside it until it is
 * called with 0. */
typedef void (*nt_v8_inspector_out)(uint64_t user, const char *json, size_t len);
typedef void (*nt_v8_inspector_pause)(uint64_t user, int32_t paused);
NT_API nt_v8_inspector *nt_v8_inspector_new(nt_v8_ctx *, const char *name, size_t len, nt_v8_inspector_out out, nt_v8_inspector_pause pause, uint64_t user);
NT_API void nt_v8_inspector_send(nt_v8_inspector *, const char *json, size_t len);
/* Free it before its context. */
NT_API void nt_v8_inspector_free(nt_v8_inspector *);

#ifdef __cplusplus
}
#endif
#endif
