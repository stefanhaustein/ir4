# IR4th Internal TODO & Ideas

Short working list of concrete follow-ups and open issues. Prune entries once implemented.

## Standard Library & Cross-Target

- Consider a portable extended-memory module (e.g. lib/xmem.ir4) with a copy-in/copy-out API (handle/offset to caller buffer) backed by `heapalloc`/`memcpy` by default on flat and virtual-24-bit targets (`zxnext`, `msx2`), and overridden by 16-bit targets with bank-switched or DMA expansion RAM — starting with lib/x16/xmem.ir4 exposing remaining High RAM banks (`(last_code_bank + 1)..MEMTOP` via KERNAL `MEMTOP` `$FF99`) from `pinned` Bank 0 helpers, and extensible to future targets such as C64 REU or Spectrum 128K.

## Bytecode VM & Compiler Cleanup

- Simplify VM extern name mapping across lib/bc32/ and tools/web/ir4vm.js: drop the `vm_` prefix in the JS host extern tables so 0/1-return functions can be declared directly as `extern <name> (...)` instead of ~55 trivial `fn <name>` forwarding wrappers (keeping wrappers only for multi-return functions, `sysexit`, or functions whose address may be taken).
- Pre-resolve `OP_CALL_EXTERN` IDs to function references once at VM startup in tools/web/ir4vm.js instead of doing `img.externs[id]` -> `host.externs[name]` on every call, and deduplicate shared extern table scaffolding between the browser and headless Node/JSC hosts.
- Remove dead 24-bit (`addr_bytes == 3` / `word_bytes == 3`) branches in src/backend/bc.c left over after removing eZ80 compact mode.
- Decide whether to remove the standalone 16-bit `be_bc` target (`-t bc` and lib/bc/), since 6502 compact mode calls `bc_emit_*` directly without `be_bc` and web uses `be_bc32`.

## Language & RFCs

- Evaluate and implement dynamic stack allocation (`stackalloc`) per docs/rfc/stackalloc.md.
