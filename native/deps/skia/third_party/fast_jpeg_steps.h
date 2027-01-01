// What fast_jpeg.h has in two versions: for any processor, and with FAST_JPEG_WIDE for AVX2 and BMI2.

#if defined(__SSE2__)
// Two steps in the C code's arithmetic, for eight numbers at a time, or sixteen with FAST_JPEG_WIDE.
#ifdef FAST_JPEG_WIDE
using Row = __m256i;
#define FAST_JPEG_OP(name) _mm256_##name
constexpr int kLanes = 2;
static Row load(const void* p) { return _mm256_loadu_si256((const __m256i*)p); }
static Row both(const void* p) { return _mm256_broadcastsi128_si256(_mm_loadu_si128((const __m128i*)p)); }
static Row eights(const uint8_t* a, const uint8_t* b) { return _mm256_inserti128_si256(_mm256_castsi128_si256(_mm_loadl_epi64((const __m128i*)a)), _mm_loadl_epi64((const __m128i*)b), 1); }
static Row none() { return _mm256_setzero_si256(); }
static Row whole(Row a, Row b) { return _mm256_cvttps_epi32(_mm256_div_ps(_mm256_cvtepi32_ps(a), _mm256_cvtepi32_ps(b))); }
#else
using Row = __m128i;
#define FAST_JPEG_OP(name) _mm_##name
constexpr int kLanes = 1;
static Row load(const void* p) { return _mm_loadu_si128((const __m128i*)p); }
static Row both(const void* p) { return load(p); }
static Row eights(const uint8_t* a, const uint8_t*) { return _mm_loadl_epi64((const __m128i*)a); }
static Row none() { return _mm_setzero_si128(); }
static Row whole(Row a, Row b) { return _mm_cvttps_epi32(_mm_div_ps(_mm_cvtepi32_ps(a), _mm_cvtepi32_ps(b))); }
#endif

static Row pair(int a, int b) { return FAST_JPEG_OP(set1_epi32)(int(uint32_t(uint16_t(a)) | uint32_t(uint16_t(b)) << 16)); }

// rgb_ycc_convert of jccolext.c, for pixels of four bytes with red first.
static void convert(j_compress_ptr cinfo, JSAMPARRAY in, JSAMPIMAGE out, JDIMENSION row, int rows) {
    constexpr JDIMENSION kOnce = kLanes * 8;
    const JDIMENSION width = cinfo->image_width;
    const Row low = FAST_JPEG_OP(set1_epi32)(255), y_rg = pair(19595, 22086), y_gb = pair(16384, 7471), b_rg = pair(-11059, -21709),
              r_gb = pair(-27439, -5329), half = FAST_JPEG_OP(set1_epi32)(32768), middle = FAST_JPEG_OP(set1_epi32)((128 << 16) + 32767);
    for (; rows-- > 0; row++) {
        const uint8_t* p = *in++;
        uint8_t* to[] = {out[0][row], out[1][row], out[2][row]};
        for (JDIMENSION x = 0; x < width; x += kOnce) {
            uint8_t last[kOnce * 4], tail[16];
            const JDIMENSION n = std::min(kOnce, width - x);
            const uint8_t* from = p + size_t(x) * 4;
            if (n < kOnce) {
                memset(last, 0, sizeof(last));
                memcpy(last, from, n * 4);
                from = last;
            }
            Row parts[3][2];
            for (int i = 0; i < 2; i++) {
                const Row px = load(from + i * sizeof(Row));
                const Row r = px & low, g = FAST_JPEG_OP(srli_epi32)(px, 8) & low, b = FAST_JPEG_OP(srli_epi32)(px, 16) & low;
                const Row rg = r | FAST_JPEG_OP(slli_epi32)(g, 16), gb = g | FAST_JPEG_OP(slli_epi32)(b, 16);
                const auto part = [&](Row by_rg, Row by_gb, Row more) {
                    const Row all = FAST_JPEG_OP(add_epi32)(FAST_JPEG_OP(madd_epi16)(rg, by_rg), FAST_JPEG_OP(madd_epi16)(gb, by_gb));
                    return FAST_JPEG_OP(srli_epi32)(FAST_JPEG_OP(add_epi32)(all, more), 16);
                };
                parts[0][i] = part(y_rg, y_gb, half);
                parts[1][i] = part(b_rg, none(), FAST_JPEG_OP(add_epi32)(FAST_JPEG_OP(slli_epi32)(b, 15), middle));
                parts[2][i] = part(none(), r_gb, FAST_JPEG_OP(add_epi32)(FAST_JPEG_OP(slli_epi32)(r, 15), middle));
            }
            for (int k = 0; k < 3; k++) {
                const Row words = FAST_JPEG_OP(packs_epi32)(parts[k][0], parts[k][1]);
#ifdef FAST_JPEG_WIDE
                const Row in_order = _mm256_permute4x64_epi64(words, 0xD8);
                const __m128i all = _mm_packus_epi16(_mm256_castsi256_si128(in_order), _mm256_extracti128_si256(in_order, 1));
#else
                const __m128i all = _mm_packus_epi16(words, words);
#endif
                if (n == kOnce) {
                    memcpy(to[k] + x, &all, kOnce);
                } else {
                    memcpy(tail, &all, 16);
                    memcpy(to[k] + x, tail, n);
                }
            }
        }
    }
}

