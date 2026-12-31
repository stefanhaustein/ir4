# Agon Light / Console8 (`-t agon`)

For the prebuilt self-hosted PASTA/80 & IR4(th) IDE package and downloads, see [Self-Hosted PASTA/80 IDE on Agon](../../frontend/pasta80/agon.md).

## Compiler Flags

```sh
./build/ir4c -t agon -o out.bin input.ir4
```

- **Target / Platform:** `-t agon` (implies `-t ez80`, platform name `"agon"`)
- **Base address:** `0x40000` (MOS 24-bit ADL executable with `MOS` header at `+0x40`, `ADL = 1`)
- **Fallback chain:** `lib/agon/` → `lib/ez80/` → `lib/`

## Memory Layout

- **24-bit eZ80 ADL mode:** `JP entry` at `0x40000`, `MOS\0\1` header at `0x40040`, code + data + BSS + return stack following.
- **`main` signature:** 0 inputs, at most 1 output.
- **Float runtime:** Uses the embedded AgDev `float32` runtime when floating-point words are referenced.

## Assumptions & Notes

- **Graphics (lib/agon/graphics.ir4):** Uses VDP VDU `22` (mode), `18` (color), `25` (`PLOT` pixel/line/fillrect).
- **Tiles (lib/agon/tile.ir4):** Native 40×30 tilemap in Mode 8 (320×240, 64-color RGB222) using VDP 16-bit buffer bitmaps (`$E000–$E0FF` for defined slots, `$E100` shared checkerboard; disjoint from lib/agon/sprite.ir4 legacy 8-bit IDs `$FA00–$FAFF`) uploaded once in RGBA2222 format and blitted via batched `mos_puts` VDU commands.
- **Modes:** Supports Agon VDP modes `8` (`320×240×6`), `9–11` (`320×240` 4/2/1-bpp), `1–2` (`512×384`), `0`/`4` (`640×480`), `12` (`320×200×6`), `16` (`640×240×6`).
- **`gfxrgb`:** Maps `0..255` RGB to Agon's default 16-color VGA palette (`0..15`, where `15` = bright white and `8` = dark gray) for 4/6-bpp modes, plus 1-bpp and 2-bpp handling.
- **Running in fab-agon-emulator:** Use `python3 tools/run_emu.py agon examples/spheres.ir4` or `python3 tools/run_emu.py agon --ide` (defaults to `--scale integer` and resolves `firmware/mos_platform.bin` + `firmware/vdp_platform.so`). Manually, place `out.bin` on the emulated SD card alongside `autoexec.txt`, then run `fab-agon-emulator --scale integer --mos <fw>/mos_platform.bin --vdp <fw>/vdp_platform.so --sdcard <dir>` (or `SDL_AUDIODRIVER=dummy` for silent headless runs).

## Native APIs

- [agon/mos](../../lib/agon/mos.md) — Direct Agon MOS and FatFS bindings (`require "agon/mos.ir4"`).

## Running `ir4c` Natively on Agon

Build `build/agon/ir4c.bin` (~165 KB) with `agondev`:

```sh
make agon       # builds build/agon/ir4c.bin + build/agon/dolce.bin
```

Copy `build/agon/ir4c.bin` to `/bin/ir4c.bin` alongside `/lib/` (see [Self-Hosted PASTA/80 IDE on Agon](../../frontend/pasta80/agon.md) for the full staged SD package, IDE setup, and benchmarks), then compile at the MOS prompt:

```sh
load /bin/ir4c.bin
run . -t agon -I /lib -o /out.bin /examples/hello.ir4
load /out.bin
run
```
