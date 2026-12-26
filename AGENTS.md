# IR4th Agent Instructions

## Workflow & Collaboration
- Do not create, edit, or delete files without explicit approval; prompts ending in `?` (including "let's ...?", "could we ...?", "wdyt?") are questions to answer first without detouring into unrequested work. Suggest concrete fixes, trade-offs, and alternatives freely, and skip boilerplate sign-offs ("Want me to...", "Should I..."). Once the user rejects an approach or picks a direction, drop the rejected idea and do not keep re-pitching it.
- On ALL CAPS or after a mistake, stop without reverting or rushing edits; report what went wrong and the actual `git status` (never say "no files modified" if earlier turns left dirty files), and present a concrete, ready-to-approve fix plan (or short numbered options with a recommendation) instead of asking the user to spell out next steps.
- Run commands and verification yourself instead of delegating them to the user (no "you can run..." checklists), unless human input, hardware, or missing permissions are genuinely required.
- Keep project agent instructions in AGENTS.md, not GEMINI.md.

## Verification & Engineering Rigor
- Verify facts directly before answering: open actual image files with `read_file` for visual questions or captures (never infer visuals from source), check docs/`git log` and all peer implementations instead of defending current code as spec (never extrapolate an exclusive rule like "only for X" from a terse comment or one target, and watch for truncated grep output), check `--help` instead of guessing CLI flags, and state clearly if something was not verified.
- Implement the exact agreed design — if a blocker or missing detail arises, stop and propose concrete options with a recommendation instead of silently substituting another approach, adding workarounds, or leaking target-specific hacks into shared libraries (lib/, RTL, IDE). Never propose app or library workarounds to mask an emulator, OS, or tooling bug; isolate and fix the actual root cause.
- Respect abstraction boundaries and fix from the bottom up: never push higher-level behavior into a lower-level primitive (e.g. cooked translation or control handling in a raw hook), and do not patch only a caller symptom while leaving a contract violation underneath. Before copying a target module as a template or fixing a contract mismatch on one target, audit all sibling targets for the same flaw, fix lower layers before callers, and tighten contract comments/docs whenever ambiguity contributed to the mistake.
- Measure before optimizing, and report results honestly without spin: verify what actually dominates runtime in the target environment before proposing an optimization, and use measurement precision tighter than the claimed delta (not a single coarse-polling sample). For optimization or simplification work, check and report before/after timing, binary size/bank count, generated hot-path IR/code, and net diff size (`git diff --stat`) — never label a regression "flat", omit size/complexity growth, or rationalize bad numbers with post-hoc excuses that contradict an earlier diagnosis; investigate the cause or propose reverting before reporting done.
- Before reporting a task done, verify every requirement in the prompt is 100% met (no "mostly fixed" handoffs or uninspected screenshots), and grep repo-wide (`src/`, `lib/`, `tests/`, `examples/`) before removing or renaming shared fields or symbols.

## Cross-Platform & 8/16-Bit Discipline
- Implement new features across all applicable targets (arm64, amiga, atari, agon, x16, x16gs, c64, cpm, spectrum, zxnext, web, etc.) rather than `#else` stubs; omit a capability only when the hardware/OS genuinely lacks it (e.g. file timestamps on CP/M 2.2 or C64 1541) and document it.
- Keep code small and cheap in cycles without compromising clarity, type safety, or disk-safe/serializable structs (never store raw pointers in `.i4o`-serialized structs or add ugly casts/micro-optimizations for small wins): use simple shift/xor hashing (no multiplication-heavy hashing) and prefer clean pointer increments over indexed traversal.
- Do not cite refactoring effort or churn against design improvements: concise, clear target code and state outweigh one-time transition costs.

## Emulators, Staging & Verification
- Standard emulators (fab-agon-emulator, fs-uae, hatari, tnylpo, x16emu + rom.bin, x64sc, zesarux, qemu-system-riscv32, sim65, node/jsc) are installed; if a sandboxed run reports "not found" or hangs (e.g. `~/opt/`, `/opt/homebrew/bin/`, `/opt/local/bin/`, `/Applications/`, or GUI access), retry with `BypassSandbox: true`.
- Run interactive emulator sessions at real hardware speed (never `--warp_mode=1` or `-warp`; pass `-mhz 12` for `x16emu -gs`). For timed batch captures, give generous timeout headroom (>=50% over expected runtime, accounting for cold `.i4o` rebuilds after updating `ir4c`).
- For interactive fs-uae, pass `--joystick_port_1=none --floppy_drive_volume=0 --floppy_drive_volume_empty=0` (never `--volume=0`) and run with `BypassSandbox: true`.
- When staging an on-target IDE/runtime (e.g. Agon SD or Amiga HD), rebuild all components (mcp, dolce, pano, pasta80, ir4c, lib/, rtl/) from source and verify interactive rendering (cursors, incremental redraws) and input end-to-end before handover.

## Formatting
- Keep Markdown clean: reserve backticks for code expressions, directives, commands, literals, or ambiguous identifiers; never insert `---` horizontal rules; avoid excessive bolding or visual clutter.
- In docs (docs/), follow the low-backtick style of docs/lib/: omit backticks in headings, origin tags, and plain file/identifier names in prose, and sort module and API lists alphabetically where natural.
