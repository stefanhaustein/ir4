# IR4th Internal TODO & Ideas

Short working list of concrete follow-ups and open issues. Prune entries once implemented.

## Standard Library & Cross-Target

- Consider a portable extended-memory module (e.g. lib/xmem.ir4) with a copy-in/copy-out API (handle/offset to caller buffer) backed by `heapalloc`/`memcpy` by default on flat and virtual-24-bit targets (`zxnext`, `msx2`), and overridden by 16-bit targets with bank-switched or DMA expansion RAM — starting with lib/x16/xmem.ir4 exposing remaining High RAM banks (`(last_code_bank + 1)..MEMTOP` via KERNAL `MEMTOP` `$FF99`) from `pinned` Bank 0 helpers, and extensible to future targets such as C64 REU or Spectrum 128K.

## PASTA/80 Cross-Target Test Gaps

Tracked from docs/frontend/pasta80/test-results.md:

- Amiga (`-t amiga`): evaluate adding `sound` support (currently `n/a`).
- Atari (`-t atari`): fix `heap.pas:118` (`TestStress`, 17/26 passed).
- C64 (`-t c64`): diagnose `files` suite timeout.
- CP/M (`-t cpm`): fix `files` failures (180/195 in `TestTextWithStrings`, `TestTypedFileIO`, and `TestLargeFiles`) and `core.pas:2746` (`TestReal`).
- X16 (`-t x16`): investigate `core` 6 `wozfp` float assertions (`TestConst`, `TestReal`, `TestVal`) and `files` 34 failures (`TestTextBooleanResultBytes`, `TestTextReadLnBounds`, `TestTypedFileIO`, `TestLargeFiles`, `TestIOResult` — align lib/x16/file.ir4 with lib/x16gs/file.ir4).
- ZX Next (`-t zxnext`): fix `core.pas:2746` (`TestReal`, 1571/1572).
- ZX81 (`-t zx81`): diagnose `heap` suite timeout.
