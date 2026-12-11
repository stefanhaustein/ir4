# Self-Hosted PASTA/80 on Amiga

This guide covers building and running the self-hosted `ir4c` and PASTA/80 Pascal compilers on AmigaOS (or in `fs-uae`).

## CPU Requirement (A1200 / 68EC020)

- **PASTA/80 and Pascal programs require an A1200 (68EC020 or higher):** PASTA/80 packs Pascal `record` fields without padding between byte-sized fields (`Boolean`, `Char`, `Byte`, enums) and multi-byte fields (`Integer`, `Pointer`, `Real`). On a 68000 (A500), unaligned 16-bit/32-bit accesses trigger a hardware Address Error (Guru Meditation). The 68EC020 in the Amiga 1200 supports unaligned accesses natively.
- C/IR4 programs compiled with `ir4c -t amiga` (including `build/amiga/ir4c` itself) follow C alignment and run on both A500 (68000) and A1200.

## Build the On-Amiga Toolchain

From the IR4th repository root:

```sh
# 1. On-Amiga IR4(th) compiler -> build/amiga/ir4c
make amiga

# 2. On-Amiga PASTA/80 Pascal compiler -> build/amiga/pasta80
# (HOME=/tmp prevents ~/.pasta80.cfg from overriding HomeDir away from pasta84/rtl)
HOME=/tmp ./pasta84/pasta80 pasta84/pasta80.pas
./build/ir4c -t amiga -I pasta84/rtl -o build/amiga/pasta80 pasta84/pasta80.ir4

# 3. On-Amiga IDE launcher & editor -> build/amiga/dolce + build/amiga/pano
HOME=/tmp ./pasta84/pasta80 pasta84/ide/dolce.pas
./build/ir4c -t amiga -I pasta84/rtl -o build/amiga/dolce pasta84/ide/dolce.ir4
HOME=/tmp ./pasta84/pasta80 pasta84/ide/pano_amiga.pas
./build/ir4c -t amiga -I pasta84/rtl -o build/amiga/pano pasta84/ide/pano_amiga.ir4
```

You can also run the automated self-host verification target (`fs-uae` with `--amiga_model=A1200`):

```sh
make test-amiga-selfhost
```

## Running the IDE

With `C:ir4c`, `C:pasta80`, `C:dolce`, and `C:pano` installed along with `DH0:lib/` and `DH0:pasta84/rtl/`:

```text
Stack 65536
C:dolce DH0:fibo.pas
```

See [ide.md](ide.md) for editor keybindings (`^B`, `^R`, `^O`, `^K`/`^U`, `^X`), `--errfile PANO.ERR`, `--wait`, and `--selftest`.

## AmigaOS Runtime & Path Notes

- **CLI stack size:** AmigaOS defaults to a 4 KB shell stack, which is too small for `ir4c` and `pasta80`. Set `Stack 32768` (or `Stack 65536`) before invoking them (for example in `S:Startup-Sequence`).
- **Volume and device paths:** Use Amiga `:` prefixes such as `DH0:` or `RAM:` (e.g. `C:pasta80 DH0:fibo.pas` and `C:ir4c -t amiga -I DH0:lib -I DH0:pasta84/rtl -o DH0:fibo DH0:fibo.ir4`).
- **Parent directory and `T:`:** On AmigaOS, a leading `/` refers to the parent directory rather than the filesystem root, and AROS in `fs-uae` does not assign `T:` by default (use `RAM:` for temporary files).

## Test Results

Via `C:dolce --selftest` in `fs-uae --amiga_model=A1200 --warp_mode=1` (2 MB Chip RAM, no Fast RAM; `DateStamp` timer):

```text
======================================
Results of PASTA/80 version 1.00 tests
======================================

                           Amiga ---> Amiga

   Tests     Cases    Passed    Failed  PASTA/80      ir4c       Run     Total
--------  --------  --------  --------  --------  --------  --------  --------
    core         -         -         -    399.6s    100.3s         -    499.9s
    heap        26        26         0     39.2s     24.5s      8.0s     71.7s
   files       194       194         0    148.9s     61.1s    292.0s    502.0s
    more        49        45         4     48.5s     19.4s      1.0s     68.9s
  params         6         5         1      9.2s     20.7s      0.5s     30.4s
   sound         4         4         0      7.6s     19.0s      5.0s     31.6s
overlays        32        32         0     40.5s     22.0s      0.4s     62.9s
--------  --------  --------  --------  --------  --------  --------  --------
   Total       311       306         5    693.5s    267.0s    306.9s   1267.4s
```

(`core` hit `ir4c: out of memory` at `208/236` under the default 2 MB Chip RAM configuration; `heap`, `files`, `sound`, and `overlays` pass 100%, `more` has 4 16/32-bit assertion mismatches, and `params` fails 1 assertion at line 27.)

## Performance Progression

| Date       | PASTA/80 |   ir4c |   Run |   Total | Notes |
| ---        |     ---: |   ---: |  ---: |    ---: | --- |
| 2026-12-02 |   693.5s | 267.0s | 306.9s | 1267.4s | Baseline A1200 (`DateStamp` timing; `core` OOM in `ir4c` at 208/236 on 2 MB Chip RAM) |
