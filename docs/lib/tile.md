# tile

[← Library Index](README.md) · Source: [lib/tile.ir4](../../lib/tile.ir4)

Non-scrolling 8x8 opaque tilemap (default: lib/graphics.ir4 fallback)
Dedicated cell-grid tile mode compatible with lib/sprite.ir4 and gfxvsync, with its own
16-entry RGB palette (tilepal) completely independent of graphics.ir4 bitmap modes and gfxrgb.

Grid & slots:
- Provides at least 32x24 tile cells and 128 custom tile slots (0..tilecount-1), separate from
  preloaded ASCII text rendered by tiletext.

Palette semantics (tilepal, indices 0..15):
- 0: global background (used behind tiletext and as C64 `$D021`).
- 1, 2: global shared multicolor slots (C64 `$D022`, `$D023`; regular colors on 4/8-bpp targets).
  On C64, place colors that map to VIC-II 8..15 (greys, brown, orange, light tints) in 0..2
  because per-cell accents are limited to VIC-II 0..7.
- 3..15: additional palette entries (16 guaranteed across all targets).
- tileinit preloads the standard 16-color ANSI/CGA palette (0 = black, 7 = light grey, 15 = white).

Pixel vs. text-terminal model:
- Pixel targets use tiledef (tileglyph is a no-op; undefined slots show a checkerboard placeholder).
- Text terminals (ANSI/CP/M/ZX81) use tileglyph (tiledef is a no-op returning 1; undefined slots
  show `[]`).

Redefinition semantics:
- Configure tilepal before tiledef, and tiledef before tiledraw/tileclear. Changing a palette or
  redefining a tile slot is only guaranteed to affect subsequent tiledraw/tileclear calls;
  already-drawn cells on screen are unspecified until redrawn.

## Functions

- **tileborder** ( ci :i )

  Set hardware border/overscan color to tilepal index *ci* (0..15; no-op if unsupported).

- **tileclear** ( id :i )

  Fill the entire tile grid with tile *id* (no-op if *id* is out of range).

- **tilecols** ( -> :i ) — Number of tile columns on screen (at least 32).
- **tilecount** ( -> :i )

  Number of custom tile slots available (at least 128; valid IDs are 0..tilecount-1).

- **tiledef** ( id :i data :a flags :i -> :i )

  Define opaque 8x8 tile *id* from 64 bytes at *data* indexing tilepal (0..15) with *flags* (`0` = default, `tileflag_hires` = prefer full 8x8 resolution over extra colors). *data* is copied/baked on call and not retained; caller buffers may be reused or freed immediately. Only guaranteed to affect subsequent tiledraw/tileclear calls. Returns 1 on success, 0 if *id* is out of range. No-op returning 1 on text terminals.
  - *c64:* Bakes into `$E400 + id*8` using tilepal as hires 8x8 if `tileflag_hires` is set or all pixels fit `{bg, fg}` with `fg` in `0..7`, else multicolor 4x8 pairing `(2p, 2p+1)` horizontally with `{bg, c1, c2, accent 0..7}`.
  - *msx2:* Packs 64 palette indices (`0..15`) into 32 4-bpp bytes and uploads to offscreen VRAM Page 1.
  - *x16:* Packs 64 palette indices (`0..15`) into 32 4-bpp bytes directly in VERA VRAM (`$01000 + id*32`).

- **tiledone** ( ) — Leave tile mode, release tile resources, and restore text mode.
- **tiledraw** ( col :i row :i id :i )

  Draw tile *id* at cell (*col*, *row*) (no-op if out of bounds).
  - *c64:* Fast 40x25 tile draw using row-offset table (writes Screen RAM `$CC00` and Color RAM `$D800`). Preserves X; uses ZP $02..$03.
  - *msx2:* Hardware-blits tile *id* from offscreen VRAM Page 1 to display cell (*col*, *row*) via HMMM.
  - *x16:* Writes tile *id* to Layer 0 map (`$00000`) and clears Layer 1 text cell (`$04000`) to space.

