# Self-Hosted PASTA/80 on ZX Spectrum Next

This guide covers building and running the self-hosted ir4c, PASTA/80 Pascal compiler, and dolce / pano IDE on ZX Spectrum Next (`-t zxnext`, 24-bit banked Z80N at 28 MHz) on real hardware or in ZEsarUX.

## Download and Install

- [pasta84-zxnext.zip (rolling preview)](https://github.com/stefanhaustein/IR4th/releases/download/preview/pasta84-zxnext.zip) — see [preview release notes](https://github.com/stefanhaustein/IR4th/releases/tag/preview)

### RAM Requirement (2 MB Next)

- The full on-device edit-compile-run toolchain (dolce.nex -> pano.nex -> pasta80.nex -> ir4c.nex) requires a 2 MB ZX Spectrum Next (1,792 KB usable RAM, requested via `hdr[8] = 1` in the .nex v1.2 header) so dolce.nex can snapshot its low-RAM pages into high physical RAM while ir4c.nex runs with compiler heap.
- Editing with dolce.nex + pano.nex and running compiled user .nex programs also work on 1 MB (768 KB) Next configurations.

### Installing the Downloaded Package

Unzip pasta84-zxnext.zip to extract the zxnext-fs/ directory, then install or launch it directly:

- **ZX Spectrum Next hardware (SD card):** Copy the contents of zxnext-fs/ (all .nex binaries, lib/, pasta84/, examples/) into a directory on your Next SD card, then browse to that directory in NextZXOS and launch dolce.nex.
- **ZEsarUX emulator:** Point `--esxdos-root-dir` at the extracted directory and load dolce.nex (requires the patched ZEsarUX build for extended keys and ESXDOS I/O; see [../../target/zxnext/README.md](../../target/zxnext/README.md)):

```sh
zesarux --noconfigfile --machine tbblue --allowturbotbbluerom \
  --tbblue-autoconfigure-sd-already-asked --enable-divmmc-paging \
  --enable-esxdos-handler --nex-no-automount-esxdos \
  --esxdos-root-dir zxnext-fs zxnext-fs/dolce.nex
```

## Running the IDE

Launching dolce.nex opens examples/hello.pas in pano. Inside pano, press `^R` to save, compile, and run, `^B` to compile only, `^L` to browse examples/ (opening a .tga file launches the tela sprite editor), and `Esc` for the menu bar. See [ide.md](ide.md) for the full list of editor shortcuts, `--errfile PANO.ERR`, `--wait`, and `--selftest`.

dolce.nex stays resident by snapshotting its 16 low-RAM pages into high physical RAM during in-RAM `sysexec` calls (lib/zxnext/sysexec.ir4) and restoring itself when each child .nex exits. Optional command-line arguments (such as `dolce --wait examples/basics/fibo.pas` or `dolce --selftest`) are passed through the 230-byte `"IR4A"` mailbox at `$7E1A`.

## Building from Source

The steps below are only needed if you want to build or modify the ZX Spectrum Next toolchain from a Git checkout instead of using the prebuilt zip above.

### Prerequisites and Cross-Compilation

Follow [README.md](README.md) to build the host tools and verify cross-compilation for ZX Spectrum Next with hello.pas:

```sh
./pasta84/pasta84.sh -t zxnext pasta84/examples/hello.pas
```

Run the resulting hello.nex in ZEsarUX (see [../../target/zxnext/README.md](../../target/zxnext/README.md)) or on Next hardware to confirm your setup works.

### Build and Stage

From the IR4th repository root:

```sh
make zxnext-pkg
```

This builds build/zxnext/ir4c.nex, build/zxnext/dolce.nex, pasta80.nex, pano.nex, tela.nex, and selftest.nex, and stages the SD / ZEsarUX ESXDOS directory in build/zxnext-fs/ (plus build/pasta84-zxnext.zip):

```text
README.txt        <- installation, NextZXOS usage, and editor shortcuts
dolce.nex         <- build/zxnext/dolce.nex
pano.nex          <- build/zxnext/pano.nex
tela.nex          <- build/zxnext/tela.nex
pasta80.nex       <- build/zxnext/pasta80.nex
selftest.nex      <- build/zxnext/selftest.nex
ir4c.nex          <- build/zxnext/ir4c.nex
pasta84/rtl/      <- pasta84/rtl/     (*.ir4 and *.pas)
pasta84/tests/    <- pasta84/tests/   (for dolce.nex --selftest)
lib/              <- lib/*.ir4, lib/z80_24/*.ir4, lib/zxnext/*.ir4
examples/         <- curated Pascal and IR4th examples (incl. sphere.tga)
```

### Automated Emulator Self-Test

Command-line arguments (`dolce --selftest` or `dolce --selftest <suite>`) are passed to .nex binaries through the 230-byte `"IR4A"` mailbox at `$7E1A` (`"IR4A"`, argc byte, followed by NUL-terminated arguments). Inside a .nex file, Bank 5 starts at file offset 512 (`$4000`), so `$7E1A` sits at file offset `512 + $2000 + ($7E1A - $6000) = $431A`.

To run `dolce --selftest` in ZEsarUX without an interactive dot-command shell, pre-populate the `$7E1A` mailbox in a copy of dolce.nex (ensuring `hdr[8] = 1` for 2 MB RAM):

```sh
python3 -c '
raw = bytearray(open("build/zxnext-fs/dolce.nex", "rb").read())
raw[8] = 1
mb = 512 + 0x2000 + (0x7E1A - 0x6000)
argv = ["dolce", "--selftest"]
payload = bytearray(b"IR4A") + bytes([len(argv)]) + b"".join(a.encode() + b"\x00" for a in argv)
raw[mb:mb+230] = payload.ljust(230, b"\x00")
open("build/dolce_selftest.nex", "wb").write(raw)
'
zesarux --noconfigfile --machine tbblue --allowturbotbbluerom \
  --tbblue-autoconfigure-sd-already-asked --enable-divmmc-paging \
  --enable-esxdos-handler --nex-no-automount-esxdos \
  --esxdos-root-dir build/zxnext-fs build/dolce_selftest.nex
```

## Test Results

Benchmarks are cold-started from a freshly staged `make zxnext-pkg` directory (no pre-existing .i4o caches). Via `dolce --selftest` in ZEsarUX (`--machine tbblue --allowturbotbbluerom`, 28 MHz Z80N, 50 Hz IM 2 timer):

```text
======================================
Results of PASTA/80 version 1.00 tests
======================================

                         ZX Next ---> ZX Next

   Tests    Cases   Passed   Failed PASTA/80     ir4c      Run    Total
-------- -------- -------- -------- -------- -------- -------- --------
    core     1572     1571        1    97.4s   244.5s    11.3s   353.2s
    heap       26       26        0     7.7s    20.5s     5.3s    33.5s
   files      194      194        0    32.4s   102.8s     4.3s   139.5s
    more       49       49        0    10.8s    21.2s     1.7s    33.7s
  params        6        6        0     2.4s     8.2s     0.1s    10.7s
   sound        4        4        0     2.2s    11.9s     4.5s    18.6s
overlays       32       32        0     8.4s    17.1s     0.1s    25.6s
-------- -------- -------- -------- -------- -------- -------- --------
   Total     1883     1882        1   161.3s   426.2s    27.3s   614.8s

                             [  FAIL  ]
```

(heap, files, more, params, sound, and overlays pass 100%; core passes 1571/1572.)

## Performance Progression

| Date       | PASTA/80 |   ir4c |  Run |  Total | Notes |
| ---        |     ---: |   ---: | ---: |   ---: | --- |
| 2026-12-26 |   161.3s | 426.2s | 27.3s | 614.8s | First full 7-suite cold selftest baseline (ZEsarUX 28 MHz, 1882/1883 passed) |

## Early Bring-Up Benchmarks

Historic micro-benchmark timings recorded during the initial z80_24 bring-up before the full 7-suite selftest was tracked above:

| Milestone | ir4c hello cold | ir4c hello warm | ir4c spheres | dolce ^R fibo | dolce --selftest params | Notes |
| --- | ---: | ---: | ---: | ---: | ---: | --- |
| Initial self-host | 65.68s | 9.11s | — | 11.68s | — | Baseline z80_24 + ir4c.nex (645 KB code) |
| Z80N `i32*`, strings, buffered file I/O | — | 5.70s | — | — | — | Pinned `MUL D,E` `i32*`, `CPIR` strlen0/strcmp0, 512 B buffered ESXDOS I/O |
| vpage fast path + BB elision | 46.39s | 4.65s | — | 9.87s | — | Pinned `__rt_mat_vp` + constant-address CB_DREL_VPAGE/WIN16 (-52.5 KB, -5 banks) |
| `$` hex and `$"..."` byte literals | 39.90s | 4.62s | 59.72s | — | 84.51s | Compact hex syntax in lib/*.ir4 (-81.8 KB source parsed on cold builds) |
| cmp_imm, local_deref, pinned u32/mod | 40.06s | 4.16s | 56.75s | 9.41s | 82.65s | z80_24 cmp_imm + stateless local_deref, pinned 16-bit/8-bit fast u32/mod and shifts |
