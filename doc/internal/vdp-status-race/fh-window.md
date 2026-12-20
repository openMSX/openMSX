# V99x8: where FH is set when the line interrupt is disabled

With IE1 = 0 (R#0 bit 4), FH (S#1 bit 0) is not latched: it is 1 during a window in
the line that matches R#19, and reading S#1 doesn't clear it. This document is about
where that window is relative to HR (S#2 bit 5).

## Result

| | text modes | all other modes |
|---|---|---|
| FH rises | together with HR | 24 to 30 VDP cycles before HR |
| FH falls, before HR falls | 14 Z80 cycles | 8 to 9 Z80 cycles |

FH and HR move together with R#18 (the horizontal adjust), also when R#18 is written in
the frame in which FH is read.

## Measurement

By igmar, on a Philips VG-8235 (V9958, PAL), with tests M06 and M13 of his test ROM. The
results are in https://github.com/openMSX/openMSX/issues/2316; the ROM and its sources
are attached to pull request 2299.

- The Z80 runs from RAM with interrupts off, locked to the VDP: 228 Z80 cycles per line,
  one Z80 cycle is 6 VDP cycles.
- R#19 = 50, IE1 = 0. The program locks on HR and reads S#1 and S#2 in line 50, one
  read per frame, each frame one Z80 cycle later.
- M06: R#18 = 00h, 02h, 07h, 08h, 0Fh written at the display start of the same frame.
  HR and FH both move by -4 VDP cycles per step of the (signed) adjust. In GRAPHIC4 FH
  rises 24 to 30 VDP cycles before HR, in TEXT1 with HR. The GRAPHIC4 rise was also seen
  on a V9938.
- M13 step 2, two runs: FH's fall in all eight non-text modes and in TEXT1 and TEXT2.

This is a direct measurement: both flags are read by the same instruction at the same
place in the program, so the result doesn't depend on a model of the CPU's I/O timing.
The resolution is one Z80 cycle.

## What is not covered

- **The line interrupt itself (IE1 = 1).** There FH is latched and causes the interrupt.
  This measurement doesn't say whether that FH is also set before HR; openMSX still sets
  it at the start of the right border in every mode. The CPU tests of pull request 2307
  (MBilderbeek, three other machines) put it about 33 VDP cycles before HR rises in the
  graphics modes and 6 in the text modes, which roughly agrees with the window measured here.
  But those values come out of a fit that involves more than FH, so they aren't used.
- **Why** the two flags differ, and differ per mode. HR and FH are presumably separate
  decodes of the same horizontal counter.

## In openMSX

`VDP::peekStatusReg()`: in the non-text modes the window starts 28 VDP cycles before the
right border and is 5 cycles shorter (it ends 33 cycles earlier). The text modes are
unchanged. `execHorAdjust()` reschedules the match, so that FH follows an R#18 write
within the frame.

Checked by sampling S#1 and S#2 over the matching line, to 30 VDP cycles:

| | HR = 1 from | FH = 1 from | FH = 1 until |
|---|---|---|---|
| GRAPHIC4 | 1284 | 1254 | 168 |
| TEXT1 | 1254 | 1254 | 198 |
| GRAPHIC4, R#18 = 08h | 1314 | 1290 | 198 |

(VDP cycles from the start of openMSX's line.)
