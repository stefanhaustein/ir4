# system

[← Library Index](README.md) · Source: [lib/system.ir4](../../lib/system.ir4)

System, CLI arguments, environment, CWD, and clock API

## Functions

- **sysargc** ( -> :i )

  Return number of command-line arguments (including index 0); 0 if unavailable

- **sysargv** ( idx :i buf :a max :i -> :i )

  Copy argument idx (0 .. sysargc-1) into buf (at most max bytes); return length or < 0 if unavailable

- **sysbinext** ( buf :a max :i -> :i )

  Copy target executable filename extension into buf (up to max bytes); return length

- **syscwd** ( buf :a max :i -> :i )

  Copy current working directory path into buf (at most max bytes); return length or < 0

- **sysenv** ( name :a nlen :i buf :a max :i -> :i )

  Look up environment variable name (nlen bytes); copy up to max bytes into buf; return length or < 0

- **sysenv0** ( name0 :a buf :a max :i -> :i )

  Look up NUL-terminated environment variable name0; copy up to max bytes into buf; return length or < 0

- **sysexit** ( code :i )

  Terminate program immediately with exit status code (default: no-op)
  - *agon:* Run `cleanup` blocks, then terminate with exit status code
  - *x16gs:* Run `cleanup` blocks, then terminate with exit status code

- **sysmillis** ( -> :i32 )

  Return monotonic millisecond counter as 32-bit signed integer (:i32)
  - *spectrum:* Return monotonic milliseconds since startup (50 Hz IM2 counter at $FF04 * 20)
  - *zxnext:* Return monotonic milliseconds since startup (50 Hz IM2 counter at $BF04 * 20)

- **syssleep** ( ms :i ) — Sleep for approximately ms milliseconds
  - *spectrum:* Sleep for approximately *ms* milliseconds using HALT (20 ms per frame)
  - *zxnext:* Sleep for approximately *ms* milliseconds using HALT (20 ms per frame)

## Platform Specifics

### 6502

Bare 6502 system hooks

### agon

Agon Light MOS system, CLI args, CWD, and millisecond clock

### amiga

AmigaOS system, CLI arguments, environment, CWD, clock, and exit cleanup

### arm64

macOS ARM64 JIT system, CLI args, environment, CWD, and clock

### bc

Bytecode VM system hooks

### c64

Commodore 64 KERNAL system clock and sleep

### cpm

CP/M BDOS CLI arguments and current drive letter

### sim65

sim65 simulator system hooks

### sim65816

sim65816 simulator system hooks

### spectrum

ZX Spectrum 48K system hooks, IM2 50 Hz clock, and sleep

### virt

RISC-V virt system hooks

### web

Web runtime system functions

### x16

Commander X16 KERNAL system clock, sleep, and CMDR-DOS CWD

### x16gs

Commander X16GS KERNAL system clock and sleep

### z80

Bare Z80 system hooks

### zx81

ZX81 system hooks (RAMTOP at $4004)

### zxnext

ZX Spectrum Next system hooks, IM2 50 Hz clock, and sleep
