# AmigaOS (-t amiga)

32-bit AmigaOS HUNK executable platform (`src/platform/amiga.c`) targeting the Motorola 68000 (`-t m68k`).

## Download

Prebuilt self-hosted PASTA/80 & IR4(th) package (Amiga 1200 / 68EC020+; Start_IDE, dolce, ir4c, pasta80, pano, tela, libraries, RTL, examples):

- [pasta84-amiga.zip (rolling preview)](https://github.com/stefanhaustein/IR4th/releases/download/preview/pasta84-amiga.zip) — see [preview release notes](https://github.com/stefanhaustein/IR4th/releases/tag/preview) and the [Amiga IDE guide](../../frontend/pasta80/amiga.md)

## Compiler Flags

```sh
./build/ir4c -t amiga -o out_amiga input.ir4
```

- **Target / Platform:** `-t amiga` (implies `-t m68k`, platform name `"amiga"`)
- **Output format:** AmigaOS `HUNK_HEADER` / `HUNK_CODE` / `HUNK_DATA` / `HUNK_RELOC32` executable, verified with `tools/m68k/check_hunk.py`.
- **Fallback chain:** `lib/amiga/` → `lib/m68k/` → `lib/`

## Companion Libraries (`lib/amiga/`)

- **Console & Terminal (`stdio.ir4`, `terminal.ir4`):** Amiga `dos.library` standard I/O and raw/ANSI console support.
- **System & Heap (`system.ir4`, `heap.ir4`):** AmigaOS `sysargc` / `sysargv` CLI parsing, `sysexit`, and `exec.library` dynamic heap (`AllocMem` / `FreeMem` / `AvailMem`) with automatic cleanup on exit.
- **File I/O (`file.ir4`):** `dos.library` file and directory operations (`fsopen`, `fsread`, `fswrite`, `fsseek`, `fspos`, `fssize`, `fsdelete`, `fsrename`, `fsdir*`, `fsmkdir`, `fsrmdir`).

## Native APIs

Direct AmigaOS library bindings (available via `require "amiga/<name>.ir4"`):

- [amiga/exec](../../lib/amiga/exec.md) — `exec.library` (`OpenLibrary`, `CloseLibrary`, `AllocMem`, `FreeMem`, `AvailMem`, `Wait`)
- [amiga/dos](../../lib/amiga/dos.md) — `dos.library` (`Open`, `Close`, `Read`, `Write`, `Seek`, `Lock`, `Examine`, `ExNext`, `Execute`, etc.)
- [amiga/gfx](../../lib/amiga/gfx.md) — `graphics.library` (`SetAPen`, `Move`, `Draw`, `RectFill`, `WritePixel`, `ReadPixel`, `WaitTOF`, etc.)
- [amiga/intuition](../../lib/amiga/intuition.md) — `intuition.library` (`OpenScreen`, `CloseScreen`, `OpenWindow`, `CloseWindow`, `GetMsg`, `ReplyMsg`, etc.)

## Running & Testing in `fs-uae`

```sh
make test-m68k          # m68k backend codegen unit tests
make test-amiga         # build Amiga binaries and validate HUNK structure
make test-amiga-emu     # run 8 runtime tests in fs-uae (A500)
```

## Self-Hosting `ir4c` on AmigaOS

`make amiga` compiles the C89 `ir4c` sources through LCC (`-target=ir4/32`) and builds `build/amiga/ir4c`:

```sh
make amiga               # builds build/amiga/ir4c
make test-amiga-selfhost # runs on-device ir4c and PASTA/80 self-host checks in fs-uae (A1200)
```

- **CLI stack:** Set `Stack 32768` (or `Stack 65536`) before running `ir4c` or `pasta80` on AmigaOS (the default 4 KB shell stack is too small).
- **CPU model:** C/IR4 programs (including `build/amiga/ir4c`) run on A500 (68000). PASTA/80 and Pascal programs with unpadded records require A1200 (68EC020); see [../../frontend/pasta80/amiga.md](../../frontend/pasta80/amiga.md).
