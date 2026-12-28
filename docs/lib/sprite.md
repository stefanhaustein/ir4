# sprite

[← Library Index](README.md) · Source: [lib/sprite.ir4](../../lib/sprite.ir4)

Hardware sprites

## Functions

- **sprcount** ( -> :i )

  Maximum number of hardware sprite slots (0 = hardware sprites unsupported; larger or multi-plane sprites may consume multiple hardware slots)
  - *agon:* 64 hardware sprites; mapped to VDP slots 63-id so sprite 0 renders in front.

- **sprdepth** ( -> :i ) — Maximum sprite color depth in bits per pixel (default: 0)
- **sprimg** ( img :i w :i h :i data :a pal :a ncolors :i -> :i )

  Define sprite image/frame *img* of screen size *w* x *h*. *data* holds *w* * *h* unsigned bytes (0 = transparent, 1..*ncolors* = 1-based palette index). *pal* holds *ncolors* unsigned bytes (color values returned by gfxrgb). Returns 1 on success, 0 if unsupported or out of sprite resources.
  - *c64:* Define sprite image img (0..47) in VIC Bank 3 (`$C000 + img*64`). ncolors = 1 uses hires (24x21); ncolors >= 2 uses multicolor (12x21, 1->`$D025`, 2->`$D027`+hw, 3->`$D026`). Pads any w < 24 or h < 21 with transparent pixels (0).

- **sprimgcount** ( -> :i )

  Maximum number of sprite image slots (0 = hardware sprites unsupported; VRAM limits may exhaust resources earlier)

- **sprmaxh** ( -> :i ) — Maximum sprite height in pixels (default: 0)
- **sprmaxw** ( -> :i ) — Maximum sprite width in pixels (default: 0)
- **sprpos** ( id :i x :i y :i )

  Move sprite *id* to screen position (*x*, *y*) (default: no-op)

- **sprset** ( id :i img :i )

  Bind image *img* to hardware sprite *id* (sprite 0 has highest priority / renders in front; default: no-op).

- **sprshow** ( id :i on :i -> :i )

  Show (*on* <> 0) or hide (*on* = 0) sprite *id* (returns 1 on success, 0 on failure or out of hardware slots; default: 0)

## Platform Specifics

### agon

Agon VDP hardware sprites

### amiga

Amiga custom-chip hardware sprites via Copper list

### bc32

Web runtime hardware-style sprites

### c64

Commodore 64 VIC-II hardware sprites (hires 24x21 or multicolor 12x21, 1x scale)

### msx2

MSX2 V9938 Sprite Mode 2 (32 x 16x16 hardware sprites in SCREEN 8)
VRAM layout (page 3, R#14 = 3):
  $F000..$F7FF ($3000..$37FF): 64 x 32-byte 16x16 sprite patterns (R#6 = $1E)
  $F800..$F9FF ($3800..$39FF): 32 x 16-byte Sprite Color Table
  $FA00..$FA7F ($3A00..$3A7F): 32 x 4-byte Sprite Attribute Table (R#5 = $F7, R#11 = $01)

### x16

Commander X16 VERA 8-bpp hardware sprites

### x16gs

Commander X16GS VERA 8-bpp hardware sprites

### zxnext

ZX Spectrum Next 24-bit 128 hardware 16x16 4-bpp paletted sprites
