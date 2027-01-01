// PNG files of canvases, for nt_sk_canvas.cc.
#pragma once
#include <vector>

#include "include/core/SkColorSpace.h"
#include "include/core/SkPixmap.h"

// False for pixels that it has no way for: other than 8 bits of sRGB in R G B A.
bool nt_sk_png_of(const SkPixmap &px, std::vector<uint8_t> &out);
