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

## Functions

- **tileborder** ( ci :i )

  Set hardware border/overscan color to tilepal index *ci* (0..15; no-op if unsupported).

- **tileclear** ( id :i )

  Fill the entire tile grid with tile *id* (no-op if *id* is out of range).

- **tilecols** ( -> :i ) — Number of tile columns on screen (at least 32).
- **tilecount** ( -> :i )

  Number of custom tile slots available (at least 128; valid IDs are 0..tilecount-1).

- **tiledef** ( id :i data :a -> :i )

  Define opaque 8x8 tile *id* from 64 bytes at *data* indexing tilepal (0..15). *data* is copied/baked on call and not retained; caller buffers may be reused or freed immediately. Returns 1 on success, 0 if *id* is out of range. No-op returning 1 on text terminals.
  - *c64:* Bakes into `$E400 + id*8` using tilepal as hires 8x8 if all pixels fit `{bg, fg}` with `fg` in `0..7`, else multicolor 4x8 pairing `(2p, 2p+1)` horizontally with `{bg, c1, c2, accent 0..7}`.

- **tiledone** ( ) — Leave tile mode, release tile resources, and restore text mode.
- **tiledraw** ( col :i row :i id :i )

  Draw tile *id* at cell (*col*, *row*) (no-op if out of bounds).
  - *c64:* Fast 40x25 tile draw using row-offset table (writes Screen RAM `$CC00` and Color RAM `$D800`). Preserves X; uses ZP $02..$03.

- **tileglyph** ( id :i c0 :i c1 :i fg :i bg :i )

  Define text-terminal fallback glyph pair (*c0*, *c1*) for tile *id* using tilepal indices *fg* and *bg*. Uses (*c0*, *c1*) on 2-col terminals (80-col ANSI/CP/M) and *c0* on 1-col/ZX81 screens; no-op on pixel targets.
  - *c64:* No-op on C64 pixel tile backend.
  - *spectrum:* No-op on Spectrum pixel tile backend.

- **tileinit** ( )

  Enter non-scrolling tile mode, load the default 16-color palette, clear the screen to slot 0 background, preload ASCII text glyphs, and fill custom tile slots with default placeholders.

- **tilepal** ( pal :a ncolors :i )

  Set up to 16 tile palette entries from *pal* (3 * *ncolors* unsigned RGB bytes: R, G, B in 0..255). Slot 0 is global background; slots 1 and 2 are C64 shared multicolor registers (`$D022`/`$D023`). Fixed-palette targets greedily map each RGB entry to its nearest hardware color once here. *pal* is copied/mapped on call and not retained; caller buffers may be reused or freed immediately.
  - *c64:* Maps up to 16 RGB triples to nearest VIC-II colors and updates `$D021/$D022/$D023` from slots 0..2.

- **tilerows** ( -> :i ) — Number of tile rows on screen (at least 24).
- **tiletext** ( col :i row :i s :a len :i fg :i )

  Draw *len* normalized-ASCII bytes from *s* starting at cell (*col*, *row*) in tilepal index *fg* over pal[0].
  - *c64:* Renders hires 8x8 ASCII from preloaded slots 32..126; tilepal colors in 8..15 map to nearest 0..7.

## Platform Specifics

### c64

Commodore 64 VIC Bank 3 hardware Multicolor Character Mode (40x25)
Screen RAM at `$CC00-$CFE7`, Color RAM at `$D800-$DBE7`, 2 KB charset at `$E000-$E7FF`
(underneath KERNAL ROM: slots 0..127 preloaded with ASCII, slots 128..255 for custom tiles 0..127).
Leaves `$C000-$CBFF` sprite images and `$CFF8-$CFFF` sprite pointers untouched.

Color mapping:
- tilepal maps each RGB triple (0..15) once to its nearest VIC-II color (0..15) by Manhattan RGB
  distance and programs `$D021 = pal[0]` (bg), `$D022 = pal[1]` (c1), `$D023 = pal[2]` (c2).
- tiledef selects hires 8x8 (`$D800` bit 3 = 0) if all 64 pixels fit `{pal[0], fg}` with `fg` in
  VIC-II `0..7`; otherwise multicolor 4x8 (`$D800` bit 3 = 1, 2:1 horizontal pairing preferring
  non-bg), greedily picking the most frequent non-shared color in VIC-II `0..7` (falling back to
  nearest `0..7` of the most frequent `8..15` color) as per-cell accent and quantizing any extra
  colors to the nearest of `{bg, c1, c2, accent}`.
- tiletext maps `pal[fg]` to nearest VIC-II `0..7` so text always stays hires 8x8.
- tileglyph is a no-op; undefined custom slots display a crisp 8x8 checkerboard.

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
