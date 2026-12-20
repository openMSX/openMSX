; VRAMMD6B.COM - isolated pairs of VRAM writes on an MSX1 (MSX-DOS).
; araubi, 2026. MIT license.
;
; Each pass: fill with EEh; 96 writes in a row 17 T-states apart (they are
; used to place the pass relative to the VDP slots) and then 224 PAIRS: two
; writes N T-states apart and a pause of 74 T-states until the next pair.
; The bytes written are 00,01,02,.. (608 bytes); they are read back slowly.
; N = 12,14,17,19,20,21,22,23,24,25,26,28,30,34 (rows P12..P34).
; 4 start positions per N (125, 140, 155 and 170 lines after the vertical
; blank: all inside the display) and 3 cycles.
; Pair: OUT (C),D / filler / OUT (98h),A or OUT (C),E /
;       INC A / LD D,A / INC A / LD E,A / ADC HL,HL / ADD HL,HL / LD HL,0
; All the measured code runs from the internal RAM and does not use the
; stack (when MSX-DOS is started from a cartridge with a microcontroller the
; stack is in its RAM, which slows the Z80 down).
; Before the passes there is a calibration: the real duration of each
; instruction, measured against the vertical blank of the VDP itself.
; Everything goes to VRAMMD6B.CSV (hex). A key stops at the end of a cycle.
;   H: header (slots)   T: cycle, JIFFY   C: cycle, routine, ruler1, ruler2
;   D: cycle, row, start position, the 1024 bytes read back
;
; The texts are in Spanish; they are kept so that this source builds the
; exact program that was run on the real machine.
; Build: pasmo VRAMMD6B.ASM VRAMMD6B.COM

BDOS    equ 0005h
CALSLT  equ 001Ch
EXPTBL  equ 0FCC1h
INITXT  equ 006Ch
JIFFY   equ 0FC9Eh

CODE    equ 4000h
BUF     equ 8000h
TABLA   equ 5C00h              ; in page 1, with the code
ENASLT  equ 0024h
RAMAD1  equ 0F342h
OUTB    equ 9000h
NPOS    equ 4
NCICLOS equ 3
LONG_PLANT equ 52
NCAL    equ 16
NMED    equ 14

        org 0100h

inicio:
        ld sp,(0006h)
        ld hl,BUF+1024
        ld b,16
it2:    ld (hl),0FFh
        inc hl
        djnz it2
        ld de,txt_ini
        ld c,9
        call BDOS
        ld de,fcb
        ld c,16h
        call BDOS
        or a
        jp nz,error
        ld hl,OUTB
        ld (outp),hl
        ld hl,txt_cab
        call pon_txt
        ; header: slots and DOS version
        in a,(0A8h)
        call pon_hex2
        call coma
        ld a,(0FFFFh)
        call pon_hex2
        call coma
        ld hl,EXPTBL
        ld b,8
cb1:    ld a,(hl)
        push hl
        push bc
        call pon_hex2
        pop bc
        pop hl
        inc hl
        djnz cb1
        call coma
        ld hl,0F341h
        ld b,4
cb2:    ld a,(hl)
        push hl
        push bc
        call pon_hex2
        pop bc
        pop hl
        inc hl
        djnz cb2
        call coma
        ld c,0Ch
        call BDOS
        call pon_hex4
        call coma
        call busca_ram
        ld a,(otra)
        call pon_hex2
        call crlf
        call vaciar

        xor a
        ld (ciclo),a
bucle_ciclo:
        ; ---- time mark
        ld a,'T'
        call pon_car
        call coma
        ld a,(ciclo)
        call pon_hex2
        call coma
        ld hl,(JIFFY)
        call pon_hex4
        call crlf
        ; ---- calibration
        call a_otra
        call vdp_scr2
        ld hl,txt_frm
        call cab_c
        call cal_frame
        call pon_hex4
        call coma
        call cal_frame
        call pon_hex4
        call crlf
        ld hl,CODE
        ld (cvec+1),hl
        ld iy,plantillas
        ld b,NCAL+NMED
