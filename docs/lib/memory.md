# memory

[← Library Index](README.md) · Source: [lib/memory.ir4](../../lib/memory.ir4)

Byte-slice memory operations

## Functions

- **memcmp** ( a :a b :a len :i -> :i )

  Compare *len* bytes at *a* and *b*; returns first nonzero (*a*[i] - *b*[i]) or 0 if equal

- **memcpy** ( dst :a src :a len :i ) — Copy *len* bytes from *src* to *dst* (overlap-safe)
- **memfill** ( dst :a len :i val :i )

  Fill *len* bytes starting at *dst* with byte value *val*

- **memscan** ( ptr :a len :i val :i -> :i )

  Scan up to *len* bytes starting at *ptr* for byte *val* (low 8 bits); returns 0-based byte offset (0..*len*-1) of first match, or -1 if absent or *len* <= 0

## Platform Specifics

### 6502

6502 memory primitives for IR4th.
Preserves X (IR4th data stack pointer). Uses ZP $02..$08.

### 65816

Native W65C816 16-bit word memory operations
Uses 24-bit [dp],Y addressing (hardware bank-carry safe across 64 KB banks).
Preserves D, DBR, M=0, X=0; uses scratch DP $04/$08.

### msx2_24

lib/msx2/memory.ir4 - MSX2 24-bit unpinned 1-page src/dst memory primitives
Maps src/a (1 page) into Page 1 ($4000..$7FFF) and dst/b (1 page) into Page 2 ($8000..$BFFF)
via page-aligned vpage_to_seg[256] at $C100 without touching Page 0 code banks.
All routines are unpinned (zero pinned Bank 0 footprint), preserve IX/IY/shadow regs, and use zero BSS.

### z80

Z80 memory primitives for IR4th.
Preserves IX, IY, and shadow registers (required by ZX81 SLOW mode); zero relocations.

### zxnext_24

ZX Spectrum Next 24-bit banked memory primitives for IR4th (ZX Spectrum Next).
Maps src/a into MMU4..5 ($8000..$BFFF) and dst/b into MMU6..7 ($C000..$FFFF)
via page-aligned vpage_to_phys[256] at $7C00, restoring ($7E0C, $7E0D) on exit.
Preserves IX, IY, and shadow registers; zero BSS scratch.
