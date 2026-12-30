# IR4(th) Companion Library

> Generated from `lib/*.ir4` by `tools/gen_lib_docs.py`.

## Naming Convention

- **Public words & scalar constants:** Lowercase without underscores (`typeiw`, `sprmaxw`, `fsopen`).
- **Enum / option constants:** `<group>_<value>` in lowercase (`fsmode_read`, `fsmode_write`).
- **Internal library symbols:** Prefixed with `__` (`__gfx_w`, `__c64_modes`, `__heap_ptr`).
- **Frontend symbols:** Language frontends targeting IR4(th) are expected to mangle or prefix user-defined names to avoid colliding with built-in keywords, companion library words, or `__` internals.

## Modules

- [file](file.md) — Sequential file I/O (fallback stubs + convenience wrappers)
- [fp32](fp32.md) — Portable IEEE-754 binary32 wrapper fallbacks
- [graphics](graphics.md) — Pixel graphics (default: ANSI 16-color VGA / 256-color UTF-8 half-block backend)
- [heap](heap.md) — First-fit dynamic memory allocator starting at __heap_start
- [i32](i32.md) — 32-bit signed division and modulo fallbacks
- [joystick](joystick.md) — Joystick and gamepad input
- [math](math.md) — Floating-point math helpers
- [memory](memory.md) — Byte-slice memory operations
- [mouse](mouse.md) — Mouse input (pixel coordinates, text cell coordinates, buttons, and key_mousedown/key_mouseup events)
- [sound](sound.md) — Sound effects
- [sprite](sprite.md) — Hardware sprites
- [stdio](stdio.md) — Console I/O, formatting, and screen control
- [string](string.md) — String operations
- [sysexec](sysexec.md) — Synchronous child process execution
- [system](system.md) — System, CLI arguments, environment, CWD, and clock API
- [terminal](terminal.md) — Text screen & cursor control (ANSI defaults)
- [tile](tile.md) — Non-scrolling 8x8 opaque tilemap (default: lib/graphics.ir4 fallback)

## Platform-Native APIs

- [agon/mos](agon/mos.md) — Agon Light MOS and FatFS bindings (RST.LIL $08 / $18)
- [amiga/dos](amiga/dos.md) — AmigaOS dos.library bindings
- [amiga/exec](amiga/exec.md) — AmigaOS exec.library bindings
- [amiga/gfx](amiga/gfx.md) — AmigaOS graphics.library bindings
- [amiga/intuition](amiga/intuition.md) — AmigaOS intuition.library bindings
- [atari/tos](atari/tos.md) — Atari ST TOS (GEMDOS / BIOS / XBIOS) trap bindings for IR4th
- [c64/kernal](c64/kernal.md) — Commodore 64 KERNAL API bindings
- [cpm/bdos](cpm/bdos.md) — CP/M BDOS entry point
- [x16/kernal](x16/kernal.md) — Commander X16 KERNAL bindings ($FF5F..$FFF0)
- [x16gs/kernal](x16gs/kernal.md) — Commander X16GS Bank-0 KERNAL trampolines and wrappers
