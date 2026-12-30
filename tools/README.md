# IR4(th) Runtime & Assembly Tooling

This directory contains tooling to synchronize in-place assembly inside `.ir4` `code` blocks and generate relocatable runtime headers (`src/`).

## `sync_asm.py` — In-Place `\\` Assembly Synchronizer

Synchronizes structured `\\` assembly comments inside `.ir4` `code ... end` blocks with their left-hand machine-code byte and relocation tokens (`0xNN:i8`, `<off>:ar`, `<off>:as`, `& <sym>`) and updates the closing `end \\ <4-hex>` FNV-1a verification tag.

### Usage

```sh
python3 tools/sync_asm.py                  # sync any out-of-date lib/**/*.ir4 files
python3 tools/sync_asm.py --check          # fail with exit status 1 if any file is out of sync
python3 tools/sync_asm.py --force          # re-assemble all \\ blocks even when hashes match
```

### How Synchronization & Verification Work

- Top-level `\\ ...` lines in a `.ir4` file define file-scoped assembly equates prepended to every `code` block in that file.
- Inside `code <target> <name> ( ... ) ... end`, lines with `\\ <asm>` act as the assembly source of truth:
  - `6502` / `c64` / `sim65`, `x16` (`65C02`), and `65816` / `x16gs` assemble via `ca65` + `ld65` (with `.p816`, `.smart`, `.a16`, `.i16` enabled on 65816).
  - `z80` / `cpm` / `zx81` assemble via `z80asm`.
  - `ez80` / `agon` assemble via `ez80-clang` + `ez80-ld` + `ez80-objcopy`.
- **Two-pass relocation detection:** Each `code` block is assembled at two distinct origins, stack addresses (`STACK`), and symbol bases (`var`, `data`, and function names in the file), emitting `0xNN:i8` for fixed bytes, `<off>:ar` for block-relative 16-bit addresses, `<off>:as` for 6502 software-stack addresses (`STACK+n,X`), and `& <sym>` for `var`, `data`, or function symbol addresses.
- **Two-layer staleness protection:**
  1. `Makefile` runs `tools/sync_asm.py --since build/.asm_sync` automatically before building or running tests.
  2. `ir4c` itself computes the same 16-bit FNV-1a mix over `\\` lines and raw code tokens and rejects any `code` block whose `end \\ <4-hex>` tag is missing or stale. When hashes match, neither `ir4c` nor `sync_asm.py` requires external assemblers to be installed.

## Floating-Point & VM Runtime Generators

Regenerate runtime headers and re-verify `.ir4` `code` libraries via `make rt` (or per-target with `make rt-ez80`, `make rt-6502`, `make rt-rv32`, `make rt-m68k`, `make rt-web`):

- `ez80/gen_ez80_rt.py` — AgDev `libagon.a` → `src/backend/ez80_rt.h` (requires `ez80-none-elf-as`/`ld`/`objcopy` + `libagon.a`)
- `6502/gen_wozfp.py` — `tools/6502/wozfp.asm` → `src/backend/6502_wozfp.h` (requires `ca65` + `ld65`)
- `rv32/gen_rv32_fp.py` — `tools/rv32/rv32_fp.c` → `src/backend/rv32_fp.h` (requires `riscv64-elf-gcc` / `riscv32` toolchain)
- `web/gen_web_vm.py` — `tools/web/ir4vm.js` → `src/plat_web_vm.h`
- `rt_util.py` — Shared relocation-diffing and C header helpers

## `stage_pkg.py` & `publish_pkgs.py` — Unified Self-Hosted Target Packager & Publisher

`stage_pkg.py` builds and stages the self-hosted IR4(th) + PASTA/80 toolchain (`ir4c`, `dolce`, `pasta80`, `pano`, `tela`, `selftest`, `README.txt`, libraries, RTL, test suites, and curated examples) into `build/<target>-fs/` and `build/pasta80-<target>.zip`:

```sh
make agon-pkg    # -> build/agon-fs/ + build/pasta80-agon.zip
make amiga-pkg   # -> build/amiga-fs/ + build/pasta80-amiga.zip
make atari-pkg   # -> build/atari-fs/ + build/pasta80-atari.zip
make msx2-pkg    # -> build/msx2-fs/ + build/pasta80-msx2.zip
make x16gs-pkg   # -> build/x16gs-fs/ + build/pasta80-x16gs.zip
make zxnext-pkg  # -> build/zxnext-fs/ + build/pasta80-zxnext.zip
```

`publish_pkgs.py` rebuilds all 6 packages (or a subset) and publishes them to a single GitHub Release (defaulting to the rolling `preview` prerelease):

```sh
make pkgs                                  # build & verify all 6 zips (--dry-run)
make publish-preview                       # build & upload all 6 zips to `preview`
python3 tools/publish_pkgs.py agon zxnext  # rebuild & refresh specific targets
python3 tools/publish_pkgs.py --tag v0.1.0 # cut a versioned release
```

### Release Checklist

Prerequisites: `agondev` (in `PATH` or `~/opt/agondev/bin`), Free Pascal (`fpc`), `lcc` (`./lcc/build/rcc`), and GitHub CLI (`gh auth status` signed in).

1. Ensure both `pasta84/` and `IR4th` have clean working trees and are pushed to `origin` (otherwise release notes record `-dirty` and the rolling `preview` tag will not advance to an unpushed `HEAD`).
2. Run `make pkgs` to rebuild host `ir4c`, host `pasta84/pasta80`, and all 6 `build/pasta80-<target>.zip` archives and review the dry-run summary.
3. Run `python3 tools/publish_pkgs.py --skip-build` (or `make publish-preview` to build and upload in one step) to create or refresh the `preview` prerelease (`--clobber` updates existing assets and notes in place).
4. For a milestone snapshot, pass `--tag vX.Y.Z` (`--no-prerelease` is automatic when the tag does not contain `pre`).

## `emulators.py` & `run_emu.py` — Emulator Discovery & Interactive Launcher

`emulators.py` provides shared, machine-independent emulator discovery and capability verification (preferring patched ZEsarUX `local-dev` and W65C816 `-gs`-capable `x16emu` builds, and honoring `ZESARUX_EMU`, `X16_EMU`, `X16_ROM`, `AGON_EMU`, `OPENMSX`, `MSXDOS2_DIR`, `MSXDOS2_TURBOR_DIR`, `FS_UAE`, `HATARI`, `X64SC`, `TNYLPO`, `SIM65`, `QEMU_RV32`, and `QEMU_M68K`). It is shared by `run_emu.py`, `run_x16.py`, `run_msx2.py`, `m68k/run_amiga.py`, and `pasta84/selftest.py`.

`run_emu.py` launches targets interactively at real hardware speed and prints emulator health diagnostics:

```sh
python3 tools/run_emu.py --doctor                         # check all emulators and patches
python3 tools/run_emu.py zxnext --ide                     # boot staged IDE (or pass a file path)
python3 tools/run_emu.py amiga examples/spheres.ir4       # compile and boot a single program
```
