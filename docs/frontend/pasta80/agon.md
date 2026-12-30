# Self-Hosted PASTA/80 IDE on Agon

This guide covers running the self-hosted Pascal edit-compile-run loop directly on Agon Light / Console8 or in fab-agon-emulator.

## Download

Prebuilt Agon Light / Console8 package (mos/dolce.bin, bin/, lib/, pasta84/rtl/, pasta84/tests/, examples/, and README.txt):

- [pasta80-agon.zip (rolling preview)](https://github.com/stefanhaustein/IR4th/releases/download/preview/pasta80-agon.zip) — see [preview release notes](https://github.com/stefanhaustein/IR4th/releases/tag/preview)

Copy the contents of agon-fs/ to the root of your Agon SD card (or pass agon-fs/ to `fab-agon-emulator --sdcard`), then run `dolce /examples/graphics/boing.pas` from the MOS prompt.

## Basic Setup

Before setting up the on-device IDE, follow [README.md](README.md) to build the host tools and verify cross-compilation for Agon with hello.pas:

```sh
./pasta84/pasta84.sh -t agon pasta84/examples/hello.pas
```

Run the resulting hello.bin in fab-agon-emulator or on Agon hardware to confirm your Agon target setup works.

## Additional Prerequisite

- [agondev](https://github.com/pcawte/agondev) (with agondev-config in PATH or ~/opt/agondev/bin) — needed to cross-compile ir4c for Agon.

## Build and Stage the On-Agon Toolchain

From the IR4th repository root:

```sh
make agon-pkg
```

This builds build/agon/ir4c.bin, build/agon/dolce.bin, pasta80.bin, pano.bin, tela.bin, and selftest.bin, and stages a ready-to-copy SD directory in build/agon-fs/ (plus build/pasta80-agon.zip) with the following layout:

```text
/README.txt           <- installation, MOS commands, and editor shortcuts
/mos/dolce.bin        <- build/agon/dolce.bin ($B0000 MOSlet)
/bin/pano.bin         <- build/agon/pano.bin
/bin/tela.bin         <- build/agon/tela.bin (sprite editor)
/bin/pasta80.bin      <- build/agon/pasta80.bin
/bin/selftest.bin     <- build/agon/selftest.bin
/bin/ir4c.bin         <- build/agon/ir4c.bin
/pasta84/rtl/         <- pasta84/rtl/
/pasta84/tests/       <- pasta84/tests/   (for dolce --selftest)
/lib/                 <- lib/*.ir4, lib/agon/*.ir4
/examples/            <- curated Pascal and IR4th examples
```

## Running the IDE

From the MOS prompt:

```text
dolce hello.pas
```

dolce stays resident in `$B0000` MOSlet space and launches pano and compiled binaries at `$40000`. See [ide.md](ide.md) for editor keybindings (`^B`, `^R`, `^O`, `^K`/`^U`, `^X`), `--errfile PANO.ERR`, `--wait`, and `--selftest`.

Note that this is still pretty slow at the moment -- we might be able to squeeze a few seconds,
but please don't expect too much.

## Test Results

Benchmarks are cold-started from a freshly staged `make agon-pkg` directory (no pre-existing .i4o caches). Via `dolce --selftest` (or `dolce --selftest <suite>`) in fab-agon-emulator at 18.432 MHz:

```text
======================================
Results of PASTA/80 version 1.00 tests
======================================

                            Agon ---> Agon

   Tests    Cases   Passed   Failed PASTA/80     ir4c      Run    Total
-------- -------- -------- -------- -------- -------- -------- --------
     ops      432      432        0    11.2s    12.9s     0.4s    24.5s
   types      621      621        0    10.8s     6.9s     0.2s    17.9s
    ctrl      357      357        0    12.0s     8.2s     3.1s    23.3s
    text      223      222        1    11.2s     8.6s     0.5s    20.3s
    heap       26       26        0     3.2s     3.4s     2.2s     8.8s
   files      194      194        0    12.4s    13.9s     5.7s    32.0s
  params        6        6        0     1.2s     2.2s     0.0s     3.4s
   sound        4        4        0     1.1s     2.9s     4.5s     8.5s
overlays       32       32        0     3.6s     3.4s     0.0s     7.0s
-------- -------- -------- -------- -------- -------- -------- --------
   Total     1895     1894        1    66.7s    62.4s    16.6s   145.7s

                             [  FAIL  ]
```

(ops, types, ctrl, heap, files, params, sound, and overlays pass 100%; text has 1 1-ULP float32 rounding mismatch in `Val('2.0E-02')` at line 653.)

## Performance Progression

| Date       | PASTA/80 |   ir4c |   Run |  Total | Notes |
| ---        |     ---: |   ---: |  ---: |   ---: | --- |
| 2026-11-28 |   386.5s | 111.9s | 33.2s |        | |
| 2026-11-29 |   263.5s |  65.8s | 33.1s | 362.4s | Dependency hack |
| 2026-11-29 |   264.3s |  67.2s | 33.5s | 365.0s | 32-bit heap.ir4 + `--verbose`/`--errfile` |
| 2026-12-13 |   237.2s |  57.8s | 31.9s | 326.9s | dolce.ir4 chain-loader (19 KB at `$B0000`) + user-space selftest.bin |
| 2026-12-13 |   238.5s |  57.9s | 31.9s | 328.3s | Backported PASTA/80 improvements |
| 2026-12-30 |    66.7s |  62.4s | 16.6s | 145.7s | Cold 9-suite baseline (`ops`/`types`/`ctrl`/`text` split + PASTA/80 & RTL optimizations; 1894/1895 passed) |

