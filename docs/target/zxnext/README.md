# ZX Spectrum Next (-t zxnext, -t zxnext_24)

ZX Spectrum Next platforms (`src/platform/zxnext.c`) emitting `.nex` v1.2 executables:

- `-t zxnext` (default 16-bit banked code): `be_z80` with Z80N hardware `MUL D,E`, 32 KB flat RAM at `$6000..$DFFF`, and an 8 KB code bank window at MMU7 (`$E000..$FFFF`, up to 127 banks / ~1 MB code). Works on 1 MB and 2 MB Nexts.
- `-t zxnext_24` (24-bit banked data & self-hosting): `be_z80_24` with 16 KB sliding data window (MMU4..5) and 16 KB code bank window (MMU6..7) for >64 KB flat data/heap and on-device `ir4c` + PASTA/80 self-hosting. For the prebuilt self-hosted IDE package and downloads, see [Self-Hosted PASTA/80 on ZX Spectrum Next](../../frontend/pasta80/zxnext.md).

## Compiler Flags

```sh
./build/ir4c -t zxnext -o out.nex input.ir4       # 16-bit flat data + 8 KB banked code (1 MB+ Next)
./build/ir4c -t zxnext_24 -o out.nex input.ir4    # 24-bit banked data + 16 KB banked code (self-hosting)
```

- Fallback chains:
  - `-t zxnext`: lib/zxnext/ → lib/z80/ → lib/
  - `-t zxnext_24`: lib/zxnext_24/ → lib/zxnext/ → lib/z80_24/ → lib/ (auto-loading lib/zxnext_24/rt.ir4)

## 16-Bit Memory and MMU Layout (-t zxnext)

- MMU0..1 (`$0000..$3FFF`): 48K ROM / ESXDOS (`RST $08`)
- MMU2 (`$4000..$5FFF`, Physical Page 10): 80x32 hardware tilemap (`$4000..$53FF`), 8x8 ROM font (`$5400..$57FF`), and pinned system area (`$5800..$5FFF`: 128-byte `code_tbl`, 96-entry `rstack`, `$5B00..$5BFF` ESXDOS scratch, `$5D00..$5E00` IM 2 vector table, 50 Hz frame counter `$5E04`, `__heap_end` `$5E08`, MMU7 shadow `$5E0D`, console cursor `$5E0E..$5E0F`, 230-byte `"IR4A"` mailbox `$5E1A..$5EFF`, exit vector `$5F76`, and 25-byte IM 2 ISR `$5F84`)
- MMU3..6 (`$6000..$DFFF`, Physical Pages 11, 4, 5, 0): 32 KB contiguous flat RAM for Bank 0 stub, `pinned` code, Bank 0 `icall` veneers, `data`, `var` BSS, heap (`__heap_start`..`$D800`), and hardware `SP` (`$DFFE` downward)
- MMU7 (`$E000..$FFFF`): 8 KB code bank window (`NEXTREG $57`, two 8 KB banks packed per 16 KB `.nex` bank)

## 24-Bit Memory and MMU Layout (-t zxnext_24)

The Z80N runs at 28 MHz with 8 KB MMU slots (`NEXTREG $50..$57`) arranged into contiguous windows:

