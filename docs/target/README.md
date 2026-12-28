# IR4(th) Targets and Runtime Conventions

Per-target documentation lives in the subdirectories here:

- Architectures: [6502](6502/README.md), [65816](65816/README.md), [ez80](ez80/README.md), [m68k](m68k/README.md), [z80](z80/README.md)
- Platforms: [agon](agon/README.md), [amiga](amiga/README.md), [c64](c64/README.md), [cpm](cpm/README.md), [msx2](msx2/README.md), [x16](x16/README.md), [x16gs](x16gs/README.md), [zx81](zx81/README.md), [zxnext](zxnext/README.md)

## Support Tiers

Targets are grouped into three support tiers that set the bar for verification and compiler complexity:

- Tier 0 (Self-hosting): Builds and runs ir4c directly on target, with full library coverage and automated emulator verification.
- Tier 1 (Full): Full execution targets with broad library coverage and automated emulator verification, without self-hosting ir4c.
- Tier 2 (Constrained): Constrained or auxiliary targets verified by the compact tests/test_*.ir4 suite and demos (kept < ~14 KB on Z80 so they fit natively). Platform support stays strictly inside src/platform/ and lib/ with no shared compiler/backend hooks.

### Target Matrix

| Tier | Target | Flag | CPU / Width | Format / Memory | Notable Libraries | Verification |
| :---: | --- | --- | --- | --- | --- | --- |
| 0 | [Agon](agon/README.md) | `-t agon` | eZ80 ADL (24/24) | MOS `.bin` (512 KB) | file, gfx, joy, sound, sprite, sysexec | `make agon`, `make test-ez80`, `selftest.py -t agon` |
| 0 | [Amiga](amiga/README.md) | `-t amiga` | m68k (32/32) | AmigaOS HUNK | file, gfx, mouse, sound, sprite, sysexec | `make amiga`, `make test-amiga-selfhost`, `selftest.py -t amiga` |
| 0 | ARM64 | `-t macos` / `-t linux` | AArch64 (64/64) | Mach-O / ELF64 | file, mouse, sysexec | `make test`, `selftest.py -t arm64` |
| 0 | Atari ST | `-t atari` | m68k (32/32) | GEMDOS `.tos` | file, gfx, joy, mouse, sound, sysexec | `make atari`, `make test-atari`, `selftest.py -t atari` |
| 0 | [MSX2](msx2/README.md) | `-t msx2` | Z80-24 (16/24) | MSX-DOS 2 `.com` (banked) | file, gfx, joy, sound, sprite | `make msx2`, `make test-msx2`, `make test-msx2-selfhost` |
| 0 | Web VM | `-t web` / `-t bc32` | Bytecode (32/32) | `.bc` / JS bundle | file, gfx, joy, mouse, sound, sprite, sysexec | `make web`, `make test-web`, `selftest.py -t web` |
| 0 | [X16GS](x16gs/README.md) | `-t x16gs` | W65C816 (16/24) | `.prg` (SuperRAM) | file, gfx, joy, mouse, sound, sprite, sysexec | `make x16gs`, `make test-x16gs`, `selftest.py -t x16gs` |
| 0 | [ZX Next](zxnext/README.md) | `-t zxnext` | Z80N-24 (16/24) | `.nex` (banked) | file, gfx, joy, sound, sprite, sysexec | `make zxnext`, `selftest.py -t zxnext` |
| 1 | [C64](c64/README.md) | `-t c64` | 6502 (16/16) | `.prg` (64 KB) | file, gfx, joy, sound, sprite | `make test`, `selftest.py -t c64` |
| 1 | [CP/M](cpm/README.md) | `-t cpm` / `-t cpm-ovl` | Z80 (16/16) | `.com` (+ `.ovl`) | file, gfx | `make test-z80`, `selftest.py -t cpm` |
| 1 | RV32 virt | `-t virt` | RV32IM (32/32) | ELF32 (QEMU virt) | stdio, system | `make test-rv32`, `selftest.py -t virt` |
| 1 | Spectrum | `-t spectrum` | Z80 (16/16) | `.tap` (48 KB) | gfx, joy, sound | `make test-examples`, `selftest.py -t spectrum` |
| 1 | [X16](x16/README.md) | `-t x16` | 65C02 (16/16) | `.prg` (High RAM banked) | file, gfx, joy, mouse, sound, sprite | `make test-x16`, `selftest.py -t x16` |
| 2 | sim65 | `-t sim65` | 6502 (16/16) | cc65 simulator binary | stdio, system | `make test-6502` |
| 2 | [ZX81](zx81/README.md) | `-t zx81` | Z80 (16/16) | `.p` (16 KB / 48 KB) | gfx, stdio, system, terminal | `tests/test_*.ir4` in ZEsarUX |

