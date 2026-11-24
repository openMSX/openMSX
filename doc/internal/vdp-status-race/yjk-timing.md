# V9958: YJK shifts the picture, not the timing

In the YJK modes (R#25 bit 3, SCREEN 10 to 12) the picture lies 4 pixels further right
than in SCREEN 8. Does only the picture move, or the VDP's timing with it (HR, FH, the
line latch, the line counter reset), as it does for R#18?

## Summary

- Only the picture moves. YJK delays the pixel output by 4 pixels; the timing stays
  where R#18 puts it.
- Sprites and the right edge of the picture move along with the pixels.
- A mid-line R#23 write takes effect at the same moment as without YJK: the display
  data is fetched at the same time and comes out 4 pixels later.

*Interpretation:* YJK is decoded per group of 4 pixels from 4 bytes, so a group's first
pixel can't be output before its fourth byte is there. A pixel path that is 4 pixels
longer fits all of this. IKA9958 (https://github.com/ika-musume/IKA9958, a V9958
rebuilt from die shots) reloads its horizontal counter from R#18 alone, without a YJK
term.

# Measurement

Measured by MBilderbeek (pull request 2310) on a Panasonic FS-A1GT and a Philips NMS
8250 with a V9958. Each test compares SCREEN 8 with SCREEN 12.

## Method

The tests use one loop (`vdpline5.asm`): sync on VR, measure the phase relative to HR's
falling edge to one Z80 cycle (`README.md` describes how), then run lines of exactly 228
Z80 cycles that write a VDP register at a fixed moment. The lines come in groups of 8;
each group writes one Z80 cycle (1.5 pixels) later than the one before. The screen is
photographed and distances are read against columns drawn in the picture, to about half
a pixel.

## Results

| test | what it does | result |
|---|---|---|
| `vdpyjk` | the same vertical lines in SCREEN 8 (top) and SCREEN 12 (bottom) | SCREEN 12's lie 4 pixels further right |
| `vdpline5` | a backdrop (R#7) stripe written at a fixed moment after HR, next to the first column | in SCREEN 12 the stripe's edge is 4 to 6 pixels further from the column: the write, and so HR, didn't move with the picture |
| `vdpmode` (SCREEN 12) | F, FH, VR and HR relative to each other | as in SCREEN 8 |
| `vdpyjk4` | staircase of R#1 writes (display off, on again 50 Z80 cycles later): a line stays black if the line latch falls in between | the same number of black lines in both modes (FS-A1GT 33 or 41, NMS 8250 66 or 74); 16 VDP cycles would make it about 21 lines more |
| `vdplc2` | R#9 LN written around the line counter reset | the edge is at the same Z80 cycle in both modes, with R#18 = 00h and 08h |
| `vdpyjk4` | staircase of R#23 writes | the seam jumps to the next 8-pixel group at the same step in both modes, on the shifted grid in SCREEN 12 |
| `vdpyjk2` | sprites 3 pixels left of columns; a column at x = 255 | both 4 pixels further right in SCREEN 12 |
| `vdplat` | the R#1 staircase with R#18 = 00h, 04h, 0Ch (also on a Sony HB-F700D, V9938) | the same in all three: the line latch does move with R#18 |

`vdpline5`, the distance from the stripe's edge to the first column in pixels, for the
first 7 groups:

| | 0 | 1 | 2 | 3 | 4 | 5 | 6 |
|---|---|---|---|---|---|---|---|
| FS-A1GT, SCREEN 8 | 10.4 | 8.4 | 7.1 | 5.1 | 3.9 | 1.8 | 0.6 |
| FS-A1GT, SCREEN 12 | 14.2 | 11.9 | 10.2 | 8.8 | 7.5 | 6.2 | 5.2 |
| NMS 8250, SCREEN 8 | 16.6 | 15.5 | 14.4 | 13.3 | 11.5 | 10.3 | 9.2 |
| NMS 8250, SCREEN 12 | 22.2 | 20.7 | 19.1 | 18.0 | 17.3 | 16.2 | 14.6 |

## What this rests on

- The phase measurement of `README.md`: the write moments are fixed relative to HR, to
  one Z80 cycle.
- A backdrop change shows where the beam is at that moment, in SCREEN 8 and 12 alike.
- Every test is a comparison between two modes on the same machine, so it doesn't depend
  on where HR, the latch or the reset are in absolute terms.

## In openMSX

`VDP::getHorizontalAdjust()` is R#18 plus 4 for YJK and places the picture.
`getTimingAdjust()` is R#18 alone and places HR, FH, the line latch and the line counter
reset. Checked: HR's edges are at the same cycle of the line with YJK on and off.

# Files

- `vdpyjk.asm`, `autoexec-vdpyjk.bas`; `vdpline5.asm` with `genyjk.py` (writes
  the `.inc` file it includes) and `vdpline5.bas`; the variants `vdpyjkl.asm`,
  `vdpyjkm.asm`, `vdpyjkn.asm` (see their headers); `vdpyjk2.bas`, `vdpyjk4.bas`,
  `vdplc2.bas`, `vdplat.bas`, `autoexec-vdpmode3.bas`.
- Programs the above build on, from other pull requests of the same series: `vdpmode.asm`
  (2307), `vdplc.asm` (2315), `vdpline4.asm` with `genstair.py` (2308).
- Assemble with sjasmplus and run as `README.md` describes. All files are as they were in
  pull request 2310.
- Results and photos: https://github.com/MBilderbeek/vdp-measurements, folder
  `vdp-status-race/yjk-timing`.
