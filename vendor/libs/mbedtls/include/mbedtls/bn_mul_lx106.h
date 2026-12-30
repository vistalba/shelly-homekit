/*
 * Multiplication for big numbers on ESP8266: *d++ += *s++ * b + c.
 *
 * The CPU has no instruction for the upper half of a 32x32 bit product. This does
 * the same as the generic code of the library but is about 12% faster, that
 * matters for HomeKit pairing.
 *
 * Based on the version of the library by Cesanta, where this was in bn_mul.h.
 * See tests/crypto.
 */

#pragma once

#define MULADDC_BNLIT(a) #a
#define MULADDC_BNSS(a) MULADDC_BNLIT(a)

/* clang-format off */
#define MULADDC_X1_INIT                      \
    asm volatile (                           \
      "    mov      a4,   %[b]       \n"     \
      "    extui    a5,   %[b],  16, 16 \n"  /* a5 = b1, a4 = b0 */

#define MULADDC_X1_CORE1(n)                  \
      "    l32i     a6,   %[s],  0      \n"  /* a6 = *s++ */ \
      "    addi     %[s], %[s],  4      \n"  \
      "    srli     a7,   a6,   16      \n"  /* a7 = s1 */  \
      "    mul16u   a8,   a6,   a5      \n"  /* a8: rx = s0 * b1 */  \
      "    mul16u   a9,   a6,   a4      \n"  /* a9: r0 = s0 * b0 */  \
      "    mul16u   a10,  a7,   a4      \n"  /* a10: ry = s1 * b0 */  \
      "    mul16u   a11,  a7,   a5      \n"  /* a11: r1 = s1 * b1 */  \
      "    extui    a6,   a8,   16, 16  \n"  /* a6 = rx >> biH */  \
      "    add      a11, a11,   a6      \n"  /* r1 += rx >> biH */  \
      "    extui    a6,  a10,   16, 16  \n"  /* a6 = ry >> biH */  \
      "    add      a11, a11,   a6      \n"  /* r1 += ry >> biH */  \
      "    slli     a8,   a8,   16      \n"  /* rx <<= biH */  \
      "    slli     a10, a10,   16      \n"  /* ry <<= biH */  \
      "    add      a9,   a9,   a8      \n"  /* r0 += rx */  \
      "    bgeu     a9,   a8,   l1_%=_" MULADDC_BNSS(n) "\n" /* if (r0 < rx) r1++ */  \
      "    addi     a11, a11,   1       \n"  \
      "l1_%=_" MULADDC_BNSS(n) ": \n"        \
      "    add      a9,   a9,   a10     \n"  /* r0 += ry */  \
      "    bgeu     a9,  a10,   l2_%=_" MULADDC_BNSS(n) "\n" /* if (r0 < ry) r1++ */  \
      "    addi     a11, a11,   1       \n"  \
      "l2_%=_" MULADDC_BNSS(n) ": \n"        \
      "    add      a9,  a9,    %[c]    \n"  /* r0 += c */  \
      "    bgeu     a9,  %[c],  l3_%=_" MULADDC_BNSS(n) "\n" /* if (r0 < c) r1++ */  \
      "    addi     a11, a11,   1       \n"  \
      "l3_%=_" MULADDC_BNSS(n) ": \n"        \
      "    l32i     a6,  %[d],  0       \n"  /* r0 += *d */  \
      "    add      a9,  a9,    a6      \n"  \
      "    bgeu     a9,  a6,    l4_%=_" MULADDC_BNSS(n) "\n" /* if (r0 < *d) r1++ */ \
      "    addi     a11, a11,   1       \n"  \
      "l4_%=_" MULADDC_BNSS(n) ": \n"        \
      "    mov      %[c], a11           \n"  \
      "    s32i     a9,  %[d], 0        \n"  /* *d = r0 */  \
      "    addi     %[d], %[d], 4       \n"  /* d++ */

#define MULADDC_X1_CORE MULADDC_X1_CORE1(__COUNTER__)

#define MULADDC_X1_STOP                      \
      : [c] "+a" (c), [d] "+a" (d), [s] "+a" (s) \
      : [b] "a" (b)                          \
      : "a4", "a5", "a6", "a7", "a8", "a9", "a10", "a11", "memory" \
    );
/* clang-format on */
