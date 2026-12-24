# IR4(th) -- Portable Assembly for the Rest of Us

**IR4(th)** is a minimal, statically typed, monomorphic concatenative intermediate language designed for retro-computing CPUs and constrained embedded systems.

The architecture is structured around three tiers of targets:

- **8-bit execution targets (Z80, 6502):** Code generation for classic 64 KB machines (CP/M, ZX81, ZX Spectrum, Commodore 64, Commander X16).
- **24-bit retro host & toolchain targets (eZ80, W65C816, Z80-24):** 24-bit addressing for expanded retro systems (Agon Light / Console8, Commander X16GS, ZX Spectrum Next) capable of hosting full toolchains, compilers, and IDEs directly on retro hardware.
- **32-bit targets (m68k, RISC-V RV32IM):** Flat 32-bit addressing for classic 32-bit systems (Amiga, Atari ST) and modern minimalistic hardware (RISC-V).

Furthermore, IR4(th) includes native ARM64 executables (`-t macos`, `-t linux`) and a built-in bytecode VM (`bc`) for fast host-side development, web demos and verification.

IR4(th) programs are compiled via a 2-pass direct machine-code compiler (`ir4c`, written in strict C89) with reachability dead-code elimination.

IR4(th) is aimed at language builders as a compiler backend target rather than a language for writing applications directly. While it is expressive enough for hand-written tests and demos, high-level features such as structs, arrays, or records are intentionally out of scope and left to frontend languages.

### Where to Start

