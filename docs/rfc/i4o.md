# RFC: Relocatable Object Format and Incremental Linking (`.i4o`)

Status: Draft

## Motivation

Currently `ir4c` is a whole-program compiler: every build re-parses, type-checks, lowers, and generates machine code for every transitive `require` (`system`, `stdio`, `string`, `math`, `file`, `libc`, etc.). On self-hosted targets this dominates compile time (for example `344.4s` in `ir4c` on X16GS and `267.0s` on Amiga across the PASTA/80 self-test suites) and forces `ir4c` to hold or spill whole-program IR tables in limited RAM.

Splitting compilation into relocatable `.i4o` object units with section-level linking eliminates both library re-parsing and library codegen while preserving IR4th's small binaries and zero-Makefile `require` workflow.

## Proposed Design

### Pointerless Unit Representation and `.i4o` Format

Each compilation unit (`Unit`) stores its state in flat, pointerless arrays so in-memory structures and on-disk `.i4o` files share the same layout (loading via `fread` with no field-by-field parser):

- **Flat pools instead of pointers:** Replace `char *` names (`FnSig`, `ConstSym`, `Buffer`, `LocalVar`) with offsets into `str_pool[]`, `in_types`/`out_types` arrays with `(type_off, in_cnt, out_cnt)` slices into `type_pool[]`, and `jtab.tbl` with `(jtab_off, count)` slices into `jtab_pool[]`.
- **Module-local isolation:** Each `Unit` starts its own `CODE`/`DATA`/`BSS` sections at local `sec_id = 0` and `offset = 0`, keeps its `str_pool` and `type_pool` local, and records `require`d unit dependencies rather than copying their code/data.
- **Header:** Magic (`"I4O"`), format version, target (`be->name`, word/addr widths), platform name, and `require`d unit list.
- **Interface Section (`.tpu`/`.ppu`-style):** Exported `FnSig`s, `ConstSym`s, `Buffer` (`var`) types, and `hot code` inline blocks. Loading only this section lets callers type-check and inline `hot code` words without separate `.h` headers or re-parsing library code.
- **Sections, Symbols, and Relocations:** One `CODE` section per `fn` and one `DATA`/`BSS` section per `data`/`var` block (with `HOT`, `ADDR_TAKEN`, `ENTRY` flags), exported strong symbols / imported external names, and `(sec_id, patch_offset, sym_id, addend, reloc_kind)` records (`ABS16`/`24`/`32`, `LO8`/`HI8`, `PCREL`, `ARM64`/`RV32` pairs, `CALL_MAYBE_BANKED`, `__heap_start`).

*(Since `.i4o` files are local cache/object artifacts produced and consumed on the same machine, in-memory pool structs can use native layout and endianness and be `fwrite`/`fread` directly.)*

### Compiler vs. Linker Responsibilities

- **Compile (`ir4c -c foo.ir4 -o foo.i4o`):**
  - Lexes, parses, type-checks, and inlines `hot code` words for a single translation unit, importing only interface sections from `require`d units.
  - Resolves intra-function branches (`BR_FWD`, `BR_BACK`, `JTAB`) and `const`s immediately, and resolves `default` overrides when building a `(target, platform)` stdlib so `.i4o` objects export only strong symbols.
  - Emits symbolic relocations for cross-symbol calls, `&fn` pointers, `var`/`data` accesses, `data_init_relocs`, and runtime helpers (`__rt_mul`, `__rt_sdivmod`, `__rt_math48`, etc.).
- **Link (`ir4c -t <plat> -o out main.i4o ...` or `main.ir4`):**
  - Resolves strong symbols across `.i4o` (and optional `.i4a` archive) inputs.
  - Runs section-level reachability GC (`--gc-sections`) starting from `main` (plus `init` and `__cleanup`), dropping unreferenced `fn`, `data`, and runtime-helper sections.
  - Packs surviving sections into resident bank 0 (`HOT`, `ADDR_TAKEN`, `main`, `init`, `DATA`, `BSS`) and overlay/High-RAM banks using exact emitted byte sizes rather than pre-codegen estimates, synthesizing per-bank call veneers where needed (`x16`, `cpm-ovl`, `zxnext`, `msx2`).
  - Applies relocations and invokes the existing platform writer (`x16gs.c`, `amiga.c`, `cpm.c`, `c64.c`, etc.).

### Zero-Makefile `require` Integration

To avoid requiring Makefiles on retro targets or changing `dolce` / `pasta84` invocations:

- When `ir4c` encounters `require "lib.ir4"`, it checks for a matching `lib.i4o` (for the active target/platform and newer than `lib.ir4` and its dependencies on hosts with timestamps).
- **Cache hit:** Loads only the interface section during compilation, then passes `lib.i4o` into the link step for `--gc-sections` and relocation.
- **Cache miss (optional on-demand mode):** Compiles `lib.ir4` -> `lib.i4o` following the `require` DAG and reuses it on subsequent builds.

## Design Trade-off: Pointerless Pools vs. Explicit Serialization

