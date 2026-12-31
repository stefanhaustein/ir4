# Z80 and Z80-24 (-t z80, -t z80_24)

16-bit integer Z80 backends in `src/backend/z80.c`: flat 16-bit data addressing (`-t z80`, used by `-t cpm`, `-t cpm-ovl`, `-t spectrum`, `-t zx81`, `-t zxnext`, and `-t msx2`) and 24-bit virtual data / 16 KB banked code (`-t z80_24`, used by `-t zxnext_24` and `-t msx2_24`).

## Compiler Flags

```sh
./build/ir4c -t z80 [-b hex_addr] -o out.bin input.ir4
./build/ir4c -t z80_24 [-b hex_addr] -o out.bin input.ir4
```

## Execution Model

- Data stack: Hardware `SP` (2-byte `:i` slots; `:a` is 2 bytes on `z80` and 3 bytes in memory / 4 bytes on `SP` on `z80_24`; `:f` and `:i32` are 4 bytes).
- Return stack: Dedicated BSS return stack on `z80` (leaving `IX`/`IY` untouched); hardware `SP` with pinned Bank 0 `rstack` for cross-bank calls on `z80_24`.
- Locals: Non-recursive scalar locals use static RAM on `z80` and live directly on pinned `SP` on `z80_24`; `:bytes` locals use `SP` on `z80` and static 24-bit BSS (`-O1`) or a 24-bit frame stack (recursive / `-O0`) on `z80_24`.
- Float runtime: Routes IEEE-754 `binary32` arithmetic, comparisons, and conversions to `code` blocks in lib/z80/fp32.ir4 or lib/z80_24/fp32.ir4 (lib/fp32.ir4), preserving `IX`, `IY`, and shadow registers.
- Platform runtime hooks (`z80_24`): Platforms may supply `pinned code` overrides (`__rt_materialize`, `__rt_bcopy`, `__rt_icall`, `__rt_bank_call`, `__rt_map_code_bank`) in an auto-loaded `lib/<platform>/rt.ir4`.

## Backend Optimizations

- Static scalar locals (`z80`) and zero-MMU pinned `SP` locals (`z80_24`).
- `PUSH HL` / `POP` peephole: Elides trailing `PUSH HL; POP HL` pairs and rewrites `PUSH HL; POP DE` to `EX DE, HL`.
- Immediate and compare-branch lowering: Fuses constant-operand arithmetic, comparisons, shifts, bit ops, memory accesses, local increments, and compare-and-branch pairs (plus `MUL D, E` on Z80N targets).
- Hot `code` inlining: `hot` `code` words up to 16 bytes are inlined directly into callers.

## Platforms

- [CP/M (-t cpm, -t cpm-ovl)](../cpm/README.md)
- [MSX2 (-t msx2, -t msx2_24)](../msx2/README.md)
- [Sinclair ZX81 (-t zx81)](../zx81/README.md)
- [ZX Spectrum Next (-t zxnext, -t zxnext_24)](../zxnext/README.md)