static void turn(Row* v) {
    Row a[8], b[8];
    for (int i = 0; i < 4; i++) {
        a[i * 2] = FAST_JPEG_OP(unpacklo_epi16)(v[i], v[i + 4]);
        a[i * 2 + 1] = FAST_JPEG_OP(unpackhi_epi16)(v[i], v[i + 4]);
    }
    for (int i = 0; i < 4; i++) {
        b[i * 2] = FAST_JPEG_OP(unpacklo_epi16)(a[i], a[i + 4]);
        b[i * 2 + 1] = FAST_JPEG_OP(unpackhi_epi16)(a[i], a[i + 4]);
    }
    for (int i = 0; i < 4; i++) {
        v[i * 2] = FAST_JPEG_OP(unpacklo_epi16)(b[i], b[i + 4]);
        v[i * 2 + 1] = FAST_JPEG_OP(unpackhi_epi16)(b[i], b[i + 4]);
    }
}

// a * `ka` + b * `kb`, without the last `shift` bits.
template <int shift> static Row sum(Row a, int ka, Row b, int kb, Row more_low, Row more_high) {
    const Row k = pair(ka, kb), half = FAST_JPEG_OP(set1_epi32)(1 << (shift - 1));
    const Row low = FAST_JPEG_OP(add_epi32)(FAST_JPEG_OP(madd_epi16)(FAST_JPEG_OP(unpacklo_epi16)(a, b), k), more_low);
    const Row high = FAST_JPEG_OP(add_epi32)(FAST_JPEG_OP(madd_epi16)(FAST_JPEG_OP(unpackhi_epi16)(a, b), k), more_high);
    return FAST_JPEG_OP(packs_epi32)(FAST_JPEG_OP(srai_epi32)(FAST_JPEG_OP(add_epi32)(low, half), shift), FAST_JPEG_OP(srai_epi32)(FAST_JPEG_OP(add_epi32)(high, half), shift));
}