cc1:    push bc
        call genera
        push iy
        pop hl
        call cab_c
        call cal_code
        call pon_hex4
        call coma
        call cal_code
        call pon_hex4
        call crlf
        ld de,LONG_PLANT
        add iy,de
        pop bc
        djnz cc1
        ld hl,esp760
        ld (cvec+1),hl
        ld hl,txt_dly
        call cab_c
        call cal_code
        call pon_hex4
        call coma
        call cal_code
        call pon_hex4
        call crlf
        call a_dos
        call vaciar
        ; ---- measurements: raw dump of what is read back
        ld iy,plant_med
        ld b,NMED
bp1:    push bc
        call a_otra
        call genera
        xor a
        ld (posk),a
bpos:   call a_otra
        call medida
        call a_dos
        ld a,'D'
        call pon_car
        call coma
        ld a,(ciclo)
        call pon_hex2
        call coma
        ld a,(iy+0)
        call pon_car
        ld a,(iy+1)
        call pon_car
        ld a,(iy+2)
        call pon_car
        call coma
        ld a,(posk)
        call pon_hex2
        call coma
        ld hl,BUF
        ld bc,1024
bd1:    ld a,(hl)
        push hl
        push bc
        call pon_hex2
        pop bc
        pop hl
        inc hl
        dec bc
        ld a,b
        or c
        jr nz,bd1
        call crlf
        call vaciar
        ld a,(posk)
        inc a
        ld (posk),a
        cp NPOS
        jp c,bpos
        ld de,LONG_PLANT
        add iy,de
        pop bc
        dec b
        jp nz,bp1
        ; ---- key pressed?
        ld c,0Bh
        call BDOS
        or a
        jr nz,fin
        ld a,(ciclo)
        inc a
        ld (ciclo),a
        cp NCICLOS
        jp c,bucle_ciclo

fin:    ld hl,(outp)
        ld (hl),1Ah
        ld de,OUTB
        ld c,1Ah
        call BDOS
        ld de,fcb
        ld c,15h
        call BDOS
        ld de,fcb
        ld c,10h
        call BDOS
        call texto
        ld de,txt_fin
        ld c,9
        call BDOS
        rst 0

error:  ld de,txt_err
        ld c,9
        call BDOS
        rst 0

texto:  ld iy,(EXPTBL-1)
        ld ix,INITXT
        call CALSLT
        ei
        ret

; ------------------------------------------------- RAM for page 1
; Look for other RAM (not the one of DOS) for page 1: (otra) = slot or FFh
busca_ram:
        ld a,0FFh
        ld (otra),a
        ld b,0                  ; primary slot
br1:    ld c,0                  ; subslot
br2:    ld hl,EXPTBL
        ld e,b
        ld d,0
        add hl,de
        ld a,(hl)
        and 80h
        jr z,br3
        ld a,c
        add a,a
        add a,a
        or 80h
br3:    or b                    ; A = slot id
        ld e,a
        ld a,(RAMAD1)           ; skip the whole primary slot of the DOS RAM
        xor e
        and 3
        jr z,br5
        push bc
        push de
        ld a,e
        ld h,40h
        call ENASLT
        di
        pop de
        pop bc
        ld hl,4000h
        call prueba_ram
        jr nz,br5
        ld hl,5FFFh
        call prueba_ram
        jr nz,br5
        ld a,e
        ld (otra),a
        jr a_dos
br5:    ld hl,EXPTBL
        ld e,b
        ld d,0
        add hl,de
        bit 7,(hl)
        jr z,br6
        inc c
        ld a,c
        cp 4
        jr c,br2
br6:    inc b
        ld a,b
        cp 4
        jr c,br1
        ; back to the DOS RAM
a_dos:  push bc
        push de
        push hl
        push ix
        push iy
        ld a,(RAMAD1)
        ld h,40h
        call ENASLT
        pop iy
        pop ix
        pop hl
        pop de
        pop bc
        ei
        ret