- **Want to write and run retro programs?** Try the [Live Web IDE](https://stefanhaustein.github.io/ir4/web/ide.html), or get started with [PASTA/80 (Pascal)](docs/frontend/pasta80/README.md) (including self-hosted retro IDEs) or [LCC (C89)](docs/frontend/lcc/README.md).
- **Building a compiler or language frontend?** Start with the [Frontend Quickstart](docs/frontend/README.md) (project layout, minimal RTL, and host/simulator test loop), then see the [Fibonacci Walkthrough](docs/examples/fib.md), [Lowering Guide](docs/lowering.md), and [Language Spec](docs/spec.md).

This project is based on [hi5](https://github.com/stefanhaustein/hi5), an earlier IR stack language prototype implemented in KMP with Z80 support motivated by [Pasta80](https://github.com/pleumann/pasta80).

## Relation to WebAssembly

IR4(th) fills a niche similar to WebAssembly (Wasm) — a statically typed, monomorphic stack-based intermediate representation — simplified to fit 8-bit and constrained retro targets:

- **Target-native widths:** Rather than mandating 32/64-bit integers, 64 KB linear-memory pages, and IEEE 754 floats, IR4(th) scales its default word (`:i`), address (`:a`), and float (`:f`) types to the target CPU (such as 16-bit or 24-bit addresses and `binary32`/`wozfp` floats), with explicit `:i32` available where needed.

- **Bare-metal access vs. sandbox:** Wasm runs in a sandboxed VM with imported host APIs; IR4(th) targets bare metal with direct flat-memory loads/stores and `extern` bindings.

- **Minimal text format and direct emission:** Instead of Wasm's binary module sections, validation rules, and strictly structured control flow, IR4(th) is a simple Forth-like text IR supporting both structured blocks (`if`, `begin`/`while`/`repeat`) and unstructured jumps (`jmp`, `jz`, `jtab`).

- **Batteries included:** While Wasm leaves runtime libraries and I/O bindings to the host environment, IR4(th) ships with a minimal portable runtime library (`lib/`) covering memory/heap, math, stdio, files, graphics, and sound across its targets so language frontends can get up and running immediately.

- **Stepping stone to Wasm:** Because IR4(th) shares Wasm's core model — a statically typed, monomorphic stack IR with local variables, structured control flow, and flat-memory access — frontends targeting IR4(th) can later add or switch to a Wasm backend with minimal structural changes.


## Examples

Hello world:

```forth
require "stdio.ir4"

data msg
  "Hello, world!\n" 0:i8
end

fn main ( -> :i )
  msg type0
  0
end
```

Recursion:

```forth
fn fib ( n :i -> :i )
  n 2 < if n return then
  n 1 - fib n 2 - fib +
end
```

See [docs/examples/fib.md](docs/examples/fib.md) for a full end-to-end walkthrough (IR4(th) → Z80 and m68k assembly), [examples/](examples/) for standalone programs, and [tests/](tests/) for the full test suite.


## Building & Testing

```sh
make              # Build build/ir4c (C89)
make test         # Compile tests for Z80, 6502, ARM64 and run native host tests
make test-rv32    # Build QEMU virt ELF32 binaries and run them via qemu-system-riscv32 (if installed)
make test-6502    # Build sim65 binaries and run them via sim65 (if installed)
make test-65816   # Build W65C816 binaries and run them in the built-in sim65816 simulator
make test-x16gs   # Run X16GS library tests and self-hosted ir4c.prg builds in x16emu -gs (if installed)
make test-z80     # Build CP/M .com binaries and run them via tnylpo (if installed)
make test-ez80    # Build Agon MOS binaries and run them via fab-agon-emulator (if installed)
make test-web     # Build 32-bit Web VM binaries and run them via Node.js or JavaScriptCore
make agon         # Cross-compile self-hosted build/ir4c_agon.bin via agondev
make x16gs        # Cross-compile self-hosted build/x16gs/ir4c.prg via LCC (ir4/16x24)
make zxnext       # Cross-compile self-hosted build/zxnext/ir4c.nex via LCC (ir4/16x24)
```

## Usage

Compile with `ir4c`:

```sh
./build/ir4c [-t z80|z80_24|ez80|6502|65816|m68k|arm64|macos|linux|rv32|bc|bc32|cpm|cpm-ovl|zx81|spectrum|zxnext|agon|sim65|sim65816|x16gs|c64|x16|x16-cart|amiga|atari|virt|virt-m68k|obj|web|web-js] [-b hex_addr] [-o out.bin] [-I dir] [-O0|-O1] [--platform name] [--zp hex_addr] [--stack-zp hex_addr[:init_x]] [--no-stack-zp] [--compact|--no-compact|--auto-compact] [--rebuild] [--progress] <input.ir4>
```

Pass `-I dir` (repeatable) to add library search directories ahead of the built-in `lib/` directory.


## Architectures & Platforms

- **[6502](docs/target/6502/README.md)** (-t 6502, configurable `--zp`, `--stack-zp`, `--no-stack-zp`, `--compact`)
  - [c64](docs/target/c64/README.md) (-t c64) — Commodore 64 PRG
  - sim65 (-t sim65) — cc65 simulator
  - [x16](docs/target/x16/README.md) (-t x16, -t x16-cart) — Commander X16 PRG and banked CRT cartridges
- **[65816](docs/target/65816/README.md)** (-t 65816) — W65C816 native mode (16-bit word, 24-bit flat address)
  - sim65816 (-t sim65816) — built-in 24-bit W65C816 simulator
  - [x16gs](docs/target/x16gs/README.md) (-t x16gs) — Commander X16GS SuperRAM executables
- **ARM64** (-t arm64, -t macos, -t linux) — AArch64 machine code and native macOS/Linux executables
- **Bytecode VM & Web** (-t bc, -t bc32, -t web, -t web-js) — 64-bit host stack VM and 32-bit JavaScript/HTML5 Canvas + WebAudio VM (`-t web`, `-t web-js`, `-t bc32`)
- **[eZ80](docs/target/ez80/README.md)** (-t ez80)
  - [agon](docs/target/agon/README.md) (-t agon) — Agon Light / Console8 24-bit ADL MOS executables
- **[m68k](docs/target/m68k/README.md)** (-t m68k) — Motorola 68000 (32-bit big-endian)
  - [amiga](docs/target/amiga/README.md) (-t amiga) — AmigaOS HUNK executables
  - atari (-t atari) — Atari ST GEMDOS `.tos` executables
- **RISC-V RV32IM** (-t rv32)
  - obj (-t obj) — relocatable ELF32 object files (linking extern symbols and libgcc soft-float)
  - virt (-t virt) — standalone QEMU virt ELF32
- **[Z80 & Z80-24](docs/target/z80/README.md)** (-t z80, -t z80_24)
  - [cpm](docs/target/cpm/README.md) (-t cpm, -t cpm-ovl) — CP/M COM executables (and overlaid binaries)
  - spectrum (-t spectrum) — Sinclair ZX Spectrum 48K `.tap` tape images
  - [zx81](docs/target/zx81/README.md) (-t zx81) — Sinclair ZX81 `.p` snapshots
  - [zxnext](docs/target/zxnext/README.md) (-t zxnext) — Sinclair ZX Spectrum Next 24-bit banked `.nex` executables

If your favourite obscure platform is missing, please file an issue or send a PR
(if the backend needs changes that are not isolated to the backend, please
always file an issue first).

`ir4c` enables `-O1` optimizations by default (toggleable with `-O0`), including reachability dead-code elimination, constant folding, power-of-2 strength reduction, immediate/compare-branch lowering, and on-demand runtime embedding. These reflect the current 2-pass stack-oriented compiler rather than a limit of IR4(th) itself — the typed, monomorphic IR leaves plenty of headroom for future backends (such as register-allocating emitters).


## Frontends

- **[PASTA/80 (Pascal)](docs/frontend/pasta80/README.md)** — Classic Pascal compiler frontend targeting IR4(th) (forked from [PASTA/80](https://github.com/pleumann/pasta80)), supporting Commodore 64, Commander X16, Agon Light, CP/M, ZX81, and ARM64 JIT.
- **[LCC (C89)](docs/frontend/lcc/README.md)** — Example integration of an IR4(th) backend into [LCC 4.2](https://github.com/stefanhaustein/lcc), supporting 16-, 16x24-, 32-, and 64-bit IR4(th) targets.

If you have added IR4(th) as a backend somewhere, please file an issue and I'll link it here.


## Companion Library

IR4(th) includes a companion library resolved via `require` along a platform → architecture → generic fallback chain (`lib/<platform>/` → `lib/<arch>/` → `lib/`):

- **Core System & Runtime** ([stdio](docs/lib/stdio.md), [file](docs/lib/file.md), [system](docs/lib/system.md), [memory](docs/lib/memory.md), [string](docs/lib/string.md), [heap](docs/lib/heap.md), [math](docs/lib/math.md), [i32](docs/lib/i32.md)) — Official frontend-facing primitives covering console I/O, files, CLI args, clock, dynamic memory, and math.
- **Retro Hardware & Demo Extensions** ([terminal](docs/lib/terminal.md), [graphics](docs/lib/graphics.md), [sprite](docs/lib/sprite.md), [sound](docs/lib/sound.md), [joystick](docs/lib/joystick.md)) — Optional, minimal-footprint abstractions intended for portable tests and demos rather than a full-featured platform SDK.

See [docs/lib/README.md](docs/lib/README.md) for the full reference.


## Repository Layout

- [src/](src/) — Compiler frontend, code buffer, and target backends
- [ref/](ref/) — Unoptimized single-pass RV32IMF reference compiler in classic Pascal ([ir4p.pas](ref/ir4p.pas))
- [lib/](lib/) — Companion library and platform overrides
- [examples/](examples/) — Standalone example programs
- [tests/](tests/) — Cross-target test suite and negative compiler tests in [tests/errors/](tests/errors/)
- [tools/](tools/) — Relocatable runtime generators and developer tools
- [docs/](docs/) — Platform documentation and screenshots


## Demos, Videos and Screenshots

| Cross-Platform Demos ([▶YT](https://www.youtube.com/watch?v=o5TX4K9Wk3c&list=PLQKhMXcXxjVY)) | PASTA/80 / IDE ([▶YT](https://www.youtube.com/watch?v=yoWveGKHaEY&list=PLXoIoe0Ru2-Y)) | Live Web Demos ([Browser](https://stefanhaustein.github.io/ir4/)) |
|---|---|---|
| <a href="https://www.youtube.com/playlist?list=PLQKhMXcXxjVY"><img src="docs/img/spheres_x16.png" alt="IR4(th) Cross-Platform Demos" width="260"></a> | <a href="https://www.youtube.com/playlist?list=PLXoIoe0Ru2-Y"><img src="docs/img/pasta_ide.png" alt="PASTA/80 & Retro IDEs" width="260"></a> | <a href="https://stefanhaustein.github.io/ir4/"><img src="docs/img/web_ide.png" alt="Live Web Demos" width="260"></a> |

### By Platform

| Sysinfo ([sysinfo.ir4](examples/sysinfo.ir4)) | Julia Set ([julia.ir4](examples/julia.ir4)) | TV Test Card ([testcard.ir4](examples/testcard.ir4)) |
|---|---|---|
| **Amiga** | | [Boing / IDE video](https://www.youtube.com/watch?v=wr6gIPY-0tI&list=PLQKhMXcXxjVY) |
| <img src="docs/img/sysinfo_amiga.png" alt="Amiga sysinfo" width="260"> | <img src="docs/img/julia_amiga.png" alt="Amiga Julia" width="260"> | <img src="docs/img/testcard_amiga.png" alt="Amiga testcard" width="260"> |
| **Atari ST** | | [TT Wire3D / IDE video](https://www.youtube.com/watch?v=k8im-Fr-m1g) |
| <img src="docs/img/sysinfo_atari.png" alt="Atari ST sysinfo" width="260"> | <img src="docs/img/julia_atari.png" alt="Atari ST Julia" width="260"> | <img src="docs/img/testcard_atari.png" alt="Atari ST testcard" width="260"> |
| **Agon** | | [Boing / IDE video](https://www.youtube.com/watch?v=5mdOous_GC0&list=PLQKhMXcXxjVY) |
| <img src="docs/img/sysinfo_agon.png" alt="Agon sysinfo" width="260"> | <img src="docs/img/julia_agon.png" alt="Agon Julia" width="260"> | <img src="docs/img/testcard_agon.png" alt="Agon testcard" width="260"> |
| **Commander X16** | [Spheres video](https://www.youtube.com/watch?v=o5TX4K9Wk3c&list=PLQKhMXcXxjVY) | [X16GS Boing / IDE video](https://www.youtube.com/watch?v=ooRzTndsuRI&list=PLQKhMXcXxjVY) |
| <img src="docs/img/sysinfo_x16.png" alt="Commander X16 sysinfo" width="260"> | <img src="docs/img/julia_x16.png" alt="Commander X16 Julia" width="260"> | <img src="docs/img/testcard_x16.png" alt="Commander X16 testcard" width="260"> |
| **Commodore 64** | [Spheres video](https://www.youtube.com/watch?v=KEt1LSIXp0I&list=PLQKhMXcXxjVY) | |
| <img src="docs/img/sysinfo_c64.png" alt="C64 sysinfo" width="260"> | <img src="docs/img/julia_c64.png" alt="C64 Julia" width="260"> | <img src="docs/img/testcard_c64.png" alt="C64 testcard" width="260"> |
| **CP/M** | | |
| <img src="docs/img/sysinfo_cpm.png" alt="CP/M sysinfo" width="260"> | <img src="docs/img/julia_cpm.png" alt="CP/M Julia" width="260"> | — |
| **Terminal (ANSI half-blocks)** | | |
| <img src="docs/img/sysinfo_arm64.png" alt="ARM64 ANSI sysinfo" width="260"> | <img src="docs/img/julia_arm64.png" alt="ARM64 ANSI Julia" width="260"> | <img src="docs/img/testcard_ansi.png" alt="ANSI terminal testcard" width="260"> |
| **Web (32-bit bytecode VM)** | [Live Spheres Demo](https://stefanhaustein.github.io/ir4/web/spheres.html) | [Live Web IDE](https://stefanhaustein.github.io/ir4/web/ide.html) |
| <img src="docs/img/sysinfo_web.png" alt="Web sysinfo" width="260"> | <img src="docs/img/julia_web.png" alt="Web Julia" width="260"> | <img src="docs/img/testcard_web.png" alt="Web testcard" width="260"> |
| **ZX81** | | |
| <img src="docs/img/sysinfo_zx81.png" alt="ZX81 sysinfo" width="260"> | <img src="docs/img/julia_zx81.png" alt="ZX81 Julia" width="260"> | — |
| **ZX Spectrum** | | |
| <img src="docs/img/sysinfo_spectrum.png" alt="ZX Spectrum sysinfo" width="260"> | <img src="docs/img/julia_spectrum.png" alt="ZX Spectrum Julia" width="260"> | <img src="docs/img/testcard_spectrum.png" alt="ZX Spectrum testcard" width="260"> |
| **ZX Spectrum Next** | [Spheres video](https://www.youtube.com/watch?v=2Sv9iFDl2Xk&list=PLQKhMXcXxjVY) | [Boing video](https://www.youtube.com/watch?v=B5Q3BkNnWXY&list=PLQKhMXcXxjVY) |
| <img src="docs/img/sysinfo_zxnext.png" alt="ZX Spectrum Next sysinfo" width="260"> | <img src="docs/img/julia_zxnext.png" alt="ZX Spectrum Next Julia" width="260"> | <img src="docs/img/testcard_zxnext.png" alt="ZX Spectrum Next testcard" width="260"> |


## Acknowledgments

Thanks to [Jörg Pleumann](https://github.com/pleumann) and [David Given](https://cowlark.com) for help and inspiration.


## License

Licensed under the **GNU General Public License v3.0 or later (GPLv3+)** with a compiled-output exception and a separate notice for the third-party 6502 float runtime (`wozfp`). See [LICENSE](LICENSE) (and [GPLv3](GPLv3) for the full GPLv3 text).
