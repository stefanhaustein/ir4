# Self-Hosted PASTA/80 on MSX2 / MSX turboR

This guide covers building and running the self-hosted ir4c, PASTA/80 Pascal compiler, and dolce / pano IDE on MSX2, MSX2+, and MSX turboR under MSX-DOS 2 (`-t msx2`, 24-bit banked Z80 / R800) on real hardware or in openMSX.

## Download

Prebuilt MSX2 / MSX turboR package (DOLCE.COM, .COM/.BIN toolchain pairs, lib/, pasta84/rtl/, pasta84/tests/, examples/, and README.txt):

- [pasta84-msx2.zip (rolling preview)](https://github.com/stefanhaustein/IR4th/releases/download/preview/pasta84-msx2.zip) — see [preview release notes](https://github.com/stefanhaustein/IR4th/releases/tag/preview)

Copy the contents of msx2-fs/ onto an MSX-DOS 2 hard disk / SD partition (or pack into an IDE disk image with `tools/run_msx2.py --make-hd`), then run `DOLCE` in `MODE 80`.

## RAM and CPU Requirements

- **Memory mapper (>= 1 MB RAM):** The full on-device edit-compile-run toolchain (DOLCE.COM -> PANO.COM -> PASTA80.COM -> IR4C.COM) requires at least 1 MB of MSX-DOS 2 primary mapper RAM (such as `Boosted_MSXturboR_with_IDE`, `Boosted_MSX2_EN`, or an expanded MSX2/turboR), since IR4C.BIN is ~458 KB before compiler heap.
- **turboR R800 acceleration:** On MSX turboR, the `-t msx2` boot stub automatically switches to R800 DRAM mode via `CHGCPU` (`$0180`) and restores the previous CPU mode on exit. Standard 3.58 MHz MSX2 machines are supported as well, though on-device compilation is significantly slower.
- **Storage (>= 2 MB):** The full staged package (including libraries, RTL, tests, and 51 examples) is ~2.0 MB, so full-package runs use a Sunrise IDE / Nextor / SD hard disk image rather than a 720 KB floppy.

## Basic Setup

Before setting up the on-device toolchain, follow [README.md](README.md) to build the host tools and verify cross-compilation for MSX2 with hello.pas:

```sh
./pasta84/pasta84.sh -t msx2 pasta84/examples/hello.pas
```

Run the resulting hello.com in openMSX (see [../../target/msx2/README.md](../../target/msx2/README.md)) or on MSX2 hardware to confirm your MSX-DOS 2 setup works.

## Build and Stage the On-MSX2 Toolchain

From the IR4th repository root:

```sh
make msx2-pkg
```

This builds build/msx2/ir4c.com (+ IR4C.BIN), build/msx2/dolce.com, PASTA80.COM (+ PASTA80.BIN), PANO.COM (+ PANO.BIN), TELA.COM (+ TELA.BIN), and SELFTEST.COM (+ SELFTEST.BIN), and stages the MSX-DOS 2 directory in build/msx2-fs/ (plus build/pasta84-msx2.zip):

```text
DOLCE.COM                  <- build/msx2/dolce.com (inline resident chain-loader)
PANO.COM, PANO.BIN         <- IDE editor
TELA.COM, TELA.BIN         <- V9938 SCREEN 8 sprite editor
PASTA80.COM, PASTA80.BIN   <- on-device Pascal compiler
SELFTEST.COM, SELFTEST.BIN <- selftest runner
IR4C.COM, IR4C.BIN         <- on-device IR4(th) compiler
pasta84/rtl/               <- pasta84/rtl/     (*.ir4 and *.pas)
pasta84/tests/             <- pasta84/tests/   (for DOLCE --selftest)
lib/                       <- lib/*.ir4, lib/z80/*.ir4, lib/z80_24/*.ir4, lib/msx2/*.ir4
examples/                  <- curated Pascal and IR4th examples (incl. sphere.tga)
```

To pack build/msx2-fs/ together with MSX-DOS 2 (`MSXDOS2.SYS` and `COMMAND2.COM`) into a bootable 16 MB Sunrise IDE hard disk image for openMSX:

```sh
python3 tools/run_msx2.py --make-hd build/msx2/pasta84-msx2.dsk
openmsx -machine Boosted_MSXturboR_with_IDE -hda build/msx2/pasta84-msx2.dsk
```

(Or on MSX2 with Sunrise IDE: `openmsx -machine Boosted_MSX2_EN -ext ide -hda build/msx2/pasta84-msx2.dsk`.)

## Running the IDE

From the MSX-DOS 2 prompt (in `MODE 80`):

```text
DOLCE                           (opens examples/hello.pas)
DOLCE examples/basics/fibo.pas  (or pass a specific file)
```

DOLCE.COM stays resident across child builds and runs via lib/msx2/sysexec.ir4: before launching a child `.COM` (or streaming `.COM` + `.BIN`), it releases its unused heap mapper segments, snapshots Page 3 (`$C000..MSX_MAIN_SP`) into a mapper segment, isolates child file handles with `_FORK` (`$60`) / `_JOIN` (`$61`), and catches child `_TERM` (`$62`) via a 256-byte `_DEFAB` (`$63`) trampoline at `($0006)`.

See [ide.md](ide.md) for editor keybindings (`^B`, `^R`, `^O`, `^K`/`^U`, `^X`), `--errfile PANO.ERR`, `--wait`, and `--selftest`.

## Running the Self-Test

From the MSX-DOS 2 prompt:

```text
DOLCE --selftest
DOLCE --selftest params
```

Or run the automated headless Sunrise IDE HD test via openMSX:

```sh
python3 tools/run_msx2.py --pkg-selftest params
python3 tools/run_msx2.py --pkg-selftest all --timeout 6000
```

## Test Results

Benchmarks are cold-started from a freshly staged `make msx2-pkg` HD image (no pre-existing .i4o caches). Via `DOLCE --selftest` in openMSX (`Boosted_MSXturboR_with_IDE`, R800 DRAM mode, 60 Hz `JIFFY` timer):

```text
======================================
Results of PASTA/80 version 1.00 tests
======================================

                            MSX2 ---> MSX2

   Tests    Cases   Passed   Failed PASTA/80     ir4c      Run    Total
-------- -------- -------- -------- -------- -------- -------- --------
     ops      432      432        0    66.7s   272.0s     5.8s   344.5s
   types      621      621        0    63.6s   119.3s     3.9s   186.8s
    ctrl      357      357        0    68.0s   135.9s    16.7s   220.6s
    text      223      223        0    64.3s   164.9s    18.0s   247.2s
    heap       26       26        0    19.0s    44.7s    15.4s    79.1s
   files      194      194        0    74.9s   259.7s    20.9s   355.5s
  params        6        6        0     7.1s    29.9s     0.8s    37.8s
   sound        4        4        0     6.4s    38.4s     5.3s    50.1s
overlays       32       32        0    20.7s    51.3s     1.1s    73.1s
-------- -------- -------- -------- -------- -------- -------- --------
   Total     1895     1895        0   390.7s  1116.1s    87.9s  1594.7s

                             [  PASS  ]
```

## Performance Progression

| Date       | PASTA/80 |    ir4c |   Run |   Total | Notes |
| ---        |     ---: |    ---: |  ---: |    ---: | --- |
| 2026-12-28 |   390.7s | 1116.1s | 87.9s | 1594.7s | First full 9-suite cold selftest baseline (openMSX `Boosted_MSXturboR_with_IDE`, R800 DRAM, 1895/1895 passed) |
