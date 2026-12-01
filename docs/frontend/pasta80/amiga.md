# Self-Hosted PASTA/80 on Amiga

This guide covers building and running the self-hosted `ir4c` and PASTA/80 Pascal compilers on AmigaOS (or in `fs-uae`).

## CPU Requirement (A1200 / 68EC020)

- **PASTA/80 and Pascal programs require an A1200 (68EC020 or higher):** PASTA/80 packs Pascal `record` fields without padding between byte-sized fields (`Boolean`, `Char`, `Byte`, enums) and multi-byte fields (`Integer`, `Pointer`, `Real`). On a 68000 (A500), unaligned 16-bit/32-bit accesses trigger a hardware Address Error (Guru Meditation). The 68EC020 in the Amiga 1200 supports unaligned accesses natively.
- C/IR4 programs compiled with `ir4c -t amiga` (including `build/amiga/ir4c` itself) follow C alignment and run on both A500 (68000) and A1200.

## Build the On-Amiga Toolchain

From the IR4th repository root:

```sh
# 1. On-Amiga IR4(th) compiler -> build/amiga/ir4c
make amiga

# 2. On-Amiga PASTA/80 Pascal compiler -> build/amiga/pasta80
# (HOME=/tmp prevents ~/.pasta80.cfg from overriding HomeDir away from pasta84/rtl)
HOME=/tmp ./pasta84/pasta80 pasta84/pasta80.pas
./build/ir4c -t amiga -I pasta84/rtl -o build/amiga/pasta80 pasta84/pasta80.ir4

# 3. On-Amiga IDE launcher & editor -> build/amiga/mcp + build/amiga/pano
HOME=/tmp ./pasta84/pasta80 pasta84/ide/mcp_amiga.pas
./build/ir4c -t amiga -I pasta84/rtl -o build/amiga/mcp pasta84/ide/mcp_amiga.ir4
HOME=/tmp ./pasta84/pasta80 pasta84/ide/pano_amiga.pas
./build/ir4c -t amiga -I pasta84/rtl -o build/amiga/pano pasta84/ide/pano_amiga.ir4
```

You can also run the automated self-host verification target (`fs-uae` with `--amiga_model=A1200`):

```sh
make test-amiga-selfhost
```

## AmigaOS Runtime & Path Notes

- **CLI stack size:** AmigaOS defaults to a 4 KB shell stack, which is too small for `ir4c` and `pasta80`. Set `Stack 32768` (or `Stack 65536`) before invoking them (for example in `S:Startup-Sequence`).
- **Volume and device paths:** Use Amiga `:` prefixes such as `DH0:` or `RAM:` (e.g. `C:pasta80 DH0:fibo.pas` and `C:ir4c -t amiga -I DH0:lib -I DH0:rtl -o DH0:fibo DH0:fibo.ir4`).
- **Parent directory and `T:`:** On AmigaOS, a leading `/` refers to the parent directory rather than the filesystem root, and AROS in `fs-uae` does not assign `T:` by default (use `RAM:` for temporary files).
