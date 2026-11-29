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

# 2. Resident $B0000 MOSlet launcher -> pasta84/ide/mcp.bin
./pasta84/pasta84.sh --release -t agon -b 0xB0000 pasta84/ide/mcp.pas

# 3. Full-screen text editor -> pasta84/ide/pano.bin
./pasta84/pasta84.sh --release -t agon pasta84/ide/pano.pas

# 4. On-Agon Pascal compiler -> pasta84/pasta80.bin
./pasta84/pasta84.sh --release -t agon pasta84/pasta80.pas
```

## Stage the Agon SD Card

Copy the binaries and runtime libraries onto your Agon SD card (or an emulator SD directory such as build/agon-sd):

```text
/mos/mcp.bin          <- pasta84/ide/mcp.bin
/bin/pano.bin         <- pasta84/ide/pano.bin
/bin/pasta84.bin      <- pasta84/pasta80.bin
/bin/ir4c.bin         <- build/ir4c_agon.bin
/pasta84/rtl/         <- pasta84/rtl/
/lib/                 <- lib/
```

For quick testing, copy pasta84/examples/ onto the SD card as well.

## Running the IDE

From the MOS prompt:

```text
mcp hello.pas
```

mcp stays resident in $B0000 MOSlet space and launches pano at $40000. Inside pano:

- **^B** — Save and compile (Pascal or IR4th, by file extension)
- **^R** — Save, compile, and run the resulting binary at $40000
- **^O** — WriteOut (save file)
- **^K / ^U** — Cut / uncut line
- **^X** — Exit pano back to MOS

mcp passes `--errfile PANO.ERR` to both pasta84 and ir4c. If compilation fails, the compiler writes the error location and message to PANO.ERR, and mcp re-opens pano with the cursor positioned at the error and the message in the status bar. When a file is loaded, the status bar also shows the free heap memory.

`mcp --wait hello.pas` pauses after each build (successful or not) until a key is pressed, so the compiler output can be read before returning to pano.

Note that this is still pretty slow at the moment -- we might be able to squeeze a few seconds,
but please don't expect too much.

## Test Results

Via `mcp --selftest` (or `mcp --selftest <suite>`) in `fab-agon-emulator` at 18.432 MHz:

```text
======================================
Results of PASTA/80 version 1.00 tests
======================================

                           Agon ---> Agon

   Tests     Cases    Passed    Failed  PASTA/80      ir4c       Run     Total
--------  --------  --------  --------  --------  --------  --------  --------
    core      1572      1551        21    157.0s     31.4s      5.2s    193.6s
    heap        26        26         0     11.0s      5.0s      2.2s     18.2s
   files       194       194         0     58.7s     15.1s     20.2s     94.0s
    more        49        45         4     17.6s      4.0s      1.2s     22.8s
  params         6         6         0      2.7s      3.5s      0.1s      6.3s
   sound         4         4         0      2.4s      3.8s      4.5s     10.7s
overlays        32        32         0     14.9s      4.4s      0.1s     19.4s
--------  --------  --------  --------  --------  --------  --------  --------
   Total      1883      1858        25    264.3s     67.2s     33.5s    365.0s

                             [  FAIL  ]
```

(`heap`, `files`, `params`, `sound`, and `overlays` pass 100%; `core` and `more` fail only the 24-bit `Integer` size/overflow assertions, matching host-compiled Agon results.)

## Performance Progression

| Date       | PASTA/80 |   ir4c |   Run |  Total | Notes |
| ---        | ---      |   ---: |  ---: |   ---: | --- |
| 2026-11-28 |   386.5s | 111.9s | 33.2s |        | |
| 2026-11-29 |   263.5s |  65.8s | 33.1s | 362.4s | Dependency hack |
| 2026-11-29 |   264.3s |  67.2s | 33.5s | 365.0s | 32-bit `heap.ir4` + `--verbose`/`--errfile` |

