# IR4(th) Language Specification

> [!WARNING]
> This specification is still a work in progress. While the core design has somewhat settled, details may still change without notice.

**IR4(th)** is a minimal, statically typed, monomorphic concatenative intermediate language designed for retro-computing CPUs (such as the Z80 and 6502) and constrained embedded systems.

IR4(th) compiles via direct 2-pass machine-code generation (with dead-code elimination) to native Z80, eZ80, 6502, W65C816, RISC-V (RV32), and ARM64 binaries, as well as portable 64-bit and 32-bit bytecode for the built-in and Web VMs.

## 1. Lexical Structure

### 1.1 Tokenization & Whitespace
* Programs consist of **whitespace-delimited tokens** (spaces, tabs, newlines).
* Line comments start with `\` (or `\\` for structured assembly comments in `code` blocks; see Section 3) followed by whitespace (or newline) and extend to the end of the line.
* `#line <num>` or `#line <num> "<filename>"` sets the current source line number (and optionally filename) for subsequent error messages.

### 1.2 Lexical Categories
* **Type Tokens (`TYPE`):** Any token starting with a leading colon (`:`) is strictly a type specifier (`:i`, `:i32`, `:a`, `:f`, `:bytes`).
* **Annotations (`@key`, `@key=value`):** Single-token metadata prefixes starting with `@` followed by a non-empty key (and optionally `=value` with no whitespace), placed before top-level declarations (currently `@hot` and `@pinned`; `@key=value` is reserved for parameterized annotations). Bare `@` remains the native-word memory-fetch operator.
* **Keywords:** Reserved syntax and control-flow tokens (`fn`, `default`, `const`, `fwd`, `init`, `cleanup`, `code`, `end`, `require`, `include`, `extern`, `var`, `:bytes`, `data`, `align`, `incbin`, `->`, `+->`, `&`, `__heap_start`, `return`, `if`, `else`, `then`, `begin`, `while`, `repeat`, `::`, `jmp`, `jz`, `jtab`, `(`, `)`).
* **Numeric Literals:** Decimal (`0`, `42`, `-10`), hexadecimal (`$FF`, `$4000`), binary (`%10110000`, `-%101`), or floating-point (`3.14`, `-0.5`), optionally carrying an attached type or width suffix (`65535:i32`, `$1234:a`, `1:f`, `$FF:i8`, `1000:i16`, `12:ar`, `4:as`).
* **Hex Byte Literals (`$"..."`):** Single-line hex byte sequences in `code` and `data` blocks (e.g., `$"ED 91 68 00"`, `$"3C42A581"`, `$""`), accepting uppercase or lowercase hex digits with optional whitespace between byte pairs (even-digit boundaries).
* **Identifiers (`IDENT`):** Any non-numeric token without a leading colon or `@` prefix that is not a keyword.

## 2. Type System 

IR4(th) defines **four stack types** on a **single unified stack** with **explicitly typed operators** (no operator overloading). Nothing smaller than a native machine word `:i` exists on the stack; byte- and 16-bit memory accesses (`u8@`, `i8@`, `i8!`, `u16@`, `i16@`, `i16!`) implicitly widen to and truncate from `:i`.

- **`:i`** — Native Word: target-native signed integer (`size_i` bytes)
- **`:i32`** — 32-bit Integer: fixed-width signed 32-bit integer
- **`:a`** — Address: target-width memory pointer (`size_a` bytes)
- **`:f`** — Float: target-native floating-point (`size_f` bytes)

