# Self-Hosted PASTA/80 on Atari TT / Falcon

This guide covers building and running the self-hosted `ir4c`, PASTA/80 Pascal compiler, and `dolce` / `pano` IDE on Atari TOS (`-t atari`) on Atari TT / Falcon hardware or in Hatari.

## CPU Requirement (Atari TT030 / Falcon030)

- **PASTA/80 and Pascal programs require an Atari TT or Falcon (68030 or higher):** PASTA/80 packs Pascal `record` fields without padding between byte-sized fields (`Boolean`, `Char`, `Byte`, enums) and multi-byte fields (`Integer`, `Pointer`, `Real`). On a 68000 (Atari ST / STE / Mega ST), unaligned 16-bit/32-bit accesses trigger a hardware Address Error (2 bombs). The 68030 in the **Atari TT030** and **Atari Falcon030** supports unaligned accesses natively in hardware and provides sufficient RAM (>= 4 MB) for self-hosted `ir4c` and `pasta80`.
- C/IR4 programs compiled with `ir4c -t atari` follow C alignment and run on a standard 68000 Atari ST/STE as well.

## Basic Setup

Before setting up the on-device toolchain, follow [README.md](README.md) to build the host tools and verify cross-compilation for Atari with hello.pas:

```sh
./pasta84/pasta84.sh -t atari pasta84/examples/hello.pas
```

Run the resulting `hello.tos` in Hatari (`--machine tt` or `--machine falcon`) or on Atari hardware to confirm your Atari target setup works.

## Build the On-Atari Toolchain

From the IR4th repository root:

```sh
# 1. On-Atari IR4(th) compiler & chain-loader -> build/atari/ir4c.tos + build/atari/dolce.tos
make atari

# 2. On-Atari PASTA/80 Pascal compiler, editor & selftest
./pasta84/pasta84.sh --release -t atari -o build/atari/pasta80.tos pasta84/pasta80.pas
./pasta84/pasta84.sh --release -t atari -o build/atari/pano.tos pasta84/ide/pano.pas
./pasta84/pasta84.sh --release -t atari -o build/atari/selftest.tos pasta84/selftest.pas
```

## Stage the Atari Drive

Copy the binaries and runtime libraries onto your Atari drive (or a Hatari GEMDOS hard drive directory such as `build/atari-hd`):

```text
dolce.tos         <- build/atari/dolce.tos
pano.tos          <- build/atari/pano.tos
pasta80.tos       <- build/atari/pasta80.tos
selftest.tos      <- build/atari/selftest.tos
ir4c.tos          <- build/atari/ir4c.tos
pasta84/rtl/      <- pasta84/rtl/
pasta84/tests/    <- pasta84/tests/   (for dolce.tos --selftest)
lib/              <- lib/
```

For quick testing, copy `pasta84/examples/` onto the drive as well.

## Running the IDE

From a TOS shell or launcher:

```text
dolce.tos examples/fibo.pas
```

See [ide.md](ide.md) for editor keybindings (`^B`, `^R`, `^O`, `^K`/`^U`, `^X`), `--errfile PANO.ERR`, `--wait`, and `--selftest`.

## Test Results

Via `dolce.tos --selftest` in `hatari --machine tt --memsize 10 --tos-res ttmed` (EmuTOS 1.4, `_hz_200` timer):

```text
======================================
Results of PASTA/80 version 1.00 tests
======================================

                           Atari ---> Atari

   Tests    Cases   Passed   Failed PASTA/80     ir4c      Run    Total
-------- -------- -------- -------- -------- -------- -------- --------
    core     1572     1547       25    43.6s    79.5s    13.0s   136.1s
    heap       26       17        9     3.4s     6.8s     5.1s    15.3s
   files      194      194        0    16.0s    26.9s     7.7s    50.6s
    more       49       45        4     4.6s     6.3s     0.5s    11.4s
  params        6        5        1     1.1s     5.1s     0.3s     6.5s
   sound        4        4        0     1.0s     5.3s     4.8s    11.1s
overlays       32       32        0     4.1s     6.3s     0.3s    10.7s
-------- -------- -------- -------- -------- -------- -------- --------
   Total     1883     1844       39    73.8s   136.2s    31.7s   241.7s
```

(`files`, `sound`, and `overlays` pass 100%; `core` passes 1547/1572, `heap` passes 17/26, `more` has 4 assertion mismatches, and `params` fails 1 assertion.)

## Performance Progression

| Date       | PASTA/80 |   ir4c |   Run |  Total | Notes |
| ---        |     ---: |   ---: |  ---: |   ---: | --- |
| 2026-12-15 |    73.8s | 136.2s | 31.7s | 241.7s | Initial Atari TT baseline (`--machine tt --memsize 10`, EmuTOS 1.4; `1844/1883` passed) |