Raw CPU / object targets (`-t z80`, `-t z80_24`, `-t ez80`, `-t 6502`, `-t 65816`, `-t m68k`, `-t rv32`, `-t obj`, `-t arm64`, `-t bc`, `-t virt-m68k`) are Tier 2 building blocks verified through `make test` and their hosted platform targets above.

## IR4A Argument Mailbox

Targets whose host OS or BASIC loader does not pass a native `argv` vector use an in-memory `"IR4A"` argument mailbox populated by a launcher (such as `sysexec`, a BASIC harness, or an on-target shell) before starting the program and read by `sysargc` / `sysargv` (lib/system.ir4).

### Binary Layout

| Offset | Size | Field | Description |
| --- | --- | --- | --- |
| `0` | 4 B | `magic` | ASCII `"IR4A"` (`$49 $52 $34 $41`). Any other value means no arguments are present. |
| `4` | 1 B | `argc` | Unsigned argument count (`0..255`, including index `0`; `sysexec` and self-hosted `ir4c` cap at 32). |
| `5` | up to `size - 5` B | `strings` | `argc` consecutive NUL-terminated ASCII strings (`argv[0]`, `argv[1]`, ...). |

Conventions and bounds:

- Index `0` is the program name slot, matching POSIX `argv[0]`. Launchers that do not supply a program name store an empty string (`$00` at offset `5`) and place user arguments starting at index `1`.
- When `magic` does not match `"IR4A"`, `sysargc` returns `0` and `sysargv` returns `-1`.
- `sysargv` scans sequentially from offset `5` and refuses to read past `base + size`. Out-of-range indices (`idx < 0` or `idx >= argc`), `max < 0`, or truncated mailboxes return `-1`.
- Launchers should invalidate the mailbox after a child exits (or before running an interactive program without arguments) by clearing byte `0` to `$00` (e.g. `POKE $0500,0` on Commander X16 / X16GS).

### Per-Target Locations

| Target | Address Range | Total Size | String Payload | Reader / Writer |
| --- | --- | --- | --- | --- |
| `-t x16` | `$0500..$05FF` (Golden RAM) | 256 B | 251 B (`$0505..$05FF`) | lib/x16/system.ir4 |
| `-t x16gs` | `$00:0500..$00:05FF` (Bank 0 Golden RAM) | 256 B | 251 B (`$00:0505..$00:05FF`) | lib/x16gs/system.ir4, lib/x16gs/sysexec.ir4, src/ir4c.c (`IR4_HOST_X16GS`) |
| `-t zxnext` | `$7E1A..$7EFF` (Pinned Bank 0 / MMU3) | 230 B | 225 B (`$7E1F..$7EFF`) | lib/zxnext/system.ir4, lib/zxnext/sysexec.ir4 |

### Example Payload

Passing three user arguments `TIC`, `TAC`, `TOE` with an empty `argv[0]` (`argc = 4`):

```text
49 52 34 41  04  00  54 49 43 00  54 41 43 00  54 4F 45 00
I  R  4  A   4   ""  T  I  C  \0  T  A  C  \0  T  O  E  \0
```
