# PASTA/80 Cross-Target Test Results

Automated results from running the PASTA/80 v1.00 test suites across IR4(th) targets with pasta84/selftest.py.

Date: 2026-12-28

## Results Matrix (Passed Assertions)

|  | Target | ops | types | ctrl | text | heap | files | params | sound | overlays | Total | Time |
| :---: | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
|  | Expected | 432 | 621 | 357 | 223 | 26 | 194 | 6 | 4 | 32 | 1895 |  |
| 🟩 | [Agon](#agon) | 432 | 621 | 357 | 223 | 26 | 194 | 6 | 4 | 32 | 1895 | 24.12s |
| 🟩 | [Amiga](#amiga) | 432 | 621 | 357 | 223 | 26 | 194 | 6 | n/a | 32 | 1891 | 15.40s |
| 🟩 | [ARM64](#arm64) | 432 | 621 | 357 | 223 | 26 | 194 | 6 | 4 | 32 | 1895 | 7.56s |
| 🟥 | [Atari](#atari) | 432 | 621 | 357 | 223 | 17 | 194 | 6 | 4 | 32 | 1886 | 80.43s |
| 🟥 | [C64](#c64) | 429 | 621 | 357 | 222 | 26 | ³⁾??? | ²⁾n/a | 4 | 32 | 1691 | 1379.37s |
| 🟥 | [CP/M](#cpm) | 432 | 621 | 357 | 223 | 26 | ³⁾180 | 6 | 4 | 32 | 1881 | 7.09s |
| 🟩 | [RV32](#rv32) | 432 | 621 | 357 | 223 | 26 | ²⁾n/a | ²⁾n/a | 4 | 32 | 1695 | 0.38s |
| 🟩 | [Web](#web) | 432 | 621 | 357 | 223 | 26 | ²⁾n/a | ²⁾n/a | 4 | 32 | 1695 | 0.80s |
| 🟥 | [X16](#x16) | 429 | 621 | 357 | 222 | 26 | ³⁾150 | 6 | 4 | 32 | 1847 | 158.28s |
| 🟩 | [X16GS](#x16gs) | 432 | 621 | 357 | 223 | 26 | 194 | 6 | 4 | 32 | 1895 | 37.92s |
| 🟩 | [ZX Next](#zx-next) | 432 | 621 | 357 | 223 | 26 | 194 | 6 | 4 | 32 | 1895 | 27.64s |
| 🟩 | [ZX Spectrum](#zx-spectrum) | 432 | 621 | 357 | 223 | 26 | ²⁾n/a | ²⁾n/a | 4 | 32 | 1695 | 172.34s |
| 🟥 | [ZX81](#zx81) | ¹⁾n/a | ¹⁾n/a | ¹⁾n/a | ¹⁾n/a | ³⁾??? | ²⁾n/a | ²⁾n/a | 4 | 32 | 36 | 188.29s |

## Timing Progression

| Date | Commit | Cases | Agon | Amiga | ARM64 | Atari | C64 | CP/M | RV32 | Web | X16 | X16GS | ZX Next | ZX Spectrum | ZX81 |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 2026-11-29 | e8c2c2e | 1883 | 35.64s 🟦 | — | 4.69s 🟦 | — | 998.94s* 🟥 | 0.95s* 🟥 | 0.42s 🟦 | 1.02s 🟦 | 57.46s 🟩 | 76.31s 🟩 | — | — | 661.50s* 🟥 |
| 2026-12-02 | cee78d8 | 1883 | 34.08s 🟦 | 47.98s 🟦 | 4.61s 🟦 | — | 981.45s* 🟥 | 30.86s* 🟥 | 0.30s 🟦 | 0.70s 🟦 | 33.13s 🟩 | 63.49s 🟩 | — | — | 661.37s* 🟥 |
| 2026-12-02 | 03abd0b | 1883 | 34.05s 🟦 | 48.69s 🟦 | 4.62s 🟦 | — | 981.19s* 🟥 | 15.88s 🟥 | 0.29s 🟦 | 0.69s 🟦 | 33.13s 🟩 | 63.48s 🟩 | — | — | 661.43s* 🟥 |
| 2026-12-09 | 07b5ba3 | 1883 | 34.82s 🟦 | 609.91s* 🟥 | 4.76s 🟦 | — | 954.91s* 🟥 | 24.03s 🟥 | 0.34s 🟦 | 0.75s 🟦 | 13.17s 🟩 | 63.76s 🟩 | — | — | 387.18s* 🟥 |
| 2026-12-13 | cc382ab | 1883 | 605.78s 🟦 | 13.90s 🟦 | 4.67s 🟦 | — | 684.27s* 🟥 | 14.01s 🟥 | 0.31s 🟦 | 0.77s 🟦 | 28.96s 🟩 | 63.74s 🟩 | — | — | 661.49s* 🟥 |
| 2026-12-17 | 75a1c72 | 1883 | 34.81s 🟦 | 13.96s 🟦 | 7.02s 🟦 | — | 684.15s* 🟥 | 12.74s 🟥 | 0.29s 🟦 | 0.77s 🟦 | 29.05s 🟩 | 63.93s 🟩 | — | — | 661.42s* 🟥 |
| 2026-12-27 | 72aa175 | 1895 | 21.85s 🟦 | 11.18s 🟦 | 6.91s 🟦 | — | 84.00s* 🟥 | 13.21s 🟥 | 0.27s 🟦 | 0.74s 🟦 | 29.11s 🟩 | 38.82s 🟩 | — | — | 214.49s* 🟥 |
| 2026-12-28 | b89f9e6 | 1895 | 21.87s 🟦 | 12.22s 🟦 | 6.95s 🟦 | 69.30s 🟥 | 84.01s* 🟥 | 13.30s 🟥 | 0.33s 🟦 | 0.73s 🟦 | 29.04s 🟩 | 38.86s 🟩 | 27.47s 🟥 | 53.34s 🟩 | 214.61s* 🟥 |
| 2026-12-28 | 0489945 | 1895 | 24.12s 🟩 | 15.40s 🟩 | 7.56s 🟩 | 80.43s 🟥 | 1379.37s* 🟥 | 7.09s 🟥 | 0.38s 🟩 | 0.80s 🟩 | 158.28s 🟥 | 37.92s 🟩 | 27.64s 🟩 | 172.34s 🟩 | 188.29s* 🟥 |

* Target had one or more timed-out (???) suites; elapsed time includes timeout waits.

## Notes

1. ZX81 executable RAM and D_FILE must fit below $8000 (15.4 KB in $4091..$7FFF); ops/types/ctrl/text exceed $7FFF (26-34 KB).
2. No host filesystem or CLI argument vector exposed for these targets/suites.
3. Incomplete or mismatched suite assertion counts (including CP/M files 180/195 and timed-out ??? suites).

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
   sound       n/a       n/a       n/a
overlays        32        32         0
--------  --------  --------  --------
   Total      1891      1891         0

              [  PASS  ]

Tests finished (15.395s).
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
    heap        26        17         9
   files       194       194         0
  params         6         6         0
   sound         4         4         0
overlays        32        32         0
--------  --------  --------  --------
   Total      1895      1886         9

              [  FAIL  ]

Tests finished (80.434s).

Failed assertions:
  heap.pas:118 (TestStress)
  heap.pas:118 (TestStress)
  heap.pas:118 (TestStress)
  heap.pas:118 (TestStress)
  heap.pas:118 (TestStress)
  heap.pas:118 (TestStress)
  heap.pas:118 (TestStress)
  heap.pas:118 (TestStress)
  heap.pas:118 (TestStress)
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
     ops       432       429         3
   types       621       621         0
    ctrl       357       357         0
    text       223       222         1
    heap        26        26         0
   files       ???       ???       ???
  params       n/a       n/a       n/a
   sound         4         4         0
overlays        32        32         0
--------  --------  --------  --------
   Total      1695      1691         4

              [  FAIL  ]

Tests finished (1379.370s).

Failed assertions:
  ops.pas:89 (TestConst)
  ops.pas:91 (TestConst)
  ops.pas:716 (TestReal)
  text.pas:653 (TestVal)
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
   files       195       180        15
  params         6         6         0
   sound         4         4         0
overlays        32        32         0
--------  --------  --------  --------
   Total      1896      1881        15

Wrong number of tests (1895 expected)!

              [  FAIL  ]

Tests finished (7.091s).

Failed assertions:
  files.pas:386 (TestTextWithStrings)
  files.pas:402 (TestTextWithStrings)
  files.pas:919 (TestTypedFileIO)
  files.pas:944 (TestTypedFileIO)
  files.pas:944 (TestTypedFileIO)
  files.pas:944 (TestTypedFileIO)
  files.pas:944 (TestTypedFileIO)
  files.pas:957 (TestTypedFileIO)
  files.pas:966 (TestTypedFileIO)
  files.pas:971 (TestTypedFileIO)
  files.pas:1064 (TestLargeFiles)
  files.pas:1085 (TestLargeFiles)
  files.pas:1096 (TestLargeFiles)
  files.pas:1124 (TestLargeFiles)
  files.pas:1125 (TestLargeFiles)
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
     ops       432       429         3
   types       621       621         0
    ctrl       357       357         0
    text       223       222         1
    heap        26        26         0
   files       184       150        34
  params         6         6         0
   sound         4         4         0
overlays        32        32         0
--------  --------  --------  --------
   Total      1885      1847        38

Wrong number of tests (1895 expected)!

              [  FAIL  ]

Tests finished (158.283s).

Failed assertions:
  ops.pas:89 (TestConst)
  ops.pas:91 (TestConst)
  ops.pas:716 (TestReal)
  text.pas:653 (TestVal)
  files.pas:773 (TestTextBooleanResultBytes)
  files.pas:775 (TestTextBooleanResultBytes)
  files.pas:777 (TestTextBooleanResultBytes)
  files.pas:779 (TestTextBooleanResultBytes)
  files.pas:782 (TestTextBooleanResultBytes)
  files.pas:823 (TestTextReadLnBounds)
  files.pas:824 (TestTextReadLnBounds)
  files.pas:834 (TestTextReadLnBounds)
  files.pas:876 (TestTypedFileIO)
  files.pas:885 (TestTypedFileIO)
  files.pas:894 (TestTypedFileIO)
  files.pas:903 (TestTypedFileIO)
  files.pas:912 (TestTypedFileIO)
  files.pas:919 (TestTypedFileIO)
  files.pas:923 (TestTypedFileIO)
  files.pas:957 (TestTypedFileIO)
  files.pas:966 (TestTypedFileIO)
  files.pas:971 (TestTypedFileIO)
  files.pas:1009 (TestLargeFiles)
  files.pas:1013 (TestLargeFiles)
  files.pas:1024 (TestLargeFiles)
  files.pas:1034 (TestLargeFiles)
  files.pas:1036 (TestLargeFiles)
  files.pas:1041 (TestLargeFiles)
  files.pas:1046 (TestLargeFiles)
  files.pas:1064 (TestLargeFiles)
  files.pas:1074 (TestLargeFiles)
  files.pas:1085 (TestLargeFiles)
  files.pas:1090 (TestLargeFiles)
  files.pas:1092 (TestLargeFiles)
  files.pas:1124 (TestLargeFiles)
  files.pas:1125 (TestLargeFiles)
  files.pas:1150 (TestIOResult)
  files.pas:1153 (TestIOResult)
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
```

### ZX81

Target flag: -t zx81 — Z80 (16-bit int, 16-bit addr, 16 KB exec / 48 KB RAM)

```text
======================================
Results of PASTA/80 version 1.00 tests
======================================

       Darwin (arm64) ---> ZX81

   Tests     Cases    Passed    Failed
--------  --------  --------  --------
     ops       n/a       n/a       n/a
   types       n/a       n/a       n/a
    ctrl       n/a       n/a       n/a
    text       n/a       n/a       n/a
    heap       ???       ???       ???
   files       n/a       n/a       n/a
  params       n/a       n/a       n/a
   sound         4         4         0
overlays        32        32         0
--------  --------  --------  --------
   Total        36        36         0

              [  FAIL  ]

Tests finished (188.291s).
```
