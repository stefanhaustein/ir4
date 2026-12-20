# Building a Compiler Frontend for IR4(th)

This guide walks through setting up a language frontend that targets IR4(th), adding a minimal runtime library, and building a fast edit-compile-test loop across retro and host targets.

## 1. Recommended Project Layout

Keep IR4(th) as a submodule or sibling checkout alongside your compiler so your repository stays self-contained and easy to build:

```text
my-lang/
  ir4/                 # IR4(th) git submodule or clone (built with `make`)
  src/                 # Your lexer, parser, type checker, and IR4(th) emitter
  rtl/                 # Your language's runtime library written in IR4(th)
    runtime.ir4
  examples/
    hello.ml
  compile.sh           # Thin wrapper: frontend -> ir4c
```

A few conventions that work well in practice:

- **Use `.i4g` for generated IR4(th) output** and `.ir4` for hand-written runtime code. `ir4c` treats both extensions identically, and `.i4g` lets you add `*.i4g` to .gitignore without hiding your hand-written `rtl/*.ir4` files.
- **Pass `-I rtl` to `ir4c`** so `require "runtime.ir4"` resolves your language runtime ahead of IR4(th)'s built-in `lib/` directory. `ir4c` locates IR4(th)'s own `lib/` automatically relative to the `ir4c` binary.
- **Wrap the two-stage pipeline in a small script** (see `pasta84/pasta84.sh` in [PASTA/80](pasta80/README.md) for a real example) that runs your frontend to emit `<prog>.i4g` and forwards target flags straight to `ir4/build/ir4c -I rtl`.

## 2. Build ir4c and Run Your First Pipeline

Build `ir4c` once (requires only a C89 compiler and `make`):

```sh
make -C ir4
```

Have your frontend emit a minimal program (`hello.i4g`) that uses IR4(th)'s built-in [stdio](../lib/stdio.md) library:

```forth
require "stdio.ir4"

data msg
  "Hello from my-lang!\n" 0 :i8
end

fn main ( -> :i )
  msg type0
  0
end
```

You can compile and run it immediately without installing any retro emulators:

```sh
# Built-in 24-bit W65C816 simulator (works on any host OS: 16-bit :i, 24-bit :a)
./ir4/build/ir4c -t sim65816 -o hello.bin hello.i4g

# Native ARM64 host executable (macOS or Linux: 64-bit :i and :a)
./ir4/build/ir4c -t macos -o hello hello.i4g && ./hello

# 32-bit Web VM (headless via Node.js, or standalone HTML page)
./ir4/build/ir4c -t bc32 --platform web -o hello.bc hello.i4g && node ir4/tools/web/ir4vm.js hello.bc
./ir4/build/ir4c -t web -o hello.html hello.i4g
```

## 3. Add a Minimal Language Runtime

Put language-specific helpers (string layout, bounds checks, I/O wrappers, formatting) in `rtl/runtime.ir4` and build them on top of IR4(th)'s companion library ([docs/lib/README.md](../lib/README.md)):

```forth
\ rtl/runtime.ir4
require "stdio.ir4"

fn rt_println_i ( v :i )
  v typei cr
end
```

Every generated `.i4g` file then starts with `require "runtime.ir4"`. Because `ir4c` performs reachability dead-code elimination from `main`, unused runtime routines and unused modules from `lib/` add zero bytes to the output binary.

Because `lib/` resolves along `lib/<platform>/` → `lib/<arch>/` → `lib/`, your runtime automatically inherits console I/O, files, CLI arguments, heap allocation, math, and optional retro graphics/sound across CP/M, C64, X16, X16GS, Agon, Amiga, Atari ST, Spectrum, Web, and native host targets.

## 4. Test Across Word Sizes Early

IR4(th) uses target-native widths for :i (signed integer), :a (address), and :f (float). Testing across at least two different width combinations early catches accidental word-size assumptions right away:

| Target flag | :i width | :a width | How to run |
| :--- | :---: | :---: | :--- |
| `-t sim65816` | 16-bit | 24-bit | Built into `ir4c` (runs automatically) |
| `-t bc32 --platform web` | 32-bit | 32-bit | `node ir4/tools/web/ir4vm.js` (or `-t web` in browser) |
| `-t macos` / `-t linux` | 64-bit | 64-bit | Native ARM64 executable |
| `-t cpm` / `-t sim65` | 16-bit | 16-bit | `tnylpo` (Z80) or `sim65` (6502) |
| `-t amiga` / `-t atari` | 32-bit | 32-bit | `fs-uae` / `hatari` (big-endian m68k) |

Testing `-t sim65816` early is especially valuable: because :i is 16-bit while :a is 24-bit, it immediately exposes any place where your frontend accidentally mixes integers and addresses instead of using `a+`, `a-`, `adiff`, or explicit `:i32` / `size_a`.

## 5. Next Steps and Reference Frontends

- [End-to-End Fibonacci Walkthrough](../examples/fib.md) — see clean IR4(th) lowered to Z80 and m68k assembly.
- [Lowering Guide](../lowering.md) — patterns for structs, arrays, locals, short-circuit booleans, and switches (`jtab`).
- [Language Specification](../spec.md) — complete syntax, type rules, and instruction reference.
- [Companion Library Reference](../lib/README.md) — portable `stdio`, `file`, `system`, `memory`, `string`, `heap`, `math`, `i32`, and retro hardware modules.
- Existing frontends for real-world reference:
  - [PASTA/80 (Pascal)](pasta80/README.md) — a direct stack-emitting frontend producing target-independent `.i4g` files.
  - [LCC (C89)](lcc/README.md) — an adapter backend integrated into an existing C compiler.
