# IR4th Internal TODO & Ideas

## Plan

### Bytecode VM & Compiler Cleanup

- Pre-resolve `OP_CALL_EXTERN` IDs to function references once at VM startup in tools/web/ir4vm.js (with a lazy-throw stub for missing externs) and remove dead `parseIr4Bin.flushTerm` and `createBrowserHost.onYield` methods, then regenerate src/plat_web_vm.h and sync docs/web/ir4vm.js.
- Allow `extern` to override a less-specific `default fn` / `default code` in src/frontend/frontend.c, then drop the `vm_` prefix across lib/bc32/ and tools/web/ir4vm.js to remove ~55 trivial forwarding wrappers (keeping wrappers only for multi-return functions, `sysexit`, or functions whose address may be taken), and rebuild docs/web/ bundles cleanly alongside it (no `vm_` fallback alias).

### Non-Scrolling Tilemap (lib/tile.ir4)

- Add a dedicated non-scrolling 8x8 opaque tile mode prioritizing 8-bit performance and colorful backgrounds (especially C64) over hires pixel drawing, using hardware character/tile modes where available and pre-baked 8x8 bitmap fallbacks elsewhere while staying compatible with lib/sprite.ir4 and gfxvsync and completely independent of graphics.ir4 bitmap modes (`gfxrgb`).
- Minimal API: `tileinit ( )`, `tiledone ( )`, `tilecols ( -> :i )`, `tilerows ( -> :i )`, `tilecount ( -> :i )`, `tilepal ( pal :a ncolors :i )`, `tileborder ( ci :i )`, `tiledef ( id :i data :a -> :i )`, `tileglyph ( id :i c0 :i c1 :i fg :i bg :i )`, `tiledraw ( col :i row :i id :i )`, `tileclear ( id :i )`, and `tiletext ( col :i row :i s :a len :i fg :i )`. Grid is at least 32x24 across all targets (40x25+ on C64, X16, X16GS, ZX Next, Agon, Amiga, Atari ST, and Web), with at least 128 custom tile slots separate from preloaded ASCII text.
- Palette and baking model: `tilepal` defines a shared 16-entry RGB palette (`3 * ncolors` bytes; slot 0 = global bg, slots 1..2 = C64 shared multicolor registers, 3..15 = additional colors; `tileinit` preloads the default 16-color ANSI/CGA palette). Pixel targets use `tiledef` (`data` = 64 bytes indexing `tilepal` `0..15`, checkerboard placeholder for undefined slots; `tileglyph` is a no-op). Text terminals (ANSI/CP/M 2-col 40x24 square cells, ZX81 32x24) use `tileglyph` (`[]` placeholder for undefined slots; `tiledef` is a no-op returning 1). `tiledraw(col, row, id)` is O(1) everywhere with no dynamic recoloring.
- Target backends over a small portable fallback in lib/tile.ir4 (lib/__tilegfx.ir4):
  - C64 (implemented): VIC Bank 3 hardware Multicolor Character Mode (40x25, `$CC00` screen RAM, `$D800` Color RAM, `$E000..$E7FF` 2 KB charset under KERNAL with preloaded ASCII + 128 custom tiles, existing `$C000..$CBFF` sprites untouched). `tiledraw` is 2 byte writes (`$CC00` + `$D800`); `$D800` bit 3 selects hires 8x8 (`<= 2` colors in `{bg, fg 0..7}` and HUD text) vs. multicolor 4x8 (`$D021/$D022/$D023` global 16-color registers from `tilepal[0..2]` + greedy per-cell accent `0..7`) per cell.
  - X16 / X16GS: VERA hardware 40x30 4-bpp tilemap (2 bytes/cell in VRAM, VERA palette entries 0..15 from `tilepal`, sprites untouched).
  - ZX Next: Bank 5 hardware 40x32 4-bpp tilemap (`NEXTREG $6B`, 2 bytes/cell, dedicated tilemap palette `NEXTREG $43, $30` from `tilepal`, sprites untouched).
  - MSX2: V9938 SCREEN 4 hardware pattern table (32x24, 1 byte/cell, 16-color hardware palette from `tilepal`, Sprite Mode 2 untouched).
  - Agon: VDP bitmaps in 320x240 (`VDU 23, 27, 3`, bitmap IDs partitioned from lib/agon/sprite.ir4).
  - Amiga / Atari ST: 4-bpp bitmap fallback with hardware palette from `tilepal` (`COLOR00..15` on Amiga leaving `COLOR17..31` for sprites) and pre-converted planar 8x8 byte-aligned copy (zero bit-shifting; or `BltBitMap` on Amiga).
  - Web: offscreen cached tile images drawn via `drawImage`.

## Ideas

- Evaluate and implement dynamic stack allocation (`stackalloc`) per docs/rfc/stackalloc.md.
- Use native 24-bit `IX`/`IY` in src/backend/ez80.c (`agon`): implement `ez_mem_imm`, `ez_data_mem`, `ez_local_mem`, and `ez_local_deref` with `LD HL, (IX+d)` / `LD (IX+d), DE` for small offsets (`-128..+127`), consider an `IX` frame pointer for recursive SP-frame locals, and consider keeping the return-stack pointer (`ez_rsp_off`) in `IY` with `LEA IY, IY±3` (updating scratch `IY` uses in lib/agon/mos.ir4).

## Rejected

- `IX`/`IY` for 24-bit data access or frame pointers on classic Z80 (`z80_24` on `zxnext`/`msx2`, plus 16-bit `z80`): unlike eZ80 ADL mode, classic Z80 `IX`/`IY` are 16-bit (so they cannot bypass `__rt_materialize`) and `LD r, (IX+d)` costs 19T/3B vs `LD r, (HL)` at 7T/1B (`INC HL` 6T/1B), making multi-byte derefs and 4-byte (`:a`/`:f`/`:i32`) SP locals slower and larger than `HL`. Caching `cur_vpage` in undocumented `IXL` saves only 5T out of ~85–110T per materialize while conflicting with ESXDOS/BIOS and scratch `IY` uses in lib/zxnext/ and lib/msx2/ (and `IX`/`IY` are reserved by ZX81 SLOW mode on 16-bit Z80). On `z80_24`, reducing `__rt_materialize` calls (e.g. caching materialized local `:a` slots across back-to-back derefs) is the better path.

- Portable extended-memory module (lib/xmem.ir4): all Tier 0 targets (`x16gs`, `zxnext`, `msx2`, `agon`, `amiga`, `atari`, `web`, `arm64`) already have 24/32/64-bit `:a` pointers where `heapalloc` and normal memory ops reach all RAM. Only stock 16-bit `-t x16` (or future C64 REU / Spectrum 128K) has expansion RAM outside `:a`, and a copy-in/copy-out handle API cannot transparently back normal pointer-based code without rewriting data structures.

- Scrolling / multi-layer hardware tilemap API: pixel-scrolled multi-layer hardware tilemaps only exist on a subset of targets (VERA on X16/X16GS, ZX Next tilemap, C64 smooth-scroll char mode) with incompatible scroll/wrap registers, flip bits, and layering rules, while bitmap-only targets (Agon, Amiga, Atari ST, MSX2 bitmap modes, Spectrum, Web Canvas) would require costly software emulation. Non-scrolling cell-grid tiles are covered by lib/tile.ir4 above, leaving scrolled/layered hardware tilemaps to target-native modules.

