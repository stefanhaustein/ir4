# graphics

[← Library Index](README.md) · Source: [lib/graphics.ir4](../../lib/graphics.ir4)

Pixel graphics (default: ANSI 16-color VGA / 256-color UTF-8 half-block backend)
Platform overrides implement the `default fn` entries below.

Color model (intentional asymmetry with terminal.ir4):
gfxcolor, gfxborder, gfxgetpx, and gfxgetpal operate on target-native color values rather than
remapping fixed hardware palettes (such as C64 VIC-II or ZX Spectrum ULA) to ANSI/CGA order.
Unlike terminal.ir4, graphics.ir4 provides gfxrgb and gfxgetpal for portable RGB mapping and
palette reflection — and targets already span incompatible encodings (1/2/4/8-bpp indexed,
ZX Next RGB332, 24-bpp Web). Keeping graphics indices native avoids lossy shoehorning, keeps
gfxgetpx round-tripping exact, and lets target-specific code use hardware color numbers directly.

## Functions

- **gfxborder** ( c :i )

  Set hardware border/overscan color *c* (value returned by gfxrgb; no-op if unsupported)

- **gfxcharh** ( -> :i )

  Character cell height in pixels (default: 2 in ANSI half-block mode)

- **gfxcharw** ( -> :i )

  Character cell width in pixels (default: 1 in ANSI half-block mode)

- **gfxcircle** ( cx :i cy :i r :i )

  Draw a circle outline of radius *r* centered at (*cx*, *cy*) using the midpoint algorithm

- **gfxclear** ( ) — Clear the graphics screen to the current drawing color
- **gfxcolor** ( c :i ) — Set current drawing color *c* (value returned by gfxrgb)
- **gfxdepth** ( -> :i )

  Per-pixel color depth in bits (1 on attribute-cell targets like C64/Spectrum, where gfxrgb may still return palette colors per cell)

- **gfxdone** ( ) — Restore text mode and release graphics resources
- **gfxfill** ( x :i y :i )

  Flood-fill 4-connected pixels matching the seed pixel color at (*x*, *y*) with the active drawing color
  - *agon:* Native VDP scanline flood fill (`VDU 25, $85`) until non-background pixel

- **gfxfillrect** ( x :i y :i w :i h :i )

  Draw a filled rectangle at (*x*, *y*) with size *w* x *h*

- **gfxgetpal** ( idx :i -> :i :i :i )

  Return RGB (*r*, *g*, *b* in 0..255) for palette entry *idx*.
  - *c64:* Return VIC-II RGB (*r*, *g*, *b* in 0..255) for native C64 color index *idx* (0..15).
  - *spectrum:* Return ULA RGB (*r*, *g*, *b* in 0..255) for native Spectrum color index *idx* (0..15).

- **gfxgetpx** ( x :i y :i -> :i )

  Read pixel color index at (*x*, *y*), or < 0 if out of bounds or unsupported
  - *agon:* Read pixel color index at (*x*, *y*) via VDP `VDU 23, 0, $84`; returns -1 if out of bounds or unsupported.
  - *c64:* Read color index at (*x*, *y*): foreground nibble when bitmap bit is set, cell background nibble when clear; -1 if out of bounds.
  - *spectrum:* Read pixel color index at (*x*, *y*): cell ink+bright when set, screen background when clear, -1 if out of bounds.

- **gfxglyph** ( ch :i dst :a -> :i )

  Read 8x8 1-bpp glyph bitmap for normalized-ASCII character *ch* (32..126) into 8 bytes at *dst* (one byte per scanline, MSB = leftmost pixel). Returns 1 on success, 0 if *ch* is out of range or unavailable. Uses native ROM/OS fonts where CPU-readable and an embedded 8x8 fallback elsewhere.
  - *x16:* Read 8x8 1-bpp glyph for ASCII *ch* (32..126) from VERA charset at `$1F000` (ISO or PETSCII).
  - *zx81:* Read 8x8 1-bpp glyph from ZX81 ROM font ($1E00) via `__ascii_to_zx81`.

- **gfxheight** ( -> :i ) — Current graphics screen height in pixels
- **gfxhz** ( -> :i ) — Vertical refresh rate in Hz (0 if gfxvsync is unsupported / no-op)
- **gfxinit** ( w :i h :i depth :i )

  Enter best-matching mode from gfxmodes for (*w*, *h*, *depth*); (0, 0, 0) selects entry 0

- **gfxline** ( x1 :i y1 :i x2 :i y2 :i ) — Draw a line from (*x1*, *y1*) to (*x2*, *y2*)
- **gfxmode** ( mode :i )

  Switch to graphics mode index *mode* (default: 0 = 16-color ANSI/VGA, 1 = 256-color xterm half-block)

- **gfxmodes** ( -> :a :i )

  Returns (addr, count) of :i16 4-tuples: (mode, width, height, depth_bpp)

- **gfxpaldepth** ( -> :i )

  Programmable hardware palette DAC depth in total RGB bits (0 if fixed-palette or direct-color)

- **gfxpx** ( x :i y :i ) — Plot a pixel at (*x*, *y*) in the current drawing color
- **gfxrect** ( x :i y :i w :i h :i )

  Draw a rectangle outline at (*x*, *y*) with size *w* x *h*

