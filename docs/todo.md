# IR4th Internal TODO & Ideas

## Plan

### Bytecode VM & Compiler Cleanup

- Pre-resolve `OP_CALL_EXTERN` IDs to function references once at VM startup in tools/web/ir4vm.js (with a lazy-throw stub for missing externs) and remove dead `parseIr4Bin.flushTerm` and `createBrowserHost.onYield` methods, then regenerate src/plat_web_vm.h and sync docs/web/ir4vm.js.
- Allow `extern` to override a less-specific `default fn` / `default code` in src/frontend/frontend.c, then drop the `vm_` prefix across lib/bc32/ and tools/web/ir4vm.js to remove ~55 trivial forwarding wrappers (keeping wrappers only for multi-return functions, `sysexit`, or functions whose address may be taken), and rebuild docs/web/ bundles cleanly alongside it (no `vm_` fallback alias).

## Ideas

- Evaluate and implement dynamic stack allocation (`stackalloc`) per docs/rfc/stackalloc.md.

## Rejected

- Portable extended-memory module (lib/xmem.ir4): all Tier 0 targets (`x16gs`, `zxnext`, `msx2`, `agon`, `amiga`, `atari`, `web`, `arm64`) already have 24/32/64-bit `:a` pointers where `heapalloc` and normal memory ops reach all RAM. Only stock 16-bit `-t x16` (or future C64 REU / Spectrum 128K) has expansion RAM outside `:a`, and a copy-in/copy-out handle API cannot transparently back normal pointer-based code without rewriting data structures.

- Portable hardware tile-layer API: hardware tilemaps only exist on a subset of targets (VERA on X16/X16GS, ZX Next tilemap, C64 char mode) with incompatible tile formats, bit depths, palette rules, and scrolling/layering constraints, while bitmap-only targets (Agon, Amiga, Atari ST, MSX2 bitmap modes, Spectrum, Web Canvas) would require costly software emulation. Portable 2D games are better served by lib/graphics.ir4 + lib/sprite.ir4, leaving hardware tilemaps to target-native modules.

