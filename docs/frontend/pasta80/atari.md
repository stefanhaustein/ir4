# Self-Hosted PASTA/80 on Atari TT / Falcon

This guide covers building and running the self-hosted ir4c, PASTA/80 Pascal compiler, and dolce / pano IDE on Atari TOS (`-t atari`) on Atari TT / Falcon hardware or in Hatari.

## Download and Install

- [pasta84-atari.zip (rolling preview)](https://github.com/stefanhaustein/IR4th/releases/download/preview/pasta84-atari.zip) — see [preview release notes](https://github.com/stefanhaustein/IR4th/releases/tag/preview)

### CPU Requirement (Atari TT030 / Falcon030)

- **PASTA/80 and Pascal programs require an Atari TT or Falcon (68030 or higher):** PASTA/80 packs Pascal `record` fields without padding between byte-sized fields (`Boolean`, `Char`, `Byte`, enums) and multi-byte fields (`Integer`, `Pointer`, `Real`). On a 68000 (Atari ST / STE / Mega ST), unaligned 16-bit/32-bit accesses trigger a hardware Address Error (2 bombs). The 68030 in the Atari TT030 and Atari Falcon030 supports unaligned accesses natively in hardware and provides sufficient RAM (>= 4 MB) for self-hosted ir4c and pasta80.
- C/IR4 programs compiled with `ir4c -t atari` follow C alignment and run on a standard 68000 Atari ST/STE as well.

### Installing the Downloaded Package

Unzip pasta84-atari.zip to extract the atari-fs/ directory, then install or launch it directly:

- **Atari TT / Falcon hardware:** Copy the contents of atari-fs/ (all .tos binaries, lib/, pasta84/, examples/) onto your Atari drive and launch dolce.tos.
- **Hatari emulator:** Mount atari-fs/ directly as a GEMDOS hard drive:

```sh
hatari --machine tt --memsize 10 --tos-res ttmed --harddrive atari-fs
```

## Running the IDE

From a TOS shell or desktop launcher:

```text
dolce.tos                               (opens examples/hello.pas)
dolce.tos examples/graphics/wire3d.pas  (open a specific file)
dolce.tos --selftest                    (run on-device PASTA/80 compiler tests)
```

Inside pano, press `^R` to save, compile, and run, `^B` to compile only, `^L` to browse examples/ (opening a .tga file launches the tela sprite editor), and `Esc` for the menu bar. See [ide.md](ide.md) for the full list of editor shortcuts, `--errfile PANO.ERR`, `--wait`, and `--selftest`.

## Building from Source

The steps below are only needed if you want to build or modify the Atari toolchain from a Git checkout instead of using the prebuilt zip above.

### Prerequisites and Cross-Compilation

Follow [README.md](README.md) to build the host tools and verify cross-compilation for Atari with hello.pas:

```sh
./pasta84/pasta84.sh -t atari pasta84/examples/hello.pas
```

Run the resulting hello.tos in Hatari (`--machine tt` or `--machine falcon`) or on Atari hardware to confirm your Atari target setup works.

### Build and Stage

From the IR4th repository root:

```sh
make atari-pkg
```

This builds build/atari/ir4c.tos, build/atari/dolce.tos, pasta80.tos, pano.tos, tela.tos, and selftest.tos, and stages a ready-to-use Atari drive / Hatari GEMDOS directory in build/atari-fs/ (plus build/pasta84-atari.zip):

```text
README.txt        <- installation, TOS commands, and editor shortcuts
dolce.tos         <- build/atari/dolce.tos
pano.tos          <- build/atari/pano.tos
tela.tos          <- build/atari/tela.tos (sprite editor)
pasta80.tos       <- build/atari/pasta80.tos
selftest.tos      <- build/atari/selftest.tos
ir4c.tos          <- build/atari/ir4c.tos
pasta84/rtl/      <- pasta84/rtl/
pasta84/tests/    <- pasta84/tests/   (for dolce.tos --selftest)
lib/              <- lib/*.ir4, lib/atari/*.ir4
examples/         <- curated Pascal and IR4th examples
```

## Test Results

Benchmarks are cold-started from a freshly staged `make atari-pkg` directory (no pre-existing .i4o caches). Via `dolce.tos --selftest` in `hatari --machine tt --memsize 10 --tos-res ttmed` (EmuTOS 1.4, `_hz_200` timer):

```text
======================================
Results of PASTA/80 version 1.00 tests
======================================

                           Atari ---> Atari

   Tests    Cases   Passed   Failed PASTA/80     ir4c      Run    Total
-------- -------- -------- -------- -------- -------- -------- --------
    core     1572     1547       25    13.6s   109.9s    12.9s   136.4s
    heap       26       17        9     1.3s     2.8s     5.2s     9.3s
   files      194      194        0     4.5s    35.8s     2.7s    43.0s
    more       49       45        4     1.7s     3.4s     0.6s     5.7s
  params        6        5        1     0.6s     0.8s     0.3s     1.7s
   sound        4        4        0     0.6s     1.0s     4.8s     6.4s
overlays       32       32        0     1.4s     2.2s     0.3s     3.9s
-------- -------- -------- -------- -------- -------- -------- --------
   Total     1883     1844       39    23.7s   155.9s    26.8s   206.4s
```

(files, sound, and overlays pass 100%; core passes 1547/1572, heap passes 17/26, more has 4 assertion mismatches, and params fails 1 assertion.)

## Performance Progression

| Date       | PASTA/80 |   ir4c |   Run |  Total | Notes |
| ---        |     ---: |   ---: |  ---: |   ---: | --- |
| 2026-12-15 |    73.8s | 136.2s | 31.7s | 241.7s | Initial Atari TT baseline (`--machine tt --memsize 10`, EmuTOS 1.4; 1844/1883 passed) |
| 2026-12-26 |    23.7s | 155.9s | 26.8s | 206.4s | PASTA/80 hashing/const/RTL + `fsreaduntil` + 0/1 booleans + LCC scalar locals + unified file I/O (1844/1883 passed) |
