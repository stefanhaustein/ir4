# PASTA/80 Cross-Target Test Results

Automated results from running the PASTA/80 v1.00 test suites across IR4(th) targets with pasta84/selftest.py.

Date: 2026-12-28

## Results Matrix (Passed Assertions)

|  | Target | core | heap | files | more | params | sound | overlays | Total | Time |
| :---: | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
|  | Expected | 1572 | 26 | 194 | 61 | 6 | 4 | 32 | 1895 |  |
| 🟦 | [Agon](#agon) | ²⁾1551 | 26 | 194 | ²⁾57 | 6 | 4 | 32 | 1870 | 21.87s |
| 🟦 | [Amiga](#amiga) | ²⁾1547 | 26 | 194 | ²⁾57 | ²⁾5 | n/a | 32 | 1861 | 12.22s |
| 🟦 | [ARM64](#arm64) | ²⁾1551 | 26 | 194 | ²⁾57 | ²⁾5 | 4 | 32 | 1869 | 6.95s |
| 🟥 | [Atari](#atari) | ²⁾1547 | 17 | 194 | ²⁾57 | ²⁾5 | 4 | 32 | 1856 | 69.30s |
| 🟥 | [C64](#c64) | ¹⁾n/a | 26 | ⁴⁾??? | 61 | ³⁾n/a | 4 | 32 | 123 | 84.01s |
| 🟥 | [CP/M](#cpm) | 1571 | 26 | ⁴⁾180 | 61 | 6 | 4 | 32 | 1880 | 13.30s |
| 🟦 | [RV32](#rv32) | ²⁾1552 | 26 | ³⁾n/a | ²⁾57 | ³⁾n/a | 4 | 32 | 1671 | 0.33s |
| 🟩 | [Spectrum](#spectrum) | ¹⁾n/a | 26 | ³⁾n/a | 61 | ³⁾n/a | 4 | 32 | 123 | 53.34s |
| 🟦 | [Web](#web) | ²⁾1552 | 26 | ³⁾n/a | ²⁾57 | ³⁾n/a | 4 | 32 | 1671 | 0.73s |
| 🟩 | [X16](#x16) | ¹⁾n/a | 26 | ³⁾n/a | 61 | ³⁾n/a | 4 | 32 | 123 | 29.04s |
| 🟩 | [X16GS](#x16gs) | 1572 | 26 | 194 | 61 | 6 | 4 | 32 | 1895 | 38.86s |
| 🟥 | [ZX Next](#zx-next) | 1571 | 26 | 194 | 61 | 6 | 4 | 32 | 1894 | 27.47s |
| 🟥 | [ZX81](#zx81) | ¹⁾n/a | ⁴⁾??? | ³⁾n/a | 61 | ³⁾n/a | 4 | 32 | 97 | 214.61s |

## Timing Progression

| Date | Commit | Cases | Agon | Amiga | ARM64 | Atari | C64 | CP/M | RV32 | Spectrum | Web | X16 | X16GS | ZX Next | ZX81 |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 2026-11-29 | e8c2c2e | 1883 | 35.64s | — | 4.69s | — | 998.94s* | 0.95s* | 0.42s | — | 1.02s | 57.46s | 76.31s | — | 661.50s* |
| 2026-12-02 | cee78d8 | 1883 | 34.08s | 47.98s | 4.61s | — | 981.45s* | 30.86s* | 0.30s | — | 0.70s | 33.13s | 63.49s | — | 661.37s* |
| 2026-12-02 | 03abd0b | 1883 | 34.05s | 48.69s | 4.62s | — | 981.19s* | 15.88s | 0.29s | — | 0.69s | 33.13s | 63.48s | — | 661.43s* |
| 2026-12-09 | 07b5ba3 | 1883 | 34.82s | 609.91s* | 4.76s | — | 954.91s* | 24.03s | 0.34s | — | 0.75s | 13.17s | 63.76s | — | 387.18s* |
| 2026-12-13 | cc382ab | 1883 | 605.78s | 13.90s | 4.67s | — | 684.27s* | 14.01s | 0.31s | — | 0.77s | 28.96s | 63.74s | — | 661.49s* |
| 2026-12-17 | 75a1c72 | 1883 | 34.81s | 13.96s | 7.02s | — | 684.15s* | 12.74s | 0.29s | — | 0.77s | 29.05s | 63.93s | — | 661.42s* |
| 2026-12-27 | 72aa175 | 1895 | 21.85s | 11.18s | 6.91s | — | 84.00s* | 13.21s | 0.27s | — | 0.74s | 29.11s | 38.82s | — | 214.49s* |
| 2026-12-28 | b89f9e6 | 1895 | 21.87s | 12.22s | 6.95s | 69.30s | 84.01s* | 13.30s | 0.33s | 53.34s | 0.73s | 29.04s | 38.86s | 27.47s | 214.61s* |

* Target had one or more timed-out (???) suites; elapsed time includes timeout waits.

## Notes

1. 64 KB RAM targets (C64, Spectrum, X16, ZX81): core exceeds the 64 KB address space without bank switching or disk overlays (CP/M uses `-t cpm-ovl`).
2. 24/32/64-bit integer targets (Agon, Amiga, ARM64, Atari, RV32, Web): Pascal Integer maps to IR4(th)'s native :i cell (3, 4, or 8 bytes), which accounts for the core and more assertions checking SizeOf(Integer) = 2 or 16-bit overflow wraparound (plus ParamStr(0) = '' on POSIX ARM64).
3. No host filesystem or CLI argument vector exposed for these targets/suites.
4. Incomplete or mismatched suite assertion counts (including CP/M files 180/195 and timed-out ??? suites).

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
    core      1572      1551        21
    heap        26        26         0
   files       194       194         0
    more        61        57         4
  params         6         6         0
   sound         4         4         0
overlays        32        32         0
--------  --------  --------  --------
   Total      1895      1870        25

              [  FAIL  ]

Tests finished (21.867s).

Failed assertions:
  core.pas:174 (TestConst)
  core.pas:201 (TestAdd)
  core.pas:216 (TestSubtract)
  core.pas:276 (TestShift)
  core.pas:282 (TestShift)
  core.pas:524 (TestBitOps)
  core.pas:525 (TestBitOps)
  core.pas:926 (TestVariantRecords)
  core.pas:934 (TestVariantRecords)
  core.pas:973 (TestVariantRecords)
  core.pas:974 (TestVariantRecords)
  core.pas:975 (TestVariantRecords)
  core.pas:976 (TestVariantRecords)
  core.pas:977 (TestVariantRecords)
  core.pas:2749 (TestReal)
  core.pas:2751 (TestReal)
  core.pas:2315 (TestSizeOf)
  core.pas:2320 (TestSizeOf)
  core.pas:2321 (TestSizeOf)
  core.pas:2323 (TestSizeOf)
  core.pas:2329 (TestSizeOf)
  more.pas:112 (TestSizeOfSubranges)
  more.pas:114 (TestSizeOfSubranges)
  more.pas:150 (TestNegativeLiteralBounds)
  more.pas:222 (TestForByteLimit)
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
    core      1572      1547        25
    heap        26        26         0
   files       194       194         0
    more        61        57         4
  params         6         5         1
   sound       n/a       n/a       n/a
overlays        32        32         0
--------  --------  --------  --------
   Total      1891      1861        30

              [  FAIL  ]

Tests finished (12.221s).

Failed assertions:
  core.pas:174 (TestConst)
  core.pas:201 (TestAdd)
  core.pas:216 (TestSubtract)
  core.pas:276 (TestShift)
  core.pas:282 (TestShift)
  core.pas:524 (TestBitOps)
  core.pas:525 (TestBitOps)
  core.pas:926 (TestVariantRecords)
  core.pas:934 (TestVariantRecords)
  core.pas:943 (TestVariantRecords)
  core.pas:944 (TestVariantRecords)
  core.pas:951 (TestVariantRecords)
  core.pas:961 (TestVariantRecords)
  core.pas:964 (TestVariantRecords)
  core.pas:973 (TestVariantRecords)
  core.pas:974 (TestVariantRecords)
  core.pas:975 (TestVariantRecords)
  core.pas:976 (TestVariantRecords)
  core.pas:977 (TestVariantRecords)
  core.pas:2746 (TestReal)
  core.pas:2315 (TestSizeOf)
  core.pas:2320 (TestSizeOf)
  core.pas:2321 (TestSizeOf)
  core.pas:2323 (TestSizeOf)
  core.pas:2329 (TestSizeOf)
  more.pas:112 (TestSizeOfSubranges)
  more.pas:114 (TestSizeOfSubranges)
  more.pas:150 (TestNegativeLiteralBounds)
  more.pas:222 (TestForByteLimit)
  params.pas:29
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
    core      1572      1551        21
    heap        26        26         0
   files       194       194         0
    more        61        57         4
  params         6         5         1
   sound         4         4         0
overlays        32        32         0
--------  --------  --------  --------
   Total      1895      1869        26

              [  FAIL  ]

Tests finished (6.953s).

Failed assertions:
  core.pas:174 (TestConst)
  core.pas:201 (TestAdd)
  core.pas:216 (TestSubtract)
  core.pas:276 (TestShift)
  core.pas:282 (TestShift)
  core.pas:524 (TestBitOps)
  core.pas:525 (TestBitOps)
  core.pas:926 (TestVariantRecords)
  core.pas:934 (TestVariantRecords)
  core.pas:973 (TestVariantRecords)
  core.pas:974 (TestVariantRecords)
  core.pas:975 (TestVariantRecords)
  core.pas:976 (TestVariantRecords)
  core.pas:977 (TestVariantRecords)
  core.pas:2709 (TestReal)
  core.pas:2746 (TestReal)
  core.pas:2315 (TestSizeOf)
  core.pas:2320 (TestSizeOf)
  core.pas:2321 (TestSizeOf)
  core.pas:2323 (TestSizeOf)
  core.pas:2329 (TestSizeOf)
  more.pas:112 (TestSizeOfSubranges)
  more.pas:114 (TestSizeOfSubranges)
  more.pas:150 (TestNegativeLiteralBounds)
  more.pas:222 (TestForByteLimit)
  params.pas:29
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
    core      1572      1547        25
    heap        26        17         9
   files       194       194         0
    more        61        57         4
  params         6         5         1
   sound         4         4         0
overlays        32        32         0
--------  --------  --------  --------
   Total      1895      1856        39

              [  FAIL  ]

Tests finished (69.301s).

Failed assertions:
  core.pas:174 (TestConst)
  core.pas:201 (TestAdd)
  core.pas:216 (TestSubtract)
  core.pas:276 (TestShift)
  core.pas:282 (TestShift)
  core.pas:524 (TestBitOps)
  core.pas:525 (TestBitOps)
  core.pas:926 (TestVariantRecords)
  core.pas:934 (TestVariantRecords)
  core.pas:943 (TestVariantRecords)
  core.pas:944 (TestVariantRecords)
  core.pas:951 (TestVariantRecords)
  core.pas:961 (TestVariantRecords)
  core.pas:964 (TestVariantRecords)
  core.pas:973 (TestVariantRecords)
  core.pas:974 (TestVariantRecords)
  core.pas:975 (TestVariantRecords)
  core.pas:976 (TestVariantRecords)
  core.pas:977 (TestVariantRecords)
  core.pas:2746 (TestReal)
  core.pas:2315 (TestSizeOf)
  core.pas:2320 (TestSizeOf)
  core.pas:2321 (TestSizeOf)
  core.pas:2323 (TestSizeOf)
  core.pas:2329 (TestSizeOf)
  heap.pas:118 (TestStress)
  heap.pas:118 (TestStress)
  heap.pas:118 (TestStress)
  heap.pas:118 (TestStress)
  heap.pas:118 (TestStress)
  heap.pas:118 (TestStress)
  heap.pas:118 (TestStress)
  heap.pas:118 (TestStress)
  heap.pas:118 (TestStress)
  more.pas:112 (TestSizeOfSubranges)
  more.pas:114 (TestSizeOfSubranges)
  more.pas:150 (TestNegativeLiteralBounds)
  more.pas:222 (TestForByteLimit)
  params.pas:29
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
    core       n/a       n/a       n/a
    heap        26        26         0
   files       ???       ???       ???
    more        61        61         0
  params       n/a       n/a       n/a
   sound         4         4         0
overlays        32        32         0
--------  --------  --------  --------
   Total       123       123         0

              [  FAIL  ]

Tests finished (84.011s).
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
    core      1572      1571         1
    heap        26        26         0
   files       195       180        15
    more        61        61         0
  params         6         6         0
   sound         4         4         0
overlays        32        32         0
--------  --------  --------  --------
   Total      1896      1880        16

Wrong number of tests (1895 expected)!

              [  FAIL  ]

Tests finished (13.296s).

Failed assertions:
  core.pas:2746 (TestReal)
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
    core      1572      1552        20
    heap        26        26         0
   files       n/a       n/a       n/a
    more        61        57         4
  params       n/a       n/a       n/a
   sound         4         4         0
overlays        32        32         0
--------  --------  --------  --------
   Total      1695      1671        24

              [  FAIL  ]

Tests finished (0.328s).

Failed assertions:
  core.pas:174 (TestConst)
  core.pas:201 (TestAdd)
  core.pas:216 (TestSubtract)
  core.pas:276 (TestShift)
  core.pas:282 (TestShift)
  core.pas:524 (TestBitOps)
  core.pas:525 (TestBitOps)
  core.pas:926 (TestVariantRecords)
  core.pas:934 (TestVariantRecords)
  core.pas:973 (TestVariantRecords)
  core.pas:974 (TestVariantRecords)
  core.pas:975 (TestVariantRecords)
  core.pas:976 (TestVariantRecords)
  core.pas:977 (TestVariantRecords)
  core.pas:2746 (TestReal)
  core.pas:2315 (TestSizeOf)
  core.pas:2320 (TestSizeOf)
  core.pas:2321 (TestSizeOf)
  core.pas:2323 (TestSizeOf)
  core.pas:2329 (TestSizeOf)
  more.pas:112 (TestSizeOfSubranges)
  more.pas:114 (TestSizeOfSubranges)
  more.pas:150 (TestNegativeLiteralBounds)
  more.pas:222 (TestForByteLimit)
```

### Spectrum

Target flag: -t spectrum — Z80 (16-bit int, 16-bit addr, 48 KB RAM)

```text
======================================
Results of PASTA/80 version 1.00 tests
======================================

     Darwin (arm64) ---> Spectrum

   Tests     Cases    Passed    Failed
--------  --------  --------  --------
    core       n/a       n/a       n/a
    heap        26        26         0
   files       n/a       n/a       n/a
    more        61        61         0
  params       n/a       n/a       n/a
   sound         4         4         0
overlays        32        32         0
--------  --------  --------  --------
   Total       123       123         0

              [  PASS  ]

Tests finished (53.335s).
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
    core      1572      1552        20
    heap        26        26         0
   files       n/a       n/a       n/a
    more        61        57         4
  params       n/a       n/a       n/a
   sound         4         4         0
overlays        32        32         0
--------  --------  --------  --------
   Total      1695      1671        24

              [  FAIL  ]

Tests finished (0.726s).

Failed assertions:
  core.pas:174 (TestConst)
  core.pas:201 (TestAdd)
  core.pas:216 (TestSubtract)
  core.pas:276 (TestShift)
  core.pas:282 (TestShift)
  core.pas:524 (TestBitOps)
  core.pas:525 (TestBitOps)
  core.pas:926 (TestVariantRecords)
  core.pas:934 (TestVariantRecords)
  core.pas:973 (TestVariantRecords)
  core.pas:974 (TestVariantRecords)
  core.pas:975 (TestVariantRecords)
  core.pas:976 (TestVariantRecords)
  core.pas:977 (TestVariantRecords)
  core.pas:2746 (TestReal)
  core.pas:2315 (TestSizeOf)
  core.pas:2320 (TestSizeOf)
  core.pas:2321 (TestSizeOf)
  core.pas:2323 (TestSizeOf)
  core.pas:2329 (TestSizeOf)
  more.pas:112 (TestSizeOfSubranges)
  more.pas:114 (TestSizeOfSubranges)
  more.pas:150 (TestNegativeLiteralBounds)
  more.pas:222 (TestForByteLimit)
```

### X16

Target flag: -t x16 — 65C02 (16-bit int, 16-bit addr, Low RAM .prg)

```text
======================================
Results of PASTA/80 version 1.00 tests
======================================

       Darwin (arm64) ---> X16

   Tests     Cases    Passed    Failed
--------  --------  --------  --------
    core       n/a       n/a       n/a
    heap        26        26         0
   files       n/a       n/a       n/a
    more        61        61         0
  params       n/a       n/a       n/a
   sound         4         4         0
overlays        32        32         0
--------  --------  --------  --------
   Total       123       123         0

              [  PASS  ]

Tests finished (29.044s).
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
    core      1572      1572         0
    heap        26        26         0
   files       194       194         0
    more        61        61         0
  params         6         6         0
   sound         4         4         0
overlays        32        32         0
--------  --------  --------  --------
   Total      1895      1895         0

              [  PASS  ]

Tests finished (38.857s).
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
    core      1572      1571         1
    heap        26        26         0
   files       194       194         0
    more        61        61         0
  params         6         6         0
   sound         4         4         0
overlays        32        32         0
--------  --------  --------  --------
   Total      1895      1894         1

              [  FAIL  ]

Tests finished (27.466s).

Failed assertions:
  core.pas:2746 (TestReal)
```

### ZX81

Target flag: -t zx81 — Z80 (16-bit int, 16-bit addr, 48 KB RAM)

```text
======================================
Results of PASTA/80 version 1.00 tests
======================================

       Darwin (arm64) ---> ZX81

   Tests     Cases    Passed    Failed
--------  --------  --------  --------
    core       n/a       n/a       n/a
    heap       ???       ???       ???
   files       n/a       n/a       n/a
    more        61        61         0
  params       n/a       n/a       n/a
   sound         4         4         0
overlays        32        32         0
--------  --------  --------  --------
   Total        97        97         0

              [  FAIL  ]

Tests finished (214.611s).
```
