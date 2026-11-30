# Motorola 68000 / 68k (-t m68k)

32-bit big-endian Motorola 68000 backend (`src/backend/m68k.c`) used by `-t amiga`.

## Compiler Flags

```sh
./build/ir4c -t m68k -o out.bin input.ir4
```

## Execution Model

- **32-bit big-endian (`size_i = 4`, `size_a = 4`, `size_i32 = 4`, `size_f = 8`):** Full 32-bit integers, pointers, and IEEE-754 doubles (software floating-point runtime in `src/backend/m68k_fp.h`).
- **Alignment:** Targets Motorola 68000 instructions. 16-bit and 32-bit memory accesses must be even-aligned on 68000 (A500), whereas 68EC020+ (A1200) permits unaligned accesses in hardware.

## Platforms

- [AmigaOS (`-t amiga`)](../amiga/README.md)
