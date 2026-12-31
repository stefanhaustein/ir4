# MSX2 / MSX-DOS 2 (-t msx2, -t msx2_24)

MSX2, MSX2+, and MSX turboR platforms under MSX-DOS 2 (`src/platform/msx2.c`), emitting `.com` (or `.com` + `.bin` streaming) executables:

- `-t msx2` (default 16-bit banked code): `be_z80` with permanently mapped Page 0 (`$0000..$3FFF`), ~31.75 KB flat RAM in Pages 0+1 (`$0100..$7FFF`), 16 KB code bank window in Page 2 (`$8000..$BFFF`), and dedicated hardware `SP` in Page 3 (`$C000..($0006)`). Works on ≥ 128 KB MSX2s and automatically enables R800 DRAM mode on MSX turboR.
- `-t msx2_24` (24-bit banked data & self-hosting): `be_z80_24` with 32 KB sliding data window (Pages 1+2) and 16 KB Page 0 code banks for >64 KB flat data/heap and on-device `ir4c` + PASTA/80 self-hosting. For the prebuilt self-hosted IDE package and downloads, see [Self-Hosted PASTA/80 on MSX2 / MSX turboR](../../frontend/pasta80/msx2.md).

## Compiler Flags

```sh
./build/ir4c -t msx2 -o out.com input.ir4       # 16-bit flat data + 16 KB Page 2 banked code (128 KB+ MSX2)
./build/ir4c -t msx2_24 -o out.com input.ir4    # 24-bit banked data + 16 KB Page 0 banked code (self-hosting)
```

- Fallback chains:
  - `-t msx2`: lib/msx2/ → lib/z80/ → lib/
  - `-t msx2_24`: lib/msx2_24/ → lib/msx2/ → lib/z80_24/ → lib/ (auto-loading lib/msx2_24/rt.ir4)

## 16-Bit Memory and Mapper Layout (-t msx2)

- Page 0 (`$0000..$3FFF`): Permanently mapped MSX-DOS 2 TPA (direct BDOS `$0005`, `RDSLT` `$000C`, `CALSLT` `$001C`, IM 1 `$0038`, CLI tail `$0080`, and Bank 0 resident stub at `$0100`)
- Pages 0+1 (`$0100..$7FFF`): ~31.75 KB contiguous flat RAM for Bank 0 stub, `pinned` code, `icall` veneers, `data`, `var` BSS, and heap (`__heap_start`..`$8000`)
- Page 2 (`$8000..$BFFF`): 16 KB code bank window switched via `PUT_P2` (up to 127 banks via `ALL_SEG`/`FRE_SEG`; skipped completely when code fits in Bank 0)
- Page 3 (`$C000..($0006)`): Dedicated hardware `SP` stack growing downward from `(($0006) & $FF00)`

## 24-Bit Memory and Mapper Layout (-t msx2_24)

MSX-DOS 2 extended BIOS memory mapper routines (`ALL_SEG`, `FRE_SEG`, `PUT_P0`, `PUT_P1`, `PUT_P2` queried via `$FFCA` `DE=$0402`) manage 16 KB segments across all four Z80 pages:

- Page 0 (`$0000..$3FFF`): 16 KB code bank window (`$0040..$3FFF`, up to 127 code banks = ~2 MB of code). Every code bank segment carries a 3-byte IM 1 `$0038` stub (`JP $C024`) jumping to the pinned Page 3 interrupt vector so MSX-DOS 2 / BIOS `KEYINT` (`JIFFY`, `KEYBUF`, `H.TIMI`) continues uninterrupted while code banks are mapped. MSX-DOS 2 BDOS (`$0005`) and Main ROM `CALSLT` (`$001C`) calls temporarily map the original TPA Page 0 segment (`orig_p0`) via pinned `__msx_bdos` and `__msx_bios` trampolines.
- Pages 1+2 (`$4000..$BFFF`): 32 KB contiguous sliding 24-bit data window mapped on demand by `__rt_materialize` / `__rt_mat_vp` (`vpage` into Page 1, `vpage + 1` into Page 2). Virtual 24-bit data/BSS/heap starts at `$010000` (`vpage 4` onward, up to 4 MB), while `vpage 0` maps `orig_p0` (`$0080` CLI tail) and `vpage 3` maps `orig_p3` (stack locals and MSX BIOS system variables).
- Page 3 (`$C000..$FFFF`): Pinned Bank 0 packed upward from `$C000` with hardware `SP` initialized from `($0006)` growing downward:
  - `$C000..$C03F`: Entry jump, banking scratch, active page/bank shadows, saved mapper jumps (`PUT_P0`/`PUT_P1`/`PUT_P2`/`ALL_SEG`/`FRE_SEG`), `MSX_EXIT_VEC`, `MSX_ISR_VEC`, dynamic 24-bit `__heap_end` (`$C011`), 10-byte multi-value return scratch (`$C015`), and turboR/PAL flags
  - `$C080..$C0FF`: 128-byte code-bank-to-segment table (`code_tbl`)
  - `$C100..$C1FF`: Page-aligned `vpage_to_seg[256]` virtual-to-mapper segment table
  - `$C200..$C31F`: 96-entry return-bank stack (`rstack`)
  - `$C320+`: Boot/exit stub, pinned runtime helpers from lib/msx2/rt.ir4, and compiler math helpers

All mapper segments allocated via `ALL_SEG` are freed via `FRE_SEG` on normal return or `sysexit`, and original TPA pages (`orig_p0`, `orig_p1`, `orig_p2`) are restored before terminating via MSX-DOS 2 `_TERM` (`$62`).

