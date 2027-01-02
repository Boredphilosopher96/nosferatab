/* C ABI over V8, shaped after the Js service of nt.script, which native/v8 answers with it.
 *
 * Values are numbers, not pointers. Each names a slot of the runtime together with the slot's use
 * count, so a stale one is recognized and acts as `undefined` instead of touching freed memory. A
 * value that a function returns is a root until nt_v8_drop. A value that arrives in an argument
 * is free of charge and lives until that host call returns; nt_v8_keep extends it. 0 is no value.
 *
 * Worlds are numbered from 0 and never reused. The worlds of one page form a group, whose number the
 * caller chooses. Node and object ids are the page's own, so two groups may use the same ones. A runtime belongs to one thread at a time, and only
 * nt_v8_terminate may be called from another one.
 *
 * Functions marked (js) can run scripts, and so can re-enter the host. When they fail they return
 * 0 or -1, and nt_v8_error describes the failure.
 *
 * Text is UTF-8 with a length. Text that a function lends out stays valid until the next call. */
#ifndef NT_V8_H
#define NT_V8_H
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif
#define NT_API __attribute__((visibility("default")))

typedef struct nt_v8_rt nt_v8_rt;
typedef uint64_t nt_v8_val;
typedef struct { const char *data; size_t len; } nt_v8_text;

/* The order of nt.script.ArgKind. */
enum nt_v8_kind { NT_V8_UNDEFINED, NT_V8_NULL, NT_V8_BOOL, NT_V8_NUMBER, NT_V8_TEXT, NT_V8_NODE, NT_V8_OBJECT, NT_V8_FUNCTION };
/* The order of nt.script.MemberKind. */
enum nt_v8_member_kind {
  NT_V8_METHOD, NT_V8_GETTER, NT_V8_SETTER, NT_V8_STATIC, NT_V8_CONSTANT, NT_V8_CONSTRUCTOR,
  NT_V8_INDEX, NT_V8_NAMED, NT_V8_NAMED_SET, NT_V8_NAMED_DELETE, NT_V8_NAMED_KEYS, NT_V8_INDEX_SET,
  NT_V8_LATE
};

/* nt.script.Arg: TEXT is `at`, `len` in the text of the call; BOOL and NUMBER are in `number`; NODE
 * has its id in `at` and its generation in `len`; OBJECT has its id in `at` and its interface plus
 * 1 in `len`, or zeros for an object that scripts made. `pad` is 1 for an OBJECT that is a node of
 * another page, 2 where the member wants a node, and NT_V8_PROXY for a Proxy. */
enum { NT_V8_PROXY = 3 };
typedef struct { uint32_t kind, at, len, pad; double number; nt_v8_val handle; } nt_v8_arg;
typedef struct { uint32_t id, generation; } nt_v8_node;
typedef struct { uint32_t iface, id; } nt_v8_object;
/* What a MutationRecord says for good: its number among the host's objects, its type (0 childList, 1 attributes,
 * 2 characterData), nodes, of which those without an id are null, how many nodes were added and removed, and which one
 * if that is one in all. */
typedef struct { uint32_t id, type; nt_v8_node target, previous, next; uint32_t came, went; nt_v8_node only; } nt_v8_change;

/* One node as the engine keeps it. Links are node ids, and 0 is none. */
typedef struct { uint32_t parent, first, last, prev, next, name, data; uint8_t kind, ns; uint16_t flags; } nt_v8_tree_node;
/* What an element has besides, in the row that `data` names. Its attributes are `count` of all from `at`
 * on. Names are the page's atoms, and 0 is the empty one. */
typedef struct { uint32_t at, count, id, class_name, classes, contents, shadow; uint8_t style, was_styled; } nt_v8_element;
/* An attribute, whose value is at `at..at + len` of the page's text of values. */
typedef struct { uint32_t name, at, len; } nt_v8_attr;

/* What the host knows the page of a group by: nt.script.Host. Only `group` means something here. */
typedef struct { uint64_t page, objects, events, web; uint32_t group; } nt_v8_page;
/* One call from a script. `self` is `this`. */
typedef struct { nt_v8_rt *rt; uint64_t user; nt_v8_page page; uint32_t world, op; nt_v8_arg self; } nt_v8_call;
/* The operation of a call that carries others, which waited until the host was needed. `self` is empty,
 * there is no answer, and scripts must not run. The arguments are records, of which a call takes one, and
 * one more for every four values after its second:
 *
 *   kind: the operation, `at` and `len`: `this`, as for OBJECT
 *   pad: how many values, up to 12, and from bit 8 on two bits for each: NT_V8_VALUE_*
 *   number, handle, and all of the next records: the values, 8 bytes each
 *
 * TEXT is `at | len << 32`, and the others are doubles. What is left of the last record is 0. */
#define NT_V8_WAITING 0xffffffffu
/* A script runs for long, see nt_v8_ask. Answers with one of the numbers there. */
#define NT_V8_ASK 0xfffffffeu
enum { NT_V8_VALUE_NONE, NT_V8_VALUE_BOOL, NT_V8_VALUE_NUMBER, NT_V8_VALUE_TEXT };
/* The operation with which V8 asks for the time of day of the page that runs, in ms since 1970. Without
 * an answer it is the system's. */
#define NT_V8_CLOCK 0x4809u
/* `addEventListener`. On a node, with a function and without a signal it waits, as NT_V8_WAITING says: the values are the
 * name, the sum of what NT_V8_LISTEN_* apply, and the lower and upper half of the function's handle, which nt_v8_keep_on
 * made already. TOLD: the script said whether it is passive. */
#define NT_V8_LISTEN 0x4001u
#define NT_V8_QUEUE_MICROTASK 0x4805u
#define NT_V8_CURRENT_EVENT 0x480au
#define NT_V8_GET_SELECTION 0x5720u
enum { NT_V8_LISTEN_CAPTURE = 1, NT_V8_LISTEN_ONCE = 2, NT_V8_LISTEN_PASSIVE = 4, NT_V8_LISTEN_TOLD = 8, NT_V8_LISTEN_HANDLER = 16 };
/* Getters of a MutationRecord, see nt_v8_records. */
#define NT_V8_RECORD_TYPE 0x4910u
#define NT_V8_RECORD_TARGET 0x4911u
#define NT_V8_RECORD_ADDED 0x4912u
#define NT_V8_RECORD_REMOVED 0x4913u
#define NT_V8_RECORD_PREVIOUS 0x4914u
#define NT_V8_RECORD_NEXT 0x4915u
/* `performance.now()`. The answer has to be nt_v8_ret_number, without anything that needs V8, since optimized code
 * asks too. */
#define NT_V8_NOW 0x4807u
/* The operation with which it asks for the object that answers for a window of another origin. The
 * argument after the function's own is the group of that window. Without one the host throws what
 * strangers get. */
#define NT_V8_STAND_IN 0x5f54u
// Answers the address that a module specifier, the second argument, has for the module at the first.
#define NT_V8_RESOLVE 0x5c05u
// The name with which a worker's world opens. No page or driver can give it.
#define NT_V8_WORKER "\x01worker"
/* The short way for what scripts do most, setting one property of a node's inline style: by its JavaScript name, or by
 * its CSS name as `setProperty` does. `self` is the node, the arguments are the name and the value. The name comes
 * with what the host said of it before in `pad`, or 0. This call may answer nothing and call nothing back but
 * nt_v8_lend_tree, without which nothing stays lent. It returns
 * NT_V8_STYLE_DONE, or 1 when the operation itself has to run, plus four times what the name means. */
