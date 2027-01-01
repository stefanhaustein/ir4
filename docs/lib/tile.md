# tile

[← Library Index](README.md) · Source: [lib/tile.ir4](../../lib/tile.ir4)

Non-scrolling 8x8 opaque tilemap (default: lib/graphics.ir4 fallback)
Dedicated cell-grid tile mode compatible with lib/sprite.ir4 and gfxvsync, with its own
16-entry RGB palette (tilepal) completely independent of graphics.ir4 bitmap modes and gfxrgb.

Grid & slots:
- Provides at least 32x24 tile cells and at least 256 uniform tile slots (0..tilecount-1).
- tileinit clears slot 0 to solid pal[0] (blank), fills slots 1..tilecount-1 with a checkerboard
  placeholder (or `[]` on text terminals), and clears the screen to slot 0. No font is preloaded;
  call tilefont (or tiledef1/tiledef with gfxglyph) to load glyphs into any chosen slot range.

Palette semantics (tilepal, indices 0..15):
- 0: global background (bit-0 color of tiledef1, blank slot 0, and C64 `$D021`).
- 1, 2: global shared multicolor slots (C64 `$D022`, `$D023`; regular colors on 4/8-bpp targets).
  On C64, place colors that map to VIC-II 8..15 (greys, brown, orange, light tints) in 0..2
  because per-cell accents are limited to VIC-II 0..7.
- 3..15: per-tile accent/foreground entries (16 guaranteed across all targets). On C64 multicolor
  4x8 tiles, horizontal pairs `(2p, 2p+1)` pick the higher code (`3` accent > `2` > `1` > `0` bg),
  matching lib/sprite.ir4's palette priority convention.
- tileinit preloads the standard 16-color ANSI/CGA palette (0 = black, 7 = light grey, 15 = white).

Pixel vs. text-terminal model:
- Pixel targets use tiledef/tiledef1 (tileglyph is a no-op; undefined slots 1..tilecount-1 show a
  checkerboard placeholder).
- Text terminals (ANSI/CP/M/ZX81) use tileglyph (tiledef/tiledef1 are no-ops returning 1; slot 0
  is blank space and undefined slots 1..tilecount-1 show `[]`). tilefont populates both tiledef1
  and tileglyph so tilewrite prints readable text on text terminals as well.

Redefinition semantics:
- Configure tilepal before tiledef/tiledef1/tilefont, and define tiles before
  tiledraw/tilewrite/tileclear. Changing a palette or redefining a tile slot is only guaranteed to
  affect subsequent tiledraw/tilewrite/tileclear calls; already-drawn cells on screen are
  unspecified until redrawn.

## Functions

- **tileborder** ( ci :i )

  Set hardware border/overscan color to tilepal index *ci* (0..15; no-op if unsupported).
  - *amiga:* No-op: Amiga overscan shares COLOR00 (tilepal[0] global background).
  - *atari:* No-op: Atari overscan shares hardware palette entry 0 (tilepal[0] global background).
  - *zxnext:* No-op: 320x256 tilemap already extends into the border region and `$4A` provides pal[0].

- **tileclear** ( id :i )

  Fill the entire tile grid with tile *id* (no-op if *id* is out of range).
  - *amiga:* Fill all 4 bitplanes with repeated tile *id* using 32-bit scanline stores.
  - *atari:* Fill the entire Atari framebuffer with repeated tile *id* using 32-bit scanline stores.

- **tilecols** ( -> :i ) — Number of tile columns on screen (at least 32).
- **tilecount** ( -> :i )

  Number of tile slots available (at least 256; valid IDs are 0..tilecount-1).

- **tiledef** ( id :i data :a flags :i -> :i )

  Define opaque 8x8 tile *id* from 64 bytes at *data* indexing tilepal (0..15) with *flags* (`0` = default, `tileflag_hires` = prefer full 8x8 resolution over extra colors). *data* is copied/baked on call and not retained; caller buffers may be reused or freed immediately. Only guaranteed to affect subsequent tiledraw/tilewrite/tileclear calls. Returns 1 on success, 0 if *id* is out of range. No-op returning 1 on text terminals.
  - *amiga:* Bake 64 palette-index bytes into 32 planar bytes (4 planes x 8 MSB-first row bytes).
  - *atari:* Bake 64 palette-index bytes into 32 row-major planar bytes (8 rows x 4 bitplane bytes).
  - *c64:* Bakes into `$E000 + id*8` using tilepal as hires 8x8 if `tileflag_hires` is set or all pixels fit `{bg, fg}` with `fg` in `0..7`, else multicolor 4x8 taking `max(left, right)` on `(2p, 2p+1)` with codes `0=bg`, `1=c1`, `2=c2`, `3=accent (0..7)`.
  - *msx2:* Packs 64 palette indices (`0..15`) into 32 4-bpp bytes and uploads to offscreen VRAM Page 1.
  - *x16:* Packs 64 palette indices (`0..15`) into 32 4-bpp bytes directly in VERA VRAM (`$01000 + id*32`).
  - *zxnext:* Packs 64 palette indices (`0..15`) into 32 4-bpp bytes and uploads to Bank 7 Page 14.