## turboR Acceleration

At startup, the boot stub reads Main ROM `$002D` via `RDSLT` (`$000C`). On MSX turboR (`$002D >= 3`), it queries `GETCPU` (`$0183`) and enables R800 DRAM mode via `CHGCPU` (`$0180`, `A = $82`) automatically, restoring the previous CPU mode on exit.

## Companion Libraries

All standard companion modules are implemented in lib/msx2/ (with `i32` and IEEE-754 `fp32` in lib/z80_24/):

- Runtime (rt.ir4): Auto-loaded pinned Bank 0 implementations of `__rt_map_code_bank`, `__rt_bank_ret`, `__rt_far_enter`, `__rt_bank_call`, `__rt_icall`, `__rt_materialize`, `__rt_mat_vp`, `__rt_bcopy`, `__msx_bdos`, and `__msx_bios`
- Memory and Strings (memory.ir4, string.ir4): Unpinned 1-page src (Page 1 `$4000..$7FFF`) / 1-page dst (Page 2 `$8000..$BFFF`) `memcpy`, `memcmp`, and `strcmp0`, plus unpinned `memfill`, `memscan`, and `strlen0`, requiring zero pinned Bank 0 RAM
- Console and Terminal (stdio.ir4, terminal.ir4): Direct V9938 SCREEN 0 WIDTH 80 (80x24) console using `R#7` for normal text (matching screen background) and solid `R#12` via `R#13 = $F0` for contrasting highlight/chrome colors and block cursor, preserving pre-existing MSX-DOS 2 screen contents on entry and syncing `CSRX`/`CSRY` on exit, with direct MSX BIOS `KEYBUF` (`$FBF0..$FC17`) keyboard input
- File I/O (file.ir4): Native MSX-DOS 2 file handle (`_OPEN`, `_CREATE`, `_CLOSE`, `_ENSURE`, `_READ`, `_WRITE`, `_SEEK`, `_DELETE`, `_RENAME`) and directory (`_FFIRST`, `_FNEXT`, `_GETCD`) I/O with shared 2 x 512-byte buffering (`__fsbuf.ir4`)
- System (system.ir4, sysexec.ir4): Monotonic `JIFFY` (`$FC9E`) millisecond clock (auto-detecting 50 Hz PAL vs. 60 Hz NTSC from Main ROM `$002B`), MSX-DOS 2 CLI arguments (`PROGRAM` + `$0080`), `_GENV` environment variables (`sysenv`), dynamic `__heap_end`, cleanup-safe `sysexit`, and synchronous `.com`/`.com`+`.bin` child execution (`sysexec`) via `_FORK`/`_DEFAB`/`_JOIN` with Page 3 snapshot and heap segment release/re-acquire
- Graphics, Tiles, Sprites, Sound, and Joystick (graphics.ir4, tile.ir4, sprite.ir4, sound.ir4, joystick.ir4): V9938 SCREEN 8 (256x212 8-bpp GRB332) with hardware `HMMV` fills, native V9938 SCREEN 5 (256x212 4-bpp 32x26) tilemaps with 256 offscreen VRAM tiles, 9-bit RGB333 palette, and hardware `HMMM`/`HMMV` blits, dynamic 1/2-plane Sprite Mode 2 (up to 32 hardware 16x16 sprites, 80 RAM-backed images, `sprdepth = 2`: 1 slot for <= 1 color/scanline, 2 slots with `CC=0` for 2 colors or `CC=1` color-OR for 3 colors), 3-channel AY-3-8910 PSG audio, and 2 PSG joystick ports plus PPI keyboard-as-joystick

## Running and Testing in openMSX

Manual interactive runs:

```sh
openmsx -machine Boosted_MSX2_EN -ext msxdos2 -diska /path/to/dir
openmsx -machine Panasonic_FS-A1GT -diska /path/to/dir
```

Automated test runner (`tools/run_msx2.py` + `make test-msx2`):

- Place stock MSX-DOS 2.20 (`MSXDOS2.SYS` and `COMMAND2.COM`) in `~/.openMSX/share/msxdos2/` (override via `MSXDOS2_DIR`) for MSX2 machines (`Boosted_MSX2_EN -ext msxdos2`).
- Place MSX-DOS 2.31+/2.44 (`MSXDOS2.SYS` and `COMMAND2.COM`) in `~/.openMSX/share/msxdos244/` (override via `MSXDOS2_TURBOR_DIR`) for MSX turboR (`Panasonic_FS-A1GT`).

```sh
make test-msx2
make test-msx2-sysexec
make test-msx2-selfhost
make test-msx2 MSX2_MACHINE=Boosted_MSX2_EN
make test-msx2 MSX2_MACHINE=Panasonic_FS-A1GT MSX2_TESTS="fib core i32"
```

## Self-Hosting ir4c and PASTA/80 on MSX2

`make msx2` cross-compiles `ir4c` through LCC (`-target=ir4/16x24`) into `build/msx2/ir4c.com` + `build/msx2/IR4C.BIN` (requires >= 1 MB RAM mapper since `IR4C.BIN` is ~458 KB before heap). For full on-device Pascal self-hosting, HD staging, and benchmarks, see [Self-Hosted PASTA/80 on MSX2 / MSX turboR](../../frontend/pasta80/msx2.md). Automated end-to-end verification of the staged HD package:

```sh
python3 tools/run_msx2.py --pkg-selftest params
python3 tools/run_msx2.py --pkg-selftest all --timeout 6000
```
