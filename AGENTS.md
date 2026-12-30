# IR4th Agent Instructions

## Repo Facts
- `src/` is strict C89 (`-std=c89`, declarations at block top) and must stay self-hostable through LCC on Z80/65816/m68k (`make selfhost`: `x16gs`, `zxnext`, `amiga`, `atari`, `web`; plus `make agon`): no 64-bit assumptions, and keep structs memory-frugal and disk-safe.
- `make` builds `build/ir4c` and runs `tools/sync_asm.py --since` on modified `lib/**/*.ir4` and `pasta84/rtl/*.ir4`.
- `make test` runs host tests, `test-codebuf`, `test-reg-lower`, `test-path`, `test-i4o`, `test-err`, `test-65816` (`x16emu -gs` if installed), `test-m68k` (`qemu-system-m68k`), Amiga hunk / Atari TOS checks (`test-amiga`, `test-atari`), `test-examples`, and `selfhost` compile checks. It does not execute `test-z80` (`tnylpo`), `test-ez80` (`fab-agon-emulator`), `test-6502` (`sim65`), `test-rv32` (`qemu-system-riscv32`), `test-web` (`node`/`jsc`), `test-x16gs` (`x16emu` self-host), `test-amiga-emu`, or ZEsarUX/Hatari/VICE runs — run target emulators for target runtime changes.
- Raw `code` blocks use `end \\ xxxx` checksums managed by `tools/sync_asm.py`. Edit the `\\` assembly lines and re-sync instead of hand-patching hex bytes, branch offsets, or tags, and run `python3 tools/sync_asm.py --check` before reporting done.
- Generated files (do not edit directly): `src/backend/{ez80_rt,6502_wozfp,rv32_fp,m68k_fp}.h` and `src/plat_web_vm.h` (`make rt-*`), plus `docs/lib/*.md` (`python3 tools/gen_lib_docs.py`).
- Per-target emulator command lines live in `docs/target/<target>/README.md`.
- IR4th comparisons produce `1` (true) and `0` (false) per `docs/spec.md` (not Forth `-1`).
- `.i4o` caches store compiled code and interfaces (not IR opcodes) and auto-invalidate via `compute_build_tag()` in `src/frontend/i4o.c` (no manual format version bump).
- `pasta84/rtl/` extensions must stay faithful to Turbo Pascal / Free Pascal / Delphi APIs (names, signatures, and semantics) and be documented with origin tags in `docs/frontend/pasta80/extensions.md`; only invent IR4th-specific APIs when no standard equivalent exists.

