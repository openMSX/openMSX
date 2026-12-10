# V9990: the line interrupt in the overscan modes

These are the test program and the measurements behind the overscan offset
of the line interrupt in `V9990::scheduleHscan()`
(`src/video/v9990/V9990.cc`).

## Result

In the overscan modes (MCS = 1: B0, B2, B4) IL (R#10-11) is still counted
from the first line of the normal display, not from the first overscan
line. The interrupt comes 41 lines (PAL) or 14 lines (NTSC) later than
openMSX had it. These are the numbers `getCursorYOffset()` already applies
to the cursor coordinates.

## Files

| File | What it is |
|------|------------|
| `pdtest4.asm` | Test source (16 KB cartridge ROM). Build: `pasmo pdtest4.asm PDTEST4.ROM`. |
| [photos and screenshots](https://github.com/araubi/OpenMSX_Ferpect/tree/main/ferpect/measurements/v9990-overscan-hirq) | Kept outside this repository: `pdtest4_X_real.jpg` (case X on the real V9990: A, B, C, D and F), `pdtest4_X_openmsx_before.png` and `pdtest4_X_openmsx_after.png` (openMSX before and after the change). |

Real machine: a Panasonic FS-A1ST with a GFX9000 (real V9990), photographed
case by case on an LCD monitor (Samsung SyncMaster 711MP). The monitor does
not show the first lines of the overscan picture.

The openMSX screenshots come from a Panasonic FS-A1ST with `-ext gfx9000`,
using `screenshot -raw` (halved in height: one pixel row per line).
The screenshot shows 240 of the overscan lines: it starts at overscan
line 26 in PAL and at line 1 in NTSC.

## Screen

B2 (R#6 = 96h, MCS = 1), R#8 = C2h. Every 16 rows of the 1024-row picture
have a colour band in rows x8-xF, and the row number is written in hex
every 8 rows, so a photo shows which picture row is on each line.

On VR the handler writes R#18 = `high` and R#17 = 0. On the line interrupt
it writes R#17 = `low`. After that write the V9990 shows row
`high * 256 + low` and continues from there, so the line where the bands
jump is the line where the handler ran. The handler runs from the BIOS
interrupt routine (H.KEYI), and its write is seen one line after the
interrupt.

## Measurements

Display line (0 = the first overscan line) where the scroll write is seen.

| Case | Timing | IL | high, low | Real V9990 | openMSX before | openMSX after |
|------|--------|----|-----------|------------|----------------|---------------|
| A | PAL  |  54 | 0, 36h | 96 | 55 | 96 |
| B | PAL  |  54 | 2, 9Bh | 96 | 55 | 96 |
| D | NTSC |  54 | 2, 9Bh | 69-70 | 55 | 69 |
| F | PAL  | 100 | 2, 9Bh | as openMSX after (*) | 101 | 142 |

(*) The photo of case F shows the same bands as the openMSX "after"
screenshot; the line number was not read from it separately.

Case C (PAL, no write on the line interrupt) is the control: the picture
is the same on the real machine and in openMSX before and after the
change. Case E (PAL, IL 0) was not photographed; openMSX goes from line 1
(before) to line 42 (after).

The same test with MCS = 0 (B3, not overscan) gives the same picture on
the real machine and in openMSX, before and after the change.

## Seen in software

Pinball Dreams (MSX port, V9990 option) uses B2 with IL 54 to split the
screen. On a real V9990 the split comes 41 lines too low and the top of
the table is shown twice; openMSX did not show that.

## Not known

- Other R#16 (display adjust) values. `getCursorYOffset()` has the same
  open question.
- The per-line mode (R#11 IEHM): not tested, unchanged.
- Interlace.
