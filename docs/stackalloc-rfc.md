# RFC: Dynamic Stack Allocation (`stackalloc`)

Status: Draft

## Motivation

IR4th currently supports fixed-size local buffers (`var buf :bytes N`) whose size must be known at compile time, and heap allocation (`alloc` / `free`). Dynamic stack allocation fills the gap between the two:

- **No heap dependency or fragmentation:** Programs that only need variable-sized temporary buffers do not have to pull in a heap allocator or pay `alloc`/`free` overhead.
- **Right-sized frames on 8-bit targets:** Recursive or helper functions can allocate `n` bytes instead of reserving a worst-case fixed buffer (e.g., `var buf :bytes 256`) at every call level on a 64 KB machine.
- **Clean composition:** Keeping `stackalloc` as a value-producing operation (`:w -> :a`) rather than a pseudo-type (such as `:stackbytes`) keeps the type system orthogonal and lets callers either bind a local (`n stackalloc -> var buf :a`) or pass the `:a` pointer straight into a call.

## Proposed Design

### Surface API

```forth
stackalloc  ( size :w -- addr :a )
```

`stackalloc` pops a byte count `n` from the data stack, allocates at least `n` bytes (rounded up to the target's stack alignment) on the stack, and pushes the base address (`:a`).

Typical usage:

```forth
fn process ( n :i )
  n stackalloc -> var buf :a
  buf n 0 fill
  ...
end
```

Or without binding a variable:

```forth
n stackalloc n 0 fill
```

### Statement-Level Constraint

At the point `stackalloc` executes, the operand stack must contain **only** the size argument `n` (stack depth 1).

On backends where the hardware stack doubles as the evaluation stack (notably Z80 and eZ80), allocating in the middle of an expression with live operands already pushed onto `SP` would trap those operands above the dynamic buffer. Requiring an empty evaluation stack aside from `n` eliminates that hazard.

### Lifetime and Arbitrary Jumps

IR4th allows arbitrary labels and jumps, so `stackalloc` is **not** tied to structured control-flow blocks (`if ... then`, `do ... loop`, `begin ... repeat`) and imposes no restriction against using `stackalloc` inside loops.

Instead, `stackalloc` has **function lifetime**: every allocation made during a call is automatically reclaimed when the enclosing `fn` exits via `return` or `end`, which is the single control-flow boundary arbitrary jumps cannot bypass.

### Optional Loop Reclamation (`stackmark` / `stackreset`)

For loops or jump-heavy routines that allocate repeatedly and need to reclaim space before returning, an optional mark/reset pair reuses the exact same stack-pointer save/restore mechanism without requiring the compiler to track arbitrary jumps:

```forth
stackmark   ( -- mark :a )
stackreset  ( mark :a -- )
```

## Frontend and IR Changes

1. **Function flag (`has_dyn_alloc`) in [frontend.c](file:///Users/haustein/src/IR4th/src/frontend/frontend.c):**
   Set `has_dyn_alloc` on the current function whenever `stackalloc` is emitted, and enforce that the operand stack depth is 1 (`n` only) at the `stackalloc` site.
2. **Disable tail-call optimization:**
   Functions with `has_dyn_alloc` must not emit `tail_call`, because a tail call reuses the caller's frame before `fn_end` can unwind dynamic allocations.
3. **Backend interface in [ir4.h](file:///Users/haustein/src/IR4th/src/ir4.h) and [reg_lower.c](file:///Users/haustein/src/IR4th/src/backend/reg_lower.c):**
   Add a `stackalloc` op (and `stackmark` / `stackreset` if included) to `Backend` and `RegBackend`, and propagate `has_dyn_alloc` to `fn_begin` / `fn_end`.

## Backend Design

### Z80 and eZ80: Memory-Backed Frame Pointer (`rt_fp`)

Neither [z80.c](file:///Users/haustein/src/IR4th/src/backend/z80.c) nor [ez80.c](file:///Users/haustein/src/IR4th/src/backend/ez80.c) uses `IX` as a frame pointer; both address stack locals at `SP + stack_bytes + local_off` and unwind frames by adding a compile-time constant (`z80_local_bytes` / `ez_frame_bytes`) to `SP`.

Moving `SP` by a runtime-unknown `n` breaks `SP`-relative local/parameter offsets and constant-size unwinding. Traditional Z80 alternatives have severe drawbacks here:

- **Switching to `IX`:** `(IX+d)` only reaches `-128..+127` bytes (overflowed by common buffers like `String[255]`), Z80 has no `LD HL, IX` instruction (`PUSH IX; POP HL` is needed for `LOCAL_ADDR`), every `(IX+d)` access pays a `0xDD` prefix and extra T-states, and `IX` may be wanted by `code` blocks.
- **Shadow registers (`EXX`):** `EXX` swaps `BC`, `DE`, and `HL` together as a bank, has no `(HL'+d)` addressing mode, would still need saving across calls, and is already used by `z80.c` for multi-word return values (`z80_fn_end`) and 32-bit/float arithmetic.
- **Dedicated separate stack:** Pre-reserves a fixed RAM region on 48–64 KB machines, causing internal memory fragmentation.

Instead, functions with `has_dyn_alloc` use a **memory-backed frame pointer (`rt_fp`)** (2 bytes on Z80, 3 bytes on eZ80), leaving every other function completely untouched:

1. **Prologue (`fn_begin`):**
   Push the caller's `rt_fp` onto `SP` and record the current `SP` in `rt_fp`:
   ```asm
   LD HL, (rt_fp)
   PUSH HL
   LD HL, 0
   ADD HL, SP
   LD (rt_fp), HL
   ```
   For non-recursive functions, scalar locals can remain in `z80_static_base` / `ez_static_base` as they do today; only parameters (in recursive functions) and stack-allocated fixed locals need `rt_fp`-relative addressing.
2. **Local/parameter addressing:**
   Inside a `has_dyn_alloc` function, stack-resident locals and parameters sit at compile-time-constant offsets above `(rt_fp)`:
   ```asm
   LD HL, (rt_fp)
   LD DE, off
   ADD HL, DE
   ```
   Because `rt_fp` does not move during `stackalloc`, those offsets remain constant regardless of how many `stackalloc` calls execute.
3. **`stackalloc` emission:**
   Pop `n` (`HL`), align to target stack alignment (2 bytes on Z80), negate, add `SP`, update `SP`, and push the new `SP` as the `:a` result (which `-> var buf :a` then stores, or the following code consumes directly).
4. **Epilogue (`fn_end` / `return`):**
   `z80_fn_end` already pops return values into `DE`/`BC`/`DE'`/`BC'` before unwinding locals. It then restores `SP` and the caller's `rt_fp`:
   ```asm
   LD HL, (rt_fp)
   LD SP, HL
   POP HL
   LD (rt_fp), HL
   ```
   From there, fixed locals/parameters and the return address are popped normally. On `ez80.c`, return addresses already reside on `ez_rsp_off` (`rstack`), and `ez_compact` mode gets the corresponding VM opcode.

This gives Z80 and eZ80 real hardware-`SP` dynamic allocation with no `±127`-byte limit, no `IX`/`EXX` conflicts, recursion safety, and zero overhead for functions that do not use `stackalloc`.

### RISC / Frame-Pointer Backends (`arm64`, `rv32`, `m68k`)

These backends already use [reg_lower.c](file:///Users/haustein/src/IR4th/src/backend/reg_lower.c) and address locals/spills relative to a hardware frame pointer (`X29` on ARM64, `s0` on RV32, `A6` on m68k).

- `stackalloc` rounds `n` up to stack alignment (16 bytes on ARM64, 4 bytes on RV32/m68k), subtracts from `SP`, and returns `SP`.
- `fn_end` ensures `SP` is always restored from the frame pointer when `has_dyn_alloc` is set, even if fixed `frame_bytes == 0`.

### 65816 ([65816.c](file:///Users/haustein/src/IR4th/src/backend/65816.c))

- When `has_dyn_alloc` is set, disable `reg816_use_hw_stack` so the function uses the software frame stack, and bump/restore the software frame pointer on `stackalloc` / `fn_end`.

### 6502 ([6502.c](file:///Users/haustein/src/IR4th/src/backend/6502.c))

- Because the 6502 hardware stack is only 256 bytes, `6502.c` already maintains a software big-local frame (`BC_ENTER_BIG` in compact mode, plus native mode). When `has_dyn_alloc` is set, force `m6502_static_frame = 0` and allocate/unwind dynamic buffers on that software frame stack.

### Bytecode ([bc.c](file:///Users/haustein/src/IR4th/src/backend/bc.c) and [plat_web_vm.h](file:///Users/haustein/src/IR4th/src/plat_web_vm.h))

- Force a non-static VM frame (`BC_ENTER`) when `has_dyn_alloc` is set, and add a `BC_ALLOCA` opcode that bumps the VM frame pointer, automatically reclaimed by `BC_RET`.

## Open Questions

1. **Zero or negative sizes:** Define whether `n == 0` returns a valid aligned pointer (or `SP`) and whether `n` is treated as unsigned (`:w` / `:u`).
2. **`stackmark` / `stackreset` in v1:** Decide whether to include `stackmark` / `stackreset` in the initial implementation or add it after `stackalloc` lands.
3. **eZ80 alignment:** Determine whether `stackalloc` on eZ80 should align to 3 bytes (native word size) or byte-exact.
