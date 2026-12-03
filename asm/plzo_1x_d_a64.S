/* plzo - LZO1X safe decoder, AArch64 assembly (Linux and macOS).
 * Same observable behaviour as c/plzo_1x_d.inc (VARIANT 'X', no dictionary)
 * and asm/plzo_1x_d_x64.S: same return code, same bytes, same output length
 * on any input, damaged and truncated streams included.
 * int plzo_1x_decode_a64(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen)
 * SPDX-License-Identifier: MIT
 *
 * Registers (a leaf: only x0-x17 and v0, all caller-saved; x18 untouched):
 *   x4 ip   x5 ie   x6 op   x7 oe   x8 dst   x3 dlen pointer   w9 state
 *   x10 length / instruction   x11 offset   x12 trailing literals
 */
#if defined(__APPLE__)
#  define SYM(x) _##x
#else
#  define SYM(x) x
#endif

/* copy x10 literal bytes x4 -> x6 (bounds already checked); clobbers
   x13-x17 and v0. 16 bytes at a time when both sides have 16 spare bytes. */
.macro LITCOPY
        add     x13, x10, #16
        sub     x14, x7, x6
        cmp     x14, x13
        b.lo    1f
        sub     x14, x5, x4
        cmp     x14, x13
        b.lo    1f
        add     x15, x6, x10
        add     x16, x4, x10
2:      ldr     q0, [x4], #16
        str     q0, [x6], #16
        cmp     x6, x15
        b.lo    2b
        mov     x6, x15
        mov     x4, x16
        b       3f
1:      mov     x17, x10
        cbz     x17, 3f
4:      ldrb    w14, [x4], #1
        strb    w14, [x6], #1
        subs    x17, x17, #1
        b.ne    4b
3:
.endm

/* an extended length: x10 = base + 255 * (zero bytes) + the first non-zero */
.macro EXTLEN base
        mov     x14, #0
5:      cmp     x4, x5
        b.hs    .Lein
        ldrb    w10, [x4], #1
        cbnz    w10, 6f
        add     x14, x14, #255
        b       5b
6:      add     x10, x10, x14
        add     x10, x10, #\base
.endm

        .text
        .globl  SYM(plzo_1x_decode_a64)
#if !defined(__APPLE__)
        .type   SYM(plzo_1x_decode_a64), %function
#endif
        .p2align 4
SYM(plzo_1x_decode_a64):
        add     x5, x0, x1              /* ie */
        mov     x4, x0                  /* ip */
        mov     x8, x2                  /* dst */
        mov     x6, x2                  /* op */
        ldr     x7, [x3]
        add     x7, x7, x2              /* oe */
        mov     w9, #0                  /* state */

        cmp     x4, x5
        b.hs    .Lein
        ldrb    w10, [x4]
        cmp     w10, #17
        b.ls    .Lloop
        add     x4, x4, #1
        sub     x10, x10, #17
        sub     x13, x7, x6
        cmp     x13, x10
        b.lo    .Leout
        sub     x13, x5, x4
        add     x14, x10, #3
        cmp     x13, x14
        b.lo    .Lein
        mov     w9, #4
        cmp     x10, #4
        csel    w9, w10, w9, lo
        LITCOPY

.Lloop:
        sub     x13, x5, x4
        cbnz    w9, .Lneed1
        cmp     x13, #3
        b.lo    .Lein
        b       .Lhave
.Lneed1:
        cbz     x13, .Lein
.Lhave:
        ldrb    w10, [x4], #1
        cmp     w10, #16
        b.hs    .Lge16
        cbnz    w9, .Lm1
        /* literal run */
        cbnz    w10, .Llr
        EXTLEN  15
.Llr:   add     x10, x10, #3
        sub     x13, x7, x6
        cmp     x13, x10
        b.lo    .Leout
        sub     x13, x5, x4
        add     x14, x10, #3
        cmp     x13, x14
        b.lo    .Lein
        LITCOPY
        mov     w9, #4
        b       .Lloop

.Lm1:   /* short match after literals */
        cmp     x4, x5
        b.hs    .Lein
        ldrb    w11, [x4], #1
        lsl     w11, w11, #2
        add     w11, w11, w10, lsr #2
        and     w12, w10, #3
        cmp     w9, #4
        b.ne    .Lm1s
        mov     x10, #3
        add     x11, x11, #2049
        b       .Lcopy
.Lm1s:  mov     x10, #2
        add     x11, x11, #1
        b       .Lcopy

.Lge16: cmp     w10, #64
        b.lo    .Lm34
        /* M2 */
        cmp     x4, x5
        b.hs    .Lein
        ldrb    w11, [x4], #1
        lsl     w11, w11, #3
        ubfx    w14, w10, #2, #3
        add     w11, w11, w14
        add     w11, w11, #1
        and     w12, w10, #3
        lsr     w10, w10, #5
        add     x10, x10, #1
        b       .Lcopy

.Lm34:  cmp     w10, #32
        b.lo    .Lm4
        /* M3 */
        ands    w10, w10, #31
        b.ne    .Lm3l
        EXTLEN  31
.Lm3l:  add     x10, x10, #2
        sub     x13, x5, x4
        cmp     x13, #2
        b.lo    .Lein
        ldrh    w11, [x4], #2
        and     w12, w11, #3
        lsr     w11, w11, #2
        add     x11, x11, #1
        b       .Lcopy

.Lm4:   /* M4 or end of stream */
        and     w15, w10, #8
        lsl     w15, w15, #11           /* hi */
        ands    w10, w10, #7
        b.ne    .Lm4l
        EXTLEN  7
.Lm4l:  add     x10, x10, #2
        sub     x13, x5, x4
        cmp     x13, #2
        b.lo    .Lein
        ldrh    w11, [x4], #2
        and     w12, w11, #3
        lsr     w11, w11, #2
        adds    x11, x11, x15
        b.eq    .Leos
        add     x11, x11, #16384

.Lcopy: /* x10 = len, x11 = off, x12 = trailing literals */
        cbz     x11, .Llb
        sub     x13, x6, x8
        cmp     x11, x13
        b.hi    .Llb
        sub     x13, x7, x6
        cmp     x13, x10
        b.lo    .Leout
        sub     x14, x6, x11            /* match source */
        cmp     x11, #8
        b.lo    .Lovl
        add     x15, x10, #16
        cmp     x13, x15
        b.lo    .Lovl
        add     x15, x6, x10            /* end of match */
        cmp     x11, #16
        b.lo    .Lm8
.Lm16:  ldr     q0, [x14], #16
        str     q0, [x6], #16
        cmp     x6, x15
        b.lo    .Lm16
        mov     x6, x15
        b       .Ltail
.Lm8:   ldr     x16, [x14], #8
        str     x16, [x6], #8
        cmp     x6, x15
        b.lo    .Lm8
        mov     x6, x15
        b       .Ltail
.Lovl:  ldrb    w16, [x14], #1
        strb    w16, [x6], #1
        subs    x10, x10, #1
        b.ne    .Lovl
.Ltail: mov     w9, w12
        cbz     w12, .Lloop
        sub     x13, x7, x6
        cmp     x13, x12
        b.lo    .Leout
        sub     x13, x5, x4
        add     x14, x12, #3
        cmp     x13, x14
        b.lo    .Lein
        mov     x10, x12
        LITCOPY
        b       .Lloop

.Leos:  mov     w0, #0
        cmp     x4, x5
        b.eq    .Ldone
        mov     w0, #-8
        b.lo    .Ldone
        mov     w0, #-4
        b       .Ldone
.Lein:  mov     w0, #-4
        b       .Ldone
.Leout: mov     w0, #-5
        b       .Ldone
.Llb:   mov     w0, #-6
.Ldone: sub     x13, x6, x8
        str     x13, [x3]
        ret
#if !defined(__APPLE__)
        .size   SYM(plzo_1x_decode_a64), .-SYM(plzo_1x_decode_a64)
        .section .note.GNU-stack,"",%progbits
#endif
