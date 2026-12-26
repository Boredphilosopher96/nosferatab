/* What V8 calls: Blood's own entry, or a quicker one that the program brings along. See entry_mac.c.
 * Only `program` links this, because a Mac's linker wants a nosferatab_host_call even where nothing uses it. In `tests`
 * the callback is the entry itself. */
#include <stddef.h>
#include <stdint.h>

typedef int32_t host_call(const void *call, const void *args, size_t argc, const uint8_t *bytes, size_t len);
host_call nosferatab_host_call;
static host_call *enter = nosferatab_host_call;
void nosferatab_enter_by(host_call *f) { enter = f; }
int32_t nosferatab_host_entry(const void *call, const void *args, size_t argc, const uint8_t *bytes, size_t len) {
  return enter(call, args, argc, bytes, len);
}
