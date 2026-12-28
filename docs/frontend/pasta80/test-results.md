# PASTA/80 Cross-Target Test Results

Automated results from running the PASTA/80 v1.00 test suites across IR4(th) targets with pasta84/selftest.py. All times in seconds (execution only, excluding host compilation).

Date: 2026-12-28

## Results Matrix

Passing cells show execution time in seconds; failing cells show passed/failed assertions.

|  | Target | ops | types | ctrl | text | heap | files | params | sound | overlays | Total |
| :---: | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
|  | Expected | 432 | 621 | 357 | 223 | 26 | 194 | 6 | 4 | 32 | 1895 |
| 🟩 | Agon | 1.4 | 1.2 | 3.7 | 1.5 | 3.0 | 6.0 | 1.1 | 4.9 | 1.1 | 24 |
| 🟩 | Amiga | 7.0 | 5.9 | 7.4 | 7.7 | 12 | 15 | 5.4 | 10 | 5.6 | 75 |
| 🟩 | ARM64 | 0.3 | 0.3 | 0.2 | 0.2 | 0.3 | 0.3 | 0.2 | 4.8 | 0.2 | 6.8 |
| 🟩 | Atari | 8.4 | 7.4 | 7.3 | 14 | 11 | 8.6 | 6.4 | 11 | 6.5 | 80 |
| 🟩 | C64 | 95 | 7.5 | 469 | 122 | 54 | —² | —¹ | 6.0 | 1.9 | 755 |
| 🟩 | CP/M | 0.2 | 0.0 | 0.1 | 0.3 | 0.1 | 8.9 | 0.0 | 0.0 | 0.0 | 9.8 |
| 🟩 | MSX2 | 37 | 26 | 103 | 67 | 80 | 288 | 16 | 20 | 17 | 656 |
| 🟩 | RV32 | 0.0 | 0.0 | 0.0 | 0.0 | 0.1 | —¹ | —¹ | 0.0 | 0.0 | 0.2 |
| 🟩 | Web | 0.0 | 0.0 | 0.4 | 0.1 | 0.2 | —¹ | —¹ | 0.0 | 0.0 | 0.7 |
| 🟩 | X16 | 8.0 | 1.6 | 11 | 11 | 24 | 60 | 1.0 | 5.4 | 1.0 | 123 |
| 🟩 | X16GS | 2.0 | 1.2 | 4.2 | 4.5 | 19 | 5.2 | 0.9 | 5.4 | 0.9 | 43 |
| 🟩 | ZX Next | 1.3 | 0.6 | 8.3 | 2.9 | 5.3 | 4.0 | 0.1 | 4.7 | 0.2 | 27 |
| 🟩 | ZX Spec. | 25 | 13 | 31 | 59 | 33 | —¹ | —¹ | 7.6 | 3.3 | 172 |

1. No host filesystem or CLI argument vector exposed for these targets/suites.
2. C64 1541 DOS is sequential-only (no fsseek or fsmode_readwrite); files.pas requires random-access Seek.
3. Incomplete or mismatched suite assertion counts (including timed-out ??? suites).

## Timing Progression

| Date | Agon | Amiga | ARM64 | Atari | C64 | CP/M | MSX2 | RV32 | Web | X16 | X16GS | ZX Next | ZX Spec. |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 2026-11-29 | 36🟦 | — | 4.7🟦 | — | 999🟥 | 1.0🟥 | — | 0.4🟦 | 1.0🟦 | 57🟦 | 76🟩 | — | — |
| 2026-12-02 | 34🟦 | 49🟦 | 4.6🟦 | — | 981🟥 | 16🟥 | — | 0.3🟦 | 0.7🟦 | 33🟦 | 63🟩 | — | — |
| 2026-12-09 | 35🟦 | 610🟥 | 4.8🟦 | — | 955🟥 | 24🟥 | — | 0.3🟦 | 0.8🟦 | 13🟦 | 64🟩 | — | — |
| 2026-12-13 | 606🟦 | 14🟦 | 4.7🟦 | — | 684🟥 | 14🟥 | — | 0.3🟦 | 0.8🟦 | 29🟦 | 64🟩 | — | — |
| 2026-12-17 | 35🟦 | 14🟦 | 7.0🟦 | — | 684🟥 | 13🟥 | — | 0.3🟦 | 0.8🟦 | 29🟦 | 64🟩 | — | — |
| 2026-12-27 | 22🟦 | 11🟦 | 6.9🟦 | — | 84🟥 | 13🟥 | — | 0.3🟦 | 0.7🟦 | 29🟦 | 39🟩 | — | — |
| 2026-12-28 | 24🟩 | 75🟩 | 6.8🟩 | 80🟩 | 755🟩 | 9.8🟩 | 656🟩 | 0.2🟩 | 0.7🟩 | 123🟩 | 43🟩 | 27🟩 | 172🟩 |

All times in seconds.

## Reproducing

```sh
python3 pasta84/selftest.py                # run all available targets
python3 pasta84/selftest.py -t x16gs       # run a single target
python3 pasta84/selftest.py --update-docs  # refresh this page
```
