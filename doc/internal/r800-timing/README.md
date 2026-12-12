# R800: memory timing measured on a turbo R

These are the test programs and the measurements behind three details of
`src/cpu/R800.hh`:

1. `setDRAMmode()` also updates the pages that are already visible.
2. An access to an external slot (primary slot 1 or 2) takes 3 wait
   cycles and is aligned to the 3.5 MHz bus, like I/O.
3. With the code running from an external slot a memory refresh takes
   28 cycles, not aligned. With the code in internal memory it is 25
   cycles after aligning, as before.

## Files

| File | What it is |
|------|------------|
| `trtest.asm` | Test 1: the code runs from the cartridge. |
| `trtest2.asm` | Test 2: the code is generated in RAM and runs there. |
| [photos](https://github.com/araubi/OpenMSX_Ferpect/tree/main/ferpect/measurements/r800-timing) | The screens of the real FS-A1ST and FS-A1GT (kept outside this repository). |

Build with pasmo (`pasmo trtest.asm trtest.rom`). Both are 16 KB
cartridge ROMs for a turbo R. The screen text is in Spanish; the rows are
in the order of the tables below.

Real machine: a Panasonic FS-A1ST. The tests were run from two different
flash cartridges, and with and without a slot expander, with the same
results.

openMSX: `-machine Panasonic_FS-A1ST -carta trtest.rom`, results read from
memory with a script.

## Method

Each test resets the S1990 timer (write to E6h), does 2048 operations and
reads the timer (E6h, E7h). One count is 3.911 us (28 cycles of
7.16 MHz). Each program runs its tests in Z80 mode, in R800 ROM mode and
in R800 DRAM mode.

The timer is read low byte first without protection against a carry, so
a result with low byte FFh can come out 256 too high. This happens once in
the tables (marked).

## Test 1: code in the cartridge

R800 ROM mode / R800 DRAM mode, in timer counts.

| Test | Real FS-A1ST | openMSX before | with change 2 | with changes 2 and 3 |
|------|--------------|----------------|---------------|----------------------|
| Empty loop (2048 DJNZ)      | 1025 / 1026 |  758 /  758 | 1002 / 1002 | 1279 (*) / 1025 |
| OTIR to VRAM (98h)          | 4540 / 4542 | 4539 / 4539 | 4540 / 4539 | 4541 / 4540 |
| INIR VDP status (99h)       | 4545 / 4543 | 4540 / 4540 | 4544 / 4543 | 4544 / 4542 |
| OTIR to OPLL (7Ch)          | 1702 / 1702 | 1496 / 1495 | 1665 / 1664 | 1701 / 1700 |
| OTIR to PSG (A0h)           | 1702 / 1702 | 1496 / 1495 | 1664 / 1665 | 1701 / 1700 |
| LDIR RAM to RAM             | 1186 / 1187 | 1005 / 1005 | 1173 / 1173 | 1186 / 1185 |
| LDIR cartridge to RAM       | 1523 / 1523 | 1172 / 1172 | 1507 / 1507 | 1523 / 1524 |
| 2048 NOPs in the cartridge  |  509 /  509 |  336 /  335 |  498 /  497 |  509 /  508 |

(*) 1023 + 256, see Method.

Z80 mode: the real machine gives 2064, 3528, 3533, 3382, 3381, 3370, 3370
and 735. openMSX gives the same before and after the changes, except
3534 for the third value.

## Test 2: code in RAM

R800 ROM mode / R800 DRAM mode, in timer counts.

| Test | Real FS-A1ST | openMSX before | openMSX after |
|------|--------------|----------------|---------------|
| NOP                    |   86 /   87 |   85 /   86 |   85 /   87 |
| LD A,(HL) (RAM)        |  336 /  336 |  336 /  335 |  336 /  336 |
| OUT (A0h),A            |  827 /  828 |  836 /  835 |  837 /  837 |
| IN A,(A2h)             |  827 /  827 |  836 /  837 |  837 /  836 |
| OUT (7Ch),A            |  828 /  827 |  836 /  836 |  837 /  837 |
| OUT (99h),A            | 4536 / 4536 | 4535 / 4534 | 4535 / 4535 |
| IN A,(99h)             | 4535 / 4535 | 4535 / 4535 | 4536 / 4535 |
| LDIR RAM to RAM        |  585 /  585 |  585 /  586 |  586 /  585 |
| LDIR BIOS to RAM       |  670 /  586 |  670 /  670 |  670 /  586 |
| LDIR cartridge to RAM  |  829 /  828 |  751 /  751 |  838 /  838 |

Z80 mode: the real machine gives 734, 1173, 1758, 1759, 1758, 1905, 1905,
3369, 3369 and 3370; openMSX is within 1 count of that before and after.

## FS-A1GT

The same two ROMs on a Panasonic FS-A1GT (flash cartridge in slot 1) give
the same numbers as the FS-A1ST, within one count.

Test 1, R800 ROM / DRAM: 1025 / 1026, 4540 / 4542, 4545 / 4542,
1702 / 1702, 1702 / 1702, 1186 / 1186, 1523 / 1523, 509 / 508.
Z80: 2064, 3528, 3533, 3382, 3382, 3370, 3370, 735.

Test 2, R800 ROM / DRAM: 87 / 87, 336 / 336, 828 / 827, 827 / 827,
827 / 827, 4536 / 4535, 4535 / 4535, 585 / 586, 670 / 586, 828 / 828.
Z80: 735, 1173, 1758, 1759, 1758, 1905, 1905, 3370, 3369, 3370.

openMSX with `-machine Panasonic_FS-A1GT` gives the same results as with
the FS-A1ST, before and after the changes.

## What this shows

- In DRAM mode the BIOS is read at RAM speed (586, like RAM to RAM).
  openMSX kept the ROM speed (670): `setDRAMmode()` changed the table of
  delays but not the delay of the page that was already selected.
- Code and data in an external slot are slower than openMSX had them:
  2048 NOPs from the cartridge take 509 counts, openMSX had 336.
  With 3 wait cycles and the alignment to the 3.5 MHz bus it is 498.
- The remaining 2% in test 1 is in the memory refresh. One refresh comes
  every 210 cycles; 28 cycles per refresh instead of 25 gives the numbers
  of both real machines in all the rows of test 1. Test 2 (code in RAM)
  already matched with 25, so the difference depends on where the code
  runs.

## Not known

- Why the refresh takes longer with the code in an external slot. The
  model here is a fit to the measurements.
- A refresh while the code runs from internal ROM in ROM mode: not
  measured, unchanged.
- LDIR from the cartridge with the code in RAM is 1% slow after the
  change (838, real 829). The I/O rows of test 2 were already 1% slow and
  are not changed.
