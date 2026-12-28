/* Chromium's settings for fontconfig, but with Expat and FreeType, and messages only in English. */
#pragma once
#include "meson-config.h"
#include "config-fixups.h"
#define ENABLE_FREETYPE 1
/* Our FreeType reads no BDF fonts. */
#undef HAVE_FT_GET_BDF_PROPERTY
#undef ENABLE_NLS
#undef HAVE_GETTEXT
#undef HAVE_DCGETTEXT
#define FC_ATTRIBUTE_VISIBILITY_HIDDEN __attribute((visibility("hidden")))
#define FC_ATTRIBUTE_VISIBILITY_EXPORT __attribute((visibility("hidden")))