- MMU0..1 (`$0000..$3FFF`): 48K ROM / ESXDOS / NextZXOS (`RST $08`)
- MMU2 (`$4000..$5FFF`, Physical Page 10): 80x32 hardware tilemap text mode (`$4000..$53FF`: 5,120-byte 2-byte/cell tilemap via `NEXTREG $6E = $00`; `$5400..$57FF`: 128 x 8-byte 1-bpp font tiles via `NEXTREG $6F = $14`, populated from 48K ROM `$3D00`)
- MMU3 (`$6000..$7FFF`, Physical Page 11): Pinned Bank 0 (always mapped)
  - `$6000..$6005`: Entry jump (`LD SP, $7AFE; JP entry`)
  - `$6006..$6197`: Resident banking scratch, 96-entry return-bank stack (`rstack`), and 108-byte code-bank-to-physical-page table (`code_tbl`)
  - `$6198+`: Boot stub, 25-byte IM 2 ISR source, pinned runtime helpers from lib/zxnext/rt.ir4, and any `pinned` user or library code
  - `$7AFE` (downward): Hardware `SP` data/call stack (scalar locals and parameters live directly on `SP` with zero MMU traffic; `:bytes` aggregate locals use static 24-bit BSS under `-O1` or a 48 KB 24-bit frame stack under recursion / `-O0`)
  - `$7B00..$7BFF`: 256-byte pinned ESXDOS bounce buffer
  - `$7C00..$7CFF`: Page-aligned `vpage_to_phys[256]` virtual-to-physical 8 KB page table
  - `$7D00..$7E00`: 257-byte IM 2 vector table (all `$7F` → `$7F7F`)
  - `$7E02..$7F7F`: Active MMU shadow state (`cur_vpage`, `cur_bank`, `cur_p0`, `cur_p1`), 50 Hz frame counter (`$7E04`), dynamic `__heap_end` (`$7E08`), shared 80x32 console cursor (`$7E0E..$7E0F`), 10-byte multi-value return scratch (`$7E10..$7E19`), 230-byte [IR4A argument mailbox](../README.md#ir4a-argument-mailbox) (`$7E1A..$7EFF`), `sysexec` handoff magic (`"NX"` at `$7F70`), child RAM ceiling (`$7F72`), and `sysexit` hook vector (`$7F76`)
  - `$7F84`: 25-byte 50 Hz IM 2 interrupt service routine
- MMU4..5 (`$8000..$BFFF`): 16 KB contiguous sliding 24-bit data window mapped on demand by `__rt_materialize` (`$008000+` = virtual page 4 onward, spanning up to ~768 KB on 1 MB Next or ~1,792 KB on 2 MB Next)
- MMU6..7 (`$C000..$FFFF`): 16 KB contiguous code bank window (up to 107 code banks; cross-bank calls go through 6-byte veneers into pinned Bank 0 trampolines; temporarily borrowed as a second 16 KB data window by `memcpy`, `memcmp`, and `__rt_bcopy`, then restored)

## Companion Libraries

All standard companion modules are implemented in lib/zxnext/ (with `i32` and IEEE-754 `fp32` in lib/z80_24/):

- Runtime (rt.ir4): Auto-loaded pinned Bank 0 implementations of `__rt_materialize`, `__rt_bcopy`, `__rt_map_code_bank`, `__rt_bank_ret`, `__rt_far_enter`, `__rt_bank_call`, and `__rt_icall`
- Console and Terminal (stdio.ir4, terminal.ir4): 80x32 hardware tilemap text (`NEXTREG $6B = $C9`, 640x256, 8x8 48K ROM font in `$5400..$57FF`) with 16 foreground x 8 background ANSI RGB332 palette pairs, attribute-inversion software cursor (preserved across `sysexec`), and Next keyboard scanning (`$FE` matrix + extended NextREGs `$B0`/`$B1`)
- File I/O (file.ir4): ESXDOS / NextZXOS `RST $08` file and directory I/O via pinned bounce buffer
- Memory (memory.ir4): Bank-aware 24-bit `memfill` and `memscan` (unpinned, single MMU4..5 window), plus `memcpy` and `memcmp` borrowing MMU6..7 as a dual data aperture
- Graphics, Tiles, Sprites, Sound, and Joystick (graphics.ir4, tile.ir4, sprite.ir4, sound.ir4, joystick.ir4): Layer 2 256x192 8-bpp RGB332 graphics, native 40x32 4-bpp hardware tilemap (Bank 5 `$4000-$44FF` attribute-less map + reserved Bank 7 Page 14 256-slot tile definitions via `NEXTREG $6F = $80` and Tilemap Second Palette 9-bit RGB333), 128 hardware 16x16 4-bpp sprites, TurboSound 9-channel AY-3-8910 audio, and Kempston/keyboard input
- System and Child Execution (system.ir4, sysexec.ir4): 50 Hz IM 2 monotonic clock, `"IR4A"` CLI arguments, cleanup-safe `sysexit`, and in-RAM `.nex` v1.2 child execution (`sysexec`) saving 16 low-RAM pages into high physical RAM and restoring the parent on child exit

## Running in ZEsarUX

Full Next keyboard support (NextREG `$B0`/`$B1` extended keys) and ESXDOS file I/O (`F_WRITE`, `F_STAT`, `F_FSTAT`, `F_GETPOS`, `F_RMDIR`) require the patched ZEsarUX fork at [stefanhaustein/zesarux](https://github.com/stefanhaustein/zesarux) (`local-dev` branch). Clone it alongside this repository (`../zesarux`) or set `ZESARUX_EMU` to the built binary; verify discovery with `python3 tools/run_emu.py --doctor`.

Interactive launch helper:

```sh
python3 tools/run_emu.py zxnext examples/spheres.ir4
python3 tools/run_emu.py zxnext --ide
```

Manual ZEsarUX command line:

```sh
zesarux --noconfigfile --machine tbblue --joystickemulated None --allowturbotbbluerom \
  --tbblue-autoconfigure-sd-already-asked --enable-divmmc-paging \
  --enable-esxdos-handler --nex-no-automount-esxdos \
  --esxdos-root-dir /path/to/dir out.nex
```

## Self-Hosting ir4c and PASTA/80 on ZX Spectrum Next

`make zxnext` cross-compiles the C89 `ir4c` compiler through LCC (`-target=ir4/16x24`) into `build/zxnext/ir4c.nex` (and `build/zxnext/dolce.nex` when pasta84 is present):

```sh
make zxnext
```

Running the full on-device toolchain (`dolce.nex` → `pano.nex` → `pasta80.nex` → `ir4c.nex`) requires a 2 MB ZX Spectrum Next (1,792 KB RAM) so `dolce.nex` can launch `ir4c.nex` with room for parent snapshots and compiler heap; `dolce.nex` + `pano.nex` editing also runs on 1 MB (768 KB) Next configurations. For full on-device Pascal self-hosting, SD staging, and benchmarks, see [../../frontend/pasta80/zxnext.md](../../frontend/pasta80/zxnext.md).
