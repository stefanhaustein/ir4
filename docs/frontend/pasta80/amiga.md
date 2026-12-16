# Self-Hosted PASTA/80 on Amiga

This guide covers building and running the self-hosted `ir4c` and PASTA/80 Pascal compilers on AmigaOS (or in `fs-uae`).

## Download

Prebuilt Amiga package (`pasta80-amiga.zip`, containing `bin/`, `lib/`, `pasta84/rtl/`, `examples/`, and `Start_IDE`):

- [IR4th / PASTA/80 for Amiga (amiga-pre1)](https://github.com/stefanhaustein/ir4/releases/tag/amiga-pre1)

Unpack the drawer onto your Amiga drive and double-click `Start_IDE` from Workbench (or `Execute Start_IDE` from Shell).

## CPU Requirement (A1200 / 68EC020)

- **PASTA/80 and Pascal programs require an A1200 (68EC020 or higher):** PASTA/80 packs Pascal `record` fields without padding between byte-sized fields (`Boolean`, `Char`, `Byte`, enums) and multi-byte fields (`Integer`, `Pointer`, `Real`). On a 68000 (A500), unaligned 16-bit/32-bit accesses trigger a hardware Address Error (Guru Meditation). The 68EC020 in the Amiga 1200 supports unaligned accesses natively.
- C/IR4 programs compiled with `ir4c -t amiga` (including `build/amiga/ir4c` itself) follow C alignment and run on both A500 (68000) and A1200.

## Basic Setup

Before setting up the on-device toolchain, follow [README.md](README.md) to build the host tools and verify cross-compilation for Amiga with hello.pas:

```sh
./pasta84/pasta84.sh -t amiga pasta84/examples/hello.pas
```

Run the resulting `hello` executable in `fs-uae` (`--amiga_model=A1200`) or on Amiga hardware to confirm your Amiga target setup works.

## Build the On-Amiga Toolchain

From the IR4th repository root:

```sh
# 1. On-Amiga IR4(th) compiler & native Intuition IDE launcher -> build/amiga/ir4c + build/amiga/dolce
make amiga

# 2. On-Amiga PASTA/80 Pascal compiler, editor & selftest -> build/amiga/pasta80 + build/amiga/pano + build/amiga/selftest
# (HOME=/tmp prevents ~/.pasta80.cfg from overriding HomeDir away from pasta84/rtl)
HOME=/tmp ./pasta84/pasta80 pasta84/pasta80.pas
./build/ir4c -t amiga -I pasta84/rtl -o build/amiga/pasta80 pasta84/pasta80.i4g
HOME=/tmp ./pasta84/pasta80 pasta84/ide/pano.pas
./build/ir4c -t amiga -I pasta84/rtl -o build/amiga/pano pasta84/ide/pano.i4g
HOME=/tmp ./pasta84/pasta80 pasta84/selftest.pas
./build/ir4c -t amiga -I pasta84/rtl -o build/amiga/selftest pasta84/selftest.i4g
```

To build the self-contained portable package (`build/pasta80-amiga.zip` with `bin/`, `lib/`, `pasta84/rtl/`, `examples/`, and Workbench `Start_IDE`):

```sh
make amiga-pkg
```

You can also run the automated self-host verification target (`fs-uae` with `--amiga_model=A1200`):

```sh
make test-amiga-selfhost
```

## Running the IDE

With `C:ir4c`, `C:pasta80`, `C:dolce`, and `C:pano` installed along with `DH0:lib/` and `DH0:pasta84/rtl/` (`C:dolce` opens its own native Intuition window with pull-down menus and a 64 KB child CLI stack):

```text
C:dolce DH0:fibo.pas
```

See [ide.md](ide.md) for editor keybindings (`^B`, `^R`, `^O`, `^K`/`^U`, `^X`), `--errfile PANO.ERR`, `--wait`, and `--selftest`.

## AmigaOS Runtime & Path Notes

- **CLI stack size:** AmigaOS defaults to a 4 KB shell stack, which is too small for `ir4c` and `pasta80`. Set `Stack 32768` (or `Stack 65536`) before invoking them (for example in `S:Startup-Sequence`).
- **Volume and device paths:** Use Amiga `:` prefixes such as `DH0:` or `RAM:` (e.g. `C:pasta80 DH0:fibo.pas` and `C:ir4c -t amiga -I DH0:lib -I DH0:pasta84/rtl -o DH0:fibo DH0:fibo.ir4`).
- **Parent directory and `T:`:** On AmigaOS, a leading `/` refers to the parent directory rather than the filesystem root, and AROS in `fs-uae` does not assign `T:` by default (use `RAM:` for temporary files).

## Test Results

Benchmarks are cold-started from a freshly synced `make amiga-pkg` directory (no pre-existing `.i4o` caches). Via `C:dolce --quiet --selftest` (`DOLCE.CHN` / `DOLCE.RES`, `sysmillis` timer) in `fs-uae --amiga_model=A1200 --fast_memory=4096 --warp_mode=1` (2 MB Chip RAM + 4 MB Fast RAM):

```text
======================================
Results of PASTA/80 version 1.00 tests
======================================

                           Amiga ---> Amiga

   Tests    Cases   Passed   Failed PASTA/80     ir4c      Run    Total
-------- -------- -------- -------- -------- -------- -------- --------
    core     1572     1547       25    88.3s    70.5s     4.7s   163.5s
    heap       26       26        0     7.9s    10.1s     6.1s    24.1s
   files      194      194        0    35.3s    31.5s    14.0s    80.8s
    more       49       45        4    11.8s     8.0s     0.8s    20.6s
  params        6        5        1     3.6s     6.5s     0.4s    10.5s
   sound        4        4        0     3.5s     9.2s     5.1s    17.8s
overlays       32       32        0    10.2s     9.5s     0.5s    20.2s
-------- -------- -------- -------- -------- -------- -------- --------
   Total     1883     1853       30   160.6s   145.3s    31.6s   337.5s
```

(`core` passes 1547/1572; `heap`, `files`, `sound`, and `overlays` pass 100%, `more` has 4 assertion mismatches, and `params` fails 1 assertion at line 29.)

## Performance Progression

| Date       | PASTA/80 |   ir4c |   Run |   Total | Notes |
| ---        |     ---: |   ---: |  ---: |    ---: | --- |
| 2026-12-02 |   693.5s | 267.0s | 306.9s | 1267.4s | Baseline A1200 (`DateStamp` timing; `core` OOM in `ir4c` at 208/236 on 2 MB Chip RAM) |
| 2026-12-12 |   268.7s | 218.1s |  40.1s |  526.9s | A1200 (`DateStamp` timing; `core` OOM in `reg_lower` on 2 MB Chip RAM) |
| 2026-12-12 |   269.2s | 248.8s |  47.2s |  565.2s | `core` now fits in 2 MB Chip RAM (`ir4c` + run complete: 1547/1572 passed) |
| 2026-12-12 |   247.3s | 170.0s |  45.8s |  463.1s | Optimizations and big `ir4c` speedup (`ir4c`: 214.6s -> 170.0s, `core` `ir4c` 86.8s; `selftest`: 25740 B; 1853/1883 passed) |
| 2026-12-14 |   169.6s | 153.2s |  82.7s |  405.5s | Cold-started `DOLCE.CHN` / `DOLCE.RES` chain-loader (`sysmillis` timer; `core` `>NIL:` 1.7s wall vs 38.2s `sysmillis` under `dolce` printing/scrolling, `overlays` `ir4c` 23.0s standalone on cold `.i4o` cache; 1853/1883 passed) |
| 2026-12-14 |   161.1s | 144.1s |  32.8s |  338.0s | Added `dolce --quiet` (skips console output during `R` chain steps) |
| 2026-12-15 |   160.6s | 145.3s |  31.6s |  337.5s | Register allocation improvements |
