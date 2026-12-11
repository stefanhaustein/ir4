# stdio

[← Library Index](README.md) · Source: [lib/stdio.ir4](../../lib/stdio.ir4)

Console I/O, formatting, and screen control
Platform overrides implement raw `rawemit` (and optionally the `default fn` entries below).

## Functions

- **charset_native** ( -> :i )

  Native boot/symbol-oriented character set (`setcharset`/`getcharset`)

- **charset_text** ( -> :i )

  Text-oriented character set with lowercase support (`setcharset`/`getcharset`)

- **cr** ( ) — Emit a newline
- **emit** ( c :i )

  Emit character *c* with platform text mapping (defaults to raw emit; PETSCII on C64)
  - *c64:* Maps ASCII to PETSCII (`charset_text`: mixed case; `charset_native`: folds `a..z` to uppercase) and clears quote mode (`$D4`) after `"`.
  - *x16:* Maps ASCII to ISO (`charset_text`) or uppercase PETSCII (`charset_native`); uses `$80` verbatim mode for `"` so quote mode never triggers.
  - *x16gs:* Maps ASCII to ISO (`charset_text`) or uppercase PETSCII (`charset_native`); uses `$80` verbatim mode for `"` so quote mode never triggers.
  - *zx81:* Text output with automatic 22-line D_FILE scrolling (avoids ZX81 ROM SCROLL? prompt).

- **getcharset** ( -> :i )

  Return active effective character set (`charset_text` when lowercase is supported, `charset_native` otherwise)
  - *zx81:* Always returns `charset_native` (`0`: ZX81 ROM has uppercase and block symbols only).

- **key** ( -> :i )

  Blocking read of next key: 1..255 for ASCII/Ctrl, or (scancode << 8) for extended keys
  - *agon:* Blocking read of next key mapped to normalized ASCII or key_*.
  - *c64:* Maps PETSCII input (in Lowercase/Uppercase mode) to normalized ASCII (unshifted a-z, shifted A-Z) or key_*.
  - *x16:* Maps key input to normalized ASCII (direct pass-through in ISO `charset_text`; PETSCII case swap in `charset_native`) or key_*.
  - *x16gs:* Maps key input to normalized ASCII (direct pass-through in ISO `charset_text`; PETSCII case swap in `charset_native`) or key_*, blinking the text cursor while waiting when enabled by termcursor.
  - *zx81:* Blocking read decoded via ROM `$07BD` to normalized ASCII.

- **key_del** ( -> :i )

- **key_down** ( -> :i )

- **key_end** ( -> :i )

- **key_f10** ( -> :i )

- **key_f3** ( -> :i )

- **key_home** ( -> :i )

  Extended navigation/event key codes returned by key (high byte = scan/event code, low byte = 0)

- **key_left** ( -> :i )

- **key_mousedown** ( -> :i )

  Mouse button-down (`0x6000`, high byte `0x60` = `#96`) and button-up (`0x6100`, high byte `0x61` = `#97`) events when `1 mouseenable` is active

- **key_mouseup** ( -> :i )

- **key_pgdn** ( -> :i )

- **key_pgup** ( -> :i )

- **key_right** ( -> :i )

- **key_up** ( -> :i )

- **keyavail** ( -> :i )

  Number of queued/available input characters (0 if none, >0 if ready); default: 0
  - *zx81:* Returns 1 if a key is currently pressed in LAST_K (`$4025`), 0 otherwise.

- **rawkey** ( -> :i )

  Wait for and return the next character from the input buffer (blocking except when unsupported; defaults to 0 in that case)
  - *agon:* Blocking read of next native key event: (vkeycode << 8) | keyascii.
  - *zx81:* Blocking read of raw 2-byte LAST_K (`$4025`) scan code.

- **setcharset** ( mode :i )

  Select text character set (`charset_native` or `charset_text`; no-op where fixed)
  - *c64:* Switch between `charset_native` (`0`, `142 emit`) and `charset_text` (`1`, `14 emit`).
  - *x16:* Switch between `charset_native` (`0`, `143 emit 142 emit`) and `charset_text` (`1`, `15 emit` ISO-8859-15).
  - *x16gs:* Switch between `charset_native` (`0`, `143 emit 142 emit`) and `charset_text` (`1`, `15 emit` ISO-8859-15).

- **type** ( s :a len :i ) — Print *len* bytes starting at *s*
- **type0** ( s :a ) — Print NUL-terminated string at *s*
- **typeb** ( n :i ) — Print *n* as minimal binary
- **typebw** ( n :i w :i ) — Print *n* as *w* zero-padded binary digits
- **typeh** ( n :i ) — Print *n* as minimal uppercase hex
- **typehw** ( n :i w :i ) — Print *n* as *w* zero-padded uppercase hex digits
- **typei** ( n :i ) — Print *n* as signed decimal
- **typeiw** ( n :i w :i )

  Print *n* as signed decimal, right-aligned with spaces to width *w*

- **typeu** ( n :i ) — Print *n* as minimal unsigned decimal

## Platform Specifics

### agon

Agon MOS console I/O (RST $10 = print char in A, RST $18 = mos_puts)
ADL mode: POP DE (ret), POP HL (c), PUSH DE, LD A, L, RST $10, RET

### amiga

AmigaOS dos.library stdio for IR4th

### arm64

macOS ARM64 console I/O, raw termios, keyavail, and key

### bc

Host I/O for bytecode VM

### c64

Commodore 64 KERNAL console I/O (`$FFD2` / `$FFE4`)

### cpm

CP/M BDOS console I/O (BDOS 2 / 6 / 11)

### sim65816

sim65816 paravirtual console output ($00FFF0)

### spectrum

ZX Spectrum 48K direct 32x24 ROM-font text, software cursor & matrix keyboard I/O

### web

Web runtime stdio

### x16

Commander X16 KERNAL console I/O (`$FFD2` / `$FFE4` / `$FFF0`)

### x16gs

Commander X16GS KERNAL console I/O ($FFD2 / $FFE4)

### zx81

Sinclair ZX81 console I/O (ROM RST `$10` / CLS `$0A2A`)

### zxnext

ZX Spectrum Next 32x24 ULA ROM-font text, software cursor & Next keyboard I/O
