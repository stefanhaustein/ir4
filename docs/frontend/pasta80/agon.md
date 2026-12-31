# Self-Hosted PASTA/80 IDE on Agon

This guide covers running the self-hosted Pascal edit-compile-run loop directly on Agon Light / Console8 or in fab-agon-emulator.

## Download and Install

- [pasta84-agon.zip (rolling preview)](https://github.com/stefanhaustein/IR4th/releases/download/preview/pasta84-agon.zip) — see [preview release notes](https://github.com/stefanhaustein/IR4th/releases/tag/preview)

Unzip pasta84-agon.zip to extract the agon-fs/ directory, then install or launch it directly:

- **Agon hardware (SD card):** Copy the contents of agon-fs/ (mos/, bin/, lib/, pasta84/, examples/) to the root of your Agon SD card. Keep dolce.bin in /mos/ and ir4c.bin, pasta80.bin, pano.bin, tela.bin, and selftest.bin in /bin/.
- **fab-agon-emulator:** Point the emulator directly at the extracted folder:

```sh
fab-agon-emulator --scale integer --sdcard agon-fs
```

## Running the IDE

From the MOS prompt:

```text
dolce                               (opens /examples/hello.pas)
dolce /examples/graphics/boing.pas  (open a specific Pascal file)
dolce /examples/ir4/spheres.ir4     (open an IR4th example)
dolce --selftest                    (run on-device PASTA/80 compiler tests)
```

Inside pano, press `^R` to save, compile, and run, `^B` to compile only, `^L` to browse examples/ (opening a .tga file launches the tela sprite editor), and `Esc` for the menu bar. See [ide.md](ide.md) for the full list of editor shortcuts, `--errfile PANO.ERR`, `--wait`, and `--selftest`.

dolce stays resident in `$B0000` MOSlet space and launches pano and compiled binaries at `$40000`. Note that on-device compilation is still fairly slow at the moment -- we might be able to squeeze a few seconds, but please don't expect too much.

## Building from Source

The steps below are only needed if you want to build or modify the Agon toolchain from a Git checkout instead of using the prebuilt zip above.

### Prerequisites and Cross-Compilation

Follow [README.md](README.md) to build the host tools, and install [agondev](https://github.com/pcawte/agondev) (with agondev-config in PATH or ~/opt/agondev/bin) to cross-compile ir4c for Agon.

Verify cross-compilation for Agon with hello.pas:

```sh
./pasta84/pasta84.sh -t agon pasta84/examples/hello.pas
```

Run the resulting hello.bin in fab-agon-emulator or on Agon hardware to confirm your Agon target setup works.

### Build and Stage

From the IR4th repository root:

```sh
make agon-pkg
```

This builds build/agon/ir4c.bin, build/agon/dolce.bin, pasta80.bin, pano.bin, tela.bin, and selftest.bin, and stages a ready-to-copy SD directory in build/agon-fs/ (plus build/pasta84-agon.zip) with the following layout:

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