| Architecture | `:i` (Native Word) | `:i32` (32-bit Int) | `:a` (Address) | `:f` (Float) |
| :--- | :--- | :--- | :--- | :--- |
| **6502** | 2 bytes (`i16`) | 4 bytes (`i32`) | 2 bytes (`u16`) | 4 bytes |
| **ARM64** | 8 bytes (`i64`) | 4 bytes (`i32`, 8-byte slot) | 8 bytes (`u64`) | 8 bytes (IEEE-754 `binary64`) |
| **eZ80 (ADL)** | 3 bytes (`i24`) | 4 bytes (`i32`) | 3 bytes (`u24`) | 4 bytes (IEEE-754 `binary32`) |
| **m68k** | 4 bytes (`i32`) | 4 bytes (`i32`) | 4 bytes (`u32`) | 4 bytes (IEEE-754 `binary32`) |
| **RV32** | 4 bytes (`i32`) | 4 bytes (`i32`) | 4 bytes (`u32`) | 4 bytes (IEEE-754 `binary32`) |
| **W65C816** | 2 bytes (`i16`) | 4 bytes (`i32`) | 3 bytes (`u24`) | 4 bytes (IEEE-754 `binary32`) |
| **Web VM (`bc32`)** | 4 bytes (`i32`) | 4 bytes (`i32`) | 4 bytes (`u32`) | 4 bytes (IEEE-754 `binary32`) |
| **Z80** | 2 bytes (`i16`) | 4 bytes (`i32`) | 2 bytes (`u16`) | 4 bytes (IEEE-754 `binary32`) |
| **Z80-24 (`z80_24`)** | 2 bytes (`i16`) | 4 bytes (`i32`) | 3 bytes (`u24`) | 4 bytes (IEEE-754 `binary32`) |

### 2.1 Literal Typing Rules
* **Bare Integer Literals** (`0`, `1`, `-42`, `$10`, `$FF`, `%1010`) implicitly default to **`:i`**.
* **Bare Floating-Point Literals** (`3.14`, `-0.5`, `1e-3` — containing `.` or `e`/`E`) implicitly default to **`:f`**.
* **Typed Literals (`<lit>:<type>`):** Any numeric literal in a function, `init`, or `cleanup` body may carry an attached `:i`, `:i32`, `:a`, or `:f` suffix with no intervening whitespace (e.g., `65535:i32`, `-1:i32`, `$FFFFFFFF:i32`, `$1234:a`, `42:i`, `1:f`). Integer literals with `:i` are range-checked against `word_bytes`; `:a` accepts unsigned integer literals checked against `addr_bytes`; `:f` accepts float or integer literals. Typed literals push their exact type directly under both `-O0` and `-O1`.
* **Signedness:** `:i` and `:i32` represent two's-complement integers; comparisons produce `1` for true and `0` for false.
* **Literal Cast Folding:** Under `-O1`, applying `i>i32`, `i>u32`, or `i>a` directly to a bare integer literal folds to a single `:i32` or `:a` push at compile time. Prefer explicit `<lit>:i32` and `<lit>:a` literals for values outside the native `:i` range so behavior is identical under `-O0` and `-O1`.
* **Literal Width Restriction:** In the current implementation, integer and address literals are restricted to 32-bit values (`-2147483648..2147483647` for `:i` / `:i32`, `0..$FFFFFFFF` for `:a`), even on 64-bit targets.

## 3. Functions, Parameters & Locals

Functions are defined at the top level using `fn ... end` syntax with a `( ... -> ... )` signature header.

```forth
fn <name> ( <inputs> -> <outputs> )
  var <local> <type>
  <body>
end
```

* **Inputs (before `->` or `)`):**
  * Declared as `IDENT TYPE` pairs (e.g., `ptr :a count :i`) or `IDENT :bytes <size>` (e.g., `buf :bytes 16`, in `fn` definitions only). On entry, arguments are popped from the unified data stack in standard Forth order (rightmost parameter popped from the top of the stack) and bound to their local names. Unnamed input parameters are not permitted.
  * For `IDENT :bytes <size>` parameters, the caller passes an `:a` source pointer; on entry, the callee allocates a local `<size>`-byte buffer, copies `<size>` bytes from the source pointer into it, and binds `IDENT` to the copy's `:a` base address (pass-by-value semantics).
* **Local Variables (`var` inside function/`init` bodies):**
  * Declared anywhere in the function body as `var IDENT TYPE` (e.g., `var sum :i`) or `var IDENT :bytes <size>` for a stack-allocated byte buffer (e.g., `var tmp :bytes 16`).
  * Scalar locals do **not** pop from the caller's stack; they allocate local storage slots initialized to `0` (`0.0` for `:f`) once on function entry.
  * `:bytes <size>` locals allocate `<size>` bytes in the function's stack frame (freed on `end`/`return`), and referencing `<ident>` pushes its `:a` base address onto the stack.
* **Outputs (optional, after `->` and before `)`):**
  * A nameless sequence of `TYPE` tokens specifying the exact stack state required at `end` or `return` (e.g., `-> :i`, `-> :f`, `-> :a :i`, or omitted for `void`).
