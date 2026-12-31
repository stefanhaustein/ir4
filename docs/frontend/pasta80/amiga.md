# Self-Hosted PASTA/80 on Amiga

This guide covers building and running the self-hosted ir4c and PASTA/80 Pascal compilers on AmigaOS (or in fs-uae).

## Download and Install

- [pasta84-amiga.zip (rolling preview)](https://github.com/stefanhaustein/IR4th/releases/download/preview/pasta84-amiga.zip) — see [preview release notes](https://github.com/stefanhaustein/IR4th/releases/tag/preview)

### CPU Requirement (A1200 / 68EC020)

- **PASTA/80 and Pascal programs require an A1200 (68EC020 or higher):** PASTA/80 packs Pascal `record` fields without padding between byte-sized fields (`Boolean`, `Char`, `Byte`, enums) and multi-byte fields (`Integer`, `Pointer`, `Real`). On a 68000 (A500), unaligned 16-bit/32-bit accesses trigger a hardware Address Error (Guru Meditation). The 68EC020 in the Amiga 1200 supports unaligned accesses natively.
- C/IR4 programs compiled with `ir4c -t amiga` (including build/amiga/ir4c itself) follow C alignment and run on both A500 (68000) and A1200.

### Installing the Downloaded Package

Unzip pasta84-amiga.zip to extract the amiga-fs/ drawer, then install or boot it directly:

- **Amiga hardware / Workbench:** Copy the amiga-fs/ drawer onto your Amiga drive, open it in Workbench, and double-click Start_IDE (or run `Execute Start_IDE` from Shell after `CD`ing into the drawer).
- **fs-uae emulator:** Mount amiga-fs/ directly as DH0: (the package includes S/Startup-Sequence and C/, so it boots straight into the IDE):

```sh
fs-uae --amiga_model=A1200 --hard_drive_0=amiga-fs \
  --joystick_port_1=none --floppy_drive_volume=0 --floppy_drive_volume_empty=0
```

## Running the IDE

Start_IDE launches C:dolce in a native Intuition window with pull-down menus (right mouse button) and a 64 KB child CLI stack, opening examples/hello.pas in pano. From Shell (with C: assigned to bin/):

```text
C:dolce                               (opens examples/hello.pas)
C:dolce DH0:examples/basics/fibo.pas  (open a specific file)
C:dolce --selftest                    (run on-device PASTA/80 compiler tests)
```

Inside pano, press `^R` to save, compile, and run, `^B` to compile only, `^L` to browse examples/ (opening a .tga file launches the tela sprite editor), or use the Intuition menus. See [ide.md](ide.md) for the full list of editor shortcuts, `--errfile PANO.ERR`, `--wait`, and `--selftest`.

### AmigaOS Runtime and Path Notes

- **CLI stack size:** AmigaOS defaults to a 4 KB shell stack, which is too small for ir4c and pasta80. Set `Stack 32768` (or `Stack 65536`) before invoking them manually (for example in S:Startup-Sequence).
- **Volume and device paths:** Use Amiga `:` prefixes such as DH0: or RAM: (e.g. `C:pasta80 DH0:fibo.pas` and `C:ir4c -t amiga -I DH0:lib -I DH0:pasta84/rtl -o DH0:fibo DH0:fibo.ir4`).
- **Parent directory and temporary files (T:):** On AmigaOS, a leading `/` refers to the parent directory rather than the filesystem root, and AROS in fs-uae does not assign T: by default (use RAM: for temporary files).

## Building from Source

The steps below are only needed if you want to build or modify the Amiga toolchain from a Git checkout instead of using the prebuilt zip above.

### Prerequisites and Cross-Compilation

Follow [README.md](README.md) to build the host tools and verify cross-compilation for Amiga with hello.pas:

```sh
./pasta84/pasta84.sh -t amiga pasta84/examples/hello.pas
```

Run the resulting hello executable in fs-uae (`--amiga_model=A1200`) or on Amiga hardware to confirm your Amiga target setup works.

### Build and Stage

From the IR4th repository root:

```sh
make amiga-pkg
```

This builds build/amiga/ir4c, build/amiga/dolce (native Intuition launcher), pasta80, pano, tela, and selftest, and stages a self-contained Workbench drawer / bootable emulator HD directory in build/amiga-fs/ (plus build/pasta84-amiga.zip) containing bin/, C/, S/Startup-Sequence, Start_IDE, lib/, pasta84/rtl/, pasta84/tests/, and examples/.

You can also run the automated self-host verification target (fs-uae with `--amiga_model=A1200`):

```sh
make test-amiga-selfhost
```

## Test Results

Benchmarks are cold-started from a freshly synced `make amiga-pkg` directory (no pre-existing .i4o caches). Via `C:dolce --quiet --selftest` (DOLCE.CHN / DOLCE.RES, sysmillis timer) in `fs-uae --amiga_model=A1200 --fast_memory=4096 --warp_mode=1` (2 MB Chip RAM + 4 MB Fast RAM):

```text
======================================
Results of PASTA/80 version 1.00 tests
======================================

                           Amiga ---> Amiga

   Tests    Cases   Passed   Failed PASTA/80     ir4c      Run    Total
-------- -------- -------- -------- -------- -------- -------- --------
    core     1572     1547       25    31.2s    69.0s     4.4s   104.6s
    heap       26       26        0     4.1s     9.9s     7.2s    21.2s
   files      194      194        0    11.0s    32.2s     7.1s    50.3s
    more       49       45        4     5.3s    11.2s     0.8s    17.3s
  params        6        5        1     2.5s     6.0s     0.4s     8.9s
   sound        4        4        0     2.5s     8.7s     5.0s    16.2s
overlays       32       32        0     4.6s     9.6s     0.5s    14.7s
-------- -------- -------- -------- -------- -------- -------- --------
   Total     1883     1853       30    61.2s   146.6s    25.4s   233.2s
```

(core passes 1547/1572; heap, files, sound, and overlays pass 100%, more has 4 assertion mismatches, and params fails 1 assertion at line 29.)

## Performance Progression

| Date       | PASTA/80 |   ir4c |   Run |   Total | Notes |
| ---        |     ---: |   ---: |  ---: |    ---: | --- |
| 2026-12-02 |   693.5s | 267.0s | 306.9s | 1267.4s | Baseline A1200 (DateStamp timing; core OOM in ir4c at 208/236 on 2 MB Chip RAM) |
| 2026-12-12 |   268.7s | 218.1s |  40.1s |  526.9s | A1200 (DateStamp timing; core OOM in reg_lower on 2 MB Chip RAM) |
| 2026-12-12 |   269.2s | 248.8s |  47.2s |  565.2s | core now fits in 2 MB Chip RAM (ir4c + run complete: 1547/1572 passed) |
| 2026-12-12 |   247.3s | 170.0s |  45.8s |  463.1s | Optimizations and big ir4c speedup (ir4c: 214.6s -> 170.0s, core ir4c 86.8s; selftest: 25740 B; 1853/1883 passed) |
| 2026-12-14 |   169.6s | 153.2s |  82.7s |  405.5s | Cold-started DOLCE.CHN / DOLCE.RES chain-loader (sysmillis timer; core `>NIL:` 1.7s wall vs 38.2s sysmillis under dolce printing/scrolling, overlays ir4c 23.0s standalone on cold .i4o cache; 1853/1883 passed) |
| 2026-12-14 |   161.1s | 144.1s |  32.8s |  338.0s | Added `dolce --quiet` (skips console output during R chain steps) |
| 2026-12-15 |   160.6s | 145.3s |  31.6s |  337.5s | Register allocation improvements |
| 2026-12-26 |    61.2s | 146.6s |  25.4s |  233.2s | PASTA/80 hashing/const/RTL + `fsreaduntil` + 0/1 booleans + LCC scalar locals + unified file I/O (1853/1883 passed) |