#define NT_V8_STYLE_PUT 0x51du
#define NT_V8_STYLE_SET 0x51eu
#define NT_V8_STYLE_DONE 2
/* Done, and the same name and text would do for any new element. */
#define NT_V8_STYLE_SURE 3
/* The short way for reading one, by the same two kinds of names and with the same answer. When it is done it has also
 * called nt_v8_ret_text. `self.pad` tells apart what is read. */
#define NT_V8_STYLE_READ 0x51bu
/* In what the host says of a name: of two elements with the same style, both have the same value. */
#define NT_V8_STYLE_ALONE 0x20000u
/* Or: it is `content`. */
#define NT_V8_STYLE_CONTENT 0x40000u
#define NT_V8_STYLE_ASK 0x51cu
/* In `self.pad` of these and of every other operation on such an object: the computed style of the node, not its inline
 * one. NT_V8_FRAMED: pages share the runtime, so the size of this one can depend on another. */
#define NT_V8_COMPUTED 1u
#define NT_V8_FRAMED 2u
/* With NT_V8_COMPUTED: the style of `::before` or `::after` of the node. */
#define NT_V8_BEFORE 4u
#define NT_V8_AFTER 8u
/* `getComputedStyle`, whose object the shim makes too unless another pseudo-element is asked for. */
#define NT_V8_COMPUTED_STYLE 0x501u
#define NT_V8_STYLE_LENGTH 0x503u
#define NT_V8_STYLE_GET 0x506u
#define NT_V8_STYLE_REMOVE 0x509u
// `getPropertyPriority`, which is always empty for a computed style.
#define NT_V8_STYLE_PRIORITY 0x507u
/* In an operation that reads sizes or positions of a node: the same short way for it. It is only done, with an answer
 * by nt_v8_ret_number or nt_v8_ret_rect, while the layout is up to date. */
#define NT_V8_SHORT 0x10000000u
/* For `contains` with one of these numbers in place of a node, which is an error on the web: what a trace of Playwright
 * asks, see agent/driver/tracing.blood. In a call `pad` of `self` says which it is, and `number` has the second argument.
 *
 * ASK: whether nothing in the node changed since KEEP. LOSE: as if it had. NUMBER: another one for each script that traces.
 * BEGIN: a walk begins of the script with this number. False if that can't be, and then nothing counts as kept. */
#define NT_V8_TRACED 1853846374u
#define NT_V8_TRACE 0x61fu
enum { NT_V8_TRACE_ASK, NT_V8_TRACE_KEEP, NT_V8_TRACE_LOSE, NT_V8_TRACE_NUMBER, NT_V8_TRACE_BEGIN };
/* getBoundingClientRect, and the last operation of such a kind. offsetParent is none. */
#define NT_V8_BOUNDING_RECT 0x600u
#define NT_V8_OFFSET_PARENT 0x606u
#define NT_V8_LAST_SIZE 0x60fu
/* x, y, width, height, left, top, right and bottom of a DOMRect, in this order. */
#define NT_V8_RECT_X 0x610u
#define NT_V8_RECT_BOTTOM 0x617u
/* The operation that NT_V8_STYLE_SET stands for, and the one that reads `style` of a node. On that object, which the shim
 * makes, `self` is the node. */
#define NT_V8_STYLE 0x500u
/* `classList` of an element, which the shim makes too. */
#define NT_V8_CLASS_LIST 0x204u
#define NT_V8_CLASS_CONTAINS 0x414u
/* Members of nodes that the shim answers from the lent tree where it can: `nodeValue` of what has none, `contains`,
 * `shadowRoot`, `document.documentElement`, `head`, `body` and `defaultView`. The names are atoms of nt.base.names. */
#define NT_V8_NODE_VALUE 0x002u
#define NT_V8_TEXT_CONTENT 0x003u
#define NT_V8_CONTAINS 0x012u
#define NT_V8_GET_ROOT_NODE 0x015u
/* The step of a TreeWalker: from which node, below which root, which kinds, and whether to pass by what is below the
 * first. */
#define NT_V8_NEXT_NODE 0x5609u
/* `childNodes`. The operations below it read one thing of a node. */
#define NT_V8_CHILD_NODES 0x00au
#define NT_V8_SHADOW_ROOT 0x221u
#define NT_V8_DOCUMENT_ELEMENT 0x300u
#define NT_V8_GET_BY_ID 0x30au
#define NT_V8_HEAD 0x301u
#define NT_V8_BODY 0x302u
#define NT_V8_DEFAULT_VIEW 0x314u
/* `assignedSlot` where the parent has no shadow tree, and `document.activeElement` once the host has answered it: only
 * the host moves the focus, and its next operation takes the loan back. */
#define NT_V8_ASSIGNED_SLOT 0x852u
#define NT_V8_ACTIVE_ELEMENT 0x903u
/* `matches` and `closest`, which the shim answers for the name of a tag. */
#define NT_V8_QUERY 0x800u
#define NT_V8_MATCHES 0x802u
#define NT_V8_CLOSEST 0x803u
/* Lists of nodes, and `labels`: reading them leaves the focus where it is. */
#define NT_V8_LIST_LENGTH 0x400u
#define NT_V8_LIST_INDEX 0x402u
#define NT_V8_LABELS 0xa05u
/* `checkVisibility`. Without options it goes the short way of sizes. */
#define NT_V8_CHECK_VISIBILITY 0x5f05u
/* More of them: `compareDocumentPosition`, `children`, `removeAttribute` of what isn't there, `compatMode`, `visibilityState`,
 * `hidden`, and `contentEditable` and `isContentEditable` where nobody set them. */
/* `onclick` and the like of elements. An element with no handler, and without the attribute whose atom nt_v8_member had as
 * the constant, answers itself. A function set there waits as for NT_V8_LISTEN, with HANDLER. */
#define NT_V8_HANDLER_GET 0x4400u
#define NT_V8_HANDLER_SET 0x4600u
/* `parent`, `top` and `frameElement` of a window. */
#define NT_V8_PARENT 0x5f40u
#define NT_V8_TOP 0x5f41u
#define NT_V8_FRAME_ELEMENT 0x5f44u
#define NT_V8_NAMESPACE_URI 0x202u
#define NT_V8_COMPARE_POSITION 0x016u
#define NT_V8_CHILDREN 0x020u
#define NT_V8_REMOVE_ATTRIBUTE 0x208u
#define NT_V8_COMPAT_MODE 0x311u
#define NT_V8_VISIBILITY_STATE 0x31au
#define NT_V8_HIDDEN 0x31bu
#define NT_V8_CONTENT_EDITABLE 0x911u
#define NT_V8_IS_EDITABLE 0x912u
enum { NT_V8_EDITABLE_NAME = 309, NT_V8_STYLE_NAME = 226, NT_V8_HTML_NAME = 159, NT_V8_HEAD_NAME = 155, NT_V8_BODY_NAME = 113, NT_V8_FRAMESET_NAME = 147 };
#define NT_V8_SET_PROPERTY 0x508u
/* The one entry into the host. Answer with one nt_v8_ret_* or nt_v8_throw_*. No answer means
 * undefined, or for a property handler that there is no such property. Returns 0 when it could not
 * finish. The scripts that run are then stopped, up to the outermost call into V8. */