; Z if (HL) is RAM (restores its value)
prueba_ram:
        ld d,(hl)
        ld (hl),55h
        ld a,(hl)
        cp 55h
        jr nz,pr1
        ld (hl),0AAh
        ld a,(hl)
        cp 0AAh
pr1:    ld (hl),d
        ret

; select the other RAM in page 1 (if any) and fill the table 00..FF
a_otra: push bc
        push de
        push hl
        push ix
        push iy
        ld a,(otra)
        cp 0FFh
        jr z,ao1
        ld h,40h
        call ENASLT
ao1:    di
        ld hl,TABLA
        ld bc,1024
ao2:    ld (hl),l
        inc hl
        dec bc
        ld a,b
        or c
        jr nz,ao2
        pop iy
        pop ix
        pop hl
        pop de
        pop bc
        ret

crlf:   ld a,13
        call pon_car
        ld a,10
        jp pon_car

; "C,cc,NAM," with the 3 letter name in HL
cab_c:  ld a,'C'
        call pon_car
        call coma
        ld a,(ciclo)
        call pon_hex2
        call coma
        ld b,3
ca1:    ld a,(hl)
        call pon_car
        inc hl
        djnz ca1
        jp coma

; ------------------------------------------------------- calibration
; HL = turns of the ruler loop between two vertical blanks
cal_frame:
        di
        in a,(99h)
cf1:    in a,(99h)
        rlca
        jr nc,cf1
        ld hl,0
cf2:    inc hl
        in a,(99h)
        rlca
        jr nc,cf2
        ret

; HL = turns of the ruler from the end of the routine (cvec) to the blank
cal_code:
        di
        ld hl,0
        call setw
        in a,(99h)
cs1:    in a,(99h)
        rlca
        jr nc,cs1
        ld c,98h
        xor a
        ld de,0
        ld hl,TABLA
cvec:   call CODE
        ld hl,0
cr1:    inc hl
        in a,(99h)
        rlca
        jr nc,cr1
        ret

; the wait loop of the measurements, 760 turns
esp760: ld de,760
e71:    dec de
        ld a,d
        or e
        jr nz,e71
        ret

; ---------------------------------------------------------------- VDP
vdp_scr2:
        ld hl,regs
        ld b,0
vs1:    ld a,(hl)
        out (99h),a
        ld a,b
        or 80h
        out (99h),a
        inc hl
        inc b
        ld a,b
        cp 8
        jr c,vs1
        ; 32 sprites at Y 209, as the BIOS leaves them
        ld hl,1B00h
        call setw
        ld b,32
sp1:    ld a,209
        out (98h),a
        ex (sp),hl
        ex (sp),hl
        xor a
        out (98h),a
        ex (sp),hl
        ex (sp),hl
        out (98h),a
        ex (sp),hl
        ex (sp),hl
        out (98h),a
        ex (sp),hl
        ex (sp),hl
        djnz sp1
        ret

regs:   db 02h,0C0h,06h,0FFh,03h,36h,07h,0F4h

setw:   ld a,l
        out (99h),a
        ld a,h
        or 40h
        out (99h),a
        ret

setr:   ld a,l
        out (99h),a
        ld a,h
        and 3Fh
        out (99h),a
        ret

; one pass: routine in CODE, start position (posk)
medida:
        di
        call vdp_scr2
        ld hl,0
        call setw
        ld bc,1280
        ld e,0EEh
ll1:    ld a,e
        out (98h),a
        dec bc
        ld a,b
        or c
        jr nz,ll1
        in a,(99h)
sy1:    in a,(99h)
        rlca
        jr nc,sy1
        ; wait for the start line (turns of 30 T-states)
        ld a,(posk)
        ld hl,950               ; 125 lines: the start of the display
        ld de,114               ; + 15 lines per start position
        or a
        jr z,dl2
        ld b,a
dl1:    add hl,de
        djnz dl1
