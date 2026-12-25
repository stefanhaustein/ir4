# Self-Hosted PASTA/80 on ZX Spectrum Next

This guide covers building and running the self-hosted `ir4c`, PASTA/80 Pascal compiler, and `dolce` / `pano` IDE on ZX Spectrum Next (`-t zxnext`, 24-bit banked Z80N at 28 MHz) on real hardware or in ZEsarUX.

## RAM Requirement (2 MB Next)

- The full on-device edit-compile-run toolchain (`dolce.nex` -> `pano.nex` -> `pasta80.nex` -> `ir4c.nex`) requires a 2 MB ZX Spectrum Next (1,792 KB usable RAM, requested via `hdr[8] = 1` in the `.nex` v1.2 header) so `dolce.nex` can snapshot its low-RAM pages into high physical RAM while `ir4c.nex` runs with compiler heap.
- Editing with `dolce.nex` + `pano.nex` and running compiled user `.nex` programs also work on 1 MB (768 KB) Next configurations.

## Basic Setup

Before setting up the on-device toolchain, follow [README.md](README.md) to build the host tools and verify cross-compilation for ZX Spectrum Next with hello.pas:

```sh
./pasta84/pasta84.sh -t zxnext -o hello.nex pasta84/examples/hello.pas
```

Run the resulting hello.nex in ZEsarUX (see [../../target/zxnext/README.md](../../target/zxnext/README.md)) or on Next hardware to confirm your setup works.

## Build the On-Next Toolchain

From the IR4th repository root:

```sh
# 1. On-Next IR4(th) compiler & chain-loader -> build/zxnext/ir4c.nex + build/zxnext/dolce.nex
make zxnext

# 2. On-Next PASTA/80 Pascal compiler, editor & selftest
./pasta84/pasta84.sh --release -t zxnext -o build/zxnext/pasta80.nex pasta84/pasta80.pas
./pasta84/pasta84.sh --release -t zxnext -o build/zxnext/pano.nex pasta84/ide/pano.pas
./pasta84/pasta84.sh --release -t zxnext -o build/zxnext/selftest.nex pasta84/selftest.pas
```

## Stage the SD or ESXDOS Directory

Copy the `.nex` binaries, runtime libraries, and test suites into your Next SD card or ZEsarUX ESXDOS directory (for example `build/zxnext-fs`):

```text
dolce.nex         <- build/zxnext/dolce.nex
pano.nex          <- build/zxnext/pano.nex
pasta80.nex       <- build/zxnext/pasta80.nex
selftest.nex      <- build/zxnext/selftest.nex
ir4c.nex          <- build/zxnext/ir4c.nex
pasta84/rtl/      <- pasta84/rtl/     (*.ir4 and *.pas)
pasta84/tests/    <- pasta84/tests/   (for dolce.nex --selftest)
lib/              <- lib/*.ir4, lib/z80_24/*.ir4, lib/zxnext/*.ir4
```

For quick testing, copy `pasta84/examples/fibo.pas` (or `boing.pas`) and `examples/hello.ir4`, `examples/spheres.ir4`, `examples/sphere.tga` into the root of the directory as well.

## Running the IDE and Self-Test

`dolce.nex` runs child `.nex` programs via in-RAM `sysexec` (`lib/zxnext/sysexec.ir4`), saving its 16 low-RAM pages into high physical RAM and restoring itself when the child exits.

Command-line arguments are passed to `.nex` binaries through the 230-byte `"IR4A"` mailbox at `$7E1A` (`"IR4A"`, `argc` byte, followed by NUL-terminated arguments). Inside a `.nex` file, Bank 5 starts at file offset 512 (`$4000`), so `$7E1A` sits at file offset `512 + $2000 + ($7E1A - $6000) = $431A`.

To launch `dolce.nex` with arguments (such as `dolce fibo.pas` or `dolce --selftest params`) in ZEsarUX without an interactive dot-command shell, pre-populate the `$7E1A` mailbox in a copy of `dolce.nex` (ensuring `hdr[8] = 1` for 2 MB RAM):

```sh
python3 -c '
raw = bytearray(open("build/zxnext-fs/dolce.nex", "rb").read())
raw[8] = 1
mb = 512 + 0x2000 + (0x7E1A - 0x6000)
argv = ["dolce", "--wait", "fibo.pas"]
payload = bytearray(b"IR4A") + bytes([len(argv)]) + b"".join(a.encode() + b"\x00" for a in argv)
raw[mb:mb+230] = payload.ljust(230, b"\x00")
open("build/dolce_fibo.nex", "wb").write(raw)
'
zesarux --noconfigfile --machine tbblue --allowturbotbbluerom \
  --tbblue-autoconfigure-sd-already-asked --enable-divmmc-paging \
  --enable-esxdos-handler --nex-no-automount-esxdos \
  --esxdos-root-dir build/zxnext-fs build/dolce_fibo.nex
```

See [ide.md](ide.md) for editor keybindings (`^B`, `^R`, `^O`, `^K`/`^U`, `^X`), `--errfile PANO.ERR`, `--wait`, and `--selftest`.

## Verified Results

Measured in ZEsarUX (`--machine tbblue --allowturbotbbluerom`, 28 MHz Z80N, 50 Hz IM 2 timer) with byte-identical verification against host `ir4c -t zxnext`:

- `dolce --selftest params` (cold `.i4o`): `6/6` passed (`PASTA/80 5.4s`, `ir4c 74.4s`, `Run 0.4s`, `Total 80.2s` reported, `82.65s` wall)
- `dolce --wait fibo.pas` (`^R`, warm `.i4o`): `9.41s` compile + run + return to `pano`
- `ir4c hello.ir4` (cold / warm `.i4o`): `40.06s` / `4.16s` (byte-identical)
- `ir4c spheres.ir4` (warm libs): `56.75s` (byte-identical)

## Performance Progression

| Milestone | `ir4c hello` cold | `ir4c hello` warm | `ir4c spheres` | `dolce ^R fibo` | `dolce --selftest params` | Notes |
| --- | ---: | ---: | ---: | ---: | ---: | --- |
| Initial self-host | 65.68s | 9.11s | — | 11.68s | — | Baseline `z80_24` + `ir4c.nex` (645 KB code) |
| Z80N `i32*`, strings, buffered file I/O | — | 5.70s | — | — | — | Pinned `MUL D,E` `i32*`, `CPIR` `strlen0`/`strcmp0`, 512 B buffered ESXDOS I/O |
| `vpage` fast path + BB elision | 46.39s | 4.65s | — | 9.87s | — | Pinned `__rt_mat_vp` + constant-address `CB_DREL_VPAGE`/`WIN16` (-52.5 KB, -5 banks) |
| `$` hex and `$"..."` byte literals | 39.90s | 4.62s | 59.72s | — | 84.51s | Compact hex syntax in `lib/*.ir4` (-81.8 KB source parsed on cold builds) |
| `cmp_imm`, `local_deref`, pinned `u32/mod` | 40.06s | 4.16s | 56.75s | 9.41s | 82.65s | `z80_24` `cmp_imm` + stateless `local_deref`, pinned 16-bit/8-bit fast `u32/mod` and shifts |
