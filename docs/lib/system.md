# system

[← Library Index](README.md) · Source: [lib/system.ir4](../../lib/system.ir4)

System, CLI arguments, environment, CWD, and clock API

## Functions

- **sysaddpoll** ( cb :a )

  Register cooperative poll callback *cb* (`( )`); no-op if already registered or table full

- **sysargc** ( -> :i )

  Return number of command-line arguments (including index 0); 0 if unavailable

- **sysargv** ( idx :i buf :a max :i -> :i )

  Copy argument idx (0 .. sysargc-1) into buf (at most max bytes); return length or < 0 if unavailable

- **sysbinext** ( buf :a max :i -> :i )

  Copy target executable filename extension into buf (up to max bytes); return length

- **sysenv** ( name :a nlen :i buf :a max :i -> :i )

  Look up environment variable name (nlen bytes); copy up to max bytes into buf; return length or < 0
  - *msx2:* Look up MSX-DOS 2 environment variable *name* (*nlen* bytes); copy up to *max* bytes into *buf*.

- **sysenv0** ( name0 :a buf :a max :i -> :i )

  Look up NUL-terminated environment variable name0; copy up to max bytes into buf; return length or < 0

- **sysexit** ( code :i )

  Terminate program immediately with exit status code (default: no-op)
  - *agon:* Run `cleanup` blocks, then terminate with exit status code
  - *c64:* Run `cleanup` blocks, store exit code at $02A8, and return cleanly to BASIC.
  - *spectrum:* Run `cleanup` blocks, then terminate with exit status code in BC.
  - *x16:* Run `cleanup` blocks, store exit code at $04FA, and return cleanly to BASIC.
  - *x16gs:* Run `cleanup` blocks, then terminate with exit status code
  - *zx81:* Run `cleanup` blocks, then terminate with exit status code in BC.

- **sysmillis** ( -> :i32 )

  Return monotonic millisecond counter as 32-bit signed integer (:i32)
  - *msx2:* Return monotonic milliseconds since startup (50 Hz PAL -> * 20; 60 Hz NTSC -> * 50 / 3)
  - *spectrum:* Return monotonic milliseconds since startup (50 Hz IM2 counter at $FF04 * 20)
  - *zx81:* Return monotonic milliseconds since startup (50 Hz FRAMES counter * 20)
  - *zxnext:* Return monotonic milliseconds since startup (50 Hz IM2 counter * 20)

- **syspoll** ( ) — Invoke all registered cooperative poll callbacks
- **sysrempoll** ( cb :a ) — Unregister cooperative poll callback *cb*
- **syssleep** ( ms :i )

  Sleep for approximately ms milliseconds and run cooperative poll hooks

## Platform Specifics

### 6502

Bare 6502 system hooks

### agon

Agon Light MOS system, CLI args, CWD, and millisecond clock

### amiga

AmigaOS system, CLI arguments, environment, CWD, clock, and exit cleanup

### arm64

macOS ARM64 JIT system, CLI args, environment, CWD, and clock

### atari

Atari ST system, CLI arguments, environment, clock, and exit

### bc32

Web runtime system functions

### c64

Commodore 64 KERNAL system clock and sleep

### cpm

CP/M BDOS CLI arguments, sleep, and exit

### msx2

MSX2 / MSX-DOS 2 system hooks, JIFFY clock, CLI args, env vars, and sysexit

### msx2_24

MSX2 24-bit system exit, heap ceiling, and _GENV overrides

### sim65

sim65 simulator system hooks

### spectrum

ZX Spectrum 48K system hooks, IM2 50 Hz clock, and sleep

### virt

RISC-V virt system hooks

### x16

Commander X16 KERNAL system clock and sleep

### x16gs

Commander X16GS KERNAL system clock and sleep

### z80

Bare Z80 system hooks

### z80_24

Bare 24-bit Z80 system hooks

### zx81

ZX81 system hooks (RAMTOP at $4004, 50 Hz FRAMES at $4034)

### zxnext

ZX Spectrum Next system hooks, IM2 50 Hz clock, CLI args, and sysexit

### zxnext_24

ZX Spectrum Next 24-bit fixed-address and exit vector overrides
