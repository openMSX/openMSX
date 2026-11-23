# V99x8: an NT write in the middle of a field

NT (R#9 bit 1) selects 50 Hz (313 lines) or 60 Hz (262 lines). What happens to the
field in which it is written?

## Result

The VDP does not latch NT per field. It behaves as if:

- a line counter counts the lines of the field, and once per line it is compared with
  the last line of a field of the rate **NT selects at that moment**;
- on a match the field ends;
- the counter has 9 bits. If it is already past the last line of the newly selected
  rate, there is no match, and the field runs on until the counter wraps at 512 lines;
- the top border (where the display starts) is taken from NT separately, at the line
  counter reset in line 8 + the vertical adjust (see issue 2191).

So an NT write changes the length of the field it is made in:

| write | field it is made in |
|---|---|
| 50 → 60 Hz, before line 262 | 262 lines |
| 50 → 60 Hz, after line 262 | 512 lines |
| 60 → 50 Hz | 313 lines |
| either, in the last part of the field's last line | unchanged; the next field gets the new rate |

The 512-line field is what makes this a mechanism and not a fit: 250 lines more than a
60 Hz field can't be explained by anything but a counter that missed its compare.

## Measurement

By MBilderbeek (pull request 2312), on a Panasonic FS-A1GT (V9958), a Sony HB-F700D
(V9938) and a Philips NMS 8250 with a V9958. The three agree to within one line.

Per trial (`vdpnt.asm`): set R#9 to the old rate and wait 3 frames; sync on VR's fall
(the display start); count N lines (HR pulses); write R#9 with the new rate; count the
lines to VR's next four edges. SCREEN 0 WIDTH 80, 212 lines, interrupts off. D is the
number of lines from that display start to the next one.

50 → 60 Hz:

| N | D | blanking after the next display | reading |
|---|---|---|---|
| 0 to 200 | 234 | 48 | this field gets 262 lines (D would be 285) |
| 205 to 252 | 484 | 48 | this field gets 512 lines: 250 more |
| 254 to 266 | 285 | 48 | written in the next field, before its counter reset: 60 Hz top border |
| 270 to 312 | 312 | 21 | written in the next field, after the reset: 262 lines with the 50 Hz top border |

60 → 50 Hz:

| N | D | blanking | reading |
|---|---|---|---|
| 0 to 225 | 339 | 99 | this field gets 313 lines (D would be 288) |
| 230 to 245 | 288 | 99 | written in the next field, before the reset |
| 248 to 260 | 261 | 126 | written in the next field, after the reset |

Where exactly the outcome switches (`vdpnt2`, `vdpnt3`: N in steps of one line and a
delay in steps of 14 Z80 cycles; `vdpnt4`: the delay in steps of one Z80 cycle, with
R#18 = 00h, 07h, 08h):

- All three switches (in time for the new rate's end; too late for the old rate's end;
  past the new rate's end) are at the same place in the line, on all three machines.
- That place does not move with R#18, unlike HR: with R#18 = 07h it is 3 to 7 Z80
  cycles later relative to HR, with 08h 7 to 14 earlier, as HR's own shift predicts.

**Independent:** igmar, Philips VG-8235 (V9958), test M21 part B of his test ROM (pull
requests 2299 and 2300). NT written in one of the first lines of a field, with four
vertical adjusts: the field gets the 60 Hz length in every case, and the new top border
only for a write up to line 14, the line of the counter reset.

## What is fitted

The moment of the compare within the line. Running the same programs in openMSX, the
real machines are matched when a write counts if it comes at least 400 VDP cycles
before the end of the line (`vdpnt4`: within one Z80 cycle on average; 380 and 420 are 3
to 5 Z80 cycles off).

This value is relative to HR in a text mode, through the emulator. There are signs that
openMSX has the text-mode HR about 30 VDP cycles late (pull requests 2307 and 2314), so
the true value may be nearer 430. It only matters for writes in that part of the line.

## In openMSX

`VDP::linesPerFrame` replaces `palTiming`. It is set at the start of the frame and
changed by an NT write (`VDP::changeRegister()`); `NUM_LINES_MAX` is now 512.

Checked by writing R#9 at a chosen line of the frame and counting the lines of that and
the next frames:

| write | at line | lines of this frame, and the next |
|---|---|---|
| 50 → 60 Hz | 20, 100 | 262, 262 |
| 50 → 60 Hz | 280, 312 | 512, 262 |
| 60 → 50 Hz | 100, 261 | 313, 313 |

## Files

- `vdpnt.asm` with `vdpnt.bas`, `vdpnt2.bas`, `vdpnt3.bas`; `vdpnt4.asm` with
  `vdpnt4.bas`; `autoexec-vdpnt.bas` runs whichever hasn't saved its result yet. Assemble
  with sjasmplus and run as `README.md` describes. They are as they were in pull request
  2312 and were not run here.
- Results: https://github.com/MBilderbeek/vdp-measurements, folder
  `vdp-status-race/nt-field`.
