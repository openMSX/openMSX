# TSX: blocks #14, #24/#25, #2A, #31 and #33

`maketsx_blocks.py OUTDIR` writes four tapes with the same MSX binary file
(4096 bytes at C000h, 1200 baud), each written with different block types:

| Tape | Blocks |
|------|--------|
| `base.tsx` | two KCS blocks (#4B): the reference |
| `info.tsx` | the same plus #33 (hardware type), #31 (message) and #2A (stop the tape if in 48K mode), which add no signal |
| `loop.tsx` | the pilot tones as a loop (#24, #12, #25) |
| `b14.tsx` | the pilot tones as #12 and the data as pure data blocks (#14) |

Results with `cassetteplayer insert`, then `BLOAD"CAS:"` on a Sony HB-20P
and a comparison of the 4096 bytes:

| Tape | openMSX before | openMSX after |
|------|----------------|---------------|
| `base.tsx` | 47.40 s, loads, 0 wrong bytes | 47.40 s, loads, 0 wrong bytes |
| `info.tsx` | `Unsupported block: #33` | 47.40 s, loads, 0 wrong bytes |
| `loop.tsx` | `Unsupported block: #24` | 47.40 s, loads, 0 wrong bytes |
| `b14.tsx`  | `Unsupported block: #14` | 47.41 s, loads, 0 wrong bytes |

Loops are not nested (the TZX specification does not allow it): a #24
inside a loop is an error. So are a #25 without a #24, a #24 with count 0
and a #14 with an invalid number of used bits. A loop can repeat its
blocks up to 65535 times, so a file is rejected when, at the end of a
pass, the tape is longer than 4 hours (a 1 kB file that asks for years
of tape is refused after 1.4 s).