- **tiledef1** ( id :i bits8 :a fg :i -> :i )

  Define opaque 8x8 1-bpp tile *id* from 8 MSB-first row bytes at *bits8* (bit 7 = leftmost pixel): set bits use tilepal index *fg* (0..15), clear bits use pal[0]. Always preserves full 8x8 horizontal resolution (hires 8x8 on C64). *bits8* is copied on call and not retained. Returns 1 on success, 0 if *id* is out of range. No-op returning 1 on text terminals.
  - *amiga:* Expand 8-byte 1-bpp MSB-first glyph directly into 4 bitplanes (fg over pal[0]).
  - *atari:* Expand 8-byte 1-bpp MSB-first glyph directly into row-major bitplanes (fg over pal[0]).
  - *c64:* Copies 8-byte 1-bpp glyph directly into `$E000 + id*8` as hires 8x8 (`pal[fg]` mapped to `0..7`).
  - *msx2:* Expands 8-byte 1-bpp MSB-first glyph into 32 4-bpp bytes and uploads to offscreen VRAM Page 1.
  - *spectrum:* Copies 8-byte 1-bpp glyph directly into `__spec_tbits` with INK = `pal[fg]` over PAPER = `pal[0]`.
  - *x16:* Expands 8-byte 1-bpp MSB-first glyph into 32 4-bpp bytes directly in VERA VRAM (`$01000 + id*32`).
  - *zxnext:* Expands 8-byte 1-bpp MSB-first glyph into 32 4-bpp bytes and uploads to Bank 7 Page 14.

- **tiledone** ( ) — Leave tile mode, release tile resources, and restore text mode.
- **tiledraw** ( col :i row :i id :i )

  Draw tile *id* at cell (*col*, *row*) (no-op if out of bounds).
  - *amiga:* Copy 32 planar bytes of tile *id* directly into Chip RAM bitplanes at (*col*, *row*).
  - *atari:* Copy 32 planar bytes of tile *id* directly into interleaved Atari framebuffer at (*col*, *row*).
  - *c64:* Fast 40x25 tile draw using row-offset table (writes Screen RAM `$CC00` and Color RAM `$D800`). Preserves X; uses ZP $02..$03.
  - *msx2:* Hardware-blits tile *id* from offscreen VRAM Page 1 to display cell (*col*, *row*) via HMMM.
  - *x16:* Writes tile *id* directly to Layer 0 map (`$00000`).
  - *zxnext:* Fast 40x32 tile draw directly into Bank 5 `$4000-$44FF` (zero MMU switching).

- **tileflag_hires** ( -> :i )

  Tile definition flag: preserve full 8x8 horizontal resolution even at the cost of extra colors (e.g. forces hires 8x8 instead of multicolor 4x8 on C64 for custom font glyphs and fine icons).

- **tilefont** ( dst :i first :i count :i fg :i )

  Load *count* 8x8 system font glyphs for ASCII *first*..*first+count-1* via gfxglyph into tile slots *dst*..*dst+count-1* in tilepal index *fg* over pal[0] (and register matching text-terminal fallback glyphs via tileglyph).

- **tileglyph** ( id :i c0 :i c1 :i fg :i bg :i )

  Define text-terminal fallback glyph pair (*c0*, *c1*) for tile *id* using tilepal indices *fg* and *bg*. Uses (*c0*, *c1*) on 2-col terminals (80-col ANSI/CP/M) and *c0* on 1-col/ZX81 screens; no-op on pixel targets.
  - *amiga:* No-op on Amiga pixel tile backend.
  - *atari:* No-op on Atari pixel tile backend.
  - *c64:* No-op on C64 pixel tile backend.
  - *msx2:* No-op on MSX2 pixel tile backend.
  - *spectrum:* No-op on Spectrum pixel tile backend.
  - *x16:* No-op on X16 / X16GS VERA pixel tile backend.
  - *zxnext:* No-op on ZX Spectrum Next pixel tile backend.

