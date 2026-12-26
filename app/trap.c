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