typedef int32_t (*nt_v8_host)(const nt_v8_call *call, const nt_v8_arg *args, size_t argc, const uint8_t *text, size_t text_len);

typedef struct { uint64_t used, committed, external; } nt_v8_heap;
/* A garbage collection that stopped the script. Began and ended so many ns ago; used bytes before and after. */
typedef struct { uint64_t began, ended, before, after; uint32_t major, pad; } nt_v8_collection;
/* `value` is what was thrown; the reader drops it. */
typedef struct {
  nt_v8_val value;
  nt_v8_text message, url, stack;
  uint32_t line, column; /* from 1, or 0 when unknown */
  uint32_t script, pad; /* V8's number of the script, or 0 */
} nt_v8_failure;
/* A place in a script. `line` and `column` count from 1, and are 0 when unknown. */
typedef struct { nt_v8_text url, function; uint32_t line, column; int32_t position; uint32_t pad; } nt_v8_site; /* `position` is -1 when not asked */
/* `kind` is the order of nt.script.UncaughtKind. For a script that was stopped, `world` is the limit in
 * ms, and `stack` is the name of its function. */
typedef struct { uint32_t kind, world; nt_v8_val promise; nt_v8_failure failure; } nt_v8_uncaught;

// How many processors this process may keep busy: fewer than the machine has when it is bound to some, or in a
// container with a limit. Ask once before the sandbox closes.
NT_API int32_t nt_v8_cores(void);
/* Starts V8 once per process, for flags or a number of workers other than the default (one per
 * core). The first runtime starts it otherwise. */
NT_API void nt_v8_init(const uint8_t *flags, size_t flags_len, int32_t workers);
/* The same with the defaults on a thread of its own, for a program that will need V8 soon. */
NT_API void nt_v8_init_early(void);

/* A process can have many runtimes, each on a thread of its own. `user` comes back in every call. `heap_limit` 0 leaves V8's own. */
/* V8 starts with the first operation that needs it. Until then a runtime only notes its interfaces and worlds,
 * which costs next to nothing. */
NT_API nt_v8_rt *nt_v8_rt_new(nt_v8_host host, uint64_t user, uint64_t heap_limit);
NT_API void nt_v8_rt_free(nt_v8_rt *);
NT_API void nt_v8_set_user(nt_v8_rt *, uint64_t user);
/* Runs up to `max` of V8's own foreground tasks and returns how many ran. */
NT_API int32_t nt_v8_pump(nt_v8_rt *, int32_t max);
// The same for one task, but never waits for threads that still work.
NT_API int32_t nt_v8_run_task(nt_v8_rt *);
/* Stops the running script from any thread. It fails with "execution was terminated". */
NT_API void nt_v8_terminate(nt_v8_rt *);
/* A script that runs for longer than this without a pause is stopped, and the page reads of it from
 * nt_v8_take_uncaught. At first it is 15 s, and 0 is no limit. */
NT_API void nt_v8_limit(nt_v8_rt *, uint32_t ms);
/* Asks the host with NT_V8_ASK about each script that runs for longer than this, again and again: 1 lets it
 * run on, however long it takes, 2 stops it, and 3 leaves it to nt_v8_limit. The call comes in the middle of
 * the script and must not touch V8. At first it is 0, which never asks. */
NT_API void nt_v8_ask(nt_v8_rt *, uint32_t ms);
/* From now on only the calling thread uses the runtime, until it has freed it. So V8 is entered once, not for each
 * call. */
NT_API void nt_v8_stay(nt_v8_rt *);
/* While a host call waits for something else, such as the network, its time doesn't count. */
NT_API void nt_v8_hold(nt_v8_rt *, int32_t on);
/* The group whose host call returned 0 last, once. Otherwise -1. */
NT_API int64_t nt_v8_take_broken(nt_v8_rt *);
NT_API void nt_v8_collect(nt_v8_rt *);
NT_API int32_t nt_v8_collect_once(nt_v8_rt *);
/* Bytes outside of V8 that go when wrappers do, more or fewer than before. V8 collects sooner. */
NT_API void nt_v8_weigh(nt_v8_rt *, int64_t bytes);
// For a heap that is large and has grown by half since the last time: starts a collection that runs beside
// scripts, or does all that nt_v8_collect does if `fully`.
enum { NT_V8_TIDY_GAP = 0, NT_V8_TIDY_REST = 1, NT_V8_TIDY_FULLY = 2 };
NT_API void nt_v8_tidy(nt_v8_rt *, int32_t how);
/* Gives the memory back to the system that malloc keeps after it was freed, if a collection has made V8's
 * heap much smaller since the last call. Call it when what the collection let go of is freed, and nobody
 * waits: it takes some ms. */
NT_API void nt_v8_give_back(nt_v8_rt *);
// The program's own allocator for large blocks (program/large.c) empties its reserve then, too.
NT_API void nt_v8_use_reserve(void (*give_back)(void));
// Lets go of what V8 needs of long scripts only while it reads them, if it has not for a second. `now` is in ns,
// from any start. Call it often, but never from inside a call of a script.
NT_API void nt_v8_park(nt_v8_rt *, uint64_t now);
// The long texts of scripts are in the process once. Others that hold the same bytes, as the network does for the
// cache and for drivers, can leave them here too. From any thread. Answers a name, or 0 for nothing.
NT_API uint64_t nt_v8_text_keep(const uint8_t *bytes, size_t len);
NT_API void nt_v8_text_read(uint64_t name, uint8_t *out, size_t cap);
NT_API void nt_v8_text_drop(uint64_t name);
NT_API uint64_t nt_v8_text_size(uint64_t name);
// Whether it is UTF-8 without a mark at its start, so that nt_v8_module_kept and nt_v8_ahead_kept can take it as it is.
// They do the same as nt_v8_module and nt_v8_ahead, which would have to look for equal bytes.
NT_API int32_t nt_v8_text_is_plain(nt_v8_rt *, uint64_t name);
NT_API nt_v8_val nt_v8_module_kept(nt_v8_rt *, uint32_t world, uint64_t name, const uint8_t *url, size_t url_len);
NT_API void nt_v8_ahead_kept(nt_v8_rt *, uint64_t id, uint64_t name, const uint8_t *url, size_t url_len);
// Gives the empty pages that V8 holds in reserve since the last collection back to the system, on another
// thread. The next work takes new ones, about 0.2 ms for each MB, so call it when a page is idle.
NT_API void nt_v8_empty_pool(nt_v8_rt *);
// Objects that V8 makes in the old generation start in the new one again, until it decides anew. 0 if the heap wasn't found.
NT_API int32_t nt_v8_forget_tenured(nt_v8_rt *);
/* Whether V8 keeps its heap small, at the price of more collections. */
NT_API void nt_v8_save_memory(nt_v8_rt *, int32_t on);
// Whether pages are opening documents. V8 then puts off collections of the whole heap, for 7 s at most.
NT_API void nt_v8_start_marking(nt_v8_rt *);
// In the first 0.4 s after nt_v8_start_marking, nt_v8_pump runs no task for so long from now. V8's threads go
// on, and so do scripts, which mark as they allocate. The second one tells how much of that is left, or 0.
NT_API void nt_v8_give_way(nt_v8_rt *, uint64_t ns);
NT_API uint64_t nt_v8_gives_way(nt_v8_rt *);
NT_API void nt_v8_set_loading(nt_v8_rt *, int32_t on);
NT_API void nt_v8_heap_stats(nt_v8_rt *, nt_v8_heap *out);
/* Takes the oldest garbage collection that nobody took yet. Returns 0 if there is none. */
NT_API int32_t nt_v8_take_collection(nt_v8_rt *, nt_v8_collection *out);
/* The bytes that the whole process has from malloc now, V8's heap not included. Slow: for tests. */
NT_API uint64_t nt_v8_malloced(void);
NT_API void nt_v8_error(nt_v8_rt *, nt_v8_failure *out);
/* Who made the current host call: the name of the member, the innermost place in a script, and the
 * nearest caller in another file, if any. Walks the stack, so ask only when it matters. Returns 0 outside of a call. */