## Workflow & Collaboration
- An imperative task (`fix`, `implement`, `add`) is approval to edit the files it needs, and build outputs under `build/` (plus `.i4o` caches and `make`'s `sync_asm.py` pass) are always fine. Prompts ending in `?` (including "let's ...?", "could we ...?", "wdyt?") are questions to answer first without editing files or detouring into unrequested work.
- Suggest concrete fixes, trade-offs, and alternatives freely, and skip boilerplate sign-offs ("Want me to...", "Should I...").
- Once the user rejects an approach or picks a direction, drop the rejected idea and do not keep re-pitching it.
- Do not commit or push unless asked.
- When the user writes in ALL CAPS (a frustration signal) or after a mistake, stop without reverting or rushing edits; report what went wrong and the actual `git status` (never say "no files modified" if earlier turns left dirty files), and present a concrete, ready-to-approve fix plan (or short numbered options with a recommendation) instead of asking the user to spell out next steps.
- Run commands and verification yourself instead of delegating them to the user (no "you can run..." checklists), unless human input, hardware, or missing permissions are genuinely required.
- After finishing a large task or when the user switches to an unrelated task in a long thread, proactively suggest `/compact` (for related follow-ups) or a fresh chat with a 2–3 line handoff summary so stale context does not degrade accuracy.

## Verification & Engineering Rigor
- Open actual image files with `read_file` for visual questions or screen captures (never infer visuals from source).
- Never state repo facts, IR4th semantics, file-format internals, or API/method names in an answer, plan, or script from memory or generic priors (e.g. Forth conventions) — read `docs/spec.md` or the source file first instead of guessing and retrying.
- Check docs, `git log`, and all peer implementations instead of defending current code as spec; never extrapolate an exclusive rule like "only for X" from a terse comment or one target, and watch for truncated grep output.
- Check `--help` instead of guessing CLI flags, and state clearly if something was not verified.
- Implement the exact agreed design — if a blocker or missing detail arises, stop and propose concrete options with a recommendation instead of silently substituting another approach, adding workarounds, or leaking target-specific hacks into shared libraries (`lib/`, RTL, IDE).
- Stop and re-check with the user before escalating scope or complexity: if an implementation blows past the pitched size/boundaries (e.g. a "~20-line" change growing into hundreds of lines or new heuristics in shared compiler/RTL code) or takes repeated workaround rounds for one target, pause and report the actual cost so the user can reconsider or drop it instead of silently piling on more complexity.
- Never add a new target/platform, embedded CPU simulator, or major subsystem to `src/`, and never change `docs/spec.md`, backend calling conventions/ABIs, or `.i4o` formats without explicit prior discussion — even if a task hits an existing backend limit, stop and present options first. `ir4c` is a compiler, not an emulator; target execution belongs in external emulators (or, only if approved, a standalone tool under `tools/`), and a backend must never be validated solely against a self-written emulator.
- Never leave throwaway debug or profiling code in `src/` (no `getenv` debug backdoors, hardcoded test paths/args, or temporary trace tables), and never break module layering (e.g. `src/platform/` including `frontend/internal.h`). Keep temporary instrumentation in scratch files or remove it before finishing.
- Flag obvious leftover debug hacks, hardcoded scratch paths, or out-of-place subsystems when you encounter them instead of silently maintaining and normalizing them.
- Never propose app or library workarounds to mask an emulator, OS, or tooling bug; isolate and fix the actual root cause.
- Respect abstraction boundaries and fix from the bottom up: never push higher-level behavior into a lower-level primitive (e.g. cooked translation or control handling in a raw hook), and do not patch only a caller symptom while leaving a contract violation or missing primitive underneath. When the real fix requires changing `docs/spec.md`, opcodes, ABIs, or `.i4o`, recommend the bottom-up fix first and ask for approval rather than pitching an upper-layer workaround to avoid asking.
- Before copying a target module as a template or fixing a contract mismatch on one target, audit all sibling targets for the same flaw, fix lower layers before callers, and tighten contract comments/docs whenever ambiguity contributed to the mistake.
- Measure before optimizing: verify what actually dominates runtime in the target environment before proposing an optimization, and use measurement precision tighter than the claimed delta (not a single coarse-polling sample).
- Report optimization and simplification results honestly without spin: check and report before/after timing, binary size/bank count, generated hot-path IR/code, and net diff size (`git diff --stat`). Never label a regression "flat", omit size/complexity growth, or rationalize bad numbers with post-hoc excuses that contradict an earlier diagnosis — investigate the cause or propose reverting before reporting done.
- Grep repo-wide (`src/`, `lib/`, `tests/`, `examples/`) before removing or renaming shared fields or symbols.
- Before reporting a task done, review your `git diff` for leftover debug code, hardcoded paths, or layering violations, and verify every requirement in the prompt is 100% met (no "mostly fixed" handoffs or uninspected screenshots). Before multi-file edits under `src/` that add new files or cross module boundaries, state the file/layer scope first.

## Cross-Platform & 8/16-Bit Discipline
- Implement new features across all applicable targets (see `src/ir4c.c` / `ir4c --help`) rather than `#else` stubs; omit a capability only when the hardware/OS genuinely lacks it (e.g. file timestamps on CP/M 2.2 or C64 1541) and document it.
- Keep code small and cheap in cycles without compromising clarity, type safety, or disk-safe/serializable structs (never store raw pointers in `.i4o`-serialized structs or add ugly casts/micro-optimizations for small wins).
- Use simple shift/xor hashing (no multiplication-heavy hashing). Write pointer increments in new or hot-path code, but don't do sweeping conversions unless asked and keep the index when the body needs it.
- When the user is considering a design change, do not cite refactoring effort or churn against improvements: concise, clear target code and state outweigh one-time transition costs.

## Emulators, Staging & Verification
- Always resolve and launch emulators through `tools/emulators.py` / `tools/run_emu.py` (check setup with `python3 tools/run_emu.py --doctor`) — never hunt for binaries in `/Applications` or hand-assemble emulator flags.
- Two emulators require custom builds discovered automatically via env vars, sibling checkouts (`../`), or `~/src`: patched ZEsarUX (`stefanhaustein/zesarux` `local-dev` for NextREG `$B0`/`$B1` extended keys and ESXDOS fixes — never use stock `/Applications/zesarux.app` for `zxnext`) and `x16emu` built from `X16Community/x16-emulator` `master` (for `-gs` W65C816) + r49 `rom.bin`.
- If a sandboxed emulator run reports "not found" or hangs (e.g. `~/src/`, `~/opt/`, `/opt/homebrew/bin/`, `/opt/local/bin/`, `/Applications/`, or GUI access), retry with `BypassSandbox: true`.
- Keep `BypassSandbox: true` commands prefix-matchable to avoid permission fatigue: never run inline `python3 -c` snippets or chained shell commands (`;`, `&&`, `|`, `>`) outside the sandbox. Do compilation and prep inside the sandbox, then invoke a stable runner (`python3 tools/run_emu.py ...`, `make test-...`, `python3 pasta84/selftest.py ...`, or one reusable `scratch/probe.py` updated via `write_file`) or the emulator binary directly, batching related diagnostic probes into a single run.
- Run interactive emulator sessions at real hardware speed (never `--warp_mode=1` or `-warp`; pass `-mhz 12` for `x16emu -gs`).
- For timed batch captures, give generous timeout headroom (>=50% over expected runtime, accounting for cold `.i4o` rebuilds after updating `ir4c`).
- For interactive `fs-uae`, pass `--joystick_port_1=none --floppy_drive_volume=0 --floppy_drive_volume_empty=0` (never `--volume=0`) and run with `BypassSandbox: true`.
- When staging an on-target IDE/runtime (e.g. Agon SD or Amiga HD), rebuild all components (mcp, dolce, pano, pasta80, ir4c, lib/, rtl/) from source and verify interactive rendering (cursors, incremental redraws) and input end-to-end before handover.
- Release packaging uses `tools/stage_pkg.py` and `tools/publish_pkgs.py` (`make pkgs` for local dry-run verification of all 6 zips, `make publish-preview` for the rolling `preview` GitHub prerelease; see `tools/README.md` for the full checklist).

## Formatting
- Keep Markdown clean: reserve backticks for code expressions, directives, commands, literals, or ambiguous identifiers; never insert `---` horizontal rules; avoid excessive bolding or visual clutter.
- In docs (`docs/`), follow the low-backtick style of `docs/lib/`: omit backticks in headings, origin tags, and plain file/identifier names in prose, and sort module and API lists alphabetically where natural.
- Keep project agent instructions in `AGENTS.md`, not `GEMINI.md`.
