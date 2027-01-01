# tga

[← Library Index](README.md) · Source: [lib/tga.ir4](../../lib/tga.ir4)

8-bit indexed TGA decoder (uncompressed Type 1 and RLE Type 9)
Uses module-global decoder state (~24 bytes BSS) to stream frames from in-memory TGA data
(e.g. incbin or a loaded file buffer) with zero file.ir4 dependency. Supports 24-bit BGR and
32-bit BGRA color maps, top-down and bottom-up rows, and the TELA multi-frame / transparency tag.

## Functions

- **tgacolors** ( -> :i ) — Number of palette entries in the active TGA (0 if no TGA is open)
- **tgaframes** ( -> :i ) — Number of frames in the active TGA (0 if no TGA is open)
- **tgaheight** ( -> :i ) — Height of one frame in pixels (0 if no TGA is open)
- **tganext** ( dst :a -> :i )

  Decode the next frame (tgawidth x tgaheight bytes, top-down) into *dst* and advance the cursor. Returns 1 on success, 0 if no frames remain or no TGA is open.

- **tgaopen** ( data :a -> :i )

  Open an 8-bit indexed TGA (Type 1 uncompressed or Type 9 RLE) in memory at *data*. Parses header, 24/32-bit colormap, and optional TELA multi-frame/transparency ID tag, and resets the frame cursor to 0. Returns 1 on success, 0 if unsupported or invalid.

- **tgapal** ( dst :a -> :i )

  Unpack the color map into 3 * tgacolors RGB bytes (R, G, B in 0..255) at *dst*. Returns the number of colors written (0 if no TGA is open).

- **tgarewind** ( ) — Reset the active TGA frame cursor back to frame 0
- **tgaskip** ( n :i -> :i )

  Advance the frame cursor past up to *n* frames without writing pixels. Returns the number of frames actually skipped.

- **tgatrans** ( -> :i )

  Transparent palette index from the TELA ID tag (0..255), or -1 if none

- **tgawidth** ( -> :i ) — Width of one frame in pixels (0 if no TGA is open)
