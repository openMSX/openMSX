; SPDX-License-Identifier: GPL-2.0-or-later
; vramtest5: too fast VRAM reads on an MSX1, and what the first failure
; looks like. The read version of vramtest4.
;
; SCREEN 2, display on, interrupts off. For each loop (see 'plantillas' at
; the end) and two start positions in the frame (0 and 7): write 2048 bytes
; 00,01,02,.. to the VRAM slowly, set the read address to 0 and read 1024
; bytes with INIs a fixed number of T-states apart.
; Each result line shows: loop name + start position, index of the first
; byte that differs (FFFF: none), number of bytes that differ, and the 6
; bytes read from 2 before the first failure. All in hex.
;
; T-states include the extra one of every M1 cycle of an MSX: INI is 18.
;
; Build: pasmo vramtest5.asm vramtest5.rom   (16kB ROM cartridge)
; araubi, 2026. MIT license.

CHGMOD  equ 005Fh
SETWRT  equ 0053h
SETRD   equ 0050h
FILVRM  equ 0056h
LDIRMV  equ 0059h
CHPUT   equ 00A2h
FORCLR  equ 0F3E9h
LINL32  equ 0F3AFh

CODE    equ 0C000h
BUF     equ 0E000h
RESUL   equ 0DA00h          ; 10 x 12 bytes: index(2) count(2) 6 bytes, start
NPRUEBA equ 5
LONG_PLANT equ 52

        org 4000h
        db "AB"
        dw inicio
        ds 12,0

inicio:
        ld sp,0F380h
        ld a,2
        call CHGMOD
        ld ix,RESUL
        ld iy,plantillas
        ld b,NPRUEBA
bp1:    push bc
        call genera
        ld a,0
        call pasada
        ld a,7
        call pasada
        ld de,LONG_PLANT
        add iy,de
        pop bc
        djnz bp1

        ei
        ld a,32
        ld (LINL32),a
        ld a,15
        ld (FORCLR),a
        ld a,1
        call CHGMOD
        ld hl,txt_titulo
        call imprime
        ld ix,RESUL
        ld iy,plantillas
        ld b,NPRUEBA
r1:     push bc
        call linea
        call linea
        ld de,LONG_PLANT
        add iy,de
        pop bc
        djnz r1
        ld hl,txt_pie
        call imprime
fin:    jr fin

linea:  ld a,(iy+0)
        call CHPUT
        ld a,(iy+1)
        call CHPUT
        ld a,(iy+2)
        call CHPUT
        ld a,(ix+10)
        add a,'0'
        call CHPUT
        ld a,' '
        call CHPUT
        ld a,(ix+1)
        call hex2
        ld a,(ix+0)
        call hex2
        ld a,' '
        call CHPUT
        ld a,(ix+3)
        call hex2
        ld a,(ix+2)
        call hex2
        ld a,' '
        call CHPUT
        ld b,6
        push ix
        pop hl
        inc hl
        inc hl
        inc hl
        inc hl
l1:     ld a,(hl)
        push hl
        push bc
        call hex2
        pop bc
        pop hl
        inc hl
        djnz l1
        ld a,13
        call CHPUT
        ld a,10
        call CHPUT
        ld de,12
        add ix,de
        ret

hex2:   push af
        rrca
        rrca
        rrca
        rrca
        call hex1
        pop af
hex1:   and 15
        add a,'0'
        cp '9'+1
        jr c,hx1
        add a,7
hx1:    jp CHPUT

; one pass, start position A
pasada: ld (ix+10),a
        ld (fase),a
        ld hl,0
        call SETWRT
        ld bc,2048
        xor a
ll1:    out (98h),a
        ex (sp),hl
        ex (sp),hl
        inc a
        dec bc
        ld e,a
        ld a,b
        or c
        ld a,e
        jr nz,ll1
        ei
        halt
        di
        ld a,(fase)
        ld b,a
        ld de,950
        or a
        jr z,e2
e1:     ld hl,34
        add hl,de
        ex de,hl
        djnz e1
e2:     dec de
        ld a,d
        or e
        jr nz,e2
        ld hl,0
        call SETRD
        di
        ld c,98h
        ld hl,BUF
        call CODE
        di
        ; find the first failure and count them
        ld hl,BUF
        ld bc,0                 ; index
        ld de,0                 ; failures
        ld (ix+0),0FFh
        ld (ix+1),0FFh
bu1:    ld a,(hl)
        cp c
        jr z,bu2
        inc de
        ld a,(ix+1)
        cp 0FFh
        jr nz,bu2
        ld (ix+0),c
        ld (ix+1),b
bu2:    inc hl
        inc bc
        ld a,b
        cp 4
        jr c,bu1
        ld (ix+2),e
        ld (ix+3),d
        ; 6 bytes from the failure - 2
        ld l,(ix+0)
        ld h,(ix+1)
        ld a,h
        cp 0FFh
        jr nz,bu3
        ld hl,2
bu3:    dec hl
        dec hl
        ld a,h
        cp 4
        jr c,bu4
        ld hl,0
bu4:    ld de,BUF
        add hl,de
        push ix
        pop de
        inc de
        inc de
        inc de
        inc de
        ld bc,6
        ldir
        ld de,12
        add ix,de
        ret

genera:
        ld de,CODE
        ld c,(iy+3)
        ld b,(iy+4)             ; BC = repeats
gen1:   push bc
        push iy
        pop hl
        ld bc,5
        add hl,bc
        ld c,(hl)               ; length
        ld b,0
        inc hl
        ldir
        pop bc
        dec bc
        ld a,b
        or c
        jr nz,gen1
        ld a,0C9h
        ld (de),a
        ret

imprime:
        ld a,(hl)
        or a
        ret z
        call CHPUT
        inc hl
        jr imprime

fase    equ 0DF00h

txt_titulo:
        db "VRAM TEST 5: TOO FAST READS",13,10
        db "N+POS FIRST COUNT BYTES -2..+3",13,10
        db "HEX. FFFF = NO FAILURE",13,10,13,10,0
txt_pie:
        db 13,10,"TAKE A PHOTO OF THIS SCREEN",0

; label (3 letters), repeats (dw), length, code bytes (up to 46).
; The code is copied 'repeats' times to RAM and run from there.
plantillas:
        db "18T"
        dw 1024
        db 2, 0EDh,0A2h                  ; INI
        ds 44,0
        db "23T"
        dw 1024
        db 3, 0EDh,0A2h,00h              ; INI / NOP
        ds 43,0
        db "25T"
        dw 1024
        db 3, 0EDh,0A2h,13h              ; INI / INC DE
        ds 43,0
        db "26T"
        dw 1024
        db 4, 0EDh,0A2h,16h,00h          ; INI / LD D,0
        ds 42,0
        db "28T"
        dw 1024
        db 4, 0EDh,0A2h,00h,00h          ; INI / NOP / NOP
        ds 42,0

        ds 8000h-$,0FFh
