# Sinclair ZX81 (-t zx81)

## Compiler Flags

```sh
./build/ir4c -t zx81 -o out.p input.ir4
```

- Target / Platform: `-t zx81` (Tier 2; implies `-t z80`, platform name `"zx81"`)
- Base address: `$4091` (`16529`) inside `2 REM` (autostarted by `1 RAND USR VAL "16529"` at `$407D`)
- Fallback chain: lib/zx81/ -> lib/z80/ -> lib/

## Memory Layout

ZX81 hardware intercepts `M1` opcode fetches above `$7FFF` for ULA video generation, so compiled machine code and `D_FILE` must stay strictly below `$8000` (15.4 KB usable code in `$4091–$7CDF`).

- `$4009–$407C`: ZX81 system variables (`CDFLAG = $40` for SLOW mode, `NXTLIN = $407D` for autostart)
- `$407D–$4090`: Line 1 (`1 RAND USR VAL "16529"`) + Line 2 `REM` header
- `$4091+`: Compiled Z80 machine code inside `2 REM`
- After `2 REM`: Expanded `32x24` `D_FILE` (793 bytes, must end `<= $8000`), `VARS` (`$80`), initialized `data` + BSS, `E_LINE` (`$76, $80`), and heap up to `RAMTOP ($4004) - 1024`
- RAM requirement: 16 KB RAM pack (`$4000–$7FFF`); `data` / BSS / heap may extend past `$8000` on a 32 KB / 48 KB RAM pack as long as code + `D_FILE` stay below `$8000`

## Assumptions & Notes

- `IX`/`IY` preservation: The Z80 backend and shared Z80 primitives (lib/z80/memory.ir4, lib/z80/i32.ir4, lib/z80/fp32.ir4) preserve `IX`, `IY`, and shadow registers, keeping ZX81 SLOW-mode display interrupts intact.
- Clock & sleep (lib/zx81/system.ir4): `sysmillis` and `syssleep` use the ROM 50 Hz `FRAMES` down-counter at `$4034` (torn-read-safe 16-bit read with 15-bit wrap tracking into a monotonic 32-bit tick count, 20 ms/frame). `__heap_end` returns `RAMTOP ($4004) - 1024`.
- Console & Terminal (lib/zx81/stdio.ir4, lib/zx81/terminal.ir4): `32x22` text area (`termwidth = 32`, `termheight = 22`), ASCII -> ZX81 character set translation in `emit` (via ROM `RST $10`), `memcpy`/`memfill`-accelerated scrolling, in-place `D_FILE` `termclear`, and `keyavail`/`key` via `LAST_K` (`$4025`).
- Graphics (lib/zx81/graphics.ir4): `64x48` 1-bit pixel graphics in `D_FILE` using ZX81 `2x2` block-mosaic characters (`$00–$07` and `$80–$87`), with `gfxvsync` and `gfxticks` backed by `FRAMES` at `$4034`.
- Running in ZEsarUX:
  ```sh
  zesarux --noconfigfile --machine ZX81 --zx8081mem 16 --snap out.p
  ```
