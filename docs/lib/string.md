# string

[← Library Index](README.md) · Source: [lib/string.ir4](../../lib/string.ir4)

String operations

## Functions

- **str0>str** ( s0 :a -> :a :i ) — Unpack NUL-terminated string *s0* to (addr, len)
- **strcmp0** ( a0 :a b0 :a -> :i )

  Compare NUL-terminated strings *a0* and *b0*; returns first nonzero (*a0*[i] - *b0*[i]) or 0

- **strlen0** ( s0 :a -> :i ) — Return length in bytes of NUL-terminated string *s0*

## Platform Specifics

### 65816

Native W65C816 NUL-terminated string primitives

### msx2_24

lib/msx2/string.ir4 - MSX2 24-bit unpinned 1-page src/dst string primitives
strlen0 uses Pages 1+2 via __rt_materialize; strcmp0 maps a0 (1 page) into Page 1 ($4000..$7FFF)
and b0 (1 page) into Page 2 ($8000..$BFFF), never touching Page 0 code banks.

### zxnext_24

lib/zxnext/string.ir4 - ZX Spectrum Next 24-bit banked NUL-terminated string primitives
Uses MMU4..5 ($8000..$BFFF) via __rt_materialize (and MMU6..7 for b0 in strcmp0),
restoring ($7E0C, $7E0D) on exit. Preserves IX, IY, and shadow registers; zero BSS scratch.