- **tileinit** ( )

  Enter non-scrolling tile mode, load the default 16-color palette, clear slot 0 to solid pal[0], fill slots 1..tilecount-1 with default placeholders, and clear the screen to slot 0.

- **tilepal** ( pal :a ncolors :i )

  Set up to 16 tile palette entries from *pal* (3 * *ncolors* unsigned RGB bytes: R, G, B in 0..255). Slot 0 is global background; slots 1 and 2 are C64 shared multicolor registers (`$D022`/`$D023`). Fixed-palette targets greedily map each RGB entry to its nearest hardware color once here. *pal* is copied/mapped on call and not retained; caller buffers may be reused or freed immediately.
  - *amiga:* Program hardware palette entries 0..15 (12-bit RGB444) via Copper + COLOR00..15.
  - *atari:* Program hardware palette entries 0..15 via gfxsetpal (ST 9-bit, TT 12-bit, Falcon 18-bit; no-op on 1-bpp monochrome monitors).
  - *c64:* Maps up to 16 RGB triples to nearest VIC-II colors and updates `$D021/$D022/$D023` from slots 0..2.
  - *msx2:* Programs V9938 hardware palette entries 0..15 (9-bit RGB333) and mirrors RGB for sprite matching.
  - *x16:* Programs VERA hardware palette entries 0..15 (`$1FA00-$1FA1F`, 12-bit RGB444) from *pal*.
  - *zxnext:* Programs Tilemap Second Palette (`0..15`, 9-bit RGB333) and sets fallback `$4A` to RGB332 of pal[0].

- **tilerows** ( -> :i ) — Number of tile rows on screen (at least 24).
- **tilewrite** ( col :i row :i data :a len :i )

  Draw *len* unsigned-byte tile IDs from *data* horizontally starting at cell (*col*, *row*), clipping against screen edges.
  - *amiga:* Copy a horizontal run of *len* tiles directly into Chip RAM bitplanes, clipping at screen edges.
  - *atari:* Copy a horizontal run of *len* tiles directly into Atari framebuffer, clipping at screen edges.
  - *msx2:* Hardware-blits *len* tile IDs horizontally to display cells via HMMM.
  - *x16:* Burst-writes *len* tile IDs horizontally to Layer 0 map (`$00000`) with a single VERA address setup.

## Platform Specifics

### agon

Agon VDP native 40x30 RGBA2222 buffered-bitmap tilemap
Mode 8 (320x240, 64-color RGB222, 40x30 cells of 8x8 pixels) with VDP 16-bit buffer bitmaps
at buffer IDs `$E000-$E0FF` (disjoint from lib/agon/sprite.ir4 legacy 8-bit IDs `$FA00-$FAFF`).

Performance & resource model:
- Only slot 0 (`$E000`, blank) and a single shared checkerboard buffer (`$E100`) are uploaded
  at `tileinit`; custom slots are uploaded once on `tiledef`/`tiledef1` as 8x8 RGBA2222 bitmaps
  (64 B pixel payload, 91 B single `mos_puts` packet).
- `tiledraw` selects + blits in one 12-byte `mos_puts` call; `tilewrite` batches runs with
  duplicate-ID elision into 1-2 `mos_puts` calls; solid `tileclear` (including slot 0) uses a
  single `gfxclear` VDU fill rectangle.
- Mode 8 provides all 64 RGB222 hardware colors simultaneously so `tilepal` and VDP sprites
  (`lib/agon/sprite.ir4`) share the display without palette contention.
- `tiledone` frees all allocated VDP tile buffers before restoring text mode.

### amiga

Amiga native 4-bitplane Chip RAM tilemap
Uses lib/amiga/graphics.ir4 Copper display: Mode 1 (320x256, 40x32 tiles) on PAL (50 Hz)
or Mode 0 (320x200, 40x25 tiles) on NTSC (60 Hz), auto-detected via gfxhz.

Memory & hardware layout:
- 256 uniform 8x8 tile slots cached as 32 planar bytes each (4 planes x 8 row bytes = 8 KB BSS).
- `tiledraw` and `tilewrite` copy 32 planar bytes directly into `__ami_planes` (stride 40 B/row);
  `tileclear` fills 40-byte scanlines via 32-bit longword stores.
