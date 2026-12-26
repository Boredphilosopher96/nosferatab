// Handwritten arm64 for the loops that a profile shows. C calling convention, and only registers that a
// call may change. Each has a Blood version that the tests compare it with. The benchmarks beside them
// say what each one gains.
//
// Every Apple M chip has what is used here beyond plain NEON: dot products and crc32.

#if defined(__aarch64__)
#if defined(__APPLE__)
#define NAME(x) _##x
.subsections_via_symbols
#else
#define NAME(x) x
.arch armv8.2-a+dotprod+crc
#endif

.macro BEGIN name
.globl NAME(\name)
.p2align 5
NAME(\name):
.endm

.text

// uint32_t nt_asm_adler32(const uint8_t *p, size_t n, uint32_t sum)
//
// For 64 bytes d0..d63: b += 64 a + (64 d0 + 63 d1 + ... + 1 d63), and a += d0 + ... + d63. The
// first part of b is summed up as the running a of each block, and multiplied once in the end.
BEGIN nt_asm_adler32
    and     w3, w2, #0xffff         // a
    lsr     w4, w2, #16             // b
    mov     w5, #65521
    movi    v31.16b, #1
    movi    v30.16b, #48
    movi    v29.16b, #32
    movi    v28.16b, #16
    adr     x6, Lfalling
    ld1     {v27.16b}, [x6]         // 16 .. 1
    add     v26.16b, v27.16b, v28.16b // 32 .. 17
    add     v25.16b, v27.16b, v29.16b
    add     v24.16b, v27.16b, v30.16b // 64 .. 49
1:  cmp     x1, #64
    b.lo    5f
    // The sums can't overflow within 5504 bytes.
    mov     x7, #5504
    cmp     x1, x7
    csel    x7, x1, x7, lo
    and     x7, x7, #~63
    sub     x1, x1, x7
    lsr     x8, x7, #6              // blocks
    madd    w4, w3, w7, w4          // b += a * bytes
    movi    v0.4s, #0               // a of the blocks, in two parts
    movi    v1.4s, #0
    movi    v2.4s, #0               // the weighted sums
    movi    v3.4s, #0
    movi    v4.4s, #0
    movi    v5.4s, #0
    movi    v6.4s, #0               // a before each block, summed
2:  ldp     q16, q17, [x0], #32
    ldp     q18, q19, [x0], #32
    add     v7.4s, v0.4s, v1.4s
    udot    v2.4s, v16.16b, v24.16b
    udot    v3.4s, v17.16b, v25.16b
    udot    v4.4s, v18.16b, v26.16b
    udot    v5.4s, v19.16b, v27.16b
    add     v6.4s, v6.4s, v7.4s
    udot    v0.4s, v16.16b, v31.16b
    udot    v1.4s, v17.16b, v31.16b
    udot    v0.4s, v18.16b, v31.16b
    udot    v1.4s, v19.16b, v31.16b
    subs    x8, x8, #1
    b.ne    2b
    add     v0.4s, v0.4s, v1.4s
    add     v2.4s, v2.4s, v3.4s
    add     v4.4s, v4.4s, v5.4s
    shl     v6.4s, v6.4s, #6
    add     v2.4s, v2.4s, v4.4s
    add     v2.4s, v2.4s, v6.4s
    addv    s0, v0.4s
    addv    s2, v2.4s
    fmov    w9, s0
    fmov    w10, s2
    add     w3, w3, w9
    add     w4, w4, w10
    udiv    w9, w3, w5
    msub    w3, w9, w5, w3
    udiv    w9, w4, w5
    msub    w4, w9, w5, w4
    b       1b
5:  cbz     x1, 7f
6:  ldrb    w9, [x0], #1
    add     w3, w3, w9
    add     w4, w4, w3
    subs    x1, x1, #1
    b.ne    6b
    udiv    w9, w3, w5
    msub    w3, w9, w5, w3
    udiv    w9, w4, w5
    msub    w4, w9, w5, w4
7:  orr     w0, w3, w4, lsl #16
    ret
.p2align 4
Lfalling:
    .byte 16, 15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1

// size_t nt_asm_same(const uint8_t *a, size_t n, const uint8_t *b, size_t): how many bytes are the same
// from the start.
BEGIN nt_asm_same
    mov     x4, x1
    mov     x1, x2
    mov     x2, x4
    mov     x3, #0
