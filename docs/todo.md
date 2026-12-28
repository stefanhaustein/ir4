# IR4th Internal TODO & Ideas

Short working list of concrete follow-ups and open issues. Prune entries once implemented.

## Commander X16 (-t x16)

- Add `"IR4A"` CLI argument mailbox support at `$0500..$05FF`: keep the streaming loader in src/platform/x16.c out of `$0500..$05FF` (e.g. run it at `$0600..$07FF` or cap the copy to `$0400..$04FF`), implement `sysargc`/`sysargv` in lib/x16/system.ir4 matching lib/x16gs/system.ir4, and enable the PASTA/80 `params` suite on x16.
- Document the `"IR4A"` argument mailbox binary layout (`"IR4A"` magic, `u8` argc, NUL-terminated argument strings, and per-target address/size limits) in one canonical place referenced by x16, x16gs, and zxnext docs.
- Consider an optional lib/x16/hram.ir4 module exposing remaining High RAM banks (`(last_code_bank + 1)..MEMTOP` via KERNAL `MEMTOP` `$FF99`) for programs that want explicit bulk data buffers beyond Low RAM.

## PASTA/80 Cross-Target Test Gaps

Tracked from docs/frontend/pasta80/test-results.md:

- Amiga (`-t amiga`): evaluate adding `sound` support (currently `n/a`).
- Atari (`-t atari`): fix `heap.pas:118` (`TestStress`, 17/26 passed).
- C64 (`-t c64`): diagnose `files` suite timeout.
- CP/M (`-t cpm`): fix `files` failures (180/195 in `TestTextWithStrings`, `TestTypedFileIO`, and `TestLargeFiles`) and `core.pas:2746` (`TestReal`).
- X16 (`-t x16`): investigate `core` 6 `wozfp` float assertions (`TestConst`, `TestReal`, `TestVal`) and `files` 34 failures (`TestTextBooleanResultBytes`, `TestTextReadLnBounds`, `TestTypedFileIO`, `TestLargeFiles`, `TestIOResult` — align lib/x16/file.ir4 with lib/x16gs/file.ir4).
- ZX Next (`-t zxnext`): fix `core.pas:2746` (`TestReal`, 1571/1572).
- ZX81 (`-t zx81`): diagnose `heap` suite timeout.