- `tilepal` programs hardware `COLOR00..COLOR15` (12-bit RGB444) via `gfxsetpal`; hardware
  sprites (`lib/amiga/sprite.ir4`) use disjoint `COLOR17..COLOR31` with zero palette contention.
- `tileborder` is a no-op because OCS/ECS/AGA overscan shares `COLOR00` (global background).

### atari

Atari ST/STE/TT/Falcon native bitplane tilemap
Uses lib/atari/graphics.ir4 Mode 0: 320x200 4-bpp (40x25 tiles) on ST/STE/TT color and
Falcon RGB, 320x240 4-bpp (40x30 tiles) on Falcon VGA, and 640x400/1280x960 1-bpp
(80x50/160x120 tiles) on monochrome monitors.

Memory & hardware layout:
- 256 uniform 8x8 tile slots cached in row-major planar layout (8 rows x 4 plane bytes =
  32 bytes/tile, 8 KB BSS) matching Atari word-interleaved bitplanes.
- `tiledraw` and `tilewrite` write 32 planar bytes directly into `__tos_fb` using 68000-safe
  byte stores (even columns at offsets +0/+2/+4/+6, odd columns at +1/+3/+5/+7, stride 160 B).
- `tileclear` fills each scanline via 32-bit longword stores (20 16-pixel groups = 40 longwords).
- `tilepal` delegates to `gfxsetpal` (ST/STE 9-bit RGB333, TT 12-bit RGB444, Falcon 18-bit
  RGB666; no-op on 1-bpp monochrome monitors).
- `tileborder` is a no-op because Atari overscan shares palette entry 0 (global background).

### c64

Commodore 64 VIC Bank 3 hardware Multicolor Character Mode (40x25)
Screen RAM at `$CC00-$CFE7`, Color RAM at `$D800-$DBE7`, 2 KB charset at `$E000-$E7FF`
(underneath KERNAL ROM: 256 uniform slots 0..255; slot 0 blank, slots 1..255 checkerboard).
Leaves `$C000-$CBFF` sprite images and `$CFF8-$CFFF` sprite pointers untouched.

Color mapping:
- tilepal maps each RGB triple (0..15) once to its nearest VIC-II color (0..15) by Manhattan RGB
  distance and programs `$D021 = pal[0]` (bg), `$D022 = pal[1]` (c1), `$D023 = pal[2]` (c2).
- tiledef selects hires 8x8 (`$D800` bit 3 = 0) when `tileflag_hires` is set (picking the dominant
  low-8 non-bg color as fg) or when all 64 pixels fit `{pal[0], fg}` with `fg` in VIC-II `0..7`;
  otherwise multicolor 4x8 (`$D800` bit 3 = 1, symmetric `max(left, right)` on 2-bit codes `0..3`
  so accent `3` > shared `2` > shared `1` > bg `0`), greedily picking the most frequent non-shared
  color in VIC-II `0..7` (falling back to nearest `0..7` of the most frequent `8..15` color) as
  per-cell accent and quantizing any extra colors to the nearest of `{bg, c1, c2, accent}`.
- tiledef1 writes 8-byte 1-bpp glyphs directly to `$E000 + id*8` and maps `pal[fg]` to nearest
  VIC-II `0..7` so 1-bpp tiles and loaded fonts always render in crisp hires 8x8.
- tileglyph is a no-op; undefined slots 1..255 display a crisp 8x8 checkerboard.

### msx2

MSX2 V9938 SCREEN 5 (Graphic 4) native 32x26 4-bpp hardware-blitted tilemap
Display Page 0 (`$00000-$069FF`, 256x212, 128 bytes/scanline): visible 32x26 tile grid (256x208)
plus 4-pixel bottom margin. Offscreen Page 1 (`$08000-$09FFF`, y = 256..319, Bank 2 `$0000-$1FFF`)
holds 256 uniform 8x8 4-bpp tiles (32 across x 8 rows; slot 0 blank, slots 1..255 checkerboard)
blitted to Page 0 via V9938 hardware `HMMM` (`tiledraw`/`tilewrite`) and `HMMV` (`tileclear` for
solid tiles). Leaves `$0F000-$0FA7F` Sprite Mode 2 tables untouched so lib/msx2/sprite.ir4 works
natively against the active 16-color V9938 RGB333 palette.

Palette & transparency:
- `R#8 = $28` (`TP = 1`) keeps palette index 0 opaque so `tileborder` (`R#7`) only affects the
  overscan border and sprites can also use palette entry 0.
