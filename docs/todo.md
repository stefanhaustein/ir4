# IR4th Internal TODO & Ideas

Short working list of concrete follow-ups and open issues. Prune entries once implemented.

## Standard Library & Cross-Target

- Consider a portable extended-memory module (e.g. lib/xmem.ir4) with a copy-in/copy-out API (handle/offset to caller buffer) backed by `heapalloc`/`memcpy` by default on flat and virtual-24-bit targets (`zxnext`, `msx2`), and overridden by 16-bit targets with bank-switched or DMA expansion RAM — starting with lib/x16/xmem.ir4 exposing remaining High RAM banks (`(last_code_bank + 1)..MEMTOP` via KERNAL `MEMTOP` `$FF99`) from `pinned` Bank 0 helpers, and extensible to future targets such as C64 REU or Spectrum 128K.

## Bytecode VM & Compiler Cleanup

- Pre-resolve `OP_CALL_EXTERN` IDs to function references once at VM startup in tools/web/ir4vm.js (with a lazy-throw stub for missing externs) and remove dead `parseIr4Bin.flushTerm` and `createBrowserHost.onYield` methods, then regenerate src/plat_web_vm.h and sync docs/web/ir4vm.js.
- Allow `extern` to override a less-specific `default fn` / `default code` in src/frontend/frontend.c, then drop the `vm_` prefix across lib/bc32/ and tools/web/ir4vm.js to remove ~55 trivial forwarding wrappers (keeping wrappers only for multi-return functions, `sysexit`, or functions whose address may be taken), and rebuild docs/web/ bundles cleanly alongside it (no `vm_` fallback alias).

## Language & RFCs

- Evaluate and implement dynamic stack allocation (`stackalloc`) per docs/rfc/stackalloc.md.
