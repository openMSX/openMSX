# Printer Emulation Information

This document describes the control codes and escape sequences supported by the emulated printers in openMSX.

## MSX Printer (msx-printer)
The MSX printer emulates the Philips VW0030 and NMS 1431, two 9-pin dot-matrix printers for MSX that understand the same codes. The behavior follows the firmware of these printers, also where that differs from the manual, and it uses the fonts of the printer.

Every page is saved as a PNG image. That happens when the page is full, after a form feed, and when the printer is unplugged.

### Settings
All these settings are in the menu Settings > Printer.

| Setting | Values (default first) | Function |
|:---|:---|:---|
| `print-resolution` | 300 (72-1200) | Resolution of the images in dpi, also for the other printers and the plotter. |
| `print-paper` | `sheet`, `fanfold` | One image per page, or one long image. |

The other settings are the DIP switches of the printer. They are used when the printer is plugged in and when it's reset with ESC @.

| Setting | Values (default first) | Function | Switch |
|:---|:---|:---|:---:|
| `print-page-length` | `12`, `8`, `11`, `14` | Page length in inches. | 1, 2 |
| `print-italic` | `off`, `on` | Start in italic mode. | 3 |
| `print-pitch` | `pica`, `elite`, `condensed`, `proportional` | Character width. | 4, 5 |
| `print-slashed-zero` | `off`, `on` | Print zeros with a slash. | 6 |
| `print-perforation-skip` | `off`, `on` | Leave the last inch of each page empty. | 8 |

Switch 7 has no function.

### Printer viewer
The window Tools > Printer viewer shows the paper while it's being printed. The red mark is the position of the print head. Like the real printer, it only prints a line when that's complete, or when the style changes.

| Button | Function |
|:---|:---|
| On line | When switched off, the MSX has to wait with printing. |
| LQ | Switch letter quality on or off. |
| LF | Move the paper 1/6 inch. |
| FF | Move the paper to the next page. |
| Eject paper | Save the paper as an image and continue on new paper. Not present on the real printer. |

Like on the real printer, LQ, LF and FF only work when the printer is off line.

The buttons on the second row start the test functions. They restart the printer: it continues on a new page, with the initial settings.

| Button | Function | On the real printer, while switching it on |
|:---|:---|:---|
| Self-test | Print a test page. | Hold LF |
| Self-test LQ | Same, in letter quality. This remains selected afterwards. | Hold LQ |
| Hex dump | While switched on, print all received data as hexadecimal numbers. | Hold FF |

The real printer continues with the self-test till it's stopped.

### Fan-fold paper
With `print-paper` set to `fanfold` all pages are saved as one long image, without a gap between the pages. Useful for banners and listings. The image is saved with the button Eject paper in the printer viewer, when the printer is unplugged, when openMSX exits, or when `print-paper` is changed. Printing continues in a new image after 20 sheets of 12 inch, or earlier when the image would get larger than 128 MB in memory. At 300 dpi that's after 14 sheets.

### Control Characters

| Code | Name | Function |
|:---:|:---|:---|
| 01H | SOH | The next character (40H-5FH) selects one of the special symbols. |
| 07H | BEL | Buzzer, ignored. |
| 08H | BS | Backspace. Moves the print head one character back, not past the left margin. |
| 09H | HT | Horizontal tab. Moves the print head to the next tab position. |
| 0AH | LF | Carriage return and line feed. |
| 0BH | VT | Same as LF. |
| 0CH | FF | Form feed. Advances the paper to the next page. |
| 0DH | CR | Carriage return. |
| 0EH | SO | Double width ON, also for images. |
| 0FH | SI | Double width OFF. |
| 18H | CAN | Cancels the text on this line that is not yet printed. |
| 1BH | ESC | Start of an escape sequence. |

### Escape Sequences
The parameters n and m are decimal digits, for example `CHR$(27);"T08"`.

