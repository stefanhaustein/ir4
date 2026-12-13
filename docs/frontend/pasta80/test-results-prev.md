# PASTA/80 Cross-Target Test Results

Automated results from running the PASTA/80 v1.00 test suites across IR4(th) targets with pasta84/selftest.py.

Date: 2026-12-09

## Results Matrix (Passed Assertions)

|  | Target | core | heap | files | more | params | sound | overlays | Total | Time |
| :---: | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
|  | Expected | 1572 | 26 | 194 | 49 | 6 | 4 | 32 | 1883 |  |
| 🟦 | [Agon](#agon) | ²⁾1551 | 26 | 194 | ²⁾45 | 6 | 4 | 32 | 1858 | 34.82s |
| 🟥 | [Amiga](#amiga) | ²⁾1547 | 26 | ⁴⁾??? | ²⁾45 | ²⁾5 | n/a | 32 | 1655 | 609.91s |
| 🟦 | [ARM64](#arm64) | ²⁾1551 | 26 | 194 | ²⁾45 | ²⁾5 | 4 | 32 | 1857 | 4.76s |
| 🟥 | [C64](#c64) | ¹⁾n/a | 26 | ⁴⁾??? | 49 | ³⁾n/a | 4 | 32 | 111 | 954.91s |
| 🟥 | [CP/M](#cpm) | 1571 | 26 | ⁴⁾180 | 49 | 6 | 4 | 32 | 1868 | 24.03s |
| 🟦 | [RV32](#rv32) | ²⁾1552 | 26 | ³⁾n/a | ²⁾45 | ³⁾n/a | 4 | 32 | 1659 | 0.34s |
| 🟦 | [Web](#web) | ²⁾1552 | 26 | ³⁾n/a | ²⁾45 | ³⁾n/a | 4 | 32 | 1659 | 0.75s |
| 🟩 | [X16](#x16) | ¹⁾n/a | 26 | ³⁾n/a | 49 | ³⁾n/a | 4 | 32 | 111 | 13.17s |
| 🟩 | [X16GS](#x16gs) | 1572 | 26 | 194 | 49 | 6 | 4 | 32 | 1883 | 63.76s |
| 🟥 | [ZX81](#zx81) | ¹⁾n/a | ⁴⁾??? | ³⁾n/a | 49 | ³⁾n/a | 4 | ⁴⁾??? | 53 | 387.18s |

## Notes

1. 64 KB RAM targets (C64, X16, ZX81): core exceeds the 64 KB address space without bank switching or disk overlays (CP/M uses `-t cpm-ovl`).
2. 24/32/64-bit integer targets (Agon, ARM64, RV32, Web): Pascal Integer maps to IR4(th)'s native :i cell (3, 4, or 8 bytes), which accounts for the core and more assertions checking SizeOf(Integer) = 2 or 16-bit overflow wraparound (plus ParamStr(0) = '' on POSIX ARM64).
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
    more        49        45         4
  params         6         6         0
   sound         4         4         0
overlays        32        32         0
--------  --------  --------  --------
   Total      1883      1858        25

              [  FAIL  ]

Tests finished (34.820s).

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
   files       ???       ???       ???
    more        49        45         4
  params         6         5         1
   sound       n/a       n/a       n/a
overlays        32        32         0
--------  --------  --------  --------
   Total      1685      1655        30

              [  FAIL  ]

Tests finished (609.909s).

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
    more        49        45         4
  params         6         5         1
   sound         4         4         0
overlays        32        32         0
--------  --------  --------  --------
   Total      1883      1857        26

              [  FAIL  ]

Tests finished (4.762s).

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
    more        49        49         0
  params       n/a       n/a       n/a
   sound         4         4         0
overlays        32        32         0
--------  --------  --------  --------
   Total       111       111         0

              [  FAIL  ]

Tests finished (954.908s).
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
    more        49        49         0
  params         6         6         0
   sound         4         4         0
overlays        32        32         0
--------  --------  --------  --------
   Total      1884      1868        16

Wrong number of tests (1883 expected)!

              [  FAIL  ]

Tests finished (24.026s).

Failed assertions:
  core.pas:3297 (TestVal)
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
    more        49        45         4
  params       n/a       n/a       n/a
   sound         4         4         0
overlays        32        32         0
--------  --------  --------  --------
   Total      1683      1659        24

              [  FAIL  ]

Tests finished (0.342s).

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
    more        49        45         4
  params       n/a       n/a       n/a
   sound         4         4         0
overlays        32        32         0
--------  --------  --------  --------
   Total      1683      1659        24

              [  FAIL  ]

Tests finished (0.754s).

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
    more        49        49         0
  params       n/a       n/a       n/a
   sound         4         4         0
overlays        32        32         0
--------  --------  --------  --------
   Total       111       111         0

              [  PASS  ]

Tests finished (13.169s).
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
    more        49        49         0
  params         6         6         0
   sound         4         4         0
overlays        32        32         0
--------  --------  --------  --------
   Total      1883      1883         0

              [  PASS  ]

Tests finished (63.764s).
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
    more        49        49         0
  params       n/a       n/a       n/a
   sound         4         4         0
overlays       ???       ???       ???
--------  --------  --------  --------
   Total        53        53         0

              [  FAIL  ]

Tests finished (387.185s).
```
