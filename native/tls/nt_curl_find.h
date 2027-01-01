/* Only on Linux. macOS has a curl of its own. */
#pragma once
#include "nt_unpack.h"

/* A function of the curl in lib/libnt_unpack.a, by its whole name, or NULL. */
NT_API void *nt_unpack_curl(const char *name);
/* Whether a connection, by its `SSL *`, speaks HTTP/2. */
NT_API int nt_unpack_is_h2(const void *ssl);