| Sequence | Function |
|:---|:---|
| ESC N | Pica, 10 characters per inch. |
| ESC E | Elite, 12 characters per inch. |
| ESC Q | Condensed, 17 characters per inch. |
| ESC P | Proportional. |
| ESC ! | Letter quality ON. |
| ESC " | Letter quality OFF. |
| ESC C B / ESC C b | Bold ON / OFF. |
| ESC C D / ESC C d | Double strike ON / OFF. |
| ESC C I / ESC C i | Italic ON / OFF. |
| ESC C S / ESC C s | Superscript ON / OFF. |
| ESC C U / ESC C u | Subscript ON / OFF. |
| ESC X / ESC Y | Underline ON / OFF. |
| ESC ( nnn,...,nnn. | Set the horizontal tab positions, in ascending order, at most 32. Replaces all existing ones. |
| ESC ) nnn,...,nnn. | Clear these horizontal tab positions. |
| ESC 2 | Clear all horizontal tab positions. |
| ESC L nnn | Set left margin to column nnn. |
| ESC / nnn | Set right margin to column nnn. |
| ESC A | Set line spacing to 1/6 inch. |
| ESC B | Set line spacing to 1/9 inch. |
| ESC T nn | Set line spacing to nn/144 inch. |
| ESC Z nn | Set line spacing to nn/216 inch. |
| ESC O nnn | Set page length to nnn lines (1-220). |
| ESC O I nn | Set page length to nn inches. |
| ESC O S nn | Skip the last nn lines of each page (perforation skip), 00 is OFF. |
| ESC G nnn mmmm | Print mmmm bytes of bit-image graphics with a density of nnn dots per inch. |
| ESC S mmmm | Print mmmm bytes of bit-image graphics, the density depends on the character width. |
| ESC @ | Reset the printer. |
| ESC [ / ESC ] | Uni-directional / bi-directional printing, ignored. |
| ESC p / ESC q | Paper-out detection ON / OFF, ignored. |
| ESC CR | Move print head to the home position, ignored. |

Some details:
- Not all styles can be combined. Condensed switches off bold and letter quality. Superscript and subscript switch off letter quality. Double strike has no effect together with letter quality, superscript or subscript. Of italic and superscript/subscript the last one wins.
- Margins are fixed positions on the paper: they don't move when the character width changes later.
- ESC O and ESC O I make the current position the top of a page, and switch off the perforation skip. So send ESC O S after these.
- ESC @ also makes the current position the top of a page. By default that starts a new image.
- Available densities for ESC G are 60, 72, 80, 90, 120, 137 and 240 dots per inch, other values are rounded. ESC S uses 80 (pica), 96 (elite), 137 (condensed) or 90 (proportional).
- In bit-image graphics the lowest bit is the top dot. Images that don't fit on the line continue on the next line.
- Unknown codes are ignored, but their parameters are printed as text.

---

## Epson Printer (epson-printer)
The Epson printer emulates the Epson FX-80 dot-matrix printer.

### Control Characters

| Code | Name | Function |
|:---:|:---|:---|
| 00H | NUL | Terminates horizontal and vertical TAB setting. |
| 07H | BEL | Sound beeper. |
| 08H | BS | Backspace. |
| 09H | TAB | Horizontal tab. |
| 0AH | LF | Line feed. |
| 0BH | VT | Vertical tab. |
| 0CH | FF | Form feed. |
| 0DH | CR | Carriage return. |
| 0EH | SO | Expanded mode ON (resets after one line). |
| 0FH | SI | Compressed mode ON. |
| 11H | DC1 | Device control 1. |
| 12H | DC2 | Compressed mode OFF. |
| 13H | DC3 | Device control 3. |
| 14H | DC4 | Expanded mode OFF. |
| 18H | CAN | Cancels all text in the print buffer. |
| 1BH | ESC | Start of an escape sequence. |

### Escape Sequences

