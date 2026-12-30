# Agon Light / Console8 (`-t agon`)

## Download

Prebuilt self-hosted PASTA/80 & IR4(th) package (dolce, ir4c, pasta80, pano, tela, libraries, RTL, examples):

- [pasta84-agon.zip (rolling preview)](https://github.com/stefanhaustein/IR4th/releases/download/preview/pasta84-agon.zip) — see [preview release notes](https://github.com/stefanhaustein/IR4th/releases/tag/preview) and the [Agon IDE guide](../../frontend/pasta80/agon.md)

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

- **Graphics (`lib/agon/graphics.ir4`):** Uses VDP VDU `22` (mode), `18` (color), `25` (`PLOT` pixel/line/fillrect).
- **Modes:** Supports Agon VDP modes `8` (`320×240×6`), `9–11` (`320×240` 4/2/1-bpp), `1–2` (`512×384`), `0`/`4` (`640×480`), `12` (`320×200×6`), `16` (`640×240×6`).
- **`gfxrgb`:** Maps `0..255` RGB to Agon's default 16-color VGA palette (`0..15`, where `15` = bright white and `8` = dark gray) for 4/6-bpp modes, plus 1-bpp and 2-bpp handling.
- **Running in fab-agon-emulator:** Use `python3 tools/run_emu.py agon examples/spheres.ir4` or `python3 tools/run_emu.py agon --ide` (defaults to `--scale integer` and resolves `firmware/mos_platform.bin` + `firmware/vdp_platform.so`). Manually, place `out.bin` on the emulated SD card alongside `autoexec.txt`, then run `fab-agon-emulator --scale integer --mos <fw>/mos_platform.bin --vdp <fw>/vdp_platform.so --sdcard <dir>` (or `SDL_AUDIODRIVER=dummy` for silent headless runs).

## Native APIs

- [agon/mos](../../lib/agon/mos.md) — Direct Agon MOS and FatFS bindings (`require "agon/mos.ir4"`).

## Running `ir4c` Natively on Agon

You can build the Agon-only `ir4c` binary (~165 KB) and stage the full SD package using `agondev`:

```sh
make agon       # builds build/agon/ir4c.bin + build/agon/dolce.bin
make agon-pkg   # stages full SD tree in build/agon-fs/ + build/pasta84-agon.zip
```

- Copy the contents of `build/agon-fs/` to the root of the Agon SD card (`/mos/dolce.bin`, `/bin/*.bin`, `/lib/`, `/pasta84/`, `/examples/`), or pass `build/agon-fs/` directly as `--sdcard` in `fab-agon-emulator` (see [../../frontend/pasta80/agon.md](../../frontend/pasta80/agon.md) for IDE setup and self-hosted PASTA/80 benchmark results: 1894/1895 assertions passing in 145.7s at 18.432 MHz).
- Compile on Agon at the MOS prompt:
  ```sh
  load /bin/ir4c.bin
  run . -t agon -I /lib -o /out.bin /examples/hello.ir4
  load /out.bin
  run
  ```
