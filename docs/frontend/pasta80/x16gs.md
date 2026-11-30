# Self-Hosted PASTA/80 on Commander X16GS

This guide covers building and running the self-hosted PASTA/80 compiler and test runner directly on the W65C816-equipped Commander X16GS or in x16emu (`-gs`).

"Preview" Video: https://www.youtube.com/watch?v=Yt0tk5EAf2k&list=PLQKhMXcXxjVY

## Basic Setup

Before setting up the on-device toolchain, follow [README.md](README.md) to build the host tools and verify cross-compilation for X16GS with hello.pas:

```sh
./pasta84/pasta84.sh -t x16gs pasta84/examples/hello.pas
```

Run the resulting hello.prg (alongside its HELLO.BIN SuperRAM payload) in x16emu with `-gs` to confirm your X16GS setup works.

## Build the On-X16GS Toolchain

From the IR4th repository root:

```sh
# 1. On-X16GS IR4(th) compiler -> build/x16gs/ir4c.prg + IR4C.BIN
make x16gs

# 2. Resident Bank $F0 launcher & selftest runner -> build/x16gs-fs/MCP.PRG + MCP.BIN
mkdir -p build/x16gs-fs
./pasta84/pasta84.sh --release -t x16gs -b 0xF01000 -o build/x16gs-fs/MCP.PRG pasta84/ide/mcp_x16gs.pas

# 3. On-X16GS Pascal compiler -> build/x16gs-fs/PASTA80.PRG + PASTA80.BIN
./pasta84/pasta84.sh --release -t x16gs -o build/x16gs-fs/PASTA80.PRG pasta84/pasta80.pas

# 4. On-X16GS IDE editor -> build/x16gs-fs/PANO.PRG + PANO.BIN
./pasta84/pasta84.sh --release -t x16gs -o build/x16gs-fs/PANO.PRG pasta84/ide/pano_x16gs.pas
```

## Stage the HostFS or SD Directory

Copy the compiler binaries, runtime libraries, and test suites into your X16GS filesystem directory (for example `build/x16gs-fs`):

```text
MCP.PRG, MCP.BIN          <- resident launcher at $F0:1000
PANO.PRG, PANO.BIN        <- IDE editor at $01:1000
PASTA80.PRG, PASTA80.BIN  <- on-device Pascal compiler at $01:1000
IR4C.PRG, IR4C.BIN        <- build/x16gs/ir4c.prg + IR4C.BIN
rtl/                      <- pasta84/rtl/
pasta84/rtl/              <- pasta84/rtl/
lib/                      <- lib/
pasta84/tests/            <- pasta84/tests/
```

## Running the IDE

`MCP fibo.pas` (with the arguments passed via the `"IR4A"` mailbox described below) loads the pano editor. Inside pano:

- **^B** — Save and compile (Pascal or IR4th, by file extension)
- **^R** — Save, compile, and run the resulting `.PRG`
- **^O** — WriteOut (save file)
- **^K / ^U** — Cut / uncut line
- **^X** — Exit pano back to BASIC

MCP passes `--errfile PANO.ERR` to both PASTA80 and IR4C. If compilation fails, the compiler writes the error location and message to PANO.ERR, and MCP re-opens pano with the cursor positioned at the error and the message in the status bar. When a file is loaded, the status bar also shows the free heap memory.

`MCP --wait fibo.pas` pauses after each build (successful or not) until a key is pressed, so the compiler output can be read before returning to pano.

## Running the Self-Test

MCP stays resident in Bank `$F0` (`$F0:1000+`, using `$00:0620..$00:06FF` in Golden RAM for its hardware return stack) while loading and running child `.PRG` binaries in Banks `$01+` (`$01:1000+`). Command-line arguments are passed via the `"IR4A"` mailbox at `$00:0500`:

- All suites: `MCP --selftest`
- Single suite: `MCP --selftest sound` (or `core`, `heap`, `files`, `more`, `params`, `overlays`)

To run `MCP --selftest` in `x16emu` from the command line, write `"IR4A"` + `argc` + NUL-terminated args to `$00:0500` via short BASIC `POKE` lines (keeping each BASIC line under ~80 characters):

```sh
python3 -c '
data = b"IR4A\x02MCP\x00--selftest\x00"
lines = [":".join(f"POKE{0x0500+i+j},{b}" for j, b in enumerate(data[i:i+5])) for i in range(0, len(data), 5)]
lines += ["LOAD\"MCP.PRG\"", "RUN", "POWEROFF"]
open("build/x16gs-fs/run_selftest.bas", "w").write("\n".join(lines) + "\n")
'
SDL_VIDEODRIVER=dummy ./x16-emulator/build/x16emu -gs -mhz 12 \
  -rom "$HOME/opt/x16emu_macos_m1-r49/rom.bin" \
  -fsroot build/x16gs-fs -bas build/x16gs-fs/run_selftest.bas \
  -echo raw -sound none | LC_ALL=C tr '\r' '\n' | LC_ALL=C tr -cd '\12\40-\176'
```

## Test Results

Via `MCP --selftest` in `x16emu -gs -mhz 12` (real time, no `-warp`):

```text
======================================
Results of PASTA/80 version 1.00 tests
======================================

                          X16GS ---> X16GS

   Tests     Cases    Passed    Failed  PASTA/80      ir4c       Run     Total
--------  --------  --------  --------  --------  --------  --------  --------
    core      1572      1572         0    179.9s    203.3s     12.6s    395.8s
    heap        26        26         0     13.5s     31.6s     19.4s     64.5s
   files       194       194         0     59.4s    100.0s     35.8s    195.2s
    more        49        49         0     15.1s     25.8s      2.2s     43.1s
  params         6         6         0      3.7s     22.8s      0.1s     26.6s
   sound         4         4         0      3.4s     24.7s      4.7s     32.8s
overlays        32        32         0     14.4s     27.3s      0.2s     41.9s
--------  --------  --------  --------  --------  --------  --------  --------
   Total      1883      1883         0    289.4s    435.5s     75.0s    799.9s

                             [  PASS  ]
```

## Performance Progression

| Date | PASTA/80 | ir4c | Run | Total | Notes |
| --- | ---: | ---: | ---: | ---: | --- |
| 2026-11-28 | 414.2s | 879.3s | 69.7s | 1363.2s |  |
| 2026-11-29 | 289.4s | 435.5s | 75.0s | 799.9s | A ton of improvements |
