# pix8

[← Library Index](README.md) · Source: [lib/pix8.ir4](../../lib/pix8.ir4)

8-bit indexed pixel-buffer transforms (rotate/flip, remap, roll)
Operates in-place on flat, tightly packed w x h byte buffers (1 byte per pixel/cell:
tiles, sprites, and level maps).

## Functions

- **pix8remap** ( buf :a len :i lut :a )

  Remap *len* bytes in *buf* in-place through lookup table *lut* (`buf[i] = lut[buf[i]]`)

- **pix8roll** ( buf :a w :i h :i dx :i dy :i )

  Cyclic-shift *w* x *h* buffer *buf* in-place by (*dx*, *dy*) pixels (positive = right/down)

- **pix8transform** ( buf :a w :i h :i mode :i )

  Apply dihedral transform *mode* (0..7) to *w* x *h* buffer *buf* in-place: bits 0..1 = 0/90/180/270 deg CW rotation; bit 2 = post-flip horizontal (pix8transform_flipx). Odd modes (1, 3, 5, 7) transpose the buffer so output dimensions become *h* x *w*.

- **pix8transform_flipx** ( -> :i )

  Horizontal mirror mode for pix8transform (also bit 2: post-flip horizontal)

- **pix8transform_flipy** ( -> :i )

  Vertical mirror mode for pix8transform (pix8transform_rot180 | pix8transform_flipx)

- **pix8transform_rot180** ( -> :i ) — Rotate 180 degrees mode for pix8transform
- **pix8transform_rot270** ( -> :i )

  Rotate 270 degrees clockwise (90 CCW) mode for pix8transform

- **pix8transform_rot90** ( -> :i ) — Rotate 90 degrees clockwise mode for pix8transform
- **pix8transform_transpose** ( -> :i )

  Transpose (main-diagonal mirror) mode for pix8transform (pix8transform_rot90 | pix8transform_flipx)
