; SPDX-License-Identifier: GPL-2.0-or-later
; PDTEST4 - V9990 overscan (MCS=1): on which display line does a scroll
; write done from the line interrupt take effect?
;
; 16 KB cartridge ROM for any MSX with a V9990 at ports 60h-6Fh.
; Build: pasmo pdtest4.asm PDTEST4.ROM
;
; Mode: R#6 = 96h, MCS = 1 (B2, overscan), R#8 = C2h. The 1024 rows of the
; picture hold 8-row colour bands (rows x8-xF of every 16) and the row
; number in hex every 8 rows. On VR the handler writes R#18 = high and
; R#17 = 0; on the line interrupt it writes R#17 = low (mode 1) or nothing
; (mode 0). Each case of the table below stays 300 frames.
        org 4000h
        db "AB"
        dw INIT
        ds 12
        db "PDTEST 4 V9990 FERPECT 2026-12-05"
HKEYI   equ 0FD9Ah
VHI     equ 0C000h
VLOW    equ 0C001h
VMODE   equ 0C002h
VCNT    equ 0C003h
ROWV    equ 0C005h
TMPR    equ 0C007h

SETR    macro rg,vl
        ld a,rg
        out (64h),a
        ld a,vl
        out (63h),a
        endm

INIT:   di
        ld a,2
        out (67h),a
        ld a,1          ; MCS=1: overscan
        out (67h),a
        SETR 6,96h
        SETR 7,08h
        SETR 8,0C2h
        SETR 9,0
        SETR 10,36h
        SETR 11,0
        SETR 12,0
        SETR 13,0
        SETR 15,0
        SETR 16,0
        SETR 17,0
        SETR 18,0
        SETR 19,0
        SETR 20,0
        SETR 21,0
        SETR 22,0
        ; palette
        SETR 14,0
        ld hl,PAL
        ld b,48
PL:     ld a,(hl)
        out (61h),a
        inc hl
        djnz PL
        ; bands: 1024 rows
        xor a
        out (64h),a
        out (63h),a
        out (63h),a
        out (63h),a
        ld de,0                 ; row
FR:     ld a,e
        and 8
        jr z,FR0
        ld a,e
        rlca
        rlca
        and 3
        ld c,a
        ld a,d
        add a,c
        and 3
        inc a
FR0:    ld b,0
FR1:    out (60h),a
        djnz FR1
FR2:    out (60h),a
        djnz FR2
        inc de
        ld a,d
        cp 4
        jr nz,FR
        ; labels every 8 rows
        ld hl,0
LB:     ld (ROWV),hl
        ld a,h
        call HEXD
        ld (TXT),a
        ld a,l
        rrca
        rrca
        rrca
        rrca
        call HEXD
        ld (TXT+1),a
        ld a,l
        call HEXD
        ld (TXT+2),a
        ld bc,16
        call DRAW3
        ld bc,300
        call DRAW3
        ld hl,(ROWV)
        ld de,8
        add hl,de
        ld a,h
        cp 4
        jr nz,LB
        ; interrupt hook (H.KEYI)
        ld a,0C3h
        ld (HKEYI),a
        ld hl,IRQ
        ld (HKEYI+1),hl
        ld hl,CASES
NEXT:   di
        ld a,(hl)
        cp 0FFh
        jr nz,NX1
        ld hl,CASES
        ld a,(hl)
NX1:    push hl
        ld (TXT),a              ; letter
        inc hl
        ld a,7
        out (64h),a
        ld a,(hl)
        out (63h),a
        inc hl
        ld a,(hl)
        ld (VHI),a
        inc hl
        ld a,(hl)
        ld (VLOW),a
        inc hl
        ld a,(hl)
        ld (VMODE),a
        inc hl
        ld a,10
        out (64h),a
        ld a,(hl)
        out (63h),a
        ld a,' '
        ld (TXT+1),a
        ld (TXT+2),a
        ld hl,24
        ld (ROWV),hl
        ld bc,200
        call DRAW3
        ld hl,512+24
        ld (ROWV),hl
        ld bc,200
        call DRAW3
        ld hl,0
        ld (VCNT),hl
        SETR 9,3
        ei
WT:     ld hl,(VCNT)
        ld de,300
        or a
        sbc hl,de
        jr c,WT
        di
        SETR 9,0
        pop hl
        ld de,6
        add hl,de
        jr NEXT

; letter, R#7, high, low, mode, IL (R#10)
CASES:  db 'A',08h,0,36h,1,36h
        db 'B',08h,2,9Bh,1,36h
        db 'C',08h,0,00h,0,36h
        db 'D',00h,2,9Bh,1,36h
        db 'E',08h,2,9Bh,1,00h
        db 'F',08h,2,9Bh,1,64h
        db 0FFh

IRQ:    in a,(66h)
        out (66h),a
        ld b,a
        and 2
        jr z,IRQ2
        ld a,(VMODE)
        or a
        jr z,IRQ1
        dec a
        jr z,IRQ0
        ld a,18
        out (64h),a
        ld a,(VHI)
        out (63h),a
IRQ0:   ld a,17
        out (64h),a
        ld a,(VLOW)
        out (63h),a
IRQ1:   ld a,15
        out (64h),a
        ld a,5
        out (63h),a
IRQ2:   ld a,b
        and 1
        ret z
        ld a,18
        out (64h),a
        ld a,(VHI)
        out (63h),a
        ld a,17
        out (64h),a
        xor a
        out (63h),a
        ld a,15
        out (64h),a
        xor a
        out (63h),a
        ld hl,(VCNT)
        inc hl
        ld (VCNT),hl
        ret

HEXD:   and 0Fh
        add a,90h
        daa
        adc a,40h
        daa
        ret

; draw TXT (3 characters, double width) at row ROWV, column BC
DRAW3:  ld (XPOS),bc
        ld hl,(ROWV)
        ld (TMPR),hl
        ld e,0
        ld b,8
D3L:    push bc
        xor a
        out (64h),a
        ld a,(XPOS)
        out (63h),a
        ld hl,(TMPR)
        add hl,hl
        ld a,(XPOS+1)
        add a,l
        ld l,a
        out (63h),a
        ld a,h
        out (63h),a
        ld hl,(TMPR)
        inc hl
        ld (TMPR),hl
        ld ix,TXT
        ld b,3
D3C:    push bc
        ld l,(ix+0)
        ld h,0
        add hl,hl
        add hl,hl
        add hl,hl
        ld bc,(0004h)
        add hl,bc
        ld d,0
        add hl,de
        ld c,(hl)
        ld b,8
D3P:    xor a
        rl c
        jr nc,D3A
        ld a,15
D3A:    out (60h),a
        out (60h),a
        djnz D3P
        inc ix
        pop bc
        djnz D3C
        inc e
        pop bc
        djnz D3L
        ret

PAL:    db 0,0,0, 0,0,20, 20,0,0, 0,14,0, 14,0,14
        db 31,31,0, 0,31,31, 31,0,31, 31,16,0
        db 10,10,10, 15,15,15, 20,20,20, 25,25,25, 31,0,0, 0,31,0, 31,31,31
TXT:    equ 0C010h
XPOS:   equ 0C014h
        ds 8000h-$