NT_API int32_t nt_v8_caller(nt_v8_rt *, nt_v8_text *member, nt_v8_site *at, nt_v8_site *from);
/* Where a function was written. Returns 0 for one that is not from a script. */
NT_API int32_t nt_v8_site_of(nt_v8_rt *, nt_v8_val function, nt_v8_site *out);
/* The address of its script's source map, or nothing. */
NT_API void nt_v8_map_of(nt_v8_rt *, nt_v8_val function, nt_v8_text *out);
/* Copies lent text to `out` and returns the bytes written. */
NT_API size_t nt_v8_copy(const nt_v8_text *from, uint8_t *out, size_t cap);

/* The table of interfaces, complete before the first world
 * is opened or prepared. A parent comes before its
 * children, or is -1. The interface called Window is the class of the global objects. `args` is
 * described at nt.script.Member; a bad letter returns -1. */
NT_API int32_t nt_v8_interface(nt_v8_rt *, const uint8_t *name, size_t len, int32_t parent);
/* What nt.script.Interface.setup says. */
NT_API void nt_v8_interface_setup(nt_v8_rt *, uint32_t iface, const uint8_t *source, size_t len);
/* What nt.script.Interface.is_worker says. */
NT_API void nt_v8_interface_worker(nt_v8_rt *, uint32_t iface);
NT_API int32_t nt_v8_member(nt_v8_rt *, uint32_t iface, uint32_t kind, uint32_t op, const uint8_t *name, size_t len, const uint8_t *args, size_t args_len, double constant);

/* Makes a global object ahead of time, which is most of the work before a world's first script. Without
 * `sure`, only when an open world still needs one. Returns 0 if nothing was left to do. With `has_time`
 * it also collects closed worlds, which takes longer. Call it while nobody waits. */
NT_API int32_t nt_v8_prepare(nt_v8_rt *, int32_t sure, int32_t has_time);
/* `heir` is a world whose window goes on as that of the new one, as when a frame gets another document,
 * or UINT32_MAX. */
NT_API uint32_t nt_v8_world_open(nt_v8_rt *, const nt_v8_page *page, const uint8_t *name, size_t len, uint32_t heir);
/* Drops every object of the world that is still held. Other worlds may keep its functions, which then
 * no longer reach the host. */
NT_API void nt_v8_world_close(nt_v8_rt *, uint32_t world);

/* Gives a world `SharedArrayBuffer`, whose memory structured clones then share, also between threads. For
 * documents and workers that are cross-origin isolated. */
NT_API void nt_v8_share_memory(nt_v8_rt *, uint32_t world); /* (js) */
// Whether `name` is the language that V8 speaks when a script asks for none.
NT_API int32_t nt_v8_speaks(nt_v8_rt *, const uint8_t *name, size_t len);
/* Lets scripts sleep in `Atomics.wait`, on a thread that has nothing else to do. */
NT_API void nt_v8_may_wait(nt_v8_rt *);
/* Lets scripts of either world reach the objects of the other, as pages of one origin may. A member
 * then always works on the page of its `this`, and a wrapper of another page is no wrapper as an
 * argument. */
NT_API void nt_v8_share(nt_v8_rt *, uint32_t from, uint32_t to);
NT_API void nt_v8_bequeath(nt_v8_rt *, uint32_t world);  // what scripts add to its window goes to the world that takes it
NT_API void nt_v8_set_token(nt_v8_rt *, uint32_t world, const uint8_t *token, size_t len);  // of a page that has an own `document.domain`
/* The page of the script that made the current host call, which is not always that of the function it
 * called. Returns 0 when there is none or no worlds share. */
NT_API int32_t nt_v8_incumbent(nt_v8_rt *, int32_t first, nt_v8_page *);
/* What `import()` in the script that is compiled next passes on, behind a zero byte after its referrer. */
NT_API void nt_v8_terms(nt_v8_rt *, const uint8_t *text, size_t len);
NT_API void nt_v8_running_terms(nt_v8_rt *, nt_v8_text *);
// The page and world whose ids name this object of ours, and what it is there. 0 for anything else, and
// while no pages share their objects.
NT_API int32_t nt_v8_home(nt_v8_rt *, nt_v8_val, nt_v8_page *page, uint32_t *world, nt_v8_arg *);
// A whole tree went to another page, where each node with an even place is the one after it. Its wrappers stay as they are and name the
// new nodes, except for those of a driver's worlds, which end.
NT_API void nt_v8_tree_moved(nt_v8_rt *, uint32_t group, uint32_t world, const nt_v8_node *nodes, size_t len);
// The same for an object, which keeps its interface.
NT_API void nt_v8_object_moved(nt_v8_rt *, nt_v8_val, uint32_t world, nt_v8_object to);
/* Shows an interface of workers in a world, which has the others from the start. */
NT_API void nt_v8_expose(nt_v8_rt *, uint32_t world, uint32_t iface);
/* A function as it was before any script could replace it: "setTimeout", "clearTimeout" or "error" of the console. */
NT_API nt_v8_val nt_v8_original(nt_v8_rt *, uint32_t world, const uint8_t *name, size_t len);
/* Defines the members named `ontouch...`, which a world has only for a touch screen. */
NT_API void nt_v8_show_touch(nt_v8_rt *, uint32_t world);

/* The snapshot is a world that no script has touched, written when the program is built. Every new world
 * is a copy of it, which takes half as long as making one from the table.
 *
 * To write one, call nt_v8_record on a new runtime, open one world, and call nt_v8_snapshot. The text is
 * good until the runtime is freed, which is all that can follow. */
NT_API void nt_v8_record(nt_v8_rt *);
NT_API void nt_v8_snapshot(nt_v8_rt *, uint32_t world, nt_v8_text *out);
/* Before the first runtime starts. `data` stays where it is, at a multiple of 8. A runtime with another table of interfaces
 * than the one it was made with does without. */
NT_API void nt_v8_use_snapshot(const uint8_t *data, size_t len);
/* The engine's own scripts, those of nt_v8_run without an address, as bytecode with the functions that ran, and that again for
 * a later program of the same build. 500 kB of them compile when the first page uses fetch, IndexedDB, animations and so on. */
NT_API void nt_v8_own_code(nt_v8_rt *, nt_v8_text *out);
NT_API void nt_v8_use_own_code(const uint8_t *data, size_t len);

