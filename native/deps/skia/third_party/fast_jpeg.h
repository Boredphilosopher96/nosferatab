// Steps of libjpeg-turbo that its archive below Skia has only in plain C, with the same result to the last byte.
#pragma once
#include <stdint.h>
#include <string.h>

#include <algorithm>
#include <utility>

extern "C" {
#include "jpeglib.h"
// After it.
#include "jerror.h"
#include "jpegint.h"
#include "jchuff.h"
}
#if defined(__SSE2__)
#include <immintrin.h>
#elif defined(__aarch64__)
#include <arm_neon.h>
#endif

namespace fast_jpeg {

// The places of a block in the order of the file.
constexpr uint8_t kOrder[64] = {0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,  12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6,  7,  14, 21, 28,
                                35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};

// One bit for each number of a block that isn't 0.
static uint64_t filled(const JCOEF* v) {
#if defined(__SSE2__)
    uint64_t none = 0;
    for (int i = 0; i < 4; i++) {
        const auto empty = [&](int k) { return _mm_cmpeq_epi16(_mm_loadu_si128((const __m128i*)(v + i * 16 + k)), _mm_setzero_si128()); };
        none |= uint64_t(uint32_t(_mm_movemask_epi8(_mm_packs_epi16(empty(0), empty(8))))) << (i * 16);
    }
    return ~none;
#elif defined(__aarch64__)
    const uint16x8_t bits = {1, 2, 4, 8, 16, 32, 64, 128};
    uint64_t all = 0;
    for (int i = 0; i < 8; i++) {
        const int16x8_t row = vld1q_s16(v + i * 8);
        all |= uint64_t(vaddvq_u16(vandq_u16(vtstq_s16(row, row), bits))) << (i * 8);
    }
    return all;
#else
    uint64_t all = 0;
    for (int i = 0; i < 64; i++) all |= uint64_t(v[i] != 0) << i;
    return all;
#endif
}

// What jchuff.c does for files with their own Huffman codes: counts the symbols of all blocks, makes the codes, and
// writes the blocks. It skips zeros by a mask and finds the length of a number without a loop.
struct Coder {
    jpeg_entropy_encoder pub;
    int last[MAX_COMPS_IN_SCAN];
    long counts[2][NUM_HUFF_TBLS][257];
    // For a symbol its code, moved up by the bits of the number that follows, and the length of both.
    struct Code { uint32_t bits, size; } codes[2][NUM_HUFF_TBLS][256];
    // What doesn't fill a byte of `raw` yet, from the top.
    uint64_t rest;
    uint32_t used;
    // The file's bits before each byte of 255 gets its 0.
    size_t count;
    uint8_t raw[8192];
    uint8_t done[2 * sizeof(raw) + 16];
};
// What a block can take: 64 codes of 16 bits with 11 bits behind them.
constexpr size_t kBlock = 64 * 27 / 8 + 8;

// Hands on the full bytes.
static void hand_on(j_compress_ptr cinfo, Coder& c) {
    uint8_t* to = c.done;
    size_t i = 0;
    while (i < c.count) {
#if defined(__SSE2__)
        if (i + 16 <= c.count) {
            const __m128i some = _mm_loadu_si128((const __m128i*)(c.raw + i));
            _mm_storeu_si128((__m128i*)to, some);
            const int full = _mm_movemask_epi8(_mm_cmpeq_epi8(some, _mm_set1_epi8(-1)));
            const int n = full == 0 ? 16 : __builtin_ctz(full) + 1;
            i += n;
            to += n;
            if (full != 0) *to++ = 0;
            continue;
        }
#elif defined(__aarch64__)
        if (i + 16 <= c.count) {
            const uint8x16_t some = vld1q_u8(c.raw + i);
            if (vmaxvq_u8(some) != 255) {
                vst1q_u8(to, some);
                i += 16;
                to += 16;
                continue;
            }
        }
#endif
        // Up to sixteen one by one.
        for (const size_t end = std::min(i + 16, c.count); i < end; i++) {
            *to++ = c.raw[i];
            if (c.raw[i] == 255) *to++ = 0;
        }
    }
    c.count = 0;
    jpeg_destination_mgr* dest = cinfo->dest;
    const uint8_t* from = c.done;
    while (from < to) {
        const size_t n = std::min(size_t(to - from), dest->free_in_buffer);
        memcpy(dest->next_output_byte, from, n);
        from += n;
        dest->next_output_byte += n;
        dest->free_in_buffer -= n;
        if (dest->free_in_buffer == 0 && !dest->empty_output_buffer(cinfo)) ERREXIT(cinfo, JERR_CANT_SUSPEND);
    }
}

namespace plain {
#include "fast_jpeg_steps.h"
}
#if defined(__SSE2__)
#pragma clang attribute push(__attribute__((target("avx2,bmi,bmi2"))), apply_to = function)
namespace wide {
#define FAST_JPEG_WIDE
#include "fast_jpeg_steps.h"
#undef FAST_JPEG_WIDE
}
#pragma clang attribute pop
static bool is_wide() {
    static const bool is = __builtin_cpu_supports("avx2") && __builtin_cpu_supports("bmi2");
    return is;
}
#else
namespace wide = plain;
static bool is_wide() { return false; }
#endif

static void end_writing(j_compress_ptr cinfo) {
    Coder& c = *(Coder*)cinfo->entropy;
    // Ones fill the last byte.
    if (c.used > 0) c.raw[c.count++] = uint8_t(c.rest >> 56 | 0xFF >> c.used);
    c.used = 0;
    hand_on(cinfo, c);
}

static void end_counting(j_compress_ptr cinfo) {
    Coder& c = *(Coder*)cinfo->entropy;
    bool did[2][NUM_HUFF_TBLS] = {};
    for (int i = 0; i < cinfo->comps_in_scan; i++) {
        const int numbers[] = {cinfo->cur_comp_info[i]->dc_tbl_no, cinfo->cur_comp_info[i]->ac_tbl_no};
        for (int kind = 0; kind < 2; kind++) {
            const int n = numbers[kind];
            if (std::exchange(did[kind][n], true)) continue;
            JHUFF_TBL*& table = kind == 0 ? cinfo->dc_huff_tbl_ptrs[n] : cinfo->ac_huff_tbl_ptrs[n];
            if (table == nullptr) table = jpeg_alloc_huff_table((j_common_ptr)cinfo);
            jpeg_gen_optimal_table(cinfo, table, c.counts[kind][n]);
        }
    }
}

static void start(j_compress_ptr cinfo, boolean counting) {
    Coder& c = *(Coder*)cinfo->entropy;
    c.pub.encode_mcu = counting ? (is_wide() ? wide::count_blocks : plain::count_blocks) : (is_wide() ? wide::write_blocks : plain::write_blocks);
    c.pub.finish_pass = counting ? end_counting : end_writing;
    memset(c.last, 0, sizeof(c.last));
    memset(c.counts, 0, sizeof(c.counts));
    c.rest = 0;
    c.used = 0;
    c.count = 0;
    if (counting) return;
    for (int i = 0; i < cinfo->comps_in_scan; i++) {
        const int numbers[] = {cinfo->cur_comp_info[i]->dc_tbl_no, cinfo->cur_comp_info[i]->ac_tbl_no};
        for (int kind = 0; kind < 2; kind++) {
            c_derived_tbl* table = nullptr;
            jpeg_make_c_derived_tbl(cinfo, kind == 0 ? TRUE : FALSE, numbers[kind], &table);
            for (int k = 0; k < 256; k++) {
                // Symbols without a code don't occur.
                const uint32_t more = table->ehufsi[k] ? k & 15 : 0;
                c.codes[kind][numbers[kind]][k] = {table->ehufco[k] << more, uint32_t(table->ehufsi[k]) + more};
            }
        }
    }
}

// After jpeg_start_compress.
static void use(j_compress_ptr cinfo) {
    if (cinfo->data_precision != 8) return;
    if (is_wide()) wide::take(cinfo); else plain::take(cinfo);
    if (!cinfo->optimize_coding || cinfo->progressive_mode || cinfo->arith_code || cinfo->num_scans != 1 || cinfo->restart_interval != 0) return;
    Coder* c = (Coder*)cinfo->mem->alloc_large((j_common_ptr)cinfo, JPOOL_IMAGE, sizeof(Coder));
    c->pub = *cinfo->entropy;
    c->pub.start_pass = start;
    cinfo->entropy = &c->pub;
    start(cinfo, TRUE);
}

}  // namespace fast_jpeg
