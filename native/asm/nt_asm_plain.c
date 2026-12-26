// The same routines in plain C, so that everything links and can be tested where there is no arm64.
#include "nt_asm.h"

#if !defined(__aarch64__)
uint32_t nt_asm_adler32(const uint8_t *p, size_t n, uint32_t sum) {
    uint32_t a = sum & 0xffff, b = sum >> 16;
    for (size_t i = 0; i < n; i++) {
        a = (a + p[i]) % 65521;
        b = (b + a) % 65521;
    }
    return b << 16 | a;
}

uint32_t nt_asm_crc32(const uint8_t *p, size_t n, uint32_t crc) {
    crc = ~crc;
    for (size_t i = 0; i < n; i++) {
        crc ^= p[i];
        for (int k = 0; k < 8; k++) crc = crc >> 1 ^ (crc & 1 ? 0xedb88320u : 0);
    }
    return ~crc;
}

size_t nt_asm_same(const uint8_t *a, size_t n, const uint8_t *b, size_t same_n) {
    (void)same_n;
    size_t i = 0;
    while (i < n && a[i] == b[i]) i++;
    return i;
}

void nt_asm_rgb(const uint8_t *rgba, size_t n, uint8_t *rgb, size_t rgb_n) {
    (void)rgb_n;
    for (size_t i = 0; i < n / 4; i++)
        for (int c = 0; c < 3; c++) rgb[i * 3 + c] = rgba[i * 4 + c];
}

void nt_asm_luma(const uint8_t *rgba, size_t n, uint8_t *luma, size_t pixels, uint32_t weights, uint32_t black) {
    (void)n;
    for (size_t i = 0; i < pixels; i++) {
        const uint8_t *p = rgba + i * 4;
        luma[i] = (uint8_t)((p[0] * (weights & 255) + p[1] * (weights >> 8 & 255) + p[2] * (weights >> 16 & 255) + black) >> 8);
    }
}
#endif
