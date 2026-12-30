# IR4th Internal TODO & Ideas

## Plan

### Bytecode VM & Compiler Cleanup

- Pre-resolve `OP_CALL_EXTERN` IDs to function references once at VM startup in tools/web/ir4vm.js (with a lazy-throw stub for missing externs) and remove dead `parseIr4Bin.flushTerm` and `createBrowserHost.onYield` methods, then regenerate src/plat_web_vm.h and sync docs/web/ir4vm.js.
- Allow `extern` to override a less-specific `default fn` / `default code` in src/frontend/frontend.c, then drop the `vm_` prefix across lib/bc32/ and tools/web/ir4vm.js to remove ~55 trivial forwarding wrappers (keeping wrappers only for multi-return functions, `sysexit`, or functions whose address may be taken), and rebuild docs/web/ bundles cleanly alongside it (no `vm_` fallback alias).

### Agon File Set / Package

- Publish a ready-to-run Agon SD card file set / zip package (building on `make agon-pkg` and tools/stage_pkg.py) containing the prebuilt binaries (dolce, pano, pasta80, ir4c, tela), lib/, pasta84/rtl/, curated IR4th and Pascal examples, and a short quick-start README so users can try IR4th and PASTA/80 on Agon hardware or fab-agon-emulator without building agondev or the host toolchain.

## Ideas

- Evaluate and implement dynamic stack allocation (`stackalloc`) per docs/rfc/stackalloc.md.
- Use native 24-bit `IX`/`IY` in src/backend/ez80.c (`agon`): implement `ez_mem_imm`, `ez_data_mem`, `ez_local_mem`, and `ez_local_deref` with `LD HL, (IX+d)` / `LD (IX+d), DE` for small offsets (`-128..+127`), consider an `IX` frame pointer for recursive SP-frame locals, and consider keeping the return-stack pointer (`ez_rsp_off`) in `IY` with `LEA IY, IY±3` (updating scratch `IY` uses in lib/agon/mos.ir4).

## Rejected

- `IX`/`IY` for 24-bit data access or frame pointers on classic Z80 (`z80_24` on `zxnext`/`msx2`, plus 16-bit `z80`): unlike eZ80 ADL mode, classic Z80 `IX`/`IY` are 16-bit (so they cannot bypass `__rt_materialize`) and `LD r, (IX+d)` costs 19T/3B vs `LD r, (HL)` at 7T/1B (`INC HL` 6T/1B), making multi-byte derefs and 4-byte (`:a`/`:f`/`:i32`) SP locals slower and larger than `HL`. Caching `cur_vpage` in undocumented `IXL` saves only 5T out of ~85–110T per materialize while conflicting with ESXDOS/BIOS and scratch `IY` uses in lib/zxnext/ and lib/msx2/ (and `IX`/`IY` are reserved by ZX81 SLOW mode on 16-bit Z80). On `z80_24`, reducing `__rt_materialize` calls (e.g. caching materialized local `:a` slots across back-to-back derefs) is the better path.

- Portable extended-memory module (lib/xmem.ir4): all Tier 0 targets (`x16gs`, `zxnext`, `msx2`, `agon`, `amiga`, `atari`, `web`, `arm64`) already have 24/32/64-bit `:a` pointers where `heapalloc` and normal memory ops reach all RAM. Only stock 16-bit `-t x16` (or future C64 REU / Spectrum 128K) has expansion RAM outside `:a`, and a copy-in/copy-out handle API cannot transparently back normal pointer-based code without rewriting data structures.

- Portable hardware tile-layer API: hardware tilemaps only exist on a subset of targets (VERA on X16/X16GS, ZX Next tilemap, C64 char mode) with incompatible tile formats, bit depths, palette rules, and scrolling/layering constraints, while bitmap-only targets (Agon, Amiga, Atari ST, MSX2 bitmap modes, Spectrum, Web Canvas) would require costly software emulation. Portable 2D games are better served by lib/graphics.ir4 + lib/sprite.ir4, leaving hardware tilemaps to target-native modules.