// One pass of jpeg_fdct_islow of jfdctint.c, whose constants have 13 bits and whose first pass keeps 2 more.
template <bool first> static void pass(Row* d) {
    constexpr int shift = first ? 11 : 15;
    const auto add = [](Row a, Row b) { return FAST_JPEG_OP(add_epi16)(a, b); };
    const auto sub = [](Row a, Row b) { return FAST_JPEG_OP(sub_epi16)(a, b); };
    const Row t0 = add(d[0], d[7]), t7 = sub(d[0], d[7]), t1 = add(d[1], d[6]), t6 = sub(d[1], d[6]), t2 = add(d[2], d[5]), t5 = sub(d[2], d[5]),
              t3 = add(d[3], d[4]), t4 = sub(d[3], d[4]);
    const Row t10 = add(t0, t3), t13 = sub(t0, t3), t11 = add(t1, t2), t12 = sub(t1, t2);
    if (first) {
        d[0] = FAST_JPEG_OP(slli_epi16)(add(t10, t11), 2);
        d[4] = FAST_JPEG_OP(slli_epi16)(sub(t10, t11), 2);
    } else {
        const Row half = FAST_JPEG_OP(set1_epi16)(2);
        d[0] = FAST_JPEG_OP(srai_epi16)(add(add(t10, t11), half), 2);
        d[4] = FAST_JPEG_OP(srai_epi16)(add(sub(t10, t11), half), 2);
    }
    d[2] = sum<shift>(t13, 4433 + 6270, t12, 4433, none(), none());
    d[6] = sum<shift>(t13, 4433, t12, 4433 - 15137, none(), none());
    const Row z3 = add(t4, t6), z4 = add(t5, t7), k3 = pair(9633 - 16069, 9633), k4 = pair(9633, 9633 - 3196);
    const Row low = FAST_JPEG_OP(unpacklo_epi16)(z3, z4), high = FAST_JPEG_OP(unpackhi_epi16)(z3, z4);
    const Row z3l = FAST_JPEG_OP(madd_epi16)(low, k3), z3h = FAST_JPEG_OP(madd_epi16)(high, k3), z4l = FAST_JPEG_OP(madd_epi16)(low, k4), z4h = FAST_JPEG_OP(madd_epi16)(high, k4);
    d[7] = sum<shift>(t4, 2446 - 7373, t7, -7373, z3l, z3h);
    d[5] = sum<shift>(t5, 16819 - 20995, t6, -20995, z4l, z4h);
    d[3] = sum<shift>(t6, 25172 - 20995, t5, -20995, z3l, z3h);
    d[1] = sum<shift>(t7, 12299 - 7373, t4, -7373, z4l, z4h);
}

// forward_DCT of jcdctmgr.c.
static void transform(j_compress_ptr cinfo, jpeg_component_info* part, JSAMPARRAY rows, JBLOCKROW blocks, JDIMENSION row, JDIMENSION column, JDIMENSION count) {
    const JQUANT_TBL* table = cinfo->quant_tbl_ptrs[part->quant_tbl_no];
    const Row middle = FAST_JPEG_OP(set1_epi16)(128);
    for (JDIMENSION k = 0; k < count; k += kLanes, column += kLanes * 8) {
        // An odd last block goes through twice.
        const JDIMENSION other = k + kLanes > count ? 0 : 8;
        Row d[8];
        for (int y = 0; y < 8; y++) {
            const uint8_t* from = rows[row + y] + column;
            d[y] = FAST_JPEG_OP(sub_epi16)(FAST_JPEG_OP(unpacklo_epi8)(eights(from, from + other), none()), middle);
        }
        turn(d);
        pass<true>(d);
        turn(d);
        pass<false>(d);
        for (int y = 0; y < 8; y++) {
            // Rounds the size to the nearest number of steps, up from the middle. A float holds such quotients well enough.
            const Row step = FAST_JPEG_OP(slli_epi16)(both(table->quantval + y * 8), 3), sign = FAST_JPEG_OP(srai_epi16)(d[y], 15);
            const Row size = FAST_JPEG_OP(add_epi16)(FAST_JPEG_OP(sub_epi16)(d[y] ^ sign, sign), FAST_JPEG_OP(srli_epi16)(step, 1));
            const Row steps = FAST_JPEG_OP(packs_epi32)(whole(FAST_JPEG_OP(unpacklo_epi16)(size, none()), FAST_JPEG_OP(unpacklo_epi16)(step, none())),
                                                       whole(FAST_JPEG_OP(unpackhi_epi16)(size, none()), FAST_JPEG_OP(unpackhi_epi16)(step, none())));
            const Row done = FAST_JPEG_OP(sub_epi16)(steps ^ sign, sign);
#ifdef FAST_JPEG_WIDE
            _mm_storeu_si128((__m128i*)(blocks[k] + y * 8), _mm256_castsi256_si128(done));
            if (other != 0) _mm_storeu_si128((__m128i*)(blocks[k + 1] + y * 8), _mm256_extracti128_si256(done, 1));
#else
            _mm_storeu_si128((__m128i*)(blocks[k] + y * 8), done);
#endif
        }
    }
}
#undef FAST_JPEG_OP
#endif