NT_API nt_v8_val nt_v8_run(nt_v8_rt *, uint32_t world, const uint8_t *source, size_t len, const uint8_t *url, size_t url_len, uint32_t line); /* (js) */
/* Compiles a long script on another thread, for nt_v8_run or nt_v8_module with the same text later. `id` is
 * for nt_v8_is_ahead: 1 while it waits for a thread, 2 while one is at it, 3 when it is done, 0 otherwise.
 * Whoever runs the script before it is done compiles it here. While it is 2 that would be done twice, so do
 * something else, or wait here for a moment. */
NT_API void nt_v8_ahead(nt_v8_rt *, uint64_t id, const uint8_t *text, size_t len, const uint8_t *url, size_t url_len, int32_t module);
NT_API int32_t nt_v8_is_ahead(nt_v8_rt *, uint64_t id, uint32_t wait_us);
/* The same question from a page that needs the script next: whether to wait for it. If no thread has begun, none will, unless
 * the script is a bundle that starts its modules. */
NT_API int32_t nt_v8_waits_for_ahead(nt_v8_rt *, uint64_t id, uint32_t wait_us);
/* Whether the page has scripts other than the one that runs next. They can start the modules of a bundle, so that they are
 * compiled with it. Modules that a script compiles later cost five times as much. */
NT_API void nt_v8_has_company(nt_v8_rt *, int32_t yes);
NT_API int32_t nt_v8_starts_modules(const uint8_t *text, size_t len); /* for tests */
/* For tests: whether a function with its parameters at `at`, in UTF-16 units, is taken for a module of a bundle. */
NT_API int32_t nt_v8_is_bundled(const uint8_t *text, size_t len, int32_t at);
/* The text of an `on...` attribute as a function. The last scope is the innermost. */
NT_API nt_v8_val nt_v8_compile_handler(nt_v8_rt *, uint32_t world, const uint8_t *name, size_t name_len, int32_t on_error, const uint8_t *body, size_t len, const uint8_t *url, size_t url_len, const nt_v8_val *scopes, size_t scope_count);
/* A value that is no longer alive is not called, and the result is `undefined`. */
NT_API nt_v8_val nt_v8_invoke(nt_v8_rt *, uint32_t world, nt_v8_val function, nt_v8_val self, const nt_v8_val *args, size_t argc); /* (js) */
NT_API void nt_v8_checkpoint(nt_v8_rt *); /* (js) */
NT_API void nt_v8_enqueue(nt_v8_rt *, uint32_t world, nt_v8_val function);
/* Whether `queueMicrotask` of the world's group may do that by itself from now on. It asks the host until then. */
NT_API void nt_v8_let_enqueue(nt_v8_rt *, uint32_t world, int32_t on);
/* Around each call of a listener. Outside of all of them `window.event` is undefined, and nobody is asked. */
NT_API void nt_v8_hear(nt_v8_rt *, int32_t begins);
/* Takes the group's oldest report and returns 1. When there is none, returns 0 or less: minus how many scripts
 * were stopped in this runtime so far, after each of which V8 may have dropped the microtasks of all groups. */
NT_API int32_t nt_v8_take_uncaught(nt_v8_rt *, uint32_t group, nt_v8_uncaught *out);
NT_API nt_v8_val nt_v8_host_function(nt_v8_rt *, uint32_t world, uint32_t op, double data);
NT_API int32_t nt_v8_to_json(nt_v8_rt *, uint32_t world, nt_v8_val, nt_v8_text *out); /* (js) */
/* Inside a host call, `out->handle` lives until that call returns. Outside of one, the caller drops
 * it when it is not 0. */
NT_API int32_t nt_v8_get(nt_v8_rt *, uint32_t world, nt_v8_val object, const uint8_t *name, size_t len, nt_v8_arg *out, nt_v8_text *text); /* (js) */
/* A bit for each name of a list that the object may have. Bit 63 alone until nt_v8_name_list gave its names, at most 62 with
 * a space between them. Runs no script: of a proxy and the like all are set. */
NT_API uint64_t nt_v8_names_in(nt_v8_rt *, uint32_t world, nt_v8_val object, uint32_t list);
NT_API void nt_v8_name_list(nt_v8_rt *, uint32_t list, const uint8_t *names, size_t len);

/* Bytecode from earlier runs: docs/compiled-scripts.md. `code` of nt_v8_run and nt_v8_module is what
 * nt_v8_code_make answered for the same source, or empty. V8 compiles as ever when it doesn't fit.
 * nt_v8_code_record and nt_v8_code_open come before the threads of pages. */
#define NT_V8_LONG_SCRIPT 16384 /* shorter ones compile fast enough */
/* V8's version and settings as one number. Starts V8. */
NT_API uint32_t nt_v8_code_tag(void);
/* Names V8's archive and the files that it was built with. */
NT_API void nt_v8_code_build(nt_v8_text *out);
/* From now on V8 notes which functions of long scripts run. What the runtimes noted belongs into `folder`,
 * and an empty one ends this. */
NT_API void nt_v8_code_record(const uint8_t *folder, size_t len);
NT_API void nt_v8_code_recording(nt_v8_text *out);
/* From now on V8 notes the same of scripts that are files and come without bytecode, as far as it costs pages nothing.
 * `fd` is where the caller wants them, and -1 before. */
NT_API void nt_v8_code_note(int32_t fd);
NT_API int32_t nt_v8_code_notes(void);
// From now on this process neither notes scripts nor takes kept code, until nt_v8_code_open hands it
// some, which a browser does only as it starts.
NT_API void nt_v8_code_shut(void);
/* Takes over `fd`. Each entry has 80 bytes: the key of its source, SHA-256 of the code, and where in the
 * file it is, as an offset and a size of 8 bytes each. */
NT_API void nt_v8_code_open(int32_t fd, uint32_t tag, const uint8_t *entries, size_t len);
/* SHA-256, with the instructions of the processor if `quick`, and without them to check these. */
NT_API void nt_v8_sha256(const uint8_t *text, size_t len, int32_t quick, uint8_t *out, size_t out_len);
/* How often V8 took code in this process, and how often it didn't fit. */
// How many scripts and modules a runtime keeps compiled for its next pages.
NT_API uint32_t nt_v8_known(nt_v8_rt *);
NT_API void nt_v8_code_counts(uint32_t *used, uint32_t *refused);
/* The i-th long script that a recording runtime has: its source, where the functions begin that ran after
 * the script itself, as numbers with spaces, and whether it is a module. 0 after the last one,
 * 2 for one to leave out. */
NT_API int32_t nt_v8_code_recorded(nt_v8_rt *, size_t i, nt_v8_text *source, nt_v8_text *functions, int32_t *module);
/* Compiles a source with these functions and runs nothing. 0 when it has a syntax error. */
NT_API int32_t nt_v8_code_make(nt_v8_rt *, const uint8_t *source, size_t len, const uint8_t *functions, size_t functions_len, int32_t module, nt_v8_text *out);

