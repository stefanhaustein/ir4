# tile

[← Library Index](README.md) · Source: [lib/tile.ir4](../../lib/tile.ir4)

Non-scrolling 8x8 opaque tilemap (default: lib/graphics.ir4 fallback)
Dedicated cell-grid tile mode compatible with lib/sprite.ir4, gfxrgb, gfxborder, and gfxvsync.
Provides at least 32x24 tile cells and 128 custom tile slots (0..tilecount-1) separate from
preloaded ASCII text rendered by tiletext.

## Functions

- **tileclear** ( id :i )

  Fill the entire tile grid with tile *id* (no-op if *id* is out of range).

- **tilecolors** ( bg :i c1 :i c2 :i )

  Set global background color *bg* and shared multicolor palette colors *c1*, *c2* (values from gfxrgb).

- **tilecols** ( -> :i ) — Number of tile columns on screen (at least 32).
- **tilecount** ( -> :i )

  Number of custom tile slots available (at least 128; valid IDs are 0..tilecount-1).

- **tiledef** ( id :i data :a pal :a ncolors :i -> :i )

  Define opaque 8x8 tile *id* from 64 palette-index bytes at *data* using *ncolors* gfxrgb entries in *pal*. Returns 1 on success, 0 if *id* or *ncolors* is out of range.
  - *c64:* Bakes into `$E400 + id*8` as hires 8x8 if all pixels fit `{bg, fg}` with `fg` in `0..7`, else multicolor 4x8 pairing `(2p, 2p+1)` horizontally with `{bg, c1, c2, accent 0..7}`.

- **tiledone** ( ) — Leave tile mode, release tile resources, and restore text mode.
- **tiledraw** ( col :i row :i id :i )

  Draw tile *id* at cell (*col*, *row*) (no-op if out of bounds).

- **tileinit** ( )

  Enter non-scrolling tile mode, clear the screen to background, and preload ASCII text glyphs.

- **tilerows** ( -> :i ) — Number of tile rows on screen (at least 24).
- **tiletext** ( col :i row :i s :a len :i fg :i )

  Draw *len* normalized-ASCII bytes from *s* starting at cell (*col*, *row*) in foreground color *fg* over the global background.
  - *c64:* Renders hires 8x8 ASCII from preloaded slots 32..126; colors 8..15 map to nearest 0..7.

## Platform Specifics

### c64

Commodore 64 VIC Bank 3 hardware Multicolor Character Mode (40x25)
Screen RAM at `$CC00-$CFE7`, Color RAM at `$D800-$DBE7`, 2 KB charset at `$E000-$E7FF`
(underneath KERNAL ROM: slots 0..127 preloaded with ASCII, slots 128..255 for custom tiles 0..127).
Leaves `$C000-$CBFF` sprite images and `$CFF8-$CFFF` sprite pointers untouched.
`$D800` bit 3 selects per-cell hires 8x8 (<= 2 colors with accent 0..7, and HUD text) vs.
multicolor 4x8 (`$D021/$D022/$D023` global 16-color registers + per-cell accent 0..7).