dl2:    ex de,hl
dl3:    dec de
        ld a,d
        or e
        jr nz,dl3
        ld hl,0
        call setw
        ld c,98h
        xor a
        ld de,0
        ld hl,TABLA
        call CODE
        ld hl,0
        call setr
        ex (sp),hl
        ex (sp),hl
        ld hl,BUF
        ld bc,1024
rl1:    in a,(98h)
        ld (hl),a
        inc hl
        dec bc
        ld a,b
        or c
        jr nz,rl1
        ret

; ------------------------------------------------------------ analysis
analiza:
        ld hl,0
        ld (cA),hl
        ld (cS),hl
        ld (cB),hl
        ld (cE),hl
        ld (cO),hl
        ld hl,0FFFFh
        ld (primero),hl
        xor a
        ld (nev),a
        ld (despl),a
        ld hl,BUF
        ld bc,0
an1:    ld a,b
        cp 4
        ret nc
        ld a,(despl)
        add a,c
        ld d,a                  ; D = expected
        ld a,(hl)
        cp d
        jr nz,an_fallo
an_sig: inc hl
        inc bc
        jr an1

an_fallo:
        call apunta
        ld a,(hl)
        inc hl
        ld e,(hl)               ; E = next
        dec hl
        inc d                   ; D = expected+1
        cp d
        jr nz,an_noA
        ld a,e
        cp 0EEh
        jr nz,an_noA2
        ; A: wrong byte + unwritten byte
        push hl
        ld hl,(cA)
        inc hl
        ld (cA),hl
        pop hl
        inc hl
        inc bc
        jr an_sig
an_noA2:
        cp d
        jr nz,an_noB
        ; B: wrong byte, the rest in place
        push hl
        ld hl,(cB)
        inc hl
        ld (cB),hl
        pop hl
        jr an_sig
an_noB: inc d
        cp d
        jr nz,an_otro
        ; S: shifted by 1
        ld a,(despl)
        inc a
        ld (despl),a
        push hl
        ld hl,(cS)
        inc hl
        ld (cS),hl
        pop hl
        jr an_sig
an_noA: cp 0EEh
        jr nz,an_noE
        push hl
        ld hl,(cE)
        inc hl
        ld (cE),hl
        pop hl
        jr an_sig
an_noE: inc d                   ; expected+2 ?
        cp d
        jr nz,an_otro
        inc d
        ld a,e
        cp d
        jr nz,an_otro
        ; shifted by 2
        ld a,(despl)
        add a,2
        ld (despl),a
        push hl
        ld hl,(cS)
        inc hl
        inc hl
        ld (cS),hl
        pop hl
        jr an_sig
an_otro:
        push hl
        ld hl,(cO)
        inc hl
        ld (cO),hl
        pop hl
        jr an_sig

; record the position BC of the failure
apunta: push hl
        ld hl,(primero)
        ld a,h
        and l
        inc a
        jr nz,ap1
        ld (primero),bc
ap1:    ld a,(nev)
        cp 8
        jr nc,ap2
        inc a
        ld (nev),a
        dec a
        add a,a
        ld e,a
        ld d,0
        ld hl,eventos
        add hl,de
        ld (hl),c
        inc hl
        ld (hl),b
ap2:    pop hl
        ld a,(despl)            ; compute D again
        add a,c
        ld d,a
        ret

; ------------------------------------------------------------ output
coma:   ld a,','
pon_car:
        push hl
        ld hl,(outp)
        ld (hl),a
        inc hl
        ld (outp),hl
        pop hl
        ret

pon_txt:
        ld a,(hl)
        or a
        ret z
        call pon_car
        inc hl
        jr pon_txt

pon_hex4:
        ld a,h
        call pon_hex2
        ld a,l
pon_hex2:
        push af
        rrca
        rrca
        rrca
        rrca
        call pon_hex1
        pop af
pon_hex1:
        and 15
        add a,'0'
        cp '9'+1
        jr c,ph1
        add a,7
ph1:    jp pon_car

; write the complete 128 byte records and keep the rest at the start
vaciar:
        ld hl,(outp)
        ld de,OUTB
        or a
        sbc hl,de               ; HL = bytes left
        ld de,OUTB
