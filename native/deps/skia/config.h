// How Skia is compiled, here and in Chromium. Every file of Skia and every shim includes this first,
// because some of these change the layout of classes.
//
// From skia/config/SkUserConfig.h and skia/BUILD.gn of the Chromium in harness/chromium.json, without
// what concerns GPUs, PDF and Windows. When Chromium moves, compare both files with this one.
#pragma once

// How the edges, blurs and layers of Chromium come out. Skia has newer code that rounds differently.
#define SK_ENABLE_LEGACY_SHADERCONTEXT
#define SK_SUPPORT_LEGACY_ANISOTROPIC_MIPMAP_SCALE
#define SK_SUPPORT_LEGACY_CONIC_CHOP
#define SK_SUPPORT_LEGACY_RRECT_TRANSFORM
#define SK_AVOID_SLOW_RASTER_PIPELINE_BLURS
#define SK_LEGACY_INITWITHPREV_LAYER_SIZING
#define SK_LEGACY_LINEAR_INSET
#define SK_LEGACY_SHADER_BLUR_1D_BOUNDS

#define SK_CANVAS_SAVE_RESTORE_PREALLOC_COUNT 16
#define SK_ALLOW_STATIC_GLOBAL_INITIALIZERS 0
#define SK_STRIKE_CACHE_DOESNT_AUTO_CHECK_PINNERS
#define SK_DEFAULT_FONT_CACHE_LIMIT 20971520

// Chromium's native order is B G R A. Pages here are R G B A, and Skia takes the same way through its
// code only when the two agree.
#define SK_R32_SHIFT 0

#define SK_DISABLE_LEGACY_INIT_DECODERS
#define SK_DISABLE_LEGACY_PNG_WRITEBUFFER
#define SK_CODEC_DECODES_BMP
#define SK_CODEC_DECODES_GIF
#define SK_CODEC_DECODES_ICO
#define SK_CODEC_DECODES_JPEG
#define SK_CODEC_DECODES_PNG
#define SK_CODEC_DECODES_PNG_WITH_LIBPNG
#define SK_CODEC_DECODES_WEBP
#define SK_CODEC_ENCODES_JPEG
#define SK_CODEC_ENCODES_PNG
#define SK_HAS_WUFFS_LIBRARY

#ifdef __APPLE__
#define SK_GAMMA_CONTRAST 0.0f
#define SK_TYPEFACE_FACTORY_CORETEXT
#else
#define SK_GAMMA_EXPONENT 1.2f
#define SK_GAMMA_CONTRAST 0.2f
#define SK_ENABLE_AVX512_OPTS
#define SK_USE_FREETYPE_EMBOLDEN
#define SK_TYPEFACE_FACTORY_FREETYPE
// Chromium on Linux draws glyphs with Fontations, which always applies the gamma. FreeType needs this.
#define SK_GAMMA_APPLY_TO_A8
#endif