/* Modules. Link every module of a graph before evaluating its root. */
NT_API nt_v8_val nt_v8_module(nt_v8_rt *, uint32_t world, const uint8_t *source, size_t len, const uint8_t *url, size_t url_len);
/* A module without imports, whose default export is the value of a JSON text. */
NT_API nt_v8_val nt_v8_json_module(nt_v8_rt *, uint32_t world, const uint8_t *source, size_t len, const uint8_t *url, size_t url_len);
NT_API uint32_t nt_v8_module_requests(nt_v8_rt *, nt_v8_val module);
/* What an import asks for. `type` is the import attribute of that name, or empty, and `unknown` the
 * name of the first other one. */
typedef struct { nt_v8_text specifier, type, unknown; } nt_v8_request;
NT_API void nt_v8_module_request(nt_v8_rt *, nt_v8_val module, uint32_t index, nt_v8_request *out);
NT_API int32_t nt_v8_module_link(nt_v8_rt *, nt_v8_val module, const nt_v8_val *resolved, size_t len);
NT_API nt_v8_val nt_v8_module_evaluate(nt_v8_rt *, uint32_t world, nt_v8_val root); /* (js) */

/* The group's calls of import(), in order. Returns 0 when there is none. The texts are lent until the next call.
 * `request` is a value that the next two take over: link the module's graph and finish, or fail. */
typedef struct { uint32_t world, pad; nt_v8_val request; nt_v8_text referrer; nt_v8_request wanted; } nt_v8_import;
NT_API int32_t nt_v8_take_import(nt_v8_rt *, uint32_t group, nt_v8_import *out);
/* Whether the group has reports or calls of import() that nobody took yet. */
NT_API int32_t nt_v8_has_left(nt_v8_rt *, uint32_t group);
NT_API void nt_v8_finish_import(nt_v8_rt *, nt_v8_val request, nt_v8_val module); /* (js) */
NT_API void nt_v8_fail_import(nt_v8_rt *, nt_v8_val request, nt_v8_val error);

/* A structured clone in two halves. A packet belongs to no runtime, so any thread may unpack or free
 * it. The ArrayBuffers in `transfer` move into it, which leaves the originals detached. Wrappers may
 * be in `transfer` too. nt_v8_unpack then takes the wrappers that stand for them, in the same order.
 * Returns NULL and records an error, which names the running operation, when a value can't be cloned. */
typedef struct nt_v8_packet nt_v8_packet;
NT_API nt_v8_packet *nt_v8_pack(nt_v8_rt *, uint32_t world, nt_v8_val, const nt_v8_val *transfer, size_t len); /* (js) */
/* The ids of the `ImageBitmap`s in it that were not in `transfer`, up to `cap` of them, and how many there
 * are. Whoever unpacks it gives a wrapper for a copy of each, after those for what moved. */
NT_API size_t nt_v8_packet_copied(const nt_v8_packet *, uint32_t *out, size_t cap);
/* Frees the packet too, also when it fails. */
NT_API nt_v8_val nt_v8_unpack(nt_v8_rt *, uint32_t world, nt_v8_packet *, const nt_v8_val *wrappers, size_t len); /* (js) */
NT_API void nt_v8_packet_free(nt_v8_packet *);
/* Objects that the host wrote in JavaScript are plain ones to V8, which would copy them as `{}`. The
 * array names the prototypes of those that have clones. The function that makes the late member `Blob`
 * also makes `clone`: `clone(object)` answers with an array that describes one, or with undefined when
 * it can't be cloned, and `clone(undefined, description)` makes the copy. */
NT_API void nt_v8_mark_hosted(nt_v8_rt *, uint32_t world, nt_v8_val prototypes, int32_t moves);
/* The bytes of a packet, which it keeps, with the files in it. 0 when it holds what has no bytes. */
NT_API int32_t nt_v8_packet_bytes(const nt_v8_packet *, nt_v8_text *);
/* Another like it, or NULL if it holds what only one can have, such as moved buffers. */
NT_API nt_v8_packet *nt_v8_packet_copy(const nt_v8_packet *);
/* A packet from such bytes, which are copied. They may come from a file: V8 checks them. */
NT_API nt_v8_packet *nt_v8_packet_of(const uint8_t *bytes, size_t len);
/* The same bytes as a string with a character for each, for a script of the host to keep, and a packet from such
 * a string. 0 when it holds what has no bytes. */
NT_API nt_v8_val nt_v8_packet_text(nt_v8_rt *, const nt_v8_packet *);
NT_API nt_v8_packet *nt_v8_packet_of_text(nt_v8_rt *, nt_v8_val);
/* A function of JavaScript, `(name, C, save, make)`, that lets structured clones keep objects of the class
 * `C`. `save(object)` answers with what to clone in its place and throws for an object that only looks like
 * one, and `make` turns that into an object again. */
NT_API nt_v8_val nt_v8_clone_maker(nt_v8_rt *, uint32_t world);
/* A function of JavaScript that reads a value, or sets it if it is given one. Promises bring back the value
 * of when they were waited for. It is `undefined` again once the microtasks of a task have run. */
NT_API nt_v8_val nt_v8_task_state(nt_v8_rt *, uint32_t world);
/* The bytes of an ArrayBuffer, a SharedArrayBuffer or a view, lent until JavaScript runs. Returns 0
 * for any other value. */
NT_API int32_t nt_v8_buffer(nt_v8_rt *, nt_v8_val, nt_v8_text *out);
/* Copies to the start of such a value. Returns 0 when it is none or is too small. */
NT_API int32_t nt_v8_write_bytes(nt_v8_rt *, nt_v8_val, const uint8_t *bytes, size_t len);
// 0 for what is no view, 1 for one of shared memory, then in the order of view_name in engine.blood.
NT_API int32_t nt_v8_view_kind(nt_v8_rt *rt, nt_v8_val value);
/* A new Uint8Array. */
NT_API nt_v8_val nt_v8_from_bytes(nt_v8_rt *, uint32_t world, const uint8_t *bytes, size_t len);
/* The same with zeros, and its bytes as nt_v8_buffer lends them. */
NT_API nt_v8_val nt_v8_new_bytes(nt_v8_rt *, uint32_t world, size_t len, nt_v8_text *out);

/* Text longer than V8 allows (about 512 MB) becomes `undefined`. */
NT_API nt_v8_val nt_v8_from_text(nt_v8_rt *, const uint8_t *text, size_t len);
/* A function for the texts of trusted types. mark(kind, object, text) marks the object and answers it, and
 * mark(kind, object) answers the text, or undefined, in any world. The kind is 0 for a script, whose text
 * `eval` runs, 1 for markup and 2 for an address. */
NT_API nt_v8_val nt_v8_marker(nt_v8_rt *, uint32_t world);
/* What `eval`, `Function` and string timers do in this world: with `error` they throw an EvalError that says so,
   and with `watched` alone nt_v8_code_tried hears of them. */
