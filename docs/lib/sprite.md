# sprite

[← Library Index](README.md) · Source: [lib/sprite.ir4](../../lib/sprite.ir4)

Hardware sprites

## Functions

- **sprcount** ( -> :i )

  Maximum number of hardware sprite slots (0 = hardware sprites unsupported; larger or multi-plane sprites may consume multiple hardware slots)
  - *agon:* 64 hardware sprites; mapped to VDP slots 63-id so sprite 0 renders in front.

- **sprdepth** ( -> :i ) — Maximum sprite color depth in bits per pixel (default: 0)
- **sprimg** ( img :i w :i h :i data :a pal :a ncolors :i -> :i )

  Define sprite image/frame *img* of screen size *w* x *h*. *data* holds *w* * *h* unsigned bytes (0 = transparent, 1..*ncolors* = 1-based palette index). *pal* holds *ncolors* 3-byte RGB triples (3 * *ncolors* unsigned bytes: R, G, B in 0..255). Palette convention for portable multi-target sprites (matching lib/tile.ir4): place global shared colors in low indices (`1`, `2`) and per-sprite hero/body colors in the highest slot (`3`, or `2` for 2-color sprites); on 2:1 multicolor targets (C64), the higher logical index wins each pair. Both *data* and *pal* are copied/baked on call and not retained; caller buffers may be reused or freed immediately. Returns 1 on success, 0 if unsupported or out of sprite resources.
  - *c64:* Define sprite image img (0..47) in VIC Bank 3 (`$C000 + img*64`). ncolors = 1 uses hires (24x21, 1->`$D027`+id). ncolors = 2 uses multicolor (12x21, 1->shared `$D025`, 2->per-sprite `$D027`+id). ncolors >= 3 uses multicolor (12x21, 1->shared `$D025`, 2->shared `$D026`, 3->per-sprite `$D027`+id). Multicolor pairs `(2x, 2x+1)` take `max(left, right)` symmetrically before VIC-II bit packing. Pads any w < 24 or h < 21 with transparent pixels (0).
  - *msx2:* Define sprite image *img* (0..79) of size *w* x *h* (1..16). Automatically uses 1 plane when every scanline has <= 1 non-zero color, or 2 planes when any scanline has 2 colors (CC=0 disjoint) or 3 colors (CC=1 bitwise color-OR).

- **sprimgcount** ( -> :i )

  Maximum number of sprite image slots (0 = hardware sprites unsupported; VRAM limits may exhaust resources earlier)

- **sprmaxh** ( -> :i ) — Maximum sprite height in pixels (default: 0)
- **sprmaxw** ( -> :i ) — Maximum sprite width in pixels (default: 0)
- **sprpos** ( id :i x :i y :i )

  Move sprite *id* to screen position (*x*, *y*) (default: no-op)

- **sprset** ( id :i img :i )

  Bind image *img* to hardware sprite *id* (sprite 0 has highest priority / renders in front; if *id* is already visible and *img* needs more hardware slots than available, extra planes may be dropped; default: no-op).
  - *c64:* Bind image *img* (0..47) to hardware sprite *id* (0..7). Preserves X; uses ZP $02.

- **sprshow** ( id :i on :i -> :i )

  Show (*on* <> 0) or hide (*on* = 0) sprite *id* (returns 1 on success, 0 on failure or out of hardware slots; default: 0)
  - *c64:* Show (*on* <> 0) or hide (*on* = 0) hardware sprite *id* (0..7); returns 1 on success, 0 if out of range.

## Platform Specifics

### agon

Agon VDP hardware sprites

### amiga

Amiga custom-chip hardware sprites via Copper list

### bc32

Web runtime hardware-style sprites

### c64

Commodore 64 VIC-II hardware sprites (hires 24x21 or multicolor 12x21, 1x scale)

Multicolor palette mapping (matching lib/c64/tile.ir4's 0=bg/trans, 1..2=shared, 3=per-object scheme):
- ncolors = 1: hires 24x21, color 1 -> per-sprite (`$D027`+id).
- ncolors = 2: pragmatic multicolor 12x21, color 1 -> shared `$D025`, color 2 -> per-sprite (`$D027`+id).
- ncolors >= 3: multicolor 12x21, color 1 -> shared `$D025`, color 2 -> shared `$D026`,
  color 3 -> per-sprite (`$D027`+id); logical indices 2 and 3 are swapped into VIC-II bit patterns
  (`11` and `10`) after pairing so logical index order matches tiles.
- In multicolor 2:1 horizontal pairs `(2x, 2x+1)`, the higher logical index wins (`max(left, right)`):
  transparent `0` always loses to foreground, and the per-sprite color (`3`, or `2` for 2-color sprites)
  symmetrically wins over shared colors (`1`, `2`).

### msx2

MSX2 V9938 Sprite Mode 2 (dynamic 1/2-plane 16x16 hardware sprites in SCREEN 8)
VRAM layout (page 3, R#14 = 3):
  $F000..$F7FF ($3000..$37FF): 32 active x 32-byte 16x16 sprite patterns (R#6 = $1E)
  $F800..$F9FF ($3800..$39FF): 32 x 16-byte Sprite Color Table
  $FA00..$FA7F ($3A00..$3A7F): 32 x 4-byte Sprite Attribute Table (R#5 = $F7, R#11 = $01)
Images with <= 1 color per scanline consume 1 hardware sprite slot; images with 2-3 colors on
any scanline dynamically allocate 2 adjacent hardware slots (CC=0 for 2 colors, CC=1 OR for 3).

### msx2_24

MSX2 24-bit VRAM sprite buffer upload override

### x16

Commander X16 / X16GS VERA 8-bpp hardware sprites

### zxnext

ZX Spectrum Next 128 hardware 16x16 4-bpp paletted sprites

### zxnext_24

ZX Spectrum Next 24-bit sprite buffer upload overrides