- `tilepal` programs V9938 hardware palette entries 0..15 (`R#16` / port `$9A`, 9-bit RGB333) and
  mirrors RGB triples into `__msx_pal_rgb` for sprite color matching. `tiledone` restores the
  standard MSX2 16-color default palette before returning to SCREEN 0 WIDTH 80.
- `tileglyph` is a no-op; undefined slots 1..255 display a 4-bpp color 0/15 checkerboard.

### msx2_24

MSX2 24-bit VRAM 8x4 tile block upload override

### spectrum

ZX Spectrum 48K native 32x24 1-bpp + attribute tilemap
Pre-bakes 256 8x8 tiles into 2 KB of 1-bpp bitmaps (`__spec_tbits`) plus 256 ULA attribute bytes
(`__spec_tattr`: BRIGHT<<6 | PAPER<<3 | INK) and blits directly into ULA screen RAM
(`$4000-$57FF`) and attribute RAM (`$5800-$5AFF`).

Color mapping:
- tilepal maps each RGB triple (0..15) once to its nearest ULA color (0..15) via gfxrgb.
- tiledef counts the mapped ULA colors in the 8x8 tile, picks the two most frequent distinct
  3-bit ULA hues as PAPER and INK (preferring pal[0] as PAPER when present, with BRIGHT taken
  from the non-black or more frequent color), and maps any remaining colors to the nearer of
  the two in Manhattan RGB distance.
- tiledef1 copies 8-byte 1-bpp glyphs directly into `__spec_tbits` with INK = `pal[fg]` over
  PAPER = `pal[0]`.
- tileglyph is a no-op; slot 0 is blank pal[0], slots 1..255 default to white-on-black checkerboard.

### x16

Commander X16 / X16GS VERA hardware 40x30 4-bpp single-layer tilemap
Layer 0: 64x32 4-bpp tilemap at VRAM `$00000-$00FFF` (visible 40x30 = 320x240), tile data at
`$01000-$02FFF` (256 uniform 8x8 4-bpp tile slots 0..255; slot 0 blank, slots 1..255
checkerboard). Leaves Layer 1 KERNAL text mode (`$1B000-$1FFFF`), `$12C00-$1EFFF` sprites, and
`$1FA20-$1FBDF` 6x6x6 sprite palette completely untouched.

Palette mapping:
- tilepal programs VERA hardware palette entries 0..15 (`$1FA00-$1FA1F`, 12-bit RGB444) directly
  without modifying `__x16_pal_mod` or entries 16..231 used by lib/x16/sprite.ir4.
- tileglyph is a no-op; undefined slots 1..255 display a 4-bpp color 0/15 checkerboard.

### zxnext

ZX Spectrum Next native 40x32 4-bpp hardware tilemap
Map: 40x32 1-byte attribute-less cells at Bank 5 Page 10 (`$4000-$44FF`, 1,280 B) via
`NEXTREG $6E = $00`, `NEXTREG $6C = $00`, leaving the 80x32 console ROM font (`$5400-$57FF`),
16-bit pinned system area (`$5800-$5FFF`), and `$6000-$7FFF` Bank 0 completely untouched.
Tile definitions: 256 uniform 8x8 4-bpp tiles (`256 * 32 = 8,192 B`) in reserved Bank 7 Page 14
(`NEXTREG $6F = $80`; slot 0 blank, slots 1..255 color 0/15 checkerboard), written by briefly
mapping Page 14 into MMU7 (`$E000-$FFFF`) and restoring via `__zxn_l2_tail`.

Palette & transparency:
- Uses Tilemap Second Palette (`NEXTREG $43 = $70`, `$6B = $B1` bit 4 = 1) so the 80x32 console's
  First Tilemap Palette (`$43 = $30`) stays intact for instant `tiledone`.
- `NEXTREG $4C = 0` makes 4-bpp index 0 transparent into fallback color `NEXTREG $4A` (set to
  RGB332 of `pal[0]` by `tilepal`) with ULA disabled (`$68 = $80`), giving all 16 opaque colors
  (`1..15` in 9-bit RGB333, `0` in 8-bit RGB332) across the full 320x256 display surface.
- `tileborder` is a no-op because the 320x256 tilemap already covers the border region.
- Compatible with lib/zxnext/sprite.ir4 (128 hardware sprites over border & tilemap).

### zxnext_24

ZX Spectrum Next 24-bit Bank 7 tile definition upload override