/* The function that a page with trusted types asks, with "code" and the text, before it compiles a text. */
NT_API void nt_v8_code_trust(nt_v8_rt *, uint32_t world, nt_v8_val check);
/* For which group the browser itself changes trees from now on, while no script runs. -1 for none. */
NT_API void nt_v8_act_for(nt_v8_rt *, int64_t group);
NT_API void nt_v8_wasm_limit(nt_v8_rt *, uint32_t world, const uint8_t *error, size_t len, int32_t watched);
NT_API void nt_v8_code_limit(nt_v8_rt *, uint32_t world, const uint8_t *error, size_t len, int32_t watched);
/* The place of one call since then that such a limit is about, until 0. */
NT_API int32_t nt_v8_code_tried(nt_v8_rt *, uint32_t world, nt_v8_site *);
NT_API nt_v8_val nt_v8_from_number(nt_v8_rt *, double);
NT_API nt_v8_val nt_v8_from_bool(nt_v8_rt *, int32_t);
NT_API nt_v8_val nt_v8_undefined(nt_v8_rt *);
NT_API nt_v8_val nt_v8_null(nt_v8_rt *);
NT_API nt_v8_val nt_v8_array(nt_v8_rt *, uint32_t world, const nt_v8_val *items, size_t len);
/* An array of the wrappers of records, which are objects of the interface `iface`. From then on the shim answers the
 * getters NT_V8_RECORD_*, and asks the host only for a node that has no wrapper, or once for each list. */
NT_API nt_v8_val nt_v8_records(nt_v8_rt *, uint32_t world, uint32_t iface, const nt_v8_change *records, size_t len);
NT_API int32_t nt_v8_same(nt_v8_rt *, nt_v8_val, nt_v8_val);
// An object's own hash, which it keeps for life. 0 for other values.
NT_API uint32_t nt_v8_hash(nt_v8_rt *, nt_v8_val);

/* Wrappers. A world has one per node or object for as long as scripts can reach it. All wrappers
 * of a tree keep each other alive. `root` is the top of the node's tree, which gets a wrapper too,
 * so that it has one whenever a node of its tree does. Inside a constructor of the same interface, the first of these
 * calls gives the object under construction its identity, so subclasses work. */
NT_API nt_v8_val nt_v8_wrap_node(nt_v8_rt *, uint32_t world, nt_v8_node node, uint32_t iface, nt_v8_node root, uint32_t root_iface);
NT_API nt_v8_val nt_v8_wrap_object(nt_v8_rt *, uint32_t world, nt_v8_object object);
/* The whole tree that had `top` as its root is now part of the tree of `root`, another one.
 * `group` is -1 for that of the current host call. */
NT_API void nt_v8_tree_joined(nt_v8_rt *, int64_t group, nt_v8_node top, nt_v8_node root, uint32_t root_iface);
/* `nodes` are now a tree of their own with `top` as its root. It can be among them.
 * `group` is -1 for that of the current host call. */
NT_API void nt_v8_tree_left(nt_v8_rt *, int64_t group, const nt_v8_node *nodes, size_t len, nt_v8_node top, uint32_t top_iface);
/* Each moves up to `cap` entries out and returns their number. Repeat until it is 0. */
NT_API size_t nt_v8_take_dead_nodes(nt_v8_rt *, uint32_t group, nt_v8_node *out, size_t cap);
NT_API size_t nt_v8_take_dead_objects(nt_v8_rt *, uint32_t group, nt_v8_object *out, size_t cap);

NT_API nt_v8_val nt_v8_keep(nt_v8_rt *, nt_v8_val);
NT_API nt_v8_val nt_v8_keep_on(nt_v8_rt *, nt_v8_val owner, nt_v8_val);
NT_API int32_t nt_v8_is_alive(nt_v8_rt *, nt_v8_val);
// Bit 0: nothing handles the promise. Bit 1: marked by `tell`, which marks it if nothing handles it.
NT_API int32_t nt_v8_promise_state(nt_v8_rt *, nt_v8_val, int32_t tell);
NT_API void nt_v8_drop(nt_v8_rt *, nt_v8_val);
/* Values that are roots right now, for leak checks. */
NT_API uint64_t nt_v8_roots(nt_v8_rt *);

/* Answers to the innermost host call. They do nothing outside of one. */
/* The current call answers with a promise from here on, also for what it throws. */
NT_API void nt_v8_promise(nt_v8_rt *);
/* A promise of `{interrupted: false}`, kept already or by nt_v8_end_scroll, which drops the handle. 0 for a kept one. */
NT_API nt_v8_val nt_v8_ret_scroll(nt_v8_rt *, int32_t is_there);
NT_API void nt_v8_end_scroll(nt_v8_rt *, nt_v8_val promise, int32_t was_interrupted); /* (js) */
NT_API void nt_v8_ret_undefined(nt_v8_rt *);
NT_API void nt_v8_ret_null(nt_v8_rt *);
NT_API void nt_v8_ret_bool(nt_v8_rt *, int32_t);
NT_API void nt_v8_ret_number(nt_v8_rt *, double);
/* A DOMRect that scripts own alone: the shim keeps its numbers, and the host never hears of it again. */
NT_API void nt_v8_ret_rect(nt_v8_rt *, double x, double y, double width, double height);
NT_API void nt_v8_ret_text(nt_v8_rt *, const uint8_t *text, size_t len);
NT_API void nt_v8_ret_value(nt_v8_rt *, nt_v8_val);
/* The same as returning nt_v8_wrap_*, without making a value. */
NT_API void nt_v8_ret_node(nt_v8_rt *, nt_v8_node node, uint32_t iface, nt_v8_node root, uint32_t root_iface);
NT_API void nt_v8_ret_object(nt_v8_rt *, nt_v8_object object);
NT_API void nt_v8_ret_missing(nt_v8_rt *);
/* Beside the answer: the nodes of the call's page, with a node's id as its place, the rows of its elements,
 * all their attributes, the text of all values, and by the atom of an id the element that has it: 0 for nobody,
 * UINT32_MAX for several. That table is empty while the host has none. They must stay as they
 * are until the script that called gives control back, by its next host call or its end. So lend them as the last thing:
 * whatever changes the tree can move them. Every call to the host ends what was lent before. Until then the
 * members that nt.script.Member describes as answers about the tree need no host call. */
NT_API void nt_v8_lend_tree(nt_v8_rt *, const nt_v8_tree_node *nodes, size_t count, const nt_v8_element *elements, size_t element_count,
                            const nt_v8_attr *attrs, size_t attr_count, const uint8_t *values, size_t len, const uint32_t *ids, size_t id_count,
                            uint32_t rules);
/* For as long: the style of each node, NT_V8_NO_STYLE for one without. Only while no style is out of date and an element's
 * style decides alone what NT_V8_STYLE_ALONE marks. `stamp` changes whenever styles are computed. `bare` has a bit for
 * each node that surely has neither `::before` nor `::after`, or is empty when nobody counted. */
NT_API void nt_v8_lend_styles(nt_v8_rt *, const uint32_t *styles, size_t count, uint32_t stamp, const uint64_t *bare, size_t bare_count);
#define NT_V8_NO_STYLE 1u
/* For as long too: what pseudo-classes and `document.activeElement` ask. `focus` is the focused element, or 0. With ELSEWHERE a
 * frame or a part of the element has the focus. */
enum { NT_V8_NOTHING_RAISED = 1, NT_V8_DESIGN = 2, NT_V8_STATES_KNOWN = 4, NT_V8_SHOWS_FOCUS = 8, NT_V8_FOCUS_ELSEWHERE = 16 };
NT_API void nt_v8_lend_states(nt_v8_rt *, uint32_t states, uint32_t focus);
/* Bits of `rules`, which nt.dom.Doc.lent_rules explains. */
enum { NT_V8_XML_APART = 1, NT_V8_XML_SHOWN = 2, NT_V8_SPACED = 4, NT_V8_LEFT = 8, NT_V8_SEVERAL = 16, NT_V8_QUIRKS = 32 };
/* The answer to a call with NT_V8_QUICK in its operation, which the shim makes for members that
 * nt_v8_quicken names. Its arguments are bare: a node has only its id, and a text was a string already.
 * Without this answer the host must have changed nothing, and the shim makes the ordinary call. */
