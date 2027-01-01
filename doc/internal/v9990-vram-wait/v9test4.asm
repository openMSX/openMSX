; SPDX-License-Identifier: GPL-2.0-or-later
; V9TEST4 - V9990 WAIT test 4 (GFX9000), Z80 mode on an MSX turbo R.
; The same measurement as V9TEST2 (4096 accesses to the VRAM port with N
; T-states between them, compared with the same code on port 00h), in
; more display modes: P1, P2, B1 at 2/4/8/16 bpp, B3, B7, B2 and B4 (MCS=1),
; with the sprites / cursor disabled (R#8 bit 6), with the display off,
; and with the accesses only in the vertical border ("vb" rows: 16 bursts
; of 256 accesses, each started when VR in the status port goes high;
; the timer is restarted for every burst, so those rows can be off by
; about 16 counts).
; Result = extra counts of 3.911 us in 4096 accesses.
; araubi, 2026. MIT license. Build: pasmo v9test4.asm v9test4.rom

CHGMOD  equ 005Fh
CHPUT   equ 00A2h
CHGCPU  equ 0180h
LINL32  equ 0F3AFh
MSXVER  equ 002Dh

V9VRAM  equ 60h
V9DATO  equ 63h
V9SEL   equ 64h
V9STAT  equ 65h
V9SYS   equ 67h

CODE    equ 0C000h          ; block of 64 accesses + loop
RESUL   equ 0E400h          ; NMODOS x NCOL x 2 bytes
modo_p  equ 0E600h
ref     equ 0E602h
acum    equ 0E604h
NMODOS  equ 19
NCOL    equ 5

        org 4000h
        db "AB"
        dw inicio
        ds 12,0

inicio:
        ld sp,0F380h
        ld a,32
        ld (LINL32),a
        ld a,1
        call CHGMOD
        ld a,(MSXVER)
        cp 3
        jr nc,es_tr
        ld hl,txt_no_tr
        jp fin_texto
es_tr:
        ld a,15
        out (V9SEL),a
        ld a,2Ah
        out (V9DATO),a
        ld a,4Fh
        out (V9SEL),a
        in a,(V9DATO)
        cp 2Ah
        jr z,hay_v9
        ld hl,txt_no_v9
        jp fin_texto
hay_v9:
        ld hl,txt_espera
        call imprime
        ld a,80h                ; Z80
        call CHGCPU
        di
        ld ix,RESUL
        ld hl,modos
        ld b,NMODOS
bm:     push bc
        push hl
        call mide_modo
        pop hl
        ld de,4
        add hl,de
        pop bc
        djnz bm
        xor a
        out (V9SYS),a
        ld b,6
        ld a,05h
        call v9reg
        ld b,8
        ld a,42h
        call v9reg
        ei

        ld a,1
        call CHGMOD
        ld hl,txt_titulo
        call imprime
        ld hl,txt_filas
        ld ix,RESUL
        ld b,NMODOS
res1:   push bc
        call imprime
        inc hl
        push hl
        ld b,NCOL
res2:   push bc
        ld l,(ix+0)
        ld h,(ix+1)
        inc ix
        inc ix
        call dec5
        pop bc
        djnz res2
        call nl
        pop hl
        pop bc
        djnz res1
        ld hl,txt_pie
fin_texto:
        call imprime
        jr $

; write A to V9990 register B
v9reg:  push af
        ld a,b
        out (V9SEL),a
        pop af
        out (V9DATO),a
        ret

; VRAM write address = 40000h
dir_esc:
        xor a
        out (V9SEL),a
        out (V9DATO),a
        out (V9DATO),a
        ld a,04h
        out (V9DATO),a
        ret
; VRAM read address = 40000h
dir_lec:
        ld a,3
        out (V9SEL),a
        xor a
        out (V9DATO),a
        out (V9DATO),a
        ld a,04h
        out (V9DATO),a
        ret

; set the mode of the entry at (modo_p): MCS, R#6, R#8, vb flag
pon_modo:
        ld hl,(modo_p)
        ld b,8
        ld a,42h                ; display off while the mode changes
        call v9reg
        ld a,(hl)
        out (V9SYS),a
        inc hl
        ld b,6
        ld a,(hl)
        call v9reg
        inc hl
        ld b,7
        xor a
        call v9reg
        ld b,13
        xor a
        call v9reg
        ld b,8
        ld a,(hl)
        jp v9reg

; ---- the NCOL columns in the mode of entry HL
mide_modo:
        ld (modo_p),hl
        call pon_modo
        ld iy,plantillas
        ld b,NCOL
mm1:    push bc
        ; reference: the same template on port 00h
        ld c,00h
        call genera
        call mide
        ld (ref),hl
        ; the real test
        ld a,(iy+1)
        cp 0DBh
        push af
        call nz,dir_esc
        pop af
        call z,dir_lec
        ld c,V9VRAM
        call genera
        call mide
        ld de,(ref)
        or a
        sbc hl,de
        jr nc,mm2
        ld hl,0                 ; faster than the reference: 0
mm2:    ld (ix+0),l
        ld (ix+1),h
        inc ix
        inc ix
        ld de,12
        add iy,de
        pop bc
        djnz mm1
        ret

; measure: run CODE (4096 accesses), HL = timer counts
mide:   ld hl,(modo_p)
        inc hl
        inc hl
        inc hl
        ld a,(hl)
        or a
        jr nz,mide_vb
        ld d,64
        xor a
        out (0E6h),a
        call CODE
        in a,(0E6h)
        ld l,a
        in a,(0E7h)
        ld h,a
        ret
; the same in 16 bursts of 256, each at the start of the vertical border
mide_vb:
        ld hl,0
        ld (acum),hl
        ld b,16
mv1:    push bc
mv2:    in a,(V9STAT)
        and 40h
        jr nz,mv2               ; wait for the display
mv3:    in a,(V9STAT)
        and 40h
        jr z,mv3                ; wait for the vertical border
        ld d,4
        xor a
        out (0E6h),a
        call CODE
        in a,(0E6h)
        ld l,a
        in a,(0E7h)
        ld h,a
        ld de,(acum)
        add hl,de
        ld (acum),hl
        pop bc
        djnz mv1
        ret

; generate in CODE: 64 x template (IY+0 = length, IY+1.. bytes; the
; second byte is the port and is replaced by C), and then
;   dec d / jp nz,CODE / ret
genera: ld de,CODE
        ld a,64
gen1:   push af
        push iy
        pop hl
        ld a,(hl)               ; length
        inc hl
        push bc
        ld c,a
        ld b,0
        push de
        ldir
        pop hl
        inc hl
        pop bc
        ld (hl),c               ; port
        pop af
        dec a
        jr nz,gen1
        ex de,hl
        ld (hl),15h             ; dec d
        inc hl
        ld (hl),0C2h            ; jp nz,CODE
        inc hl
        ld (hl),low CODE
        inc hl
        ld (hl),high CODE
        inc hl
        ld (hl),0C9h            ; ret
        ret

; 12-byte templates: length, bytes (D3/DB nn = OUT/IN (nn),A, 12 T)
; padding: 00 NOP 5 T, 06 00 LD B,0 8 T (with the M1 wait)
plantillas:
        db 2, 0D3h,0, 0,0,0,0,0,0,0,0,0                 ; OUT 12
        db 3, 0D3h,0, 00h, 0,0,0,0,0,0,0,0              ; OUT 17
        db 4, 0D3h,0, 06h,0, 0,0,0,0,0,0,0              ; OUT 20
        db 2, 0DBh,0, 0,0,0,0,0,0,0,0,0                 ; IN 12
        db 4, 0DBh,0, 06h,0, 0,0,0,0,0,0,0              ; IN 20

; MCS (port 67h), R#6, R#8, 1 = only in the vertical border
modos:
        db 0, 05h, 42h, 0       ; P1, display off
        db 0, 05h, 82h, 0       ; P1
        db 0, 05h,0C2h, 0       ; P1, sprites disabled
        db 0, 59h, 82h, 0       ; P2
        db 0, 59h,0C2h, 0       ; P2, sprites disabled
        db 0, 84h, 82h, 0       ; B1 2 bpp
        db 0, 85h, 82h, 0       ; B1 4 bpp
        db 0, 86h, 82h, 0       ; B1 8 bpp
        db 0, 87h, 82h, 0       ; B1 16 bpp
        db 0, 86h,0C2h, 0       ; B1 8 bpp, cursor disabled
        db 0, 99h, 82h, 0       ; B3 4 bpp
        db 0, 9Ah, 82h, 0       ; B3 8 bpp
        db 0, 9Bh, 82h, 0       ; B3 16 bpp
        db 0,0A9h, 82h, 0       ; B7 4 bpp
        db 1, 96h, 82h, 0       ; B2 8 bpp (MCS=1)
        db 1,0A9h, 82h, 0       ; B4 4 bpp (MCS=1)
        db 0, 86h, 42h, 0       ; B1 8 bpp, display off
        db 0, 05h, 82h, 1       ; P1, vertical border only
        db 0, 86h, 82h, 1       ; B1 8 bpp, vertical border only

nl:     ld a,13
        call CHPUT
        ld a,10
        jp CHPUT
imprime:
        ld a,(hl)
        or a
        ret z
        call CHPUT
        inc hl
        jr imprime
; HL in 4 digits after a space (9999 at most)
dec5:   ld de,10000
        or a
        sbc hl,de
        add hl,de
        jr c,dec5a
        ld hl,9999
dec5a:  ld a,' '
        call CHPUT
        ld de,1000
        call dig
        ld de,100
        call dig
        ld de,10
        call dig
        ld a,l
        add a,'0'
        jp CHPUT
dig:    ld a,'0'-1
dig1:   inc a
        or a
        sbc hl,de
        jr nc,dig1
        add hl,de
        jp CHPUT

txt_no_tr:
        db "THIS ROM NEEDS AN MSX TURBO R",0
txt_no_v9:
        db "V9990 NOT FOUND (60h)",0
txt_espera:
        db "V9990 WAIT 4: MEASURING...",0
txt_titulo:
        db "V9990 WAIT 4 (Z80, 4096 ACC.)",13,10
        db "EXTRA COUNTS (1 = 3.9 US)",13,10
        db "       O12  O17  O20  I12  I20",13,10,0
txt_filas:
        db "P1 off",0
        db "P1    ",0
        db "P1 -s ",0
        db "P2    ",0
        db "P2 -s ",0
        db "B1 2b ",0
        db "B1 4b ",0
        db "B1 8b ",0
        db "B1 16b",0
        db "B1 8-s",0
        db "B3 4b ",0
        db "B3 8b ",0
        db "B3 16b",0
        db "B7 4b ",0
        db "B2 8b ",0
        db "B4 4b ",0
        db "B1 off",0
        db "P1 vb ",0
        db "B1 vb ",0
txt_pie:
        db "TAKE A PHOTO OF THIS SCREEN",0

        ds 8000h-$,0FFh
