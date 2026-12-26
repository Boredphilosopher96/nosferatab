/* Why the last exported call ended early. Only a library knows, so its C `main` says whom to ask, and
 * a program made by `blood build nosferatab.main` answers with nothing. */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

static const char *(*ask)(void);

void nosferatab_trap_source(const char *(*f)(void)) { ask = f; }
size_t nosferatab_trap_text(uint8_t *out, size_t size) {
  const char *text = ask ? ask() : NULL;
  size_t n = text ? strlen(text) : 0;
  if (n > size) n = size;
  if (n) memcpy(out, text, n);
  return n;
}

/* What V8 calls: Blood's own entry, or a quicker one that the program brings along. See entry_mac.c. */
typedef int32_t host_call(const void *call, const void *args, size_t argc, const uint8_t *bytes, size_t len);
host_call nosferatab_host_call;
static host_call *enter = nosferatab_host_call;
void nosferatab_enter_by(host_call *f) { enter = f; }
int32_t nosferatab_host_entry(const void *call, const void *args, size_t argc, const uint8_t *bytes, size_t len) {
  return enter(call, args, argc, bytes, len);
}