- **tileflag_hires** ( -> :i )

  Tile definition flag: preserve full 8x8 horizontal resolution even at the cost of extra colors (e.g. forces hires 8x8 instead of multicolor 4x8 on C64 for custom font glyphs and fine icons).

- **tileglyph** ( id :i c0 :i c1 :i fg :i bg :i )

  Define text-terminal fallback glyph pair (*c0*, *c1*) for tile *id* using tilepal indices *fg* and *bg*. Uses (*c0*, *c1*) on 2-col terminals (80-col ANSI/CP/M) and *c0* on 1-col/ZX81 screens; no-op on pixel targets.
  - *c64:* No-op on C64 pixel tile backend.
  - *msx2:* No-op on MSX2 pixel tile backend.
  - *spectrum:* No-op on Spectrum pixel tile backend.
  - *x16:* No-op on X16 / X16GS VERA pixel tile backend.

- **tileinit** ( )

  Enter non-scrolling tile mode, load the default 16-color palette, clear the screen to slot 0 background, preload ASCII text glyphs, and fill custom tile slots with default placeholders.

- **tilepal** ( pal :a ncolors :i )

  Set up to 16 tile palette entries from *pal* (3 * *ncolors* unsigned RGB bytes: R, G, B in 0..255). Slot 0 is global background; slots 1 and 2 are C64 shared multicolor registers (`$D022`/`$D023`). Fixed-palette targets greedily map each RGB entry to its nearest hardware color once here. *pal* is copied/mapped on call and not retained; caller buffers may be reused or freed immediately.
  - *c64:* Maps up to 16 RGB triples to nearest VIC-II colors and updates `$D021/$D022/$D023` from slots 0..2.
  - *msx2:* Programs V9938 hardware palette entries 0..15 (9-bit RGB333) and mirrors RGB for sprite matching.
  - *x16:* Programs VERA hardware palette entries 0..15 (`$1FA00-$1FA1F`, 12-bit RGB444) from *pal*.

- **tilerows** ( -> :i ) — Number of tile rows on screen (at least 24).
- **tiletext** ( col :i row :i s :a len :i fg :i )

  Draw *len* normalized-ASCII bytes from *s* starting at cell (*col*, *row*) in tilepal index *fg* over pal[0].
  - *c64:* Renders hires 8x8 ASCII from preloaded slots 32..126; tilepal colors in 8..15 map to nearest 0..7.
  - *msx2:* Renders 8x8 MSX ROM glyphs directly into SCREEN 5 VRAM in *fg* over palette index 0.
  - *x16:* Renders 1-bpp ISO ASCII glyphs on Layer 1 (`fg` over transparent bg) and clears Layer 0 to slot 256.

## Platform Specifics

### c64

Commodore 64 VIC Bank 3 hardware Multicolor Character Mode (40x25)
Screen RAM at `$CC00-$CFE7`, Color RAM at `$D800-$DBE7`, 2 KB charset at `$E000-$E7FF`
(underneath KERNAL ROM: slots 0..127 preloaded with ASCII, slots 128..255 for custom tiles 0..127).
Leaves `$C000-$CBFF` sprite images and `$CFF8-$CFFF` sprite pointers untouched.

Color mapping:
- tilepal maps each RGB triple (0..15) once to its nearest VIC-II color (0..15) by Manhattan RGB
  distance and programs `$D021 = pal[0]` (bg), `$D022 = pal[1]` (c1), `$D023 = pal[2]` (c2).
- tiledef selects hires 8x8 (`$D800` bit 3 = 0) when `tileflag_hires` is set (picking the dominant
  low-8 non-bg color as fg) or when all 64 pixels fit `{pal[0], fg}` with `fg` in VIC-II `0..7`;
  otherwise multicolor 4x8 (`$D800` bit 3 = 1, 2:1 horizontal pairing preferring non-bg), greedily
  picking the most frequent non-shared color in VIC-II `0..7` (falling back to nearest `0..7` of
  the most frequent `8..15` color) as per-cell accent and quantizing any extra colors to the
  nearest of `{bg, c1, c2, accent}`.
