# PASTA/80 Cross-Target Test Results

Automated results from running the PASTA/80 v1.00 test suites across IR4(th) targets with pasta84/selftest.py.

Date: 2026-12-28

## Results Matrix (Passed Assertions)

|  | Target | ops | types | ctrl | text | heap | files | params | sound | overlays | Total | Time |
| :---: | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
|  | Expected | 432 | 621 | 357 | 223 | 26 | 194 | 6 | 4 | 32 | 1895 |  |
| 🟩 | [Agon](#agon) | 432 | 621 | 357 | 223 | 26 | 194 | 6 | 4 | 32 | 1895 | 24.12s |
| 🟩 | [Amiga](#amiga) | 432 | 621 | 357 | 223 | 26 | 194 | 6 | 4 | 32 | 1895 | 75.01s |
| 🟩 | [ARM64](#arm64) | 432 | 621 | 357 | 223 | 26 | 194 | 6 | 4 | 32 | 1895 | 7.56s |
| 🟩 | [Atari](#atari) | 432 | 621 | 357 | 223 | 26 | 194 | 6 | 4 | 32 | 1895 | 79.59s |
| 🟩 | [C64](#c64) | 432 | 621 | 357 | 223 | 26 | ²⁾n/a | ¹⁾n/a | 4 | 32 | 1695 | 754.89s |
| 🟩 | [CP/M](#cpm) | 432 | 621 | 357 | 223 | 26 | 194 | 6 | 4 | 32 | 1895 | 9.80s |
| 🟩 | [RV32](#rv32) | 432 | 621 | 357 | 223 | 26 | ¹⁾n/a | ¹⁾n/a | 4 | 32 | 1695 | 0.38s |
| 🟩 | [Web](#web) | 432 | 621 | 357 | 223 | 26 | ¹⁾n/a | ¹⁾n/a | 4 | 32 | 1695 | 0.80s |
| 🟩 | [X16](#x16) | 432 | 621 | 357 | 223 | 26 | 194 | 6 | 4 | 32 | 1895 | 122.90s |
| 🟩 | [X16GS](#x16gs) | 432 | 621 | 357 | 223 | 26 | 194 | 6 | 4 | 32 | 1895 | 37.92s |
| 🟩 | [ZX Next](#zx-next) | 432 | 621 | 357 | 223 | 26 | 194 | 6 | 4 | 32 | 1895 | 27.64s |
| 🟩 | [ZX Spectrum](#zx-spectrum) | 432 | 621 | 357 | 223 | 26 | ¹⁾n/a | ¹⁾n/a | 4 | 32 | 1695 | 172.34s |


1. No host filesystem or CLI argument vector exposed for these targets/suites.
2. C64 1541 DOS is sequential-only (no fsseek or fsmode_readwrite); files.pas requires random-access Seek.
3. Incomplete or mismatched suite assertion counts (including timed-out ??? suites).

## Timing Progression

| Date | Agon | Amiga | ARM64 | Atari | C64 | CP/M | RV32 | Web | X16 | X16GS | ZX Next | ZX Spectrum |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 2026-11-29 | 36s 🟦 | — | 4.69s 🟦 | — | 999s* 🟥 | 0.95s* 🟥 | 0.42s 🟦 | 1.02s 🟦 | 57s 🟦 | 76s 🟩 | — | — |
| 2026-12-02 | 34s 🟦 | 49s 🟦 | 4.62s 🟦 | — | 981s* 🟥 | 16s 🟥 | 0.29s 🟦 | 0.69s 🟦 | 33s 🟦 | 63s 🟩 | — | — |
| 2026-12-09 | 35s 🟦 | 610s* 🟥 | 4.76s 🟦 | — | 955s* 🟥 | 24s 🟥 | 0.34s 🟦 | 0.75s 🟦 | 13s 🟦 | 64s 🟩 | — | — |
| 2026-12-13 | 606s 🟦 | 14s 🟦 | 4.67s 🟦 | — | 684s* 🟥 | 14s 🟥 | 0.31s 🟦 | 0.77s 🟦 | 29s 🟦 | 64s 🟩 | — | — |
| 2026-12-17 | 35s 🟦 | 14s 🟦 | 7.02s 🟦 | — | 684s* 🟥 | 13s 🟥 | 0.29s 🟦 | 0.77s 🟦 | 29s 🟦 | 64s 🟩 | — | — |
| 2026-12-27 | 22s 🟦 | 11s 🟦 | 6.91s 🟦 | — | 84s* 🟥 | 13s 🟥 | 0.27s 🟦 | 0.74s 🟦 | 29s 🟦 | 39s 🟩 | — | — |
| 2026-12-28 | 24s 🟩 | 75s 🟩 | 7.56s 🟩 | 80s 🟩 | 755s 🟩 | 9.80s 🟩 | 0.38s 🟩 | 0.80s 🟩 | 123s 🟩 | 38s 🟩 | 28s 🟩 | 172s 🟩 |

* Target had one or more timed-out (???) suites; elapsed time includes timeout waits.


## Reproducing

```sh
python3 pasta84/selftest.py                # run all available targets
python3 pasta84/selftest.py -t x16gs       # run a single target
python3 pasta84/selftest.py --update-docs  # refresh this page
```

## Individual Target Reports

### Agon

Target flag: -t agon — eZ80 ADL (24-bit int, 24-bit addr)

```text
======================================
Results of PASTA/80 version 1.00 tests
======================================

       Darwin (arm64) ---> Agon

   Tests     Cases    Passed    Failed
--------  --------  --------  --------
     ops       432       432         0
   types       621       621         0
    ctrl       357       357         0
    text       223       223         0
    heap        26        26         0
   files       194       194         0
  params         6         6         0
   sound         4         4         0
overlays        32        32         0
--------  --------  --------  --------
   Total      1895      1895         0

              [  PASS  ]

Tests finished (24.118s).
```

### Amiga

Target flag: -t amiga — m68k HUNK (32-bit int, 32-bit addr)

```text
======================================
Results of PASTA/80 version 1.00 tests
======================================

      Darwin (arm64) ---> Amiga

   Tests     Cases    Passed    Failed
--------  --------  --------  --------
     ops       432       432         0
   types       621       621         0
    ctrl       357       357         0
    text       223       223         0
    heap        26        26         0
   files       194       194         0
  params         6         6         0
   sound         4         4         0
overlays        32        32         0
--------  --------  --------  --------
   Total      1895      1895         0

              [  PASS  ]

Tests finished (75.013s).
```

### ARM64

Target flag: -t arm64 — AArch64 JIT (64-bit int, 64-bit addr)

```text
======================================
Results of PASTA/80 version 1.00 tests
======================================

      Darwin (arm64) ---> ARM64

   Tests     Cases    Passed    Failed
--------  --------  --------  --------
     ops       432       432         0
   types       621       621         0
    ctrl       357       357         0
    text       223       223         0
    heap        26        26         0
   files       194       194         0
  params         6         6         0
   sound         4         4         0
overlays        32        32         0
--------  --------  --------  --------
   Total      1895      1895         0

              [  PASS  ]

Tests finished (7.564s).
```

### Atari

Target flag: -t atari — m68k TOS (32-bit int, 32-bit addr, TT030)

```text
======================================
Results of PASTA/80 version 1.00 tests
======================================

      Darwin (arm64) ---> Atari

   Tests     Cases    Passed    Failed
--------  --------  --------  --------
     ops       432       432         0
   types       621       621         0
    ctrl       357       357         0
    text       223       223         0
    heap        26        26         0
   files       194       194         0
  params         6         6         0
   sound         4         4         0
overlays        32        32         0
--------  --------  --------  --------
   Total      1895      1895         0

              [  PASS  ]

Tests finished (79.594s).
```

### C64

Target flag: -t c64 — 6502 (16-bit int, 16-bit addr)

```text
======================================
Results of PASTA/80 version 1.00 tests
======================================

       Darwin (arm64) ---> C64

   Tests     Cases    Passed    Failed
--------  --------  --------  --------
     ops       432       432         0
   types       621       621         0
    ctrl       357       357         0
    text       223       223         0
    heap        26        26         0
   files       n/a       n/a       n/a
  params       n/a       n/a       n/a
   sound         4         4         0
overlays        32        32         0
--------  --------  --------  --------
   Total      1695      1695         0

              [  PASS  ]

Tests finished (754.891s).
```

### CP/M

Target flag: -t cpm — Z80 (16-bit int, 16-bit addr, overlays)

```text
======================================
Results of PASTA/80 version 1.00 tests
======================================

       Darwin (arm64) ---> CP/M

   Tests     Cases    Passed    Failed
--------  --------  --------  --------
     ops       432       432         0
   types       621       621         0
    ctrl       357       357         0
    text       223       223         0
    heap        26        26         0
   files       194       194         0
  params         6         6         0
   sound         4         4         0
overlays        32        32         0
--------  --------  --------  --------
   Total      1895      1895         0

              [  PASS  ]

Tests finished (9.798s).
```

### RV32

Target flag: -t virt — QEMU RISC-V virt (32-bit int, 32-bit addr)

```text
======================================
Results of PASTA/80 version 1.00 tests
======================================

       Darwin (arm64) ---> RV32

   Tests     Cases    Passed    Failed
--------  --------  --------  --------
     ops       432       432         0
   types       621       621         0
    ctrl       357       357         0
    text       223       223         0
    heap        26        26         0
   files       n/a       n/a       n/a
  params       n/a       n/a       n/a
   sound         4         4         0
overlays        32        32         0
--------  --------  --------  --------
   Total      1695      1695         0

              [  PASS  ]

Tests finished (0.385s).
```

### Web

Target flag: -t web — Bytecode VM bc32 (32-bit int, 32-bit addr)

```text
======================================
Results of PASTA/80 version 1.00 tests
======================================

       Darwin (arm64) ---> Web

   Tests     Cases    Passed    Failed
--------  --------  --------  --------
     ops       432       432         0
   types       621       621         0
    ctrl       357       357         0
    text       223       223         0
    heap        26        26         0
   files       n/a       n/a       n/a
  params       n/a       n/a       n/a
   sound         4         4         0
overlays        32        32         0
--------  --------  --------  --------
   Total      1695      1695         0

              [  PASS  ]

Tests finished (0.795s).
```

### X16

Target flag: -t x16 — 65C02 (16-bit int, 16-bit addr, High RAM banked .prg)

```text
======================================
Results of PASTA/80 version 1.00 tests
======================================

       Darwin (arm64) ---> X16

   Tests     Cases    Passed    Failed
--------  --------  --------  --------
     ops       432       432         0
   types       621       621         0
    ctrl       357       357         0
    text       223       223         0
    heap        26        26         0
   files       194       194         0
  params         6         6         0
   sound         4         4         0
overlays        32        32         0
--------  --------  --------  --------
   Total      1895      1895         0

              [  PASS  ]

Tests finished (122.896s).
```

### X16GS

Target flag: -t x16gs — W65C816 (16-bit int, 24-bit addr)

```text
======================================
Results of PASTA/80 version 1.00 tests
======================================

      Darwin (arm64) ---> X16GS

   Tests     Cases    Passed    Failed
--------  --------  --------  --------
     ops       432       432         0
   types       621       621         0
    ctrl       357       357         0
    text       223       223         0
    heap        26        26         0
   files       194       194         0
  params         6         6         0
   sound         4         4         0
overlays        32        32         0
--------  --------  --------  --------
   Total      1895      1895         0

              [  PASS  ]

Tests finished (37.922s).
```

### ZX Next

Target flag: -t zxnext — Z80N (16-bit int, 24-bit addr, banked .nex)

```text
======================================
Results of PASTA/80 version 1.00 tests
======================================

     Darwin (arm64) ---> ZX Next

   Tests     Cases    Passed    Failed
--------  --------  --------  --------
     ops       432       432         0
   types       621       621         0
    ctrl       357       357         0
    text       223       223         0
    heap        26        26         0
   files       194       194         0
  params         6         6         0
   sound         4         4         0
overlays        32        32         0
--------  --------  --------  --------
   Total      1895      1895         0

              [  PASS  ]

Tests finished (27.641s).
```

### ZX Spectrum

Target flag: -t spectrum — Z80 (16-bit int, 16-bit addr, 48 KB RAM)

```text
======================================
Results of PASTA/80 version 1.00 tests
======================================

   Darwin (arm64) ---> ZX Spectrum

   Tests     Cases    Passed    Failed
--------  --------  --------  --------
     ops       432       432         0
   types       621       621         0
    ctrl       357       357         0
    text       223       223         0
    heap        26        26         0
   files       n/a       n/a       n/a
  params       n/a       n/a       n/a
   sound         4         4         0
overlays        32        32         0
--------  --------  --------  --------
   Total      1695      1695         0

              [  PASS  ]

Tests finished (172.339s).
````