va1:    ld a,h
        or a
        jr nz,va2
        ld a,l
        cp 128
        jr c,va3
va2:    push hl
        push de
        ld c,1Ah
        call BDOS
        ld de,fcb
        ld c,15h
        call BDOS
        pop de
        ld hl,128
        add hl,de
        ex de,hl
        pop hl
        ld bc,128
        or a
        sbc hl,bc
        jr va1
va3:    ; move the rest (L bytes from DE) to OUTB
        ld c,l
        ld b,0
        ex de,hl
        ld de,OUTB
        ld a,c
        or a
        jr z,va4
        ldir
va4:    ld (outp),de
        ret

; ------------------------------------------------------------ templates
genera:
        ld de,CODE
        ld a,(iy+0)
        cp 'P'
        jr nz,gen0
        ; pairs: first 96 writes in a row 17 T-states apart (OUT (98h),A / INC A)
        ; to place the pass relative to the VDP slots, and LD D,A / INC A / LD E,A
        ld b,96
g61:    ld a,0D3h
        ld (de),a
        inc de
        ld a,098h
        ld (de),a
        inc de
        ld a,03Ch
        ld (de),a
        inc de
        djnz g61
        ld a,057h
        ld (de),a
        inc de
        ld a,03Ch
        ld (de),a
        inc de
        ld a,05Fh
        ld (de),a
        inc de
gen0:
        ld c,(iy+3)
        ld b,(iy+4)
gen1:   push bc
        push iy
        pop hl
        ld bc,5
        add hl,bc
        ld c,(hl)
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


txt_ini:
        db "VRAMMD6B: tarda unos 3 minutos y deja VRAMMD6B.CSV.",13,10
        db "Una tecla = terminar al acabar el ciclo.",13,10,"$"
txt_cab:
        db "VRAMMD6B (araubi, MIT). H=A8,FFFF,EXPTBL+SLTTBL,RAMAD,VERDOS,RANURA del codigo (FF=la del DOS) / T,ciclo,JIFFY / "
        db "C,ciclo,rutina,regla1,regla2 / D,ciclo,ritmo,arranque(125+15x lineas),1024 bytes leidos",13,10,"H,",0
txt_fin:
        db "Hecho: VRAMMD6B.CSV",13,10,"$"
txt_err:
        db "No se puede crear VRAMMD6B.CSV",13,10,"$"
txt_frm: db "FRM"
txt_dly: db "DLY"

fcb:    db 0,"VRAMMD6BCSV"
        ds 25,0

outp:   dw 0
otra:   db 0FFh
ciclo:  db 0
posk:   db 0
cA:     dw 0
cS:     dw 0
cB:     dw 0
cE:     dw 0
cO:     dw 0
tA:     dw 0
tS:     dw 0
tB:     dw 0
tE:     dw 0
tO:     dw 0
primero: dw 0
nev:    db 0
despl:  db 0
eventos: ds 16,0

; label (3), repeats (dw), length, code bytes (up to 46)
plantillas:
        db "NUL"
        dw 1
        db 1,000h    ; empty: 1 NOP
        ds 45,0
        db "NOP"
        dw 1024
        db 1,000h
        ds 45,0
        db "INA"
        dw 1024
        db 1,03Ch    ; INC A
        ds 45,0
        db "IDE"
        dw 1024
        db 1,013h    ; INC DE
        ds 45,0
        db "LDR"
        dw 1024
        db 1,07Eh    ; LD A,(HL)
        ds 45,0
        db "LDW"
        dw 1024
        db 1,077h    ; LD (HL),A
        ds 45,0
        db "ADN"
        dw 1024
        db 2,0C6h,001h    ; ADD A,1
        ds 44,0
        db "LHL"
        dw 1024
        db 3,021h,000h,000h    ; LD HL,0
        ds 43,0
        db "JR0"
        dw 1024
        db 2,018h,000h    ; JR +0
        ds 44,0
        db "EXS"
        dw 1024
        db 1,0E3h    ; EX (SP),HL
        ds 45,0
        db "NEG"
        dw 1024
        db 2,0EDh,044h    ; NEG (two M1 cycles)
        ds 44,0
        db "IPP"
        dw 1024
        db 2,0DBh,0A8h    ; IN A,(A8h)
        ds 44,0
        db "IVD"
        dw 1024
        db 2,0DBh,098h    ; IN A,(98h)
        ds 44,0
        db "OUN"
        dw 1024
        db 2,0D3h,098h    ; OUT (98h),A
        ds 44,0
        db "OUC"
        dw 1024
        db 2,0EDh,079h    ; OUT (C),A
        ds 44,0
        db "OTI"
        dw 1024
        db 2,0EDh,0A3h    ; OUTI
        ds 44,0
