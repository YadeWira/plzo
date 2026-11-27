/* plzo - LZO1X safe decoder, x86-64 assembly (System V and Windows x64).
 * Same observable behaviour as c/plzo_1x_d.inc (VARIANT 'X', no dictionary).
 * int plzo_1x_decode_x64(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen)
 * SPDX-License-Identifier: MIT
 */
        .intel_syntax noprefix
#if defined(__APPLE__)
#  define SYM(x) _##x
#else
#  define SYM(x) x
#endif
        .text
        .globl  SYM(plzo_1x_decode_x64)
#if !defined(__APPLE__) && !defined(_WIN32)
        .type   SYM(plzo_1x_decode_x64), @function
#endif
        .p2align 4
SYM(plzo_1x_decode_x64):
        push    rbx
        push    r12
#if defined(_WIN32)
        push    rsi
        push    rdi
        /* Windows: rcx=src rdx=slen r8=dst r9=dlen -> System V order */
        mov     rax, r9
        mov     r10, r8
        mov     rdi, rcx
        mov     rsi, rdx
        mov     rdx, r10
        mov     rcx, rax
#endif
        push    rcx                     /* save dlen pointer */
        lea     r8, [rdi + rsi]         /* ie */
        mov     rsi, rdi                /* ip */
        mov     r10, rdx                /* dst */
        mov     rdi, rdx                /* op */
        mov     r9, [rcx]
        add     r9, rdx                 /* oe */
        xor     ebx, ebx                /* state */

        cmp     rsi, r8
        jae     .Lein
        movzx   eax, byte ptr [rsi]
        cmp     eax, 17
        jbe     .Lloop
        inc     rsi
        sub     eax, 17
        mov     rcx, r9
        sub     rcx, rdi
        cmp     rcx, rax
        jb      .Leout
        mov     rcx, r8
        sub     rcx, rsi
        lea     rdx, [rax + 3]
        cmp     rcx, rdx
        jb      .Lein
        mov     ecx, eax
        rep movsb
        mov     ebx, eax
        cmp     eax, 4
        jb      .Lloop
        mov     ebx, 4

.Lloop:
        mov     rcx, r8
        sub     rcx, rsi
        test    ebx, ebx
        jnz     .Lneed1
        cmp     rcx, 3
        jb      .Lein
        jmp     .Lhave
.Lneed1:
        test    rcx, rcx
        jz      .Lein
.Lhave:
        movzx   eax, byte ptr [rsi]
        inc     rsi
        cmp     eax, 16
        jae     .Lge16
        test    ebx, ebx
        jnz     .Lm1
        /* literal run */
        test    eax, eax
        jnz     .Llr
        xor     edx, edx
.Lext0: cmp     rsi, r8
        jae     .Lein
        movzx   eax, byte ptr [rsi]
        test    eax, eax
        jnz     .Lext0b
        inc     rsi
        add     rdx, 255
        jmp     .Lext0
.Lext0b:
        inc     rsi
        add     rax, rdx
        add     rax, 15
.Llr:   add     rax, 3
        mov     rcx, r9
        sub     rcx, rdi
        cmp     rcx, rax
        jb      .Leout
        mov     rcx, r8
        sub     rcx, rsi
        lea     rdx, [rax + 3]
        cmp     rcx, rdx
        jb      .Lein
        mov     rcx, rax
        call    .Llitcopy
        mov     ebx, 4
        jmp     .Lloop

.Lm1:   /* short match after literals */
        cmp     rsi, r8
        jae     .Lein
        movzx   edx, byte ptr [rsi]
        inc     rsi
        shl     edx, 2
        mov     ecx, eax
        shr     ecx, 2
        add     edx, ecx
        mov     r12d, eax
        and     r12d, 3
        cmp     ebx, 4
        jne     .Lm1s
        mov     ecx, 3
        add     rdx, 2049
        jmp     .Lcopy
.Lm1s:  mov     ecx, 2
        inc     rdx
        jmp     .Lcopy

.Lge16: cmp     eax, 64
        jb      .Lm34
        /* M2 */
        mov     ecx, eax
        shr     ecx, 5
        inc     ecx
        cmp     rsi, r8
        jae     .Lein
        movzx   edx, byte ptr [rsi]
        inc     rsi
        shl     edx, 3
        mov     r12d, eax
        shr     r12d, 2
        and     r12d, 7
        add     edx, r12d
        inc     edx
        mov     r12d, eax
        and     r12d, 3
        jmp     .Lcopy

.Lm34:  cmp     eax, 32
        jb      .Lm4
        /* M3 */
        and     eax, 31
        jnz     .Lm3l
        xor     edx, edx
.Lext3: cmp     rsi, r8
        jae     .Lein
        movzx   eax, byte ptr [rsi]
        test    eax, eax
        jnz     .Lext3b
        inc     rsi
        add     rdx, 255
        jmp     .Lext3
.Lext3b:
        inc     rsi
        add     rax, rdx
        add     rax, 31
.Lm3l:  lea     rcx, [rax + 2]
        mov     rax, r8
        sub     rax, rsi
        cmp     rax, 2
        jb      .Lein
        movzx   edx, word ptr [rsi]
        add     rsi, 2
        mov     r12d, edx
        and     r12d, 3
        shr     edx, 2
        inc     edx
        jmp     .Lcopy

.Lm4:   /* M4 or end of stream */
        mov     r11d, eax
        and     r11d, 8
        shl     r11d, 11                /* hi */
        and     eax, 7
        jnz     .Lm4l
        xor     edx, edx
.Lext4: cmp     rsi, r8
        jae     .Lein
        movzx   eax, byte ptr [rsi]
        test    eax, eax
        jnz     .Lext4b
        inc     rsi
        add     rdx, 255
        jmp     .Lext4
.Lext4b:
        inc     rsi
        add     rax, rdx
        add     rax, 7
.Lm4l:  lea     rcx, [rax + 2]
        mov     rax, r8
        sub     rax, rsi
        cmp     rax, 2
        jb      .Lein
        movzx   edx, word ptr [rsi]
        add     rsi, 2
        mov     r12d, edx
        and     r12d, 3
        shr     edx, 2
        add     rdx, r11
        jz      .Leos
        add     rdx, 16384

.Lcopy: /* rcx = len, rdx = off, r12 = trailing literals */
        test    rdx, rdx
        jz      .Llb
        mov     rax, rdi
        sub     rax, r10
        cmp     rdx, rax
        ja      .Llb
        mov     rax, r9
        sub     rax, rdi
        cmp     rax, rcx
        jb      .Leout
        mov     r11, rdi
        sub     r11, rdx
        cmp     rdx, 8
        jb      .Lovl
        lea     rax, [rcx + 8]
        mov     rdx, r9
        sub     rdx, rdi
        cmp     rdx, rax
        jb      .Lovl
        lea     rdx, [rdi + rcx]        /* end of match */
.Lm8:   mov     rax, [r11]
        mov     [rdi], rax
        add     r11, 8
        add     rdi, 8
        cmp     rdi, rdx
        jb      .Lm8
        mov     rdi, rdx
        jmp     .Ltail
.Lovl:  movzx   eax, byte ptr [r11]
        mov     [rdi], al
        inc     r11
        inc     rdi
        dec     rcx
        jnz     .Lovl
.Ltail: mov     ebx, r12d
        test    r12d, r12d
        jz      .Lloop
        mov     rax, r9
        sub     rax, rdi
        cmp     rax, r12
        jb      .Leout
        mov     rax, r8
        sub     rax, rsi
        lea     rdx, [r12 + 3]
        cmp     rax, rdx
        jb      .Lein
        mov     rcx, r12
        call    .Llitcopy
        jmp     .Lloop

/* copy rcx literal bytes rsi -> rdi (bounds already checked) */
.Llitcopy:
        lea     rax, [rcx + 16]
        mov     rdx, r9
        sub     rdx, rdi
        cmp     rdx, rax
        jb      .Llitslow
        mov     rdx, r8
        sub     rdx, rsi
        cmp     rdx, rax
        jb      .Llitslow
        lea     rdx, [rdi + rcx]
        add     rcx, rsi                /* end of source */
.Ll16:  movdqu  xmm0, [rsi]
        movdqu  [rdi], xmm0
        add     rsi, 16
        add     rdi, 16
        cmp     rdi, rdx
        jb      .Ll16
        mov     rdi, rdx
        mov     rsi, rcx
        ret
.Llitslow:
        rep movsb
        ret

.Leos:  xor     eax, eax
        cmp     rsi, r8
        je      .Ldone
        mov     eax, -8
        jb      .Ldone
        mov     eax, -4
        jmp     .Ldone
.Lein:  mov     eax, -4
        jmp     .Ldone
.Leout: mov     eax, -5
        jmp     .Ldone
.Llb:   mov     eax, -6
.Ldone: pop     rcx
        sub     rdi, r10
        mov     [rcx], rdi
#if defined(_WIN32)
        pop     rdi
        pop     rsi
#endif
        pop     r12
        pop     rbx
        ret
#if !defined(__APPLE__) && !defined(_WIN32)
        .size   SYM(plzo_1x_decode_x64), .-SYM(plzo_1x_decode_x64)
        .section .note.GNU-stack,"",@progbits
#endif
