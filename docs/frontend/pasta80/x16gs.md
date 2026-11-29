# Self-Hosted PASTA/80 on Commander X16GS

This guide covers building and running the self-hosted PASTA/80 compiler and test runner directly on the W65C816-equipped Commander X16GS or in x16emu (`-gs`).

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
```

## Stage the HostFS or SD Directory

Copy the compiler binaries, runtime libraries, and test suites into your X16GS filesystem directory (for example `build/x16gs-fs`):

```text
MCP.PRG, MCP.BIN          <- resident launcher at $F0:1000
PASTA80.PRG, PASTA80.BIN  <- on-device Pascal compiler at $01:1000
IR4C.PRG, IR4C.BIN        <- build/x16gs/ir4c.prg + IR4C.BIN
rtl/                      <- pasta84/rtl/
pasta84/rtl/              <- pasta84/rtl/
lib/                      <- lib/
pasta84/tests/            <- pasta84/tests/
```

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
SDL_VIDEODRIVER=dummy ./x16-emulator/build/x16emu -gs -mhz 40 \
  -rom "$HOME/opt/x16emu_macos_m1-r49/rom.bin" \
  -fsroot build/x16gs-fs -bas build/x16gs-fs/run_selftest.bas \
  -warp -echo raw -sound none | LC_ALL=C tr '\r' '\n' | LC_ALL=C tr -cd '\12\40-\176'
```

## Test Results

Via `MCP --selftest` in `x16emu -gs -mhz 40`:

```text
======================================
Results of PASTA/80 version 1.00 tests
======================================

                          X16GS ---> X16GS

   Tests    Passed    Failed     Total  PASTA/80      ir4c       Run
--------  --------  --------  --------  --------  --------  --------
    core      1572         0      1572     63.6s    141.0s      3.7s
    heap        26         0        26      8.5s     38.1s      4.3s
   files       194         0       194     24.1s     65.1s     10.7s
    more        49         0        49      8.9s     38.2s      0.7s
  params         6         0         6      5.2s     33.7s      0.0s
   sound         4         0         4      5.1s     34.0s      4.6s
overlays        32         0        32      8.7s     39.0s      0.1s
--------  --------  --------  --------  --------  --------  --------
   Total      1883         0      1883    124.1s    389.1s     24.1s

                             [  PASS  ]
```