plant_med:
        db "P12"
        dw 224
        db 14,0EDh,051h,0D3h,098h,03Ch,057h,03Ch,05Fh,0EDh,06Ah,029h,021h,000h,000h
        ds 32,0
        db "P14"
        dw 224
        db 14,0EDh,051h,0EDh,059h,03Ch,057h,03Ch,05Fh,0EDh,06Ah,029h,021h,000h,000h
        ds 32,0
        db "P17"
        dw 224
        db 15,0EDh,051h,000h,0D3h,098h,03Ch,057h,03Ch,05Fh,0EDh,06Ah,029h,021h,000h,000h
        ds 31,0
        db "P19"
        dw 224
        db 15,0EDh,051h,023h,0D3h,098h,03Ch,057h,03Ch,05Fh,0EDh,06Ah,029h,021h,000h,000h
        ds 31,0
        db "P20"
        dw 224
        db 16,0EDh,051h,006h,000h,0D3h,098h,03Ch,057h,03Ch,05Fh,0EDh,06Ah,029h,021h,000h,000h
        ds 30,0
        db "P21"
        dw 224
        db 15,0EDh,051h,023h,0EDh,059h,03Ch,057h,03Ch,05Fh,0EDh,06Ah,029h,021h,000h,000h
        ds 31,0
        db "P22"
        dw 224
        db 16,0EDh,051h,000h,000h,0D3h,098h,03Ch,057h,03Ch,05Fh,0EDh,06Ah,029h,021h,000h,000h
        ds 30,0
        db "P23"
        dw 224
        db 17,0EDh,051h,021h,000h,000h,0D3h,098h,03Ch,057h,03Ch,05Fh,0EDh,06Ah,029h,021h,000h,000h
        ds 29,0
        db "P24"
        dw 224
        db 16,0EDh,051h,000h,023h,0D3h,098h,03Ch,057h,03Ch,05Fh,0EDh,06Ah,029h,021h,000h,000h
        ds 30,0
        db "P25"
        dw 224
        db 16,0EDh,051h,018h,000h,0D3h,098h,03Ch,057h,03Ch,05Fh,0EDh,06Ah,029h,021h,000h,000h
        ds 30,0
        db "P26"
        dw 224
        db 16,0EDh,051h,000h,023h,0EDh,059h,03Ch,057h,03Ch,05Fh,0EDh,06Ah,029h,021h,000h,000h
        ds 30,0
        db "P28"
        dw 224
        db 16,0EDh,051h,023h,023h,0EDh,059h,03Ch,057h,03Ch,05Fh,0EDh,06Ah,029h,021h,000h,000h
        ds 30,0
        db "P30"
        dw 224
        db 18,0EDh,051h,021h,000h,000h,023h,0D3h,098h,03Ch,057h,03Ch,05Fh,0EDh,06Ah,029h,021h,000h,000h
        ds 28,0
        db "P34"
        dw 224
        db 20,0EDh,051h,021h,000h,000h,021h,000h,000h,0D3h,098h,03Ch,057h,03Ch,05Fh,0EDh,06Ah,029h,021h,000h,000h
        ds 26,0
fin_prog:
