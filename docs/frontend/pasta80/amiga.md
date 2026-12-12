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

Via `C:selftest` in `fs-uae --amiga_model=A1200 --warp_mode=1` (2 MB Chip RAM, no Fast RAM; `DateStamp` timer):

```text
======================================
Results of PASTA/80 version 1.00 tests
======================================

                           Amiga ---> Amiga

   Tests    Cases   Passed   Failed PASTA/80     ir4c      Run    Total
-------- -------- -------- -------- -------- -------- -------- --------
    core     1572     1547       25   142.5s   115.7s     6.6s   264.8s
    heap       26       26        0    12.1s    13.4s     7.8s    33.3s
   files      194      194        0    54.5s    46.9s    23.7s   125.1s
    more       49       45        4    17.6s    10.6s     0.9s    29.1s
  params        6        5        1     5.0s     7.6s     0.5s    13.1s
   sound        4        4        0     4.6s     8.1s     5.0s    17.7s
overlays       32       32        0    14.9s    12.3s     0.6s    27.8s
-------- -------- -------- -------- -------- -------- -------- --------
   Total     1883     1853       30   251.2s   214.6s    45.1s   510.9s
```

(`core` now compiles and runs on 2 MB Chip RAM with 1547/1572 passing; `heap`, `files`, `sound`, and `overlays` pass 100%, `more` has 4 assertion mismatches, and `params` fails 1 assertion at line 29.)

## Performance Progression

| Date       | PASTA/80 |   ir4c |   Run |   Total | Notes |
| ---        |     ---: |   ---: |  ---: |    ---: | --- |
| 2026-12-02 |   693.5s | 267.0s | 306.9s | 1267.4s | Baseline A1200 (`DateStamp` timing; `core` OOM in `ir4c` at 208/236 on 2 MB Chip RAM) |
| 2026-12-12 |   268.7s | 218.1s |  40.1s |  526.9s | A1200 (`DateStamp` timing; `core` OOM in `reg_lower` on 2 MB Chip RAM) |
| 2026-12-12 |   269.2s | 248.8s |  47.2s |  565.2s | `core` now fits in 2 MB Chip RAM (`ir4c` + run complete: 1547/1572 passed) |
| 2026-12-12 |   263.7s | 228.0s |  47.6s |  539.3s | Further codegen/size optimizations (`ir4c`: 248.8s -> 228.0s; 1853/1883 passed) |
| 2026-12-12 |   264.1s | 240.9s |  47.1s |  552.1s | Smaller binaries (`selftest`: 28180 B); `ir4c` +12.9s, `Run` 47.1s (1853/1883 passed) |
| 2026-12-12 |   256.0s | 219.3s |  47.8s |  523.1s | Fastest full run (`selftest`: 27220 B; `PASTA/80` -8.1s, `ir4c` -21.6s; 1853/1883 passed) |
| 2026-12-12 |   251.2s | 214.6s |  45.1s |  510.9s | New fastest full run (`selftest`: 25800 B; all 3 phases faster; 1853/1883 passed) |
