; SPDX-License-Identifier: GPL-2.0-or-later
; IRQTEST - how long does the CPU of an MSX turbo R take to accept an
; interrupt, in IM 0, IM 1 and IM 2? Z80, R800 ROM and R800 DRAM modes.
;
; Method. A loop in RAM (C000h) runs a fixed number of iterations and is
; timed with the S1990 timer (E6h/E7h, 3.911 us per count), 32 times:
;   run A    interrupts disabled
;   run CALL the loop does CALL 0038h once per iteration (0038h, in RAM,
;            is: INC DE / RET) in the place of three NOPs
;   run IM n interrupts enabled in IM n; the vertical interrupt of the VDP
;            arrives at 0038h (IM 0: the bus gives FFh = RST 38h; IM 2:
;            vector at C2FFh), the same INC DE / RET. If the bus does not
;            give FFh in IM 2, the row is marked "BUS?" and IM 0 is skipped
; The loop itself reads the VDP status (to clear the interrupt) and does
; EI, in every run, so the handler does not touch the VDP: the time of the
; VDP access is the same in all the runs and drops out.
; Page 0 is main RAM only during the runs. Every row is printed when it
; is measured. For every run the screen shows N (the number of calls or interrupts,
; counted in DE) and D = time of the run - time of run A, in counts.
;   cost of an interrupt  = D / N of an IM row      (entry + INC DE + RET)
;   cost of a call        = D / N of the CALL row   (CALL + INC DE + RET
;                                                    - 3 NOP)
; 1 count = 14 T-states of the Z80 = 28 cycles of the R800.
; araubi, 2026. MIT license. Build: pasmo irqtest.asm irqtest.rom

CHGMOD  equ 005Fh
CHPUT   equ 00A2h
CHGCPU  equ 0180h
LINL32  equ 0F3AFh
MSXVER  equ 002Dh

SEG     equ 0C000h          ; the timed loop
TABLA   equ 0C200h          ; IM 2 vector table
acum    equ 0C480h          ; 3 bytes
acumA   equ 0C483h          ; 3 bytes
savA8   equ 0C486h
savSS   equ 0C487h
vueltas equ 0C488h          ; 2 bytes
busmal  equ 0C48Ah          ; 1 = an IM 2 vector was not read as FFh
fila    equ 0C48Bh          ; 2 bytes: pointer to the row label
cpu     equ 0C48Dh          ; CPU mode of this block
NSEG    equ 32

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
        call imprime
        jr $
es_tr:
        ld hl,txt_titulo
        call imprime
        ld hl,seg_src
        ld de,SEG
        ld bc,seg_fin-seg_src
        ldir
        ld hl,txt_filas
        ld (fila),hl
        ld a,80h                ; Z80
        ld hl,180
        call mide_cpu
        ld a,81h                ; R800 ROM
        ld hl,1600
        call mide_cpu
        ld a,82h                ; R800 DRAM
        ld hl,1600
        call mide_cpu
        ld a,80h
        call CHGCPU
        ld hl,txt_pie
        call imprime
        ei
        jr $

; ---- all the runs with CPU mode A and HL iterations per timing.
; Every row is printed as soon as it is measured.
mide_cpu:
        ld (vueltas),hl
        ld (cpu),a
        call CHGCPU
        di
        ld hl,(vueltas)
        ld (SEG+1),hl
        xor a
        ld (busmal),a
        ; run A
        xor a
        ld b,a
        call corre
        ld hl,(acum)
        ld (acumA),hl
        ld a,(acum+2)
        ld (acumA+2),a
        ; run CALL
        xor a
        ld b,1
        call corre
        call muestra
        call nl
        ; IM 1, IM 2, IM 0
        ld a,0FBh
        ld bc,0001h
        call corre
        call muestra
        call nl
        ld a,0FBh
        ld bc,0002h
        call corre
        call muestra
        ld a,(busmal)
        or a
        jr z,mc1
        ; the bus does not give FFh: IM 0 would run an unknown opcode
        ld hl,txt_bus
        call imprime
        call nl
        ld hl,(fila)
        call imprime
        inc hl
        ld (fila),hl
        ld hl,txt_salta
        call imprime
        jp nl
mc1:    call nl
        ; IM 0 only in Z80 mode: on a real FS-A1ST the R800 hangs here
        ; (IRQTEST 2), although the bus gives FFh
        ld a,(cpu)
        cp 80h
        jr z,mc2
        ld hl,(fila)
        call imprime
        inc hl
        ld (fila),hl
        ld hl,txt_no
        call imprime
        jp nl
