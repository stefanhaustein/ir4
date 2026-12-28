# PASTA/80 Cross-Target Test Results

Automated results from running the PASTA/80 v1.00 test suites across IR4(th) targets with pasta84/selftest.py.

Date: 2026-12-28

## Results Matrix (Passed Assertions)

|  | Target | ops | types | ctrl | text | heap | files | params | sound | overlays | Total | Time |
| :---: | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
|  | Expected | 432 | 621 | 357 | 223 | 26 | 194 | 6 | 4 | 32 | 1895 |  |
| 🟩 | Agon | 432 | 621 | 357 | 223 | 26 | 194 | 6 | 4 | 32 | 1895 | 24.12s |
| 🟩 | Amiga | 432 | 621 | 357 | 223 | 26 | 194 | 6 | 4 | 32 | 1895 | 75.01s |
| 🟩 | ARM64 | 432 | 621 | 357 | 223 | 26 | 194 | 6 | 4 | 32 | 1895 | 7.56s |
| 🟩 | Atari | 432 | 621 | 357 | 223 | 26 | 194 | 6 | 4 | 32 | 1895 | 79.59s |
| 🟩 | C64 | 432 | 621 | 357 | 223 | 26 | —² | —¹ | 4 | 32 | 1695 | 754.89s |
| 🟩 | CP/M | 432 | 621 | 357 | 223 | 26 | 194 | 6 | 4 | 32 | 1895 | 9.80s |
| 🟩 | RV32 | 432 | 621 | 357 | 223 | 26 | —¹ | —¹ | 4 | 32 | 1695 | 0.38s |
| 🟩 | Web | 432 | 621 | 357 | 223 | 26 | —¹ | —¹ | 4 | 32 | 1695 | 0.80s |
| 🟩 | X16 | 432 | 621 | 357 | 223 | 26 | 194 | 6 | 4 | 32 | 1895 | 122.90s |
| 🟩 | X16GS | 432 | 621 | 357 | 223 | 26 | 194 | 6 | 4 | 32 | 1895 | 37.92s |
| 🟩 | ZX Next | 432 | 621 | 357 | 223 | 26 | 194 | 6 | 4 | 32 | 1895 | 27.64s |
| 🟩 | ZX Spec. | 432 | 621 | 357 | 223 | 26 | —¹ | —¹ | 4 | 32 | 1695 | 172.34s |

1. No host filesystem or CLI argument vector exposed for these targets/suites.
2. C64 1541 DOS is sequential-only (no fsseek or fsmode_readwrite); files.pas requires random-access Seek.
3. Incomplete or mismatched suite assertion counts (including timed-out ??? suites).

## Timing Progression

| Date | Agon | Amiga | ARM64 | Atari | C64 | CP/M | RV32 | Web | X16 | X16GS | ZX Next | ZX Spec. |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 2026-11-29 | 36🟦 | — | 4.7🟦 | — | 999🟥 | 1.0🟥 | 0.4🟦 | 1.0🟦 | 57🟦 | 76🟩 | — | — |
| 2026-12-02 | 34🟦 | 49🟦 | 4.6🟦 | — | 981🟥 | 16🟥 | 0.3🟦 | 0.7🟦 | 33🟦 | 63🟩 | — | — |
| 2026-12-09 | 35🟦 | 610🟥 | 4.8🟦 | — | 955🟥 | 24🟥 | 0.3🟦 | 0.8🟦 | 13🟦 | 64🟩 | — | — |
| 2026-12-13 | 606🟦 | 14🟦 | 4.7🟦 | — | 684🟥 | 14🟥 | 0.3🟦 | 0.8🟦 | 29🟦 | 64🟩 | — | — |
| 2026-12-17 | 35🟦 | 14🟦 | 7.0🟦 | — | 684🟥 | 13🟥 | 0.3🟦 | 0.8🟦 | 29🟦 | 64🟩 | — | — |
| 2026-12-27 | 22🟦 | 11🟦 | 6.9🟦 | — | 84🟥 | 13🟥 | 0.3🟦 | 0.7🟦 | 29🟦 | 39🟩 | — | — |
| 2026-12-28 | 24🟩 | 75🟩 | 7.6🟩 | 80🟩 | 755🟩 | 9.8🟩 | 0.4🟩 | 0.8🟩 | 123🟩 | 38🟩 | 28🟩 | 172🟩 |

All times in seconds.

## Reproducing

```sh
python3 pasta84/selftest.py                # run all available targets
python3 pasta84/selftest.py -t x16gs       # run a single target
python3 pasta84/selftest.py --update-docs  # refresh this page
```