static uint32_t length(int v) { return v == 0 ? 0 : 32 - __builtin_clz(uint32_t(v < 0 ? -v : v)); }

// Calls `one(table, symbol, number)` for all that a block puts into the file.
template <typename One> static inline void symbols(const JCOEF* block, int last, One one) {
    const int step = block[0] - last;
    one(0, length(step), step);
    uint32_t at = 0;
    for (uint64_t left = filled(block) & ~uint64_t(1); left != 0; left &= left - 1) {
        const uint32_t k = __builtin_ctzll(left);
        uint32_t zeros = k - at - 1;
        for (; zeros > 15; zeros -= 16) one(1, 0xF0, 0);
        const int v = block[k];
        one(1, zeros << 4 | length(v), v);
        at = k;
    }
    if (at != 63) one(1, 0, 0);
}

static boolean count_blocks(j_compress_ptr cinfo, JBLOCKROW* blocks) {
    Coder& c = *(Coder*)cinfo->entropy;
    for (int i = 0; i < cinfo->blocks_in_MCU; i++) {
        const int part = cinfo->MCU_membership[i];
        const jpeg_component_info* info = cinfo->cur_comp_info[part];
        JCOEF* block = blocks[i][0];
        // Only `write_blocks` reads it after this.
        JCOEF as_is[64];
        memcpy(as_is, block, sizeof(as_is));
        for (int k = 0; k < 64; k++) block[k] = as_is[kOrder[k]];
        long* counts[] = {c.counts[0][info->dc_tbl_no], c.counts[1][info->ac_tbl_no]};
        symbols(block, c.last[part], [&](int table, uint32_t symbol, int) { counts[table][symbol]++; });
        c.last[part] = block[0];
    }
    return TRUE;
}

static boolean write_blocks(j_compress_ptr cinfo, JBLOCKROW* blocks) {
    Coder& c = *(Coder*)cinfo->entropy;
    if (c.count + cinfo->blocks_in_MCU * kBlock > sizeof(c.raw)) hand_on(cinfo, c);
    uint64_t rest = c.rest;
    uint32_t used = c.used;
    uint8_t* to = c.raw + c.count;
    for (int i = 0; i < cinfo->blocks_in_MCU; i++) {
        const int part = cinfo->MCU_membership[i];
        const jpeg_component_info* info = cinfo->cur_comp_info[part];
        const JCOEF* block = blocks[i][0];
        const Coder::Code* codes[] = {c.codes[0][info->dc_tbl_no], c.codes[1][info->ac_tbl_no]};
        symbols(block, c.last[part], [&](int table, uint32_t symbol, int v) {
            const Coder::Code code = codes[table][symbol];
            const uint32_t number = uint32_t(v + (v >> 31)) & ((1u << (symbol & 15)) - 1);
            used += code.size;
            rest |= uint64_t(code.bits | number) << (64 - used);
            const uint64_t out = __builtin_bswap64(rest);
            memcpy(to, &out, 8);
            to += used >> 3;
            rest <<= used & ~7u;
            used &= 7;
        });
        c.last[part] = block[0];
    }
    c.rest = rest;
    c.used = used;
    c.count = to - c.raw;
    return TRUE;
}

static void take(j_compress_ptr cinfo) {
#if defined(__SSE2__)
    if ((cinfo->in_color_space == JCS_EXT_RGBA || cinfo->in_color_space == JCS_EXT_RGBX) && cinfo->jpeg_color_space == JCS_YCbCr) {
        cinfo->cconvert->color_convert = convert;
    }
    if (cinfo->dct_method == JDCT_ISLOW) cinfo->fdct->forward_DCT = transform;
#endif
}
