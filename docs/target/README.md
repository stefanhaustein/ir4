# IR4(th) Targets and Runtime Conventions

Per-target documentation lives in the subdirectories here:

- Architectures: [6502](6502/README.md), [65816](65816/README.md), [ez80](ez80/README.md), [m68k](m68k/README.md), [z80](z80/README.md)
- Platforms: [agon](agon/README.md), [amiga](amiga/README.md), [c64](c64/README.md), [cpm](cpm/README.md), [msx2](msx2/README.md), [x16](x16/README.md), [x16gs](x16gs/README.md), [zx81](zx81/README.md), [zxnext](zxnext/README.md)

## IR4A Argument Mailbox

Targets whose host OS or BASIC loader does not pass a native `argv` vector use an in-memory `"IR4A"` argument mailbox populated by a launcher (such as `sysexec`, a BASIC harness, or an on-target shell) before starting the program and read by `sysargc` / `sysargv` (lib/system.ir4).

### Binary Layout

| Offset | Size | Field | Description |
| --- | --- | --- | --- |
| `0` | 4 B | `magic` | ASCII `"IR4A"` (`$49 $52 $34 $41`). Any other value means no arguments are present. |
| `4` | 1 B | `argc` | Unsigned argument count (`0..255`, including index `0`; `sysexec` and self-hosted `ir4c` cap at 32). |
| `5` | up to `size - 5` B | `strings` | `argc` consecutive NUL-terminated ASCII strings (`argv[0]`, `argv[1]`, ...). |

Conventions and bounds:

- Index `0` is the program name slot, matching POSIX `argv[0]`. Launchers that do not supply a program name store an empty string (`$00` at offset `5`) and place user arguments starting at index `1`.
- When `magic` does not match `"IR4A"`, `sysargc` returns `0` and `sysargv` returns `-1`.
- `sysargv` scans sequentially from offset `5` and refuses to read past `base + size`. Out-of-range indices (`idx < 0` or `idx >= argc`), `max < 0`, or truncated mailboxes return `-1`.
- Launchers should invalidate the mailbox after a child exits (or before running an interactive program without arguments) by clearing byte `0` to `$00` (e.g. `POKE $0500,0` on Commander X16 / X16GS).

### Per-Target Locations

| Target | Address Range | Total Size | String Payload | Reader / Writer |
| --- | --- | --- | --- | --- |
| `-t x16` | `$0500..$05FF` (Golden RAM) | 256 B | 251 B (`$0505..$05FF`) | lib/x16/system.ir4 |
| `-t x16gs` | `$00:0500..$00:05FF` (Bank 0 Golden RAM) | 256 B | 251 B (`$00:0505..$00:05FF`) | lib/x16gs/system.ir4, lib/x16gs/sysexec.ir4, src/ir4c.c (`IR4_HOST_X16GS`) |
| `-t zxnext` | `$7E1A..$7EFF` (Pinned Bank 0 / MMU3) | 230 B | 225 B (`$7E1F..$7EFF`) | lib/zxnext/system.ir4, lib/zxnext/sysexec.ir4 |

### Example Payload

Passing three user arguments `TIC`, `TAC`, `TOE` with an empty `argv[0]` (`argc = 4`):

```text
49 52 34 41  04  00  54 49 43 00  54 41 43 00  54 4F 45 00
I  R  4  A   4   ""  T  I  C  \0  T  A  C  \0  T  O  E  \0
```
