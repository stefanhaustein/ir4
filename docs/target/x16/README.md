# Commander X16 (-t x16)

16-bit cell / 16-bit address 65C02 platform targeting the Commander X16 (src/platform/x16.c), using 8 KB High RAM code banking at `$A000..$BFFF` (via `$00`) to keep Low RAM free for data, BSS, and heap while leaving KERNAL ROM mapped at `$C000..$FFFF`.

## Compiler Flags

```sh
./build/ir4c -t x16 -o out.prg input.ir4
```

- Target and platform: `-t x16` (implies `-t 6502`, platform name x16)
- Base address: `0x0801` (BASIC `10 SYS 2061` autostart `.prg`)
- Output format: single self-contained `.prg` when Bank 0, initialized data, and packed High RAM code banks fit below `$9F00`; automatically switches to a ~275-byte `.prg` loader plus `<STEM>.BIN` sidecar for larger binaries
- Fallback chain: lib/x16/ → lib/6502/ → lib/

## Memory Layout

- Zero Page:
  - `default_zp`: `0x7C`
  - `default_stack_zp`: `0x22..0x5A` (override with `--stack-zp` or `--no-stack-zp`)
  - `tmp`: `0x02..0x03`
- Golden RAM (`$0400..$07FF`):
  - `$0400..$04FF`: free
  - `$0500..$05FF`: [IR4A argument mailbox](../README.md#ir4a-argument-mailbox) (`sysargc` / `sysargv`), preserved across both inline and streaming `.prg` boot
  - `$0600..$07FF`: used transiently at boot by the streaming `.prg` loader (`$0600..$07FD` + 2-byte length scratch at `$07FE..$07FF`), then free at runtime
- Low RAM (`$0801..$9EFF`, ~37.7 KB, `ram_top` / `bfp` = `0x9F00`):
  - Bank 0 resident stub (~225 B), `__bank_call` trampoline, `pinned` words, runtime helpers, and Bank 0 function-pointer veneers
  - Initialized `data`, static `var` BSS, downward-growing recursive frame stack (`bfp`), and heap (`__heap_start` upward to `$9EFF`)
- High RAM (`$A000..$BFFF`, 8 KB banks via `$00`):
  - Bank `0` is left untouched for KERNAL
  - Banks `1..N` hold native 6502 code packed by the linker (up to 63 banks / 504 KB on stock 512 KB X16, or 255 banks / ~2 MB on 2 MB machines)
- ROM (`$C000..$FFFF`, `$01` untouched): KERNAL ROM remains permanently mapped across all code bank switches

## High RAM Code Banking

- Cross-bank calls (`__bank_call`): calls between High RAM banks (or from Bank 0 into a High RAM bank) go through 6-byte per-bank veneers (`JSR __bank_call; .byte bank; .word addr`). The Bank 0 trampoline saves `$00` on the hardware stack, switches `$00` to the target bank, calls the target without clobbering `X` (the data stack pointer), and restores `$00` on return.
- Indirect calls (`icall`): function pointers targeting banked functions resolve to Bank 0 veneers, keeping all `:a` pointers 16-bit.
- Oversized functions (>7.5 KB): non-`pinned`, non-`hot` IR4th functions whose native 6502 code exceeds the usable 8 KB bank budget are automatically re-emitted in compact bytecode VM form so they fit inside a High RAM bank without consuming Low RAM. Any `hot` or raw `code` component still exceeding 8 KB at link time is automatically pinned to Bank 0.
- Boot loaders:
  - Inline `.prg` mode: an ~117-byte unpacker appended after initialized data copies packed bank slices into High RAM banks `1..N`, restores the `$080D` entry jump, and jumps to the resident entry stub (which then zeroes BSS, reclaiming the temporary copy).
  - Streaming `.prg` + `<STEM>.BIN` mode: the `.prg` copies a ~215-byte loader into Golden RAM (`$0600..$07FD`) which streams Bank 0 + initialized data to `$0801` and High RAM banks `1..N` directly into `$A000..$BFFF` via KERNAL `MACPTR` (`$FF44`), leaving `$0500..$05FF` untouched.

## Companion Libraries

- Console and Terminal (lib/x16/stdio.ir4, lib/x16/terminal.ir4): Best-match ANSI `0..15` → PETSCII color codes, KERNAL `rawemit` (`$FFD2`) / `inkey` (`$FFE4`) / `termgoto` & `termx`/`termy` via `PLOT` (`$FFF0`), `termwidth`/`termheight` via `SCREEN` (`$FFED`), and `$80` verbatim `"` handling in `emit`.
- File I/O (lib/x16/file.ir4): CMDR-DOS file and directory I/O via KERNAL `SETLFS`/`SETNAM`/`OPEN`/`CHKIN`/`CKOUT`/`CHRIN`/`CHROUT`/`CLOSE`.
- Graphics (lib/x16/graphics.ir4):
  - Mode `128`: `320×240×8bpp` (VERA Mode `$80` via KERNAL `screen_mode` `$FF5F`)
  - Mode `1`: `160×120×8bpp` (VERA Mode `$80` with `DC_HSCALE`/`DC_VSCALE = 32`)
  - `gfxmode` programs VERA palette indices `16..231` (`$1FA20`) to a `6×6×6` RGB cube (`v * 3` per 4-bit channel) for `gfxrgb`.
  - `gfxfillrect` uses VERA `+1` (`$10`) auto-increment for rows and `+320` (`$E0`) auto-increment for `w = 1` vertical spans.
- System (lib/x16/system.ir4): KERNAL `RDTIM` millisecond clock (`sysmillis` / `syssleep`), `$0500..$05FF` `"IR4A"` command-line arguments (`sysargc` / `sysargv`), `__heap_end` (`$9F00`), and `.prg` `sysbinext`.
- Native APIs: [x16/kernal](../../lib/x16/kernal.md) — Direct Commander X16 KERNAL bindings (`require "x16/kernal.ir4"`).

## Running in x16emu

For small single-file `.prg` outputs:

```sh
x16emu -rom /path/to/rom.bin -prg out.prg -run
```

When a `<STEM>.BIN` sidecar is emitted alongside `out.prg`, place both files in the `-fsroot` directory:

```sh
x16emu -rom /path/to/rom.bin -fsroot /path/to/dir -prg out.prg -run
```