- tiletext maps `pal[fg]` to nearest VIC-II `0..7` so text always stays hires 8x8.
- tileglyph is a no-op; undefined custom slots display a crisp 8x8 checkerboard.

### msx2

MSX2 V9938 SCREEN 5 (Graphic 4) native 32x26 4-bpp hardware-blitted tilemap
Display Page 0 (`$00000-$069FF`, 256x212, 128 bytes/scanline): visible 32x26 tile grid (256x208)
plus 4-pixel bottom margin. Offscreen Page 1 (`$08000-$09FFF`, y = 256..319, Bank 2 `$0000-$1FFF`)
holds 256 custom 8x8 4-bpp tiles (32 across x 8 rows) blitted to Page 0 via V9938 hardware `HMMM`
(`tiledraw`) and `HMMV` (`tileclear` for solid tiles). Leaves `$0F000-$0FA7F` Sprite Mode 2 tables
untouched so lib/msx2/sprite.ir4 works natively against the active 16-color V9938 RGB333 palette.

Palette & transparency:
- `R#8 = $28` (`TP = 1`) keeps palette index 0 opaque so `tileborder` (`R#7`) only affects the
  overscan border and sprites can also use palette entry 0.
- `tilepal` programs V9938 hardware palette entries 0..15 (`R#16` / port `$9A`, 9-bit RGB333) and
  mirrors RGB triples into `__msx_pal_rgb` for sprite color matching. `tiledone` restores the
  standard MSX2 16-color default palette before returning to SCREEN 0 WIDTH 80.
- `tileglyph` is a no-op; undefined custom slots display a 4-bpp color 0/15 checkerboard.

### msx2_24

MSX2 24-bit VRAM 8x4 tile block upload override

### spectrum

ZX Spectrum 48K native 32x24 1-bpp + attribute tilemap
Pre-bakes 128 custom 8x8 tiles into 1 KB of 1-bpp bitmaps (`__spec_tbits`) plus 128 ULA
attribute bytes (`__spec_tattr`: BRIGHT<<6 | PAPER<<3 | INK) and blits directly into ULA
screen RAM (`$4000-$57FF`) and attribute RAM (`$5800-$5AFF`). `tiletext` renders directly
from the Spectrum ROM font (`$3D00`) via `__spec_draw_glyph`.

Color mapping:
- tilepal maps each RGB triple (0..15) once to its nearest ULA color (0..15) via gfxrgb.
- tiledef counts the mapped ULA colors in the 8x8 tile, picks the two most frequent distinct
  3-bit ULA hues as PAPER and INK (preferring pal[0] as PAPER when present, with BRIGHT taken
  from the non-black or more frequent color), and maps any remaining colors to the nearer of
  the two in Manhattan RGB distance.
- tileglyph is a no-op; undefined custom slots display a white-on-black 8x8 checkerboard.

### x16

Commander X16 / X16GS VERA hardware 40x30 4-bpp tilemap + 1-bpp text layer
Layer 0: 64x32 4-bpp tilemap at VRAM `$00000-$00FFF` (visible 40x30 = 320x240), tile data at
`$01000-$0301F` (slots 0..255 for custom 8x8 4-bpp tiles, slot 256 for solid background tile).
Layer 1: 64x32 1-bpp 16-color ISO text overlay at VRAM `$04000-$04FFF` using the KERNAL ISO
font at `$1F000-$1F7FF` (bg nibble 0 is transparent so Layer 0 shows through; `tiledraw` clears
Layer 1 to transparent space and `tiletext` clears Layer 0 to slot 256 for exact single-plane
overwrite semantics). Leaves `$12C00-$1EFFF` sprites and `$1FA20-$1FBDF` 6x6x6 sprite palette
untouched.

Palette mapping:
- tilepal programs VERA hardware palette entries 0..15 (`$1FA00-$1FA1F`, 12-bit RGB444) directly
  without modifying `__x16_pal_mod` or entries 16..231 used by lib/x16/sprite.ir4.
- tileglyph is a no-op; undefined custom slots display a 4-bpp color 0/15 checkerboard.