| Sequence | Function |
|:---|:---|
| ESC ! n | Master Print Mode Select (combined bitmask for elite, compressed, bold, etc.). |
| ESC % n | Select character set (n=0: ROM, n=1: RAM). |
| ESC & ... | Define user-defined characters. |
| ESC * m n1 n2 | Select bit-image graphics mode. |
| ESC - n | Underline mode ON (n=1) or OFF (n=0). |
| ESC 0 | Set line spacing to 1/8 inch. |
| ESC 1 | Set line spacing to 7/72 inch. |
| ESC 2 | Set line spacing to 1/6 inch. |
| ESC 3 n | Set line spacing to n/216 inch. |
| ESC 4 | Italic mode ON. |
| ESC 5 | Italic mode OFF. |
| ESC 6 | Enable printing of international italic characters. |
| ESC 7 | Disable printing of international italic characters. |
| ESC 8 | Enable paper-out sensor. |
| ESC 9 | Disable paper-out sensor. |
| ESC : | Copy ROM character set to RAM. |
| ESC < | Uni-directional printing mode ON. |
| ESC = | Set 8th bit of data to 0. |
| ESC > | Set 8th bit of data to 1. |
| ESC @ | Reset printer. |
| ESC A n | Set line spacing to n/72 inch. |
| ESC E | Emphasized mode (bold) ON. |
| ESC F | Emphasized mode (bold) OFF. |
| ESC G | Double-strike mode ON. |
| ESC H | Double-strike mode OFF. |
| ESC I n | Print characters 1-31 literally (n=1). |
| ESC J n | Immediate line feed of n/216 inch. |
| ESC K n1 n2 | Single-density bit-image graphics (480 dots per line). |
| ESC L n1 n2 | Double-density bit-image graphics (960 dots per line). |
| ESC M | Elite mode ON (12 cpi). |
| ESC P | Elite mode OFF (10 cpi). |
| ESC Q n | Set right margin to n characters. |
| ESC R n | Select international character set (0:USA, 1:FR, 2:DE, 3:UK, 4:DK, 5:SE, 6:IT, 7:ES, 8:JP). |
| ESC S n | Script mode ON (n=0: super, n=1: sub). |
| ESC T | Script mode OFF. |
| ESC U n | Uni-directional mode ON (n=1) or OFF (n=0). |
| ESC W n | Expanded mode ON (n=1) or OFF (n=0). |
| ESC Z n1 n2 | Quadruple-density bit-image graphics. |
| ESC ^ m n1 n2 | Nine-pin bit-image graphics mode. |
| ESC j n | Immediate reverse line feed of n/216 inch. |
| ESC p n | Proportional mode ON (n=1) or OFF (n=0). |

---

## BASIC Examples

### MSX Printer Example
This program demonstrates common formatting codes for the `msx-printer`.

```basic
10 LPRINT "--- MSX Printer Demo ---"
20 LPRINT CHR$(27);"E";"Elite Mode"
30 LPRINT CHR$(27);"Q";"Condensed Mode"
40 LPRINT CHR$(27);"P";"Proportional Mode"
50 LPRINT CHR$(27);"N";"Normal Mode"
60 LPRINT CHR$(27);"!";"Letter Quality ON"
70 LPRINT CHR$(27);CHR$(34);"Letter Quality OFF"
80 LPRINT CHR$(27);"CB";"Bold ON";CHR$(27);"Cb";" OFF"
90 LPRINT CHR$(27);"CI";"Italic ON";CHR$(27);"Ci";" OFF"
100 LPRINT CHR$(27);"X";"Underline ON";CHR$(27);"Y";" OFF"
110 LPRINT "Standard ";CHR$(27);"CS";"Super";CHR$(27);"Cs";" and ";CHR$(27);"CU";"Sub";CHR$(27);"Cu"
120 LPRINT CHR$(14);"Double Width ON"
130 LPRINT CHR$(15);"Double Width OFF"
140 LPRINT CHR$(12); : ' Form Feed
```

### Epson Printer Example
This program demonstrates common formatting codes for the `epson-printer`.

```basic
10 LPRINT "--- Epson FX-80 Demo ---"
20 LPRINT CHR$(27);"M";"Elite Mode (12 cpi)"
30 LPRINT CHR$(27);"P";"Pica Mode (10 cpi)"
40 LPRINT CHR$(15);"Compressed Mode ON";CHR$(18);" OFF"
50 LPRINT CHR$(27);"E";"Emphasized ON";CHR$(27);"F";" OFF"
60 LPRINT CHR$(27);"G";"Double-Strike ON";CHR$(27);"H";" OFF"
70 LPRINT CHR$(27);"4";"Italic Mode ON";CHR$(27);"5";" OFF"
80 LPRINT CHR$(27);"-";CHR$(1);"Underline ON";CHR$(27);"-";CHR$(0);" OFF"
90 LPRINT CHR$(27);"W";CHR$(1);"Expanded ON";CHR$(27);"W";CHR$(0);" OFF"
100 LPRINT "Normal ";CHR$(27);"S";CHR$(0);"Super";CHR$(27);"T";" and ";CHR$(27);"S";CHR$(1);"Sub";CHR$(27);"T"
110 LPRINT CHR$(12); : ' Form Feed
```
