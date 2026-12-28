# Self-Hosted PASTA/80 IDE

The on-device PASTA/80 IDE combines the `dolce` resident build/run orchestrator with the `pano` full-screen editor (`pasta84/ide/`) to provide a self-hosted Pascal and IR4th edit-compile-run loop directly on target hardware.

For target-specific toolchain builds, disk/SD staging, and memory maps, see [Agon](agon.md), [Amiga](amiga.md), [Atari TT / Falcon](atari.md), [MSX2 / MSX turboR](msx2.md), [X16GS](x16gs.md), and [ZX Spectrum Next](zxnext.md), or try it directly in the browser via the [Web IDE Demo](https://stefanhaustein.github.io/ir4/web/ide.html). For PASTA/84 Pascal RTL additions beyond upstream PASTA/80, see [PASTA/84 RTL Extensions](extensions.md).

## Editor & Build Loop

Launch `dolce <source.pas>` (or `<source.ir4>`) to open the file in `pano` (nano-style keybindings plus an `Esc` menu bar). Inside `pano`:

- **^B** — Save and compile (Pascal or IR4th, selected by file extension)
- **^R** — Save, compile, and run the resulting binary
- **^O** — WriteOut (save file)
- **^L** — Open file
- **^W / ^N** — Find / find next
- **^G** — Go to line
- **^K / ^U** — Cut / uncut line
- **^X** — Exit `pano` back to the OS/monitor

`dolce` passes `--errfile PANO.ERR` to both `pasta80` and `ir4c`. If compilation fails, the compiler writes the error location and message to `PANO.ERR`, and `dolce` re-opens `pano` with the cursor positioned at the error and the message in the status bar. When a file is loaded, the status bar also shows free heap memory.

Passing `--wait` (`dolce --wait <file>`) pauses after each build (successful or not) until a key is pressed so compiler output can be read before returning to `pano`.

## On-Device Self-Test

`dolce --selftest` compiles and runs the PASTA/80 test suites directly on the target and reports per-suite assertion counts and `PASTA/80` / `ir4c` / `Run` timings:

- All suites: `dolce --selftest`
- Single suite: `dolce --selftest <suite>` (`core`, `heap`, `files`, `more`, `params`, `sound`, or `overlays`)
- Pause before/after: `dolce --selftest --wait`