1:  sub     x4, x2, x3
    cmp     x4, #16
    b.lo    3f
    ldr     q0, [x0, x3]
    ldr     q1, [x1, x3]
    cmeq    v0.16b, v0.16b, v1.16b
    shrn    v0.8b, v0.8h, #4        // 4 bits for each byte
    fmov    x5, d0
    cmn     x5, #1
    b.ne    2f
    add     x3, x3, #16
    b       1b
2:  mvn     x5, x5
    rbit    x5, x5
    clz     x5, x5
    add     x0, x3, x5, lsr #2
    ret
3:  cbz     x4, 5f
4:  ldrb    w5, [x0, x3]
    ldrb    w6, [x1, x3]
    cmp     w5, w6
    b.ne    5f
    add     x3, x3, #1
    cmp     x3, x2
    b.lo    4b
5:  mov     x0, x3
    ret

// void nt_asm_rgb(const uint8_t *rgba, size_t n, uint8_t *rgb, size_t)
BEGIN nt_asm_rgb
    lsr     x4, x1, #2              // pixels
    mov     x1, x2
    mov     x2, x4
1:  subs    x2, x2, #32
    b.lo    2f
    ld4     {v0.16b, v1.16b, v2.16b, v3.16b}, [x0], #64
    ld4     {v4.16b, v5.16b, v6.16b, v7.16b}, [x0], #64
    st3     {v0.16b, v1.16b, v2.16b}, [x1], #48
    st3     {v4.16b, v5.16b, v6.16b}, [x1], #48
    b       1b
2:  adds    x2, x2, #32
    b.eq    4f
3:  ldrh    w3, [x0]
    ldrb    w4, [x0, #2]
    strh    w3, [x1]
    strb    w4, [x1, #2]
    add     x0, x0, #4
    add     x1, x1, #3
    subs    x2, x2, #1
    b.ne    3b
4:  ret

// void nt_asm_luma(const uint8_t *rgba, size_t n, uint8_t *luma, size_t pixels, uint32_t weights,
//                  uint32_t black)
//
// (r * weight 0 + g * weight 1 + b * weight 2 + black) >> 8, with the weights in the bytes of a word.
BEGIN nt_asm_luma
    dup     v30.4s, w4
    dup     v31.4s, w5
    mov     x1, x2
    mov     x2, x3
1:  subs    x2, x2, #16
    b.lo    2f
    ldp     q0, q1, [x0], #32
    ldp     q2, q3, [x0], #32
    mov     v4.16b, v31.16b
    mov     v5.16b, v31.16b
    mov     v6.16b, v31.16b
    mov     v7.16b, v31.16b
    udot    v4.4s, v0.16b, v30.16b
    udot    v5.4s, v1.16b, v30.16b
    udot    v6.4s, v2.16b, v30.16b
    udot    v7.4s, v3.16b, v30.16b
    uzp1    v4.8h, v4.8h, v5.8h     // sums fit 16 bits
    uzp1    v6.8h, v6.8h, v7.8h
    uzp2    v4.16b, v4.16b, v6.16b  // the high byte of each
    str     q4, [x1], #16
    b       1b
2:  adds    x2, x2, #16
    b.eq    4f
3:  ldr     s0, [x0], #4
    mov     v4.16b, v31.16b
    udot    v4.2s, v0.8b, v30.8b
    fmov    w5, s4
    lsr     w5, w5, #8
    strb    w5, [x1], #1
    subs    x2, x2, #1
    b.ne    3b
4:  ret

// uint32_t nt_asm_crc32(const uint8_t *p, size_t n, uint32_t crc): the CRC of PNG and zlib. Start
// with 0.
BEGIN nt_asm_crc32
    mvn     w2, w2
1:  subs    x1, x1, #32
    b.lo    2f
    ldp     x3, x4, [x0], #16
    ldp     x5, x6, [x0], #16
    crc32x  w2, w2, x3
    crc32x  w2, w2, x4
    crc32x  w2, w2, x5
    crc32x  w2, w2, x6
    b       1b
2:  adds    x1, x1, #32
    b.eq    4f
3:  ldrb    w3, [x0], #1
    crc32b  w2, w2, w3
    subs    x1, x1, #1
    b.ne    3b
4:  mvn     w0, w2
    ret
#endif
