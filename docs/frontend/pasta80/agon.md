# Self-Hosted PASTA/80 IDE on Agon

This guide covers running the self-hosted Pascal edit-compile-run loop directly on Agon Light / Console8 or in fab-agon-emulator.

"Preview" Video: https://www.youtube.com/watch?v=LHqlATYfPNA&list=PLQKhMXcXxjVY

## Basic Setup

Before setting up the on-device IDE, follow [README.md](README.md) to build the host tools and verify cross-compilation for Agon with hello.pas:

```sh
./pasta84/pasta84.sh -t agon pasta84/examples/hello.pas
```

Run the resulting hello.bin in fab-agon-emulator or on Agon hardware to confirm your Agon target setup works.

## Additional Prerequisite

- [agondev](https://github.com/pcawte/agondev) (with `agondev-config` in PATH or `~/opt/agondev/bin`) — needed to cross-compile ir4c for Agon.

## 3. Build the On-Agon Toolchain

From the IR4th repository root:

```sh
# 1. On-Agon IR4(th) compiler -> build/ir4c_agon.bin
make agon

# 2. Resident $B0000 MOSlet chain-loader -> pasta84/ide/dolce.bin
./build/ir4c -t agon -b 0xB0000 -o pasta84/ide/dolce.bin pasta84/ide/dolce.ir4

# 3. Full-screen text editor -> pasta84/ide/pano.bin
./pasta84/pasta84.sh --release -t agon pasta84/ide/pano.pas

# 4. On-Agon Pascal compiler -> pasta84/pasta80.bin
./pasta84/pasta84.sh --release -t agon pasta84/pasta80.pas

# 5. On-Agon selftest runner -> pasta84/selftest.bin
./pasta84/pasta84.sh --release -t agon pasta84/selftest.pas
```

## Stage the Agon SD Card

Copy the binaries and runtime libraries onto your Agon SD card (or an emulator SD directory such as build/agon-sd):

```text
/mos/dolce.bin        <- pasta84/ide/dolce.bin
/bin/pano.bin         <- pasta84/ide/pano.bin
/bin/pasta80.bin      <- pasta84/pasta80.bin
/bin/selftest.bin     <- pasta84/selftest.bin
/bin/ir4c.bin         <- build/ir4c_agon.bin
/pasta84/rtl/         <- pasta84/rtl/
/pasta84/tests/       <- pasta84/tests/   (for dolce --selftest)
/lib/                 <- lib/
```

For quick testing, copy pasta84/examples/ onto the SD card as well.

## Running the IDE

From the MOS prompt:

```text
dolce hello.pas
```

`dolce` stays resident in `$B0000` MOSlet space and launches `pano` and compiled binaries at `$40000`. See [ide.md](ide.md) for editor keybindings (`^B`, `^R`, `^O`, `^K`/`^U`, `^X`), `--errfile PANO.ERR`, `--wait`, and `--selftest`.

Note that this is still pretty slow at the moment -- we might be able to squeeze a few seconds,
but please don't expect too much.

## Test Results

Via `dolce --selftest` (or `dolce --selftest <suite>`) in `fab-agon-emulator` at 18.432 MHz:

```text
======================================
Results of PASTA/80 version 1.00 tests
======================================

                            Agon ---> Agon

   Tests    Cases   Passed   Failed PASTA/80     ir4c      Run    Total
-------- -------- -------- -------- -------- -------- -------- --------
    core     1572     1551       21   138.8s    29.6s     4.1s   172.5s
    heap       26       26        0     9.9s     4.0s     2.3s    16.2s
   files      194      194        0    54.3s    13.5s    20.4s    88.2s
    more       49       45        4    16.8s     2.8s     0.6s    20.2s
  params        6        6        0     2.8s     2.0s     0.0s     4.8s
   sound        4        4        0     2.5s     2.8s     4.5s     9.8s
overlays       32       32        0    13.4s     3.2s     0.0s    16.6s
-------- -------- -------- -------- -------- -------- -------- --------
   Total     1883     1858       25   238.5s    57.9s    31.9s   328.3s

                             [  FAIL  ]
```

(`heap`, `files`, `params`, `sound`, and `overlays` pass 100%; `core` and `more` fail only the 24-bit `Integer` size/overflow assertions, matching host-compiled Agon results.)

## Performance Progression

| Date       | PASTA/80 |   ir4c |   Run |  Total | Notes |
| ---        | ---      |   ---: |  ---: |   ---: | --- |
| 2026-11-28 |   386.5s | 111.9s | 33.2s |        | |
| 2026-11-29 |   263.5s |  65.8s | 33.1s | 362.4s | Dependency hack |
| 2026-11-29 |   264.3s |  67.2s | 33.5s | 365.0s | 32-bit `heap.ir4` + `--verbose`/`--errfile` |
| 2026-12-13 |   237.2s |  57.8s | 31.9s | 326.9s | `dolce.ir4` chain-loader (19 KB at `$B0000`) + user-space `selftest.bin` |
| 2026-12-13 |   238.5s |  57.9s | 31.9s | 328.3s | Backported PASTA/80 improvements |

