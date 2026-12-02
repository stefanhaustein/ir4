# W65C816 (-t 65816)

Native-mode 16-bit word / 24-bit flat-address W65C816 backend (`src/backend/65816.c`) used by `-t x16gs` and `-t sim65816`.

## Compiler Flags

```sh
./build/ir4c -t 65816 [-b hex_addr] -o out.bin input.ir4
./build/ir4c -t sim65816 -o out.bin input.ir4   # compile and run in built-in simulator
```

## Execution Model

- **Processor mode:** Native mode (`E = 0`) with 16-bit accumulator (`M = 0`) and 16-bit index registers (`X = 0`) preserved across IR operations.
- **Type widths (`16x24`):**
  - `:i` = 2 bytes (signed 16-bit)
  - `:a` = 3 bytes (unsigned 24-bit linear address)
  - `:i32` = 4 bytes (32-bit integer)
  - `:f` = 4 bytes (IEEE-754 single-precision `binary32`)
- **Expression & call convention (`reg_lower`):** Lowered through `src/backend/reg_lower.c` using 4-byte Direct Page register slots rather than a hardware-indexed data stack:
  - `$84..$A0` (8 slots, 4 bytes each): expression stack, arguments `0..7`, and return values `0..7` (overflow args beyond 8 pass on the software frame stack).
  - `$A4..$C8` (10 slots, 4 bytes each): callee-saved local variable registers; additional locals and `:bytes` buffers spill to the frame.
  - `code 65816` / `code x16gs` words follow the same DP-register ABI (parameters `0..7` in `$84..$A0`, returns in `$84..$A0`, invoked via direct `JSL`), with `tools/sync_asm.py` mapping signature parameter names and `RET`/`RET0`..`RET7` in `\\` assembly comments to `$84, $88, ...`.
- **Return stack:** Hardware stack `S` using 24-bit `JSL` / `RTL` calls.
- **Direct Page (`D`):**
  - `$00..$03` (`DP_PTR0`), `$04..$07` (`DP_PTR1`), `$08..$0B` (`DP_TMP0`), `$0C..$0F` (`DP_TMP1`): scratch registers for 24-bit `[dp]` / `[dp],Y` addressing and temporaries.
  - `$10..$13` (`DP_LFP`): 24-bit local frame pointer for `:bytes` locals and spilled frames, indexed directly via `[DP_LFP]` / `[DP_LFP],Y` (must be preserved by `code 65816` words).
  - `$14..$1B` (`DP_TMP2`, `DP_RET`): additional runtime temporaries.
  - `$80..$83` (`DP_RSP`): downward-growing 24-bit register-mode frame/stack pointer in a 16 KB BSS `rstack` (placed above `$0400..$045F` low-RAM trampolines on X16GS).
  - `$CC..$CF` (`SCR0`): backend scratch slot.
- **Locals:** Leaf and non-recursive functions use Direct Page callee-saved slots (`$A4..$C8`) and hardware `S` return addresses; recursive or `:bytes`-bearing functions allocate frames on `DP_RSP` / `DP_LFP`.
- **64 KB bank boundaries:** Because the W65C816 `PC` wraps within a 64 KB program bank (`PBR`), `ir_emit` pads functions that would straddle a 64 KB code boundary into the next bank automatically. Data pointers (`a+`, `a-`, `a32+`, `+->`, and `[dp],Y` memory/string loops) propagate carry and borrow across 24-bit banks.

## Backend Optimizations

- **Register-style DP lowering (`reg_lower`):** Eliminates software data-stack `INX`/`DEX` traffic across expressions, calls, and `code` invocations, keeping hot locals in Direct Page slots `$A4..$C8`.
- **8-bit fast paths in `mul16` / `udivmod16`:** `mul16` exits as soon as the multiplier reaches 0 (cutting 8-bit multiplies in half), and `udivmod16` takes an 8-bit loop count when the dividend fits in 8 bits.
- **Bank-carry fast path:** Constant pointer offsets (`a+`, `a-`, `local_add_imm`) and `a32+` skip bank-byte adjustments via `BCC` / `BCS` when the low 16-bit addition does not cross a 64 KB boundary.
- **Immediate & compare-branch fusion:** Fuses constant arithmetic, bitwise, shift, comparison, direct `:a`-local pointer dereferences, zero-compare branches (`BEQ`/`BNE`/`BMI`/`BPL` without `CMP #0`), and compare-and-branch pairs.
- **Short relative branches & startup BSS zeroing:** Emits 2-byte signed 8-bit relative branches (`BRA`, `BEQ`, `BNE`, `BCC`, `BCS`, `BMI`, `BPL`) for both backward loops and in-range forward jumps, automatically relaxing out-of-range branches to `BRL`, and clears BSS at startup with a 16-bit `[DP_PTR0],Y` word loop.
- **Native companion overrides (`lib/65816/`):** Provides native `code 65816` implementations for `i32<<`, `u32>>`, `i32>>`, `i32*`, `u32/mod`, `adiff32`, `memfill`, `memcpy`, `memcmp`, `strlen0`, and `strcmp0`.

## Platforms

- **sim65816 (-t sim65816)** — Built-in 2 MB flat-RAM W65C816 simulator (`src/platform/sim65816.c`) with console and host file I/O traps for headless testing.
- [Commander X16GS (-t x16gs)](../x16gs/README.md)