mc2:    ld a,0FBh
        ld bc,0000h
        call corre
        call muestra
        jp nl

; page 0 = main RAM (slot 3-0), with the handler: INC DE / RET at 0038h.
; At 3838h, where IM 2 arrives if the bus does not give FFh, the same
; plus a mark in (busmal).
ram0:   in a,(0A8h)
        ld (savA8),a
        or 03h
        out (0A8h),a
        ld a,(0FFFFh)
        cpl
        ld (savSS),a
        and 0FCh
        ld (0FFFFh),a
        ld hl,0C913h
        ld (0038h),hl
        ld hl,man2
        ld de,3838h
        ld bc,man2f-man2
        ldir
        ld hl,TABLA
        ld de,TABLA+1
        ld bc,255
        ld (hl),38h
        ldir
        xor a
        ld (TABLA+256),a
        ld a,high TABLA
        ld i,a
        ret
man2:   ld a,1
        ld (busmal),a
        inc de
        ret
man2f:
rom0:   im 1
        ld a,(savSS)
        ld (0FFFFh),a
        ld a,(savA8)
        out (0A8h),a
        ret

; run: A = opcode at the EI place (00h or FBh), B = 1 for the CALL,
; C = interrupt mode. Out: DE = N, (acum) = total time
corre:  ld (SEG+(seg_x1-seg_src)),a
        push bc
        ld hl,0
        ld a,b
        or a
        ld a,0
        jr z,co1
        ld hl,0038h
        ld a,0CDh
co1:    ld (SEG+(seg_x2-seg_src)),a
        ld (SEG+(seg_x2-seg_src)+1),hl
        call ram0
        pop bc
        ld a,c
        im 0
        or a
        jr z,co3
        im 1
        dec a
        jr z,co3
        im 2
co3:    ld hl,0
        ld (acum),hl
        xor a
        ld (acum+2),a
        ld de,0
        ld b,NSEG
co2:    push bc
        call SEG
        ld a,(acum)
        add a,l
        ld (acum),a
        ld a,(acum+1)
        adc a,h
        ld (acum+1),a
        ld a,(acum+2)
        adc a,0
        ld (acum+2),a
        pop bc
        djnz co2
        jp rom0

; print the row label, N (DE) and D = acum - acumA (65535 if too big)
muestra:
        push de
        ld hl,(fila)
        call imprime
        inc hl
        ld (fila),hl
        pop hl
        call dec5
        ld hl,(acum)
        ld de,(acumA)
        or a
        sbc hl,de
        ld a,(acumA+2)
        ld e,a
        ld a,(acum+2)
        sbc a,e
        jr z,mu1
        ld hl,0FFFFh
mu1:    jp dec5

; ---- the timed loop (copied to SEG; relative jumps only)
seg_src:
        ld hl,0                 ; iterations (patched)
        xor a
        out (0E6h),a            ; restart the timer
seg_o:  ld b,0
seg_i:  djnz seg_i
        in a,(99h)              ; clear the VDP interrupt
seg_x1: nop                     ; EI in the IM runs
seg_x2: nop                     ; CALL 0038h in the CALL run
        nop
        nop
        dec hl
        ld a,h
        or l
        jr nz,seg_o
        di
seg_t:  in a,(0E7h)
        ld h,a
        in a,(0E6h)
        ld l,a
        in a,(0E7h)
        cp h
        jr nz,seg_t
        ret
seg_fin:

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
dec5:   ld a,' '
        call CHPUT
        ld de,10000
        call dig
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
txt_titulo:
        db "IRQTEST 3 (ABOUT 90 SECONDS)",13,10
        db "N = EVENTS, D = EXTRA COUNTS",13,10
        db "                N     D",13,10,0
txt_filas:
        db "Z80   CALL ",0
        db "Z80   IM 1 ",0
        db "Z80   IM 2 ",0
        db "Z80   IM 0 ",0
        db "R800R CALL ",0
        db "R800R IM 1 ",0
        db "R800R IM 2 ",0
        db "R800R IM 0 ",0
        db "R800D CALL ",0
        db "R800D IM 1 ",0
        db "R800D IM 2 ",0
        db "R800D IM 0 ",0
txt_bus:
        db " BUS?",0
txt_no:
        db " NOT RUN",0
txt_salta:
        db " SKIPPED",0
txt_pie:
        db "END. TAKE A PHOTO",0

        ds 8000h-$,0FFh
