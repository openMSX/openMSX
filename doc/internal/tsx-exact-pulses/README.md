# TSX: exact pulse lengths

`TsxParser` used to turn the tape into a waveform sampled at 58900 Hz, so
every pulse was rounded to a multiple of 17 us. A 2400 baud pulse is about
100 us. Tapes ripped with MAKETSX keep the pulse lengths of the original
tape (for instance 346 T-states of 3.5 MHz instead of the nominal 364),
and with some of those lengths the BIOS never finds the header.

Now the parser keeps the length of every pulse in T-states and `TsxImage`
looks up the level at the exact time.

## Test

`maketsx.py PILOT BIT0 BIT1 > OUT.tsx` writes a tape with one binary file
(4096 bytes at C000h, a known pattern) in two KCS (#4B) blocks with the
given pulse lengths. The tapes below were loaded on a Sony HB-20P with
`BLOAD"CAS:"` and the 4096 bytes were compared.

| Tape | Pulse lengths | openMSX before | openMSX after |
|------|---------------|----------------|---------------|
| 1200 baud, nominal | 729 1458 729 | loads, 0 wrong bytes | loads, 0 wrong bytes |
| 2400 baud, nominal | 364 729 364 | loads, 0 wrong bytes | loads, 0 wrong bytes |
| 2400 baud | 346 692 346 | no "Found:" | loads, 0 wrong bytes |
| 2400 baud | 344 688 344 | no "Found:" | loads, 0 wrong bytes |

346/692 and 344/688 are the values MAKETSX wrote for the header and data
blocks of a commercial 2400 baud tape (Congo Bongo, Sega / Philips, 1983).
That tape behaves the same: no "Found:" before the change, "Found:CONGO"
after it.
