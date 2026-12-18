# IR4th Agent Instructions

## Workflow & Collaboration
- Never create, edit, or delete files unless the user explicitly asks for changes. Prompts ending in `?` (including tentative proposals such as "let's ...?", "could we ...?", or "wdyt?") are questions — answer them first and wait for an explicit go-ahead before modifying files. When identifying a problem, answering questions, or discussing designs, feel free to suggest concrete solutions, trade-offs, alternatives, and counter-proposals — just hold off on editing files until asked.
- Avoid boilerplate sign-off prompts asking to make edits (e.g., "Want me to...", "Should I apply this?"); stating the proposed fix or options is enough.
- When the user writes in ALL CAPS, stop immediately and reflect carefully on what went wrong — do not scramble to undo changes, revert files, or rush into hasty fixes that risk making things worse. Acknowledge the mistake, assess the current state calmly, and wait for explicit direction before modifying anything.
- When asked a question, answer what was asked directly and promptly rather than detouring into unrequested edits or unrelated background work — never use speed as an excuse to skip verifying facts or cut corners during implementation.
- Never assign work, verification steps, or manual commands to the user when tools are available to perform or check them directly. Only ask the user to perform an action when it genuinely requires human input (such as missing permissions/credentials, physical hardware, or an interactive UI the agent cannot drive) or when the user explicitly asks for commands/instructions, and explain why it cannot be performed automatically. Do not end replies with "you can run..." or checklists for the user to execute.
- Keep project agent instructions in AGENTS.md rather than creating GEMINI.md files.

## Verification & Engineering Rigor
- Never guess, assume, or speculate about code behavior, tool availability, compiler/target behavior, or implementation details — verify directly in files or by running tools first. If something has not been checked or measured in the current session, state clearly that it has not been verified instead of filling in plausible details.
- Once a design or plan is agreed with the user, implement that exact plan — never silently deviate, cut corners, or substitute a different approach mid-implementation. If an unforeseen blocker, edge case, or missing detail comes up, stop, report it, and ask before changing the agreed design.
- Never introduce silent workarounds, duplicate helpers, or hacks to bypass a compiler, library, or tooling bug or quirk, and never leak target-specific special cases into generic/shared libraries or shared IDE/RTL code (keep platform quirks strictly inside target backends). Stop, explain the root cause, and discuss fixing it properly vs. alternatives before proceeding.
- Before reporting an implementation task as complete, re-read every requirement in the user's prompt and verify each item is 100% satisfied — never ship partial ("mostly fixed") work as done.

## Cross-Platform Completeness
- Implement new functionality (runtime/library APIs, compiler features, caching, and tooling) across all applicable target platforms (arm64, amiga, agon, x16, x16gs, c64, cpm, web, etc.) rather than leaving `#else` stubs or host-only implementations.
- Only omit a capability on a target when the underlying hardware or OS genuinely lacks it (for example, file timestamps on CP/M 2.2 or C64 1541), and document that limitation explicitly.

## 8-Bit / 16-Bit Target Discipline
- We are building software for 8-bit and 16-bit systems: keep code small and cheap in cycles.
- Do not cite refactoring effort or transition churn as a counter-argument against design changes: on 8-bit and 16-bit targets, keeping the system state and code concise and clear outweighs one-time refactoring costs.
- Avoid multiplication-heavy or fancy hashing — use simple shift/xor hashing.
- Prefer pointer increment traversal over indexed array traversal where pointer increment suffices.

## Emulators, Staging & End-to-End Verification
- Standard target emulators (fab-agon-emulator, fs-uae, tnylpo, x16emu + rom.bin, x64sc, zesarux, qemu-system-riscv32, sim65, node/jsc) are expected to be available in the development environment unless noted otherwise.
- If a sandboxed test or selftest.py run reports an emulator as "not found" or hangs/times out (for example due to sandbox restrictions on install locations like `~/opt/`, `/opt/homebrew/bin/`, `/opt/local/bin/`, or `/Applications/`, or GUI/window-server access), re-run that command outside the sandbox (`BypassSandbox: true`) rather than assuming the emulator is missing.
- Always run interactive emulator sessions at real target system speed — never enable warp, turbo, or speedup flags (such as `--warp_mode=1` or `-warp`), as interactive sessions are used to judge real-hardware performance. In particular, pass `-mhz 12` when running `x16emu -gs` to match the real Commander X16GS clock speed.
- When launching fs-uae for interactive use, pass `--joystick_port_1=none` so fs-uae does not auto-map host cursor keys to Amiga Joystick Port 1, pass `--floppy_drive_volume=0 --floppy_drive_volume_empty=0` to silence floppy drive noise without muting Amiga audio (do not pass `--volume=0`), and run outside the sandbox (`BypassSandbox: true`) so GUI/window-server connections succeed.
- When staging an on-target IDE or runtime directory (e.g. Agon SD card or Amiga HD), rebuild all involved components (mcp, dolce, pano, pasta80, ir4c, plus lib/ and rtl/) from current sources instead of reusing stale prebuilt binaries.
- Verify staged setups end-to-end before handing an interactive session over to the user: beyond boot/compile/exit and emulator log checks, verify that interactive UI rendering (such as cursors and incremental redraws) and keyboard/mouse input paths actually work in the target console or graphics mode.

## Markdown & Formatting Style
- Keep Markdown prose clean and readable; avoid wrapping every name, link label, file extension, or short flag in backticks when plain text is clearer. Reserve backticks for actual code expressions, multi-word commands, or identifiers where plain text would be ambiguous.
- Never insert `---` horizontal rules in Markdown files or responses (renderers already draw section dividers under headings).
- Avoid intrusive or noisy formatting (excessive bolding, decorative dividers, or visual clutter).