Two implementation strategies exist for turning `.i4o` units into memory structures:

### Option A: Pointerless Pools (`str_pool` / `type_pool` / `jtab_pool` offsets)

- **In-memory access:** Requires `pool + off` indirection at every `name`, `in_types`, and `jtab` access, refactoring existing `frontend.c` / `ir_emit.c` code (with `~1–3 KB` net binary-size difference if wrapped in small helpers).
- **Load speed & heap:** Zero-copy `fread` straight into live pools; eliminates temporary read buffers and per-symbol `malloc`s (~3–6 KB heap saved on 16/32-bit targets).
- **Symbol lookup (`SymHt`):** Registers exported names into `fn_ht`/`buf_ht`/`const_ht` once per symbol at `.i4o` load/link time; inner parsing/codegen/GC remain integer-only.
- **Migration style:** Incremental in-place refactor (by-value pools -> `Unit` -> `.i4o`).

### Option B: Existing Pointer Structs + Binary Serializer/Deserializer

- **In-memory access:** Zero changes to existing pointer access (`sig->name`, `sig->in_types[i]`); no indirection overhead in memory.
- **Load speed & heap:** Can still read an `.i4o` in 1 bulk `fread` into a buffer, then unpacks/allocates pointer structs in RAM — still orders of magnitude faster than text lexing/codegen.
- **Symbol lookup (`SymHt`):** Calls `intern_str()` once per exported symbol on load so `SymHt` pointer equality continues to work unchanged.
- **Migration style:** Additive `.i4o` reader/writer + `Unit` isolation, leaving existing frontend structs untouched.

Both approaches still need **module isolation** (0-based local section IDs/offsets and explicit import/export tables). Option B is less invasive if preserving direct pointer access is preferred; Option A is preferable if minimizing `malloc` fragmentation, RAM copies, and loader code on target is the priority.

## Packaging and Code Size Impact

### Single Binary (`ir4c`) vs. Separate `ir4ld`

Keeping the `.i4o` linker inside `ir4c` is preferable to shipping a separate `ir4ld` executable on retro targets:

- If split into two binaries, the compiler accounts for ~85–90% of `ir4c` and the linker for ~10–15% (~30–50 KB), with shared runtime/libc code duplicated in both executables.
- Keeping both in `ir4c` adds only ~15–25 KB of `.i4o`/GC/relocation logic to `ir4c` (and on overlay targets like `cpm-ovl`, sits in its own overlay bank), while allowing `ir4c -t <plat> -o out main.ir4` to compile `main` in memory, link `lib/*.i4o` directly, and avoid spawning a second process or writing a temporary `main.i4o`.

### Output Binary Size

- **Minimal impact (~0%–1%):** Per-function/data sections with `--gc-sections` preserve function-level dead-code elimination, and keeping `hot code` words in the `.i4o` interface preserves `hot code` inlining.
- **Minor boundary effects:** Because `require` forms an acyclic DAG, direct calls into `.i4o` libraries cannot form recursion cycles; only functions that perform `IR_ICALL` (or are `ADDR_TAKEN` and could be re-entered via callbacks) need conservative `is_recursive` stack locals. On `6502`/`ez80`, precompiled `.i4o`s also wouldn't participate in whole-program `auto` compact-mode heat selection.

## Incremental Migration Path

Rather than introducing a throwaway intermediate format or rewriting the compiler in one shot, `ir4c` can migrate incrementally while keeping `make test` green after every step:

1. **Pointerless / by-value pools in place (global):** Convert pointer-vectors (`ConstVec`, `BufVec`, `FnSigVec`, `FnIRVec`) to by-value vectors, `jtab.tbl` -> `jtab_pool`, `FnSig` type arrays -> `type_pool`, and symbol/local `name` pointers -> `str_pool` offsets one by one. This pays off even before `.i4o` (eliminating hundreds of small `malloc`s and heap fragmentation on 16/32-bit targets, with `~1–3 KB` net binary-size difference if wrapped in small access helpers) and gives the later `Unit` split trivial cleanup.
2. **Per-module `Unit` isolation (in-process):** Partition the pools, `data_buf`/`raw_code_buf` sections, and relocations out of globals into a `Unit` struct per `.ir4` file so `require` isolates each library's local IDs/offsets in memory while whole-program linking continues unchanged.
3. **`.i4o` persistence and `x16gs` bring-up:** Add `fwrite`/`fread` persistence on top of `Unit` and enable `-c` / `.i4o` linking first on `x16gs` (`65816` flat 24-bit `JSL` and data addressing, no bank veneers needed, largest self-hosted `ir4c` bottleneck at `344.4s`).
4. **Remaining targets:** Add per-backend relocation kinds and helper CRT sections incrementally for `amiga` (`m68k`), `agon` (`ez80`), `cpm`/`cpm-ovl` (`z80` with overlay veneers), `6502` (`lo`/`hi`/bank veneers), `arm64`, `rv32`, and `bc32`.
