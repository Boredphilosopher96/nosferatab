// What nt_sk_gl.cc needs of nt_sk_canvas.cc.
#pragma once
#include <cstddef>
#include <cstdint>

// Puts pixels in R G B A into a bitmap, whose lowest row comes first, with `low_first` as they are, and `solid` if nothing of them is see-through, and gives it a new number, which it
// returns. 0 when there is no such bitmap.
uint32_t nt_sk_canvas_put(uint32_t canvas, const uint8_t *rgba, uint32_t w, uint32_t h, bool premultiplied, bool low_first, bool solid);