* **Forward Declarations (`fwd`):**
  * `fwd <name> ( <inputs> -> <outputs> )` declares a function signature before its `fn <name> ... end` definition (allowing mutual recursion); the later `fn` definition must match the declared input and output types. Forward declarations apply only to functions—`var` and `data` must be declared before use.
* **Initialization Blocks (`init ... end`):**
  * One or more top-level `init ... end` blocks may be defined across the program and `require`d modules. Each behaves as an anonymous void function (`( )`) and runs once in source order before `main`.
* **Cleanup Blocks (`cleanup ... end`):**
  * One or more top-level `cleanup ... end` blocks may be defined across the program and `require`d modules (for example, to flush and close files or restore the terminal). Each behaves as an anonymous void function (`( )`).
  * The compiler always provides a void word `__cleanup` that runs all `cleanup` blocks in reverse source order (so higher-level modules clean up before the modules they depend on). It is called automatically after `main` returns (`main`'s outputs are preserved), and platform `sysexit` implementations call it before terminating.
  * Cleanup is best-effort: it does not run on reset, crashes, or hard breaks to the host, and `cleanup` blocks must not call `sysexit`.
* **Declaration Annotations (`@key`, `@key=value`):**
  * Single-token annotations starting with `@` may prefix top-level `fn` and `code` definitions (in any order, alongside `default` on `fn`). Unknown annotations, duplicate annotations, and annotations on `const` are rejected. Parameterized annotations use the single-token `@key=value` form with no whitespace around `=` (none are defined yet).
  * **`@hot`:** Marks a performance-critical `fn` or `code` word. On compact-bytecode targets (such as 6502 `--compact` or banked `-t x16`), `@hot fn` stays native machine code instead of being compacted. On raw `code` words, `@hot code` inlines short `<= 16`-byte blocks directly into callers.
  * **`@pinned`:** On code-banked targets (such as `-t zxnext`, `-t msx2`, `-t cpm-ovl`, and `-t x16`), forces placement of a `fn` or `code` definition into shared Bank 0 so the word remains mapped across bank switches (for example, MMU/banking trampolines, ROM/OS syscall wrappers, or cross-bank helpers). On non-banked targets, `@pinned` is accepted as a no-op. A `@pinned code` block referencing another function via `& <ident>` requires the target to also be `@pinned` (or in Bank 0); non-pinned `code` blocks referencing each other via `&` are co-located in the same code bank automatically.
* **Machine-Code Words (`code ... end`):**
  * `code <target> <name> ( <inputs> -> <outputs> ) <bytes> end` (optionally prefixed with `@hot` to inline short `<= 16`-byte blocks directly into callers, and/or `@pinned` to place in Bank 0 on banked targets) defines a raw machine-code word emitted into the executable code segment (subject to DCE) using hex byte literals (`$"ED 91 68 00"`), attached-suffix literal tokens (`<val>:i8`, `<val>:i16`, `<val>:i32`, `<off>:ar` for a 16-bit address relative to the start of the `code` block, `<off>:as` for a 16-bit address relative to the 6502 data stack buffer), and `& <ident>` (relocated address of a `var`, `data`, or function symbol on 16-bit and 24-bit targets), following the target's `call` / `return` convention. `<target>` must be a valid architecture or platform name matching the active compilation target (`6502`, `65816`, `z80`, `z80_24`, `ez80`, `m68k`, `rv32`, `arm64`, `bc32`, `c64`, `x16`, `x16gs`, `agon`, `cpm`, `zx81`, `spectrum`, `zxnext`, `zxnext_24`, `msx2`, `msx2_24`, `amiga`, `atari`, `sim65`, `virt`, `web`, etc.). As an ISA compatibility rule, `code z80` (and any 16-bit ancestor platform in a `z80_24` platform chain, such as `code zxnext` on `zxnext_24` or `code msx2` on `msx2_24`) is accepted on `z80_24` targets provided the non-discarded block does not use `:a` pointers in its signature and does not reference `var` or `data` symbols via `&` (`& <fn>` and block-relative relocations remain allowed); higher-rank `z80_24` overrides cleanly discard lower-rank 16-bit `:a` blocks. On 6502, 65816, Z80/Z80-24/eZ80, and RV32, `end` implicitly emits `RTS` (`$60`), `RTL` (`$6B`), `RET` (`$C9`), or `RET` (`$00008067`) when the word is emitted out-of-line, and omits it when `@hot code` is inlined into a caller. When `\\` assembly comments appear inside a `code ... end` block, `end` carries a 4-hex-digit sync hash (`end \\ <hex>`) verified by `ir4c` and maintained by `tools/sync_asm.py` (which formats raw byte runs as uppercase, byte-spaced `$"..."`). On `65816` targets (`65816`, `x16gs`), `tools/sync_asm.py` automatically maps signature parameter names and `RET` / `RET0`..`RET7` in `\\` comments to Direct Page slots `$84`, `$88`, … (`$84 + 4*i`), matching `reg_lower`'s DP calling convention (avoiding `A`, `X`, or `Y` as parameter names since `ca65` reserves them). *(Note: `code` words are currently disabled on `arm64`, `rv32`, and `m68k` while their register calling conventions are being aligned.)*

### 3.1 Accessing, Mutating & Addressing Locals
* **Read (`<ident>`):** Pushes the value of parameter or local `<ident>` (of its declared type `T`) onto the stack.
* **Write (`-> <ident>`):** Pops the top value from the stack (verifying its type matches `<ident>`'s declared type `T`) and stores it into `<ident>`.
* **Add-Assign (`+-> <ident>`):** Pops a delta (`:i` for `:i` or `:a` variables, `:i32` for `:i32`, `:f` for `:f`) and adds it in place to `<ident>`.
* **Declare & Initialize (`-> var <ident> :<type>`):** Declares a function-scoped local scalar (`:i`, `:i32`, `:a`, or `:f`) and initializes it by popping the top value from the stack (not valid for `:bytes`).
* **Address (`& <ident>`):** Pushes the memory address of parameter, local, typed global, or function `<ident>` onto the stack with type `:a` (functions referenced via `&` are retained by dead-code elimination).

### 3.2 Global Variables & Named Data Buffers (`var`)
Top-level writable globals and fixed-size buffers can be declared outside word definitions:

```forth
var <name> :i            \ Typed scalar global (:i, :i32, :a, or :f)
var <name> :bytes <size> \ Raw byte buffer
```

* Typed globals (`:i`, `:i32`, `:a`, `:f`) behave like locals: `<name>` reads the value, `-> <name>` assigns to it, `+-> <name>` adds to it, and `& <name>` pushes its `:a` address.
* `var <name> :bytes <size>` allocates `<size>` bytes aligned to `word_bytes`; referencing `<name>` pushes its `:a` base address (`( -> :a )`).
* **`__heap_start`:** Built-in constant pushing the `:a` address immediately following all static code, `data`, `var`, and target runtime data.

### 3.3 Compile-Time Constants (`const`)
Top-level compile-time constants can be declared outside word definitions with an explicit attached type suffix (`:i`, `:i32`, `:a`, or `:f`):

```forth
const KEY_ESC 27:i
const VIC_CTRL $D011:a
const TICK_HZ 1000000:i32
const PI 3.14159:f
default const SCREEN_W 80:i
```

* Syntax: `const <name> <val>:<type>` (or `default const <name> <val>:<type>`). Integer literals are checked against `word_bytes` for `:i` or 32-bit range for `:i32`; `:a` accepts unsigned integer literals checked against `addr_bytes`; `:f` accepts floating-point or integer literals.
* Referencing `<name>` inside a function pushes the literal directly onto the stack with its declared type (participating in constant folding and immediate instruction fusion). Unlike `fn`, `const` cannot be used with `&`.
* Constants declared with `default const` may be overridden by a `const` with the same type — or 1:1 by a nullary `fn <name> ( -> :<type> )` — within the same compilation unit (`require` group or unit 0); likewise, a `default fn <name> ( -> :<type> )` may be overridden by a matching `const` within the same compilation unit (Uniform Access Principle).
* **Built-in Target Constants:** `size_i`, `size_a`, and `size_f` provide the target `:i` byte sizes of `:i`, `:a`, and `:f`. Target flag `target_<name>` constants (`1` when active, `0` otherwise) are predefined for each architecture (`z80`, `z80_24`, `ez80`, `6502`, `65816`, `m68k`, `arm64`, `rv32`, `bc32`) and platform (`cpm`, `zx81`, `spectrum`, `zxnext`, `zxnext_24`, `msx2`, `msx2_24`, `agon`, `sim65`, `x16gs`, `c64`, `x16`, `amiga`, `atari`, `virt`, `obj`, `jit`, `web`), with the active architecture and every platform in the active platform chain set to `1`.

### 3.4 Pre-Initialized Data (`data ... end`)
Top-level read-only tables and constants can be defined outside word definitions:

```forth
data <name>
  10:i8 -5:i8 1000:i16
  $"DE AD BE EF"
  "hi\n" 0:i8
  align
  100 -200
  & my_var & my_fn
end
```

* `data <name> ... end` aligns the data pointer to the target's native word size and binds `<name>` (`( -- :a )`).
* `<val>:i8` emits 1 byte (`-128..255`). `<val>:i16` emits 2 little-endian bytes (`-32768..65535`). `<val>:i32` emits 4 little-endian bytes (`-2147483648..4294967295`). `<val>:i` (or a bare integer without a width suffix) emits 1 native word (`word_bytes`).
* `$"..."` emits raw hex bytes left-to-right (accepting uppercase/lowercase hex digits and optional spaces/tabs between byte pairs; empty `$""` emits 0 bytes).
* `& <ident>` emits the `addr_bytes`-wide relocated address of a previously declared `var`, `data`, or `fn` (`fwd` allowed; functions referenced via `&` are retained by dead-code elimination).
* `"..."` emits raw string bytes (supporting `\n`, `\r`, `\t`, `\0`, `\\`, `\"` escapes) without an implicit NUL terminator.
* `incbin "<path>"` streams raw bytes from a binary file into the data segment (resolved relative to the current source file's directory, then CWD / `-I` search paths, and tracked for `.i4o` cache freshness).
* `align` advances the data pointer to the next multiple of `word_bytes`.
* `data` blocks are semantically read-only and must be declared before they are referenced.

### 3.5 Including Files (`require` and `include`)
Top-level `require` loads another `.ir4` module at most once as its own cached compilation unit (`.i4o`), with platform/CPU layering:

```forth
require "<filename>"
```

* `<filename>` is resolved by searching roots in order: the directory of the file containing `require`, any `-I <dir>` directories in CLI order, and finally the compiler's `lib/` roots.
* Within the **first root** that contains at least one match, all matching specificity levels are loaded under a shared `require` group (most-specific parsed first):
  1. `<root>/<plat_0>/<filename>`, `<root>/<plat_1>/<filename>`, … (active platform chain, e.g. `msx2_24/sprite.ir4` → `msx2/sprite.ir4`, or single-level `c64/stdio.ir4`, `x16/graphics.ir4`, `agon/stdio.ir4`)
  2. `<root>/<cpu>/<filename>` (e.g. `6502/i32.ir4`, `z80/memory.ir4`, `z80_24/i32.ir4`, `ez80/...`)
  3. `<root>/<filename>` (portable fallback)
* Functions declared with `default fn` and constants declared with `default const` may be overridden within the same compilation unit (`require` group or unit 0) by a non-default definition with a matching signature or type (including 1:1 `default const` ↔ `fn ( -> :<type> )` overrides). Overrides across different compilation units, duplicate `default` declarations, and duplicate non-default definitions are rejected.
* Repeated `require` directives for an already-loaded file path are ignored (and record a dependency on the unit that loaded it).

Top-level `include` splices a single `.ir4` file directly into the **current** compilation unit (same `require` group and specificity rank):

```forth
include "<filename>"
```

* `<filename>` is resolved relative to the including file first, then across `-I <dir>` and the compiler's `lib/` roots, without `<platform>/` or `<cpu>/` layering.
* The included path is appended to the enclosing unit's tracked source list (so edits invalidate the enclosing unit's `.i4o` cache) and registered as seen under the enclosing unit's group. Re-including a file, self-includes, include cycles, or `include` after `require` fail with an error; a subsequent `require` of an already-included path resolves to the enclosing unit.
* Top-level `\\` assembly-equate state is file-scoped and does not leak between includer and included file.
* **Single-pass constant ordering:** `const` values are resolved as tokens are parsed, so compile-time parameter constants referenced by an included file (for example, buffer sizes or handle counts) must be defined **before** the `include` line.
* **Same-rank override order:** within the same compilation unit and rank, **both orders** are valid for `default fn` + `fn` (or `code`): defining the non-default override before `include` discards the included `default fn`, while defining it after `include` replaces the earlier `default fn` in place (including calls already emitted inside the included file). Both orders are likewise valid for `default const` + `const`, except that because constants expand in a single pass, code inside the included file only observes an overridden `const` when the non-default `const` appears before `include`.

### 3.6 External Functions (`extern`)
Top-level `extern` declares an external platform/OS function:

```forth
extern putchar ( c :i -> :i )                  \ ARM64 (C ABI, macOS/Linux)
extern bdos $0005 ( C :i DE :i -> A :i )       \ Z80 CP/M (fixed addr + registers)
```

* Signatures use `( inputs -> outputs )` (or `( inputs )` for void) with at most 1 return value.
* On ARM64 (`-t macos`, `-t linux`), no address is given; symbols emit object relocations (`BL` / `ARM64_RELOC_BRANCH26` or `R_AARCH64_CALL26`), are linked by the host `cc`, and are called using the ARM64 C ABI (`X0..X7`, `D0..D7`).
* On RISC-V RV32 (`--obj`), symbolic `extern` calls emit ELF relocations (`R_RISCV_HI20` / `R_RISCV_LO12_I`) using the `ilp32` C ABI (`a0..a7`); fixed-address `extern` declarations are also supported for bare-metal targets (`--virt`).
* On 16-bit targets (Z80 / 6502), a fixed 16-bit address is required and parameter/return names specify CPU registers (`A, B, C, D, E, H, L, BC, DE, HL` on Z80; `A, X, Y` on 6502).

## 4. Core Instruction Set

In stack-effect notation `( before -- after )`, the rightmost item is the top of the stack. All types—including `:f`—reside on the single unified stack.

### 4.1 Stack Manipulation
*(Stack primitives move existing typed slots without altering their types).*

| Instruction | Stack Effect | Description |
| :--- | :--- | :--- |
| `dup` | `( t -- t t )` | Duplicate top stack item |
| `drop` | `( t -- )` | Discard top stack item |
| `swap` | `( t1 t2 -- t2 t1 )` | Exchange top two stack items |

### 4.2 Integer Arithmetic & Bitwise Operations (`:i` and `:i32`)
Native `:i` operators are unprefixed; `:i32` operators use an `i32` prefix (`u32` for unsigned division, remainder, and logical right shift):

| `:i` Op | `:i` Stack Effect | `:i32` Op | `:i32` Stack Effect | Description |
| :--- | :--- | :--- | :--- | :--- |
| `+` | `( :i :i -- :i )` | `i32+` | `( :i32 :i32 -- :i32 )` | Addition |
| `-` | `( :i :i -- :i )` | `i32-` | `( :i32 :i32 -- :i32 )` | Subtraction (`a - b`) |
| `*` | `( :i :i -- :i )` | `i32*` | `( :i32 :i32 -- :i32 )` | Multiplication |
| `/` | `( :i :i -- :i )` | `i32/` | `( :i32 :i32 -- :i32 )` | Signed division (`a / b`, truncating toward 0) |
| `mod` | `( :i :i -- :i )` | `i32mod` | `( :i32 :i32 -- :i32 )` | Signed remainder (`a mod b`) |
| `/mod` | `( :i :i -- :i :i )` | `i32/mod` | `( :i32 :i32 -- :i32 :i32 )` | Signed division and remainder (`a b -- rem quot`, truncating toward 0) |
| `u/` | `( :i :i -- :i )` | `u32/` | `( :i32 :i32 -- :i32 )` | Unsigned division |
| `umod` | `( :i :i -- :i )` | `u32mod` | `( :i32 :i32 -- :i32 )` | Unsigned remainder |
| `u/mod` | `( :i :i -- :i :i )` | `u32/mod` | `( :i32 :i32 -- :i32 :i32 )` | Unsigned division and remainder (`a b -- rem quot`) |
| `and` | `( :i :i -- :i )` | `i32and` | `( :i32 :i32 -- :i32 )` | Bitwise AND |
| `or` | `( :i :i -- :i )` | `i32or` | `( :i32 :i32 -- :i32 )` | Bitwise OR |
| `xor` | `( :i :i -- :i )` | `i32xor` | `( :i32 :i32 -- :i32 )` | Bitwise XOR |
| `invert` | `( :i -- :i )` | `i32invert` | `( :i32 -- :i32 )` | Bitwise one's complement |
| `<<` | `( :i :i -- :i )` | `i32<<` | `( :i32 :i -- :i32 )` | Logical shift left (`a << b`) |
| `>>` | `( :i :i -- :i )` | `i32>>` | `( :i32 :i -- :i32 )` | Arithmetic (sign-preserving) shift right (`a >> b`) |
| `u>>` | `( :i :i -- :i )` | `u32>>` | `( :i32 :i -- :i32 )` | Logical (zero-filling) shift right (`a u>> b`) |

### 4.3 Address Arithmetic (`:a`)
Byte offsets passed to `a+` and `a-` are signed `:i` values (sign-extended to `size_a` bytes on mixed-width targets such as W65C816 where `size_i < size_a`); `adiff` returns the signed `:i` byte distance between two nearby addresses.

| Instruction | Stack Effect | Description |
| :--- | :--- | :--- |
| `a+` | `( :a :i -- :a )` | Add byte offset `:i` to address `:a` |
| `a-` | `( :a :i -- :a )` | Subtract byte offset `:i` from address `:a` |
| `adiff` | `( :a :a -- :i )` | Signed byte distance between two addresses (`a1 - a2`) |

### 4.4 Floating-Point Operations (`:f`)

| Instruction | Stack Effect | Description |
| :--- | :--- | :--- |
| `f+` | `( :f :f -- :f )` | Floating-point addition |
| `f-` | `( :f :f -- :f )` | Floating-point subtraction (`a - b`) |
| `f*` | `( :f :f -- :f )` | Floating-point multiplication |
| `f/` | `( :f :f -- :f )` | Floating-point division (`a / b`) |
| `fnegate` | `( :f -- :f )` | Floating-point negation (`-a`) |

### 4.5 Comparisons (`:i`, `:i32`, `:a`, and `:f`)
All comparisons consume two values and push a boolean flag of type **`:i`** (`1` for true, `0` for false).

| Instruction | Stack Effect | Semantics |
| :--- | :--- | :--- |
| `=` , `<>` | `( :i :i -- :i )` | Native word equal / not equal |
| `<` , `>` , `<=` , `>=` | `( :i :i -- :i )` | Signed native word comparisons |
| `u<` , `u>` , `u<=` , `u>=` | `( :i :i -- :i )` | Unsigned native word comparisons |
| `i32=` , `i32<>` | `( :i32 :i32 -- :i )` | 32-bit integer equal / not equal |
| `i32<` , `i32>` , `i32<=` , `i32>=` | `( :i32 :i32 -- :i )` | Signed 32-bit integer comparisons |
| `u32<` , `u32>` , `u32<=` , `u32>=` | `( :i32 :i32 -- :i )` | Unsigned 32-bit integer comparisons |
| `a=` , `a<>` , `a<` , `a>` , `a<=` , `a>=` | `( :a :a -- :i )` | Address equality and unsigned pointer comparisons |
| `f=` , `f<>` , `f<` , `f>` , `f<=` , `f>=` | `( :f :f -- :i )` | Floating-point comparisons |

### 4.6 Memory Load & Store (Standard Forth Operators)
Fixed-width memory operations (`u8@`, `i8@`, `i8!`, `u16@`, `i16@`, `i16!`) widen to `:i` on load and truncate the low bits of `:i` on store.

| Instruction | Stack Effect | Description |
| :--- | :--- | :--- |
| `i8@` | `( :a -- :i )` | Fetch signed 8-bit byte from address, sign-extended to `:i` |
| `u8@` | `( :a -- :i )` | Fetch unsigned 8-bit byte from address, zero-extended to `:i` |
| `i8!` | `( :i :a -- )` | Store low 8 bits of `:i` to address |
| `i16@` | `( :a -- :i )` | Fetch signed 16-bit integer from address, sign-extended to `:i` |
| `u16@` | `( :a -- :i )` | Fetch unsigned 16-bit integer from address, zero-extended to `:i` |
| `i16!` | `( :i :a -- )` | Store low 16 bits of `:i` to address |
| `i32@` | `( :a -- :i32 )` | Fetch 32-bit integer (`:i32`) from address |
| `i32!` | `( :i32 :a -- )` | Store 32-bit integer (`:i32`) to address |
| `@` | `( :a -- :i )` | Fetch native word (`:i`) from address |
| `!` | `( :i :a -- )` | Store native word (`:i`) to address |
| `a@` | `( :a -- :a )` | Fetch target-width pointer (`:a`) from address |
| `a!` | `( :a :a -- )` | Store target-width pointer (`:a`) to address |
| `f@` | `( :a -- :f )` | Fetch target-width float (`:f`) from address |
| `f!` | `( :f :a -- )` | Store target-width float (`:f`) to address |

### 4.7 Explicit Type Conversions

| Instruction | Stack Effect | Description |
| :--- | :--- | :--- |
| `sext` | `( :i -- :i )` | Sign-extend low 8 bits of `:i` to full word width `:i` |
| `i>a` | `( :i -- :a )` | Convert native word `:i` to address `:a` (sign-extended when `size_a > size_i`; literal `<u32> i>a` folds full `size_a` unsigned address) |
| `a>i` | `( :a -- :i )` | Convert address `:a` to native word `:i` (truncates low `size_i` bytes when `size_a > size_i`) |
| `i>f` | `( :i -- :f )` | Convert signed native word `:i` to float `:f` |
| `f>i` | `( :f -- :i )` | Truncate float `:f` to signed native word `:i` |
| `i>i32` | `( :i -- :i32 )` | Sign-extend (or truncate on 64-bit) `:i` to `:i32` |
| `i>u32` | `( :i -- :i32 )` | Zero-extend (or truncate on 64-bit) `:i` to `:i32` |
| `i32>i` | `( :i32 -- :i )` | Sign-extend (or truncate on 16-bit) `:i32` to `:i` |
| `i32>f` | `( :i32 -- :f )` | Convert signed 32-bit integer `:i32` to float `:f` |
| `f>i32` | `( :f -- :i32 )` | Truncate float `:f` toward zero to signed 32-bit integer `:i32` |

## 5. Control Flow & Static Stack Invariants

* **Conditional Branches (`<cond :i> if ... else ... then`):** Pops a `:i` flag. Both branches must leave the type stack with identical depth and types. If `else` is omitted, the true branch must leave the stack completely even (unchanged).
* **Pre-Tested Loops (`begin <cond :i> while ... repeat`):** `while` pops a `:i` flag. The combined condition and loop body must leave the type stack completely even at `repeat`.
* **Labels & Branches (`:: <name>`, `jmp <name>`, `<cond :i> jz <name>`):** Function-local labels and forward/backward branches. The type stack must be empty at `::`, at `jmp`, and after popping `:i` at `jz`; `::` cannot appear inside an open `if` or `begin` block.
* **Jump Tables (`<idx :i> jtab <l0> <l1> ... <ln> end`):** Pops `:i` index `idx` and jumps to function-local label `l[idx]`. The remaining type stack must be empty (matching `jmp` and `::`). Bounds checking is the caller's responsibility; out-of-range indices are unchecked. At least one label is required.
* **Calls & Early Return (`<word_name>`, `( <inputs> -> <outputs> )`, `return`):** Direct calls (`<word_name>`) validate the caller stack against callee inputs and push outputs. Indirect calls (`<args...> <fn :a> ( <inputs> -> <outputs> )`, where `<inputs>` and `<outputs>` are nameless type tokens) pop the `:a` target address and declared input types, call the address, and push the declared output types. `return` verifies the stack matches the word's declared output types after `->`.

## 6. Minimum Implementation Limits

A conforming IR4th implementation must support at least the following limits:

| Construct | Minimum Limit | Notes |
| :--- | :--- | :--- |
| Token length | 255 bytes | Identifiers, keywords, numeric literals, and `require` paths (`data` string literals excluded) |
| Locals per function | 128 | Includes parameters, `:bytes` parameter copies, and body `var` declarations |
| Return values | 4 | Per `fn`, `fwd`, `code`, or indirect call signature (`extern` supports at most 1) |
| Indirect call inputs | 255 | Subject to target virtual-stack / register limits |
| Virtual stack depth | 256 | Maximum expression/call stack depth in register-based backends |

Target `extern` calls are additionally bounded by each backend's register-passing convention (for example, up to 3 registers on 6502, 8 on RV32, and 8 integer + 8 float on ARM64).

Compiler-internal tables and indices (such as total functions, constants, labels, jump-table entries, and per-word IR instructions) are additionally bounded by the host platform's signed integer range (`int`, at least 32,767 entries on 16-bit hosts), while `data` offsets are bounded by `size_t` and available host memory.

For complete runnable programs, see [examples/](../examples/) and [tests/](../tests/).