- **gfxrgb** ( r :i g :i b :i -> :i )

  Map 8-bit RGB (*r*, *g*, *b* in 0..255) to the platform's native color value for gfxcolor. On attribute-cell targets (gfxdepth = 1), non-zero colors may still set per-cell attributes.
  - *c64:* Map 8-bit RGB (*r*, *g*, *b*) to nearest native VIC-II color index (0..15).
  - *x16:* Map 8-bit RGB to X16 default 6x6x6 palette cube (indices 16..231)

- **gfxsetpal** ( idx :i r :i g :i b :i )

  Set palette entry *idx* to (*r*, *g*, *b* in 0..255) on programmable-palette targets (no-op on fixed-palette or direct-color targets).

- **gfxtext** ( x :i y :i s :a len :i )

  Draw *len* normalized-ASCII bytes starting at *s* with top-left at pixel (*x*, *y*) in the current drawing color. Text-cell targets snap (*x*, *y*) to the nearest character cell (default: ANSI `x, y/2`).
  - *agon:* Pixel-positioned 8x8 text via VDP `VDU 5` at the graphics cursor.
  - *c64:* Pixel-positioned 8x8 text from C64 Char ROM ($D800) using `emit` ASCII mapping.
  - *cpm:* Snaps (*x*, *y*) to VT52 character cell (`x, y`) via `type`.
  - *spectrum:* Pixel-positioned 8x8 text from Spectrum ROM font ($3D00) in the current drawing color.
  - *x16:* Pixel-positioned 8x8 text from VERA VRAM ($1F000) using ISO ASCII font loaded by `gfxmode`.
  - *zx81:* Snaps (*x*, *y*) to the nearest 2x2 cell (`x/2, y/2`) in `D_FILE` via `type`.
  - *zxnext:* Pixel-positioned 8x8 text from pinned Spectrum ROM font ($3D00) on Layer 2

- **gfxticks** ( -> :i ) — Return platform tick counter (wraps monotonically; default: 0)
- **gfxvsync** ( ) — Wait for vertical blank / next frame sync and run cooperative poll hooks
- **gfxwidth** ( -> :i ) — Current graphics screen width in pixels

## Platform Specifics

### agon

Agon VDP stateful graphics

### amiga

Amiga custom-chip Copper display + graphics.library drawing

### atari

Atari ST / TT / Falcon XBIOS bitplane graphics for IR4th

### bc32

Web Canvas pixel graphics

### c64

Commodore 64 VIC-II Hires Bitmap (320x200) in VIC Bank 3 (`$C000-$FFFF`)

Memory layout:
- `$0801-$CBFF` (~49 KB): Unbroken Code + BSS + Heap + bfp frame stack (`ram_top = $CC00`)
- `$CC00-$CFE7` (1000 B): VIC Character RAM (foreground/background 8x8 color attributes)
- `$D000-$DFFF`: VIC / SID / CIA I/O
- `$E000-$FF3F` (8000 B): VIC Graphics RAM (underneath KERNAL ROM; CPU writes go to RAM,
  reads use `__c64_peek_under` with `$01=$35` while IRQs are disabled)

**Color model:** gfxdepth returns 1 (1 bpp pixel density, so B/W-aware apps like mandel avoid clash),
while gfxcolor, gfxborder, gfxgetpx, and gfxgetpal use native VIC-II color indices (0..15), and
gfxrgb matches 8-bit RGB against all 16 VIC-II colors. Calling gfxcolor followed by gfxclear sets the
screen background color (`__c64_bg`), clears `$E000-$FF3F` to 0, and fills `$CC00-$CFE7`
with that background color in the low nibble. Drawing with gfxcolor = bg clears bitmap
bits (revealing the cell background without altering its foreground nibble); drawing with
gfxcolor <> bg sets bitmap bits and updates the 8x8 cell's foreground (high) nibble in
`$CC00` while preserving its background nibble (ZX Spectrum-style attribute clash).

### cpm

CP/M VT52 ASCII brightness graphics (80x24, 8 shades)

### msx2

MSX2 V9938 SCREEN 8 (256x212 8-bpp GRB332) graphics

### msx2_24

MSX2 24-bit Page-0 RDSLT & PAL flag overrides

### spectrum

ZX Spectrum 48K 256x192 bitmap + 32x24 attribute graphics

Color model: gfxdepth returns 1 (1 bpp pixel density with 8x8 attribute cells), while
gfxcolor, gfxborder, gfxgetpal, and gfxrgb use native ULA color indices 0..15
(bit 0 = Blue, bit 1 = Red, bit 2 = Green, bit 3 = Bright).

### x16

Commander X16 / X16GS VERA 8bpp bitmap modes (320x240 and 160x120 via Mode $80)

### x16gs

Commander X16GS W65C816 VERA line-drawer overrides

### zx81

Sinclair ZX81 64x48 block-mosaic pixel graphics in D_FILE

### zxnext

ZX Spectrum Next Layer 2 256x192 8-bpp RGB332 graphics

### zxnext_24

ZX Spectrum Next 24-bit Layer 2 MMU7 shadow overrides
