// See nt_asm.S, or nt_asm_plain.c on processors other than arm64.
#pragma once
#include <stddef.h>
#include <stdint.h>

uint32_t nt_asm_adler32(const uint8_t *p, size_t n, uint32_t sum);
uint32_t nt_asm_crc32(const uint8_t *p, size_t n, uint32_t crc);
size_t nt_asm_same(const uint8_t *a, size_t n, const uint8_t *b, size_t same_n);
void nt_asm_rgb(const uint8_t *rgba, size_t n, uint8_t *rgb, size_t rgb_n);
void nt_asm_luma(const uint8_t *rgba, size_t n, uint8_t *luma, size_t pixels, uint32_t weights, uint32_t black);