enum { NT_V8_CHANGED = 1, NT_V8_CHANGED_FIRST, NT_V8_MADE, NT_V8_MORE, NT_V8_PLAIN = 8 };
/* PLAIN comes with a made element that nothing in the host follows. Members with a note can wait then:
 * ATTRIBUTE sets the one of its first text, VALUE and TEXT take a text, and APPEND a node. Records of
 * NT_V8_WAITING with NT_V8_QUICK in `kind` are such calls: `at` is `this`, `len` and `pad` are the first
 * argument's `at` and `len`, and `handle` has those of the second as TEXT does. A call in short form also
 * brings the waiting ones along, before its own arguments, with their number in `pad` of `self`.
 * ELEMENT, ELEMENT_NS and NEW_TEXT make a node, whose id is in `at`, see nt_v8_lend_room. STYLE_PUT sets the property
 * that `handle` names to the text at `len` and `pad`. NT_V8_MIXED beside that number: listeners are among them. */
#define NT_V8_MIXED 0x80000000u
enum { NT_V8_NOTE_NONE, NT_V8_NOTE_ATTRIBUTE, NT_V8_NOTE_VALUE, NT_V8_NOTE_TEXT, NT_V8_NOTE_APPEND, NT_V8_NOTE_ELEMENT, NT_V8_NOTE_ELEMENT_NS, NT_V8_NOTE_NEW_TEXT };
#define NT_V8_QUICK 0x20000000u
NT_API void nt_v8_ret_changed(nt_v8_rt *, uint32_t answer, nt_v8_node node, uint32_t iface, const nt_v8_tree_node *nodes, size_t count,
                               const nt_v8_element *elements, size_t element_count, const nt_v8_attr *attrs, size_t attr_count,
                               const uint8_t *values, size_t len, uint32_t rules);
/* Beside what was lent: the next new nodes take the last of `free` first, then `slot_count` and up, each with its slot's
 * generation or `floor`. Until the host runs again, the shim makes elements of names that came back as PLAIN by itself. */
NT_API void nt_v8_lend_room(nt_v8_rt *, const uint32_t *free, size_t free_count, const uint32_t *generations, size_t slot_count, uint32_t floor);
/* Of the member that was added last. */
NT_API void nt_v8_quicken(nt_v8_rt *, uint32_t note);
/* Also beside the answer, and for as long: the nodes of the list that the call was made on. */
NT_API void nt_v8_lend_list(nt_v8_rt *, const uint32_t *ids, size_t count);
NT_API void nt_v8_lend_refs(nt_v8_rt *, const nt_v8_node *nodes, size_t count);
/* Answers with the text of an atom of the page, in capitals if `upper`. An atom never gets another text, so
 * the string is made once and kept for the page. */
NT_API void nt_v8_ret_name(nt_v8_rt *, uint32_t atom, int32_t upper, const uint8_t *text, size_t len);
/* Inside a call that asks for an attribute by its name: whether it is worth making an atom of the name. */
NT_API int32_t nt_v8_wants_name(nt_v8_rt *);
/* The atom that the name stands for, on an HTML element or on others. */
NT_API void nt_v8_learn_name(nt_v8_rt *, uint32_t atom, int32_t html);
/* In `querySelector`: its text is `.` and the class `atom`, or the name of the tag `atom`. Of all atoms below `bound` none
 * differs from that only in case, which a selector would overlook in SVG. 0: some does. */
NT_API void nt_v8_learn_selector(nt_v8_rt *, uint32_t atom, uint32_t bound);
/* These put Chromium's words in front, such as "Failed to execute 'appendChild' on 'Node': ". */
NT_API void nt_v8_throw_dom(nt_v8_rt *, const uint8_t *name, size_t len, const uint8_t *message, size_t message_len);
NT_API void nt_v8_throw_type(nt_v8_rt *, const uint8_t *message, size_t len);
/* Throws a value as it is, such as one that nt_v8_invoke failed with. */
NT_API void nt_v8_throw_value(nt_v8_rt *, nt_v8_val);

/* The inspector: Runtime, Debugger, Profiler, HeapProfiler and Console of the Chrome DevTools
 * Protocol. A session opens with its first message, and sees the worlds of that message's group. While a breakpoint holds the script, `pause`
 * is called over and over, and should wait for the next message and send it. Without a `pause`
 * function, breakpoints do not stop. */
typedef void (*nt_v8_pause)(uint64_t user);
NT_API void nt_v8_on_pause(nt_v8_rt *, nt_v8_pause pause);
NT_API void nt_v8_inspect(nt_v8_rt *, uint32_t group, uint32_t session, const uint8_t *json, size_t len); /* (js) */
/* Before the first world of a document in a frame: its worlds belong to the sessions of the group `root`,
 * which hear of them with the frame's number in `auxData`. */
// The number that the inspector gave this world, or 0 before anybody inspected.
NT_API uint32_t nt_v8_inspected_as(nt_v8_rt *, uint32_t world);
NT_API void nt_v8_inspect_frame(nt_v8_rt *, uint32_t group, uint32_t root, uint32_t frame);
NT_API void nt_v8_inspect_close(nt_v8_rt *, uint32_t session);
/* Takes the session's oldest reply or event. Returns 0 when there is none. */
NT_API int32_t nt_v8_take_inspected(nt_v8_rt *, uint32_t session, nt_v8_text *out);
/* The node whose wrapper a RemoteObjectId of the session names. Returns 0 when it names none. */
NT_API int32_t nt_v8_inspected_node(nt_v8_rt *, uint32_t session, const uint8_t *id, size_t len, nt_v8_node *out);
/* What a RemoteObjectId of the session names, and the object group that holds it. Returns 0 when it names
 * nothing. `what` stays undefined unless it is an object of ours; the reader drops its handle. */
NT_API int32_t nt_v8_inspected_home(nt_v8_rt *, uint32_t session, const uint8_t *id, size_t len, nt_v8_page *page, uint32_t *world, nt_v8_arg *what, nt_v8_text *group);
/* Where the inspector says that a function was written: V8's number of the script, and line and column from 0. */
NT_API nt_v8_val nt_v8_inspected_place(nt_v8_rt *, nt_v8_val function, uint32_t *script, int32_t *line, int32_t *column);
/* A value as the JSON of a Runtime.RemoteObject, held by the session under an object group. Returns 0
 * without a session. */
NT_API int32_t nt_v8_inspected_object(nt_v8_rt *, uint32_t session, uint32_t world, nt_v8_val value, const uint8_t *group, size_t len, nt_v8_text *out);
/* Tells every session of the world's group about an exception that nothing caught. */
NT_API void nt_v8_inspect_error(nt_v8_rt *, uint32_t world, nt_v8_val error, const uint8_t *message, size_t len, const uint8_t *url, size_t url_len, uint32_t line, uint32_t column, uint32_t script, uint32_t muted);

#ifdef __cplusplus
}
#endif
#endif
