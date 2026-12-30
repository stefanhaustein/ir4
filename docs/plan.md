# IR4th Internal TODO & Ideas

## Plan

### Bytecode VM & Compiler Cleanup

- Pre-resolve `OP_CALL_EXTERN` IDs to function references once at VM startup in tools/web/ir4vm.js (with a lazy-throw stub for missing externs) and remove dead `parseIr4Bin.flushTerm` and `createBrowserHost.onYield` methods, then regenerate src/plat_web_vm.h and sync docs/web/ir4vm.js.
- Allow `extern` to override a less-specific `default fn` / `default code` in src/frontend/frontend.c, then drop the `vm_` prefix across lib/bc32/ and tools/web/ir4vm.js to remove ~55 trivial forwarding wrappers (keeping wrappers only for multi-return functions, `sysexit`, or functions whose address may be taken), and rebuild docs/web/ bundles cleanly alongside it (no `vm_` fallback alias).

### Agon File Set / Package

- Publish a ready-to-run Agon SD card file set / zip package (building on `make agon-pkg` and tools/stage_pkg.py) containing the prebuilt binaries (dolce, pano, pasta80, ir4c, tela), lib/, pasta84/rtl/, curated IR4th and Pascal examples, and a short quick-start README so users can try IR4th and PASTA/80 on Agon hardware or fab-agon-emulator without building agondev or the host toolchain.

### Non-Scrolling Tilemap (lib/tile.ir4)

- Add a dedicated non-scrolling 8x8 opaque tile mode prioritizing 8-bit performance and colorful backgrounds (especially C64) over hires pixel drawing, using hardware character/tile modes where available and pre-baked 8x8 bitmap/attribute fallbacks elsewhere while staying compatible with lib/sprite.ir4, gfxrgb, gfxborder, and gfxvsync.
- Minimal API: `tileinit ( )`, `tiledone ( )`, `tilecols ( -> :i )`, `tilerows ( -> :i )`, `tilecount ( -> :i )`, `tilecolors ( bg :i c1 :i c2 :i )`, `tiledef ( id :i data :a pal :a ncolors :i -> :i )`, `tiledraw ( col :i row :i id :i )`, `tileclear ( id :i )`, and `tiletext ( col :i row :i s :a len :i fg :i )`. Grid is at least 32x24 across all targets (40x25+ on C64, X16, X16GS, ZX Next, Agon, Amiga, Atari ST, and Web), with at least 128 custom tile slots separate from preloaded ASCII text.
- Color and baking model: `tilecolors` sets the global background and 2 shared multicolor colors; `tiledef` bakes an opaque 8x8 tile (`data` = 64 bytes indexing `pal` of `gfxrgb` values) into native format once so `tiledraw(col, row, id)` is O(1) everywhere with no dynamic recoloring.
- Target backends over a small portable fallback in lib/tile.ir4 (backed by lib/graphics.ir4, downsampling to 1 cell on ANSI `1x2`, ZX81 `2x2`, and CP/M `1x1`):
  - C64: VIC Bank 3 hardware Multicolor Character Mode (40x25, `$CC00` screen RAM, `$D800` Color RAM, `$E000..$E7FF` 2 KB charset under KERNAL with preloaded ASCII + 128 custom tiles, existing `$C000..$CBFF` sprites untouched). `tiledraw` is 2 byte writes (`$CC00` + `$D800`); `$D800` bit 3 selects hires 8x8 (`<= 2` colors and HUD text) vs. multicolor 4x8 (`$D021/$D022/$D023` global 16-color registers + per-cell accent `0..7`) per cell.
  - X16 / X16GS: VERA hardware 40x30 4-bpp or 8-bpp tilemap (2 bytes/cell in VRAM, sprites untouched).
  - ZX Next: Bank 5 hardware 40x32 4-bpp tilemap (`NEXTREG $6B`, 2 bytes/cell, sprites untouched).
  - MSX2: V9938 SCREEN 4 hardware pattern table (32x24, 1 byte/cell, Sprite Mode 2 untouched) or SCREEN 8 offscreen VRAM `HMMM` blitter (32x26, 8-bpp).
  - Agon: VDP bitmaps in 320x240 (`VDU 23, 27, 3`, bitmap IDs partitioned from lib/agon/sprite.ir4).
  - Amiga / Atari ST: bitmap fallback with pre-converted planar 8x8 byte-aligned copy (zero bit-shifting; or `BltBitMap` on Amiga).
  - ZX Spectrum: ULA 256x192 bitmap + 32x24 attribute-cell fallback (8 bitmap bytes + 1 attribute byte per cell, quantizing >2 colors to dominant paper/ink at `tiledef`).
  - Web: offscreen cached tile images drawn via `drawImage`.

## Ideas

- Evaluate and implement dynamic stack allocation (`stackalloc`) per docs/rfc/stackalloc.md.
- Use native 24-bit `IX`/`IY` in src/backend/ez80.c (`agon`): implement `ez_mem_imm`, `ez_data_mem`, `ez_local_mem`, and `ez_local_deref` with `LD HL, (IX+d)` / `LD (IX+d), DE` for small offsets (`-128..+127`), consider an `IX` frame pointer for recursive SP-frame locals, and consider keeping the return-stack pointer (`ez_rsp_off`) in `IY` with `LEA IY, IY±3` (updating scratch `IY` uses in lib/agon/mos.ir4).

## Rejected

- `IX`/`IY` for 24-bit data access or frame pointers on classic Z80 (`z80_24` on `zxnext`/`msx2`, plus 16-bit `z80`): unlike eZ80 ADL mode, classic Z80 `IX`/`IY` are 16-bit (so they cannot bypass `__rt_materialize`) and `LD r, (IX+d)` costs 19T/3B vs `LD r, (HL)` at 7T/1B (`INC HL` 6T/1B), making multi-byte derefs and 4-byte (`:a`/`:f`/`:i32`) SP locals slower and larger than `HL`. Caching `cur_vpage` in undocumented `IXL` saves only 5T out of ~85–110T per materialize while conflicting with ESXDOS/BIOS and scratch `IY` uses in lib/zxnext/ and lib/msx2/ (and `IX`/`IY` are reserved by ZX81 SLOW mode on 16-bit Z80). On `z80_24`, reducing `__rt_materialize` calls (e.g. caching materialized local `:a` slots across back-to-back derefs) is the better path.

- Portable extended-memory module (lib/xmem.ir4): all Tier 0 targets (`x16gs`, `zxnext`, `msx2`, `agon`, `amiga`, `atari`, `web`, `arm64`) already have 24/32/64-bit `:a` pointers where `heapalloc` and normal memory ops reach all RAM. Only stock 16-bit `-t x16` (or future C64 REU / Spectrum 128K) has expansion RAM outside `:a`, and a copy-in/copy-out handle API cannot transparently back normal pointer-based code without rewriting data structures.

- Scrolling / multi-layer hardware tilemap API: pixel-scrolled multi-layer hardware tilemaps only exist on a subset of targets (VERA on X16/X16GS, ZX Next tilemap, C64 smooth-scroll char mode) with incompatible scroll/wrap registers, flip bits, and layering rules, while bitmap-only targets (Agon, Amiga, Atari ST, MSX2 bitmap modes, Spectrum, Web Canvas) would require costly software emulation. Non-scrolling cell-grid tiles are covered by lib/tile.ir4 above, leaving scrolled/layered hardware tilemaps to target-native modules.

