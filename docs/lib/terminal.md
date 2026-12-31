# terminal

[← Library Index](README.md) · Source: [lib/terminal.ir4](../../lib/terminal.ir4)

Text screen & cursor control (ANSI defaults)

Color model (intentional asymmetry with graphics.ir4):
termfg and termbg always accept ANSI/CGA color indices 0..15 (0..7 standard, 8..15 bright)
on every target. Unlike graphics.ir4, a text terminal API has no RGB reflection or palette
query (ANSI SGR only exposes fixed indices), so non-ANSI targets map 0..15 to the closest
visual color in the active hardware palette (for example, C64/X16/X16GS VIC-II/PETSCII,
ZX Spectrum ULA, or Atari ST 2/4/16-color modes).

Target-specific code that wants native hardware color indices directly without
translation can always fall back to platform-native APIs (for example, writing `$0286`/`$D021`
or calling `c64/kernal.ir4` on C64, emitting PETSCII color codes via `rawemit` on X16/X16GS,
or writing ULA attributes directly on Spectrum).

## Functions

- **termalt** ( on :i )

  Enter (*on* <> 0) or leave (*on* = 0) the alternate screen buffer (no-op if unsupported)
  - *arm64:* Switch xterm alternate screen buffer (`ESC[?1049h` / `ESC[?1049l`), restored automatically on exit

- **termbg** ( c :i )

  Set background text color *c* using ANSI color index (0..7, 8..15 bright; ANSI default)
  - *c64:* Records background color for the next termclear (`$D021`; standard text mode has no per-character background).
  - *msx2:* Records background color for the next termclear and toggles R#12 inversion by dark/light polarity.

- **termclear** ( )

  Clear screen (applying active background color where supported) and home cursor (ANSI default)
  - *c64:* Applies saved termbg color (`$D021`) and clears the text screen.
  - *msx2:* Applies saved termfg/termbg to R#7 (and inverted pair to R#12) and clears the text screen.
  - *zx81:* Clear the pre-expanded 32x24 D_FILE in place without calling ROM CLS (which shifts VARS..E_LINE).

- **termcleareol** ( ) — Clear from cursor to end of current line (ANSI default)
- **termcleareos** ( ) — Clear from cursor to end of screen (ANSI default)
- **termcursor** ( visible :i )

  Show (*visible* <> 0) or hide (*visible* = 0) the text cursor (ANSI default)
  - *amiga:* AmigaOS console.device cursor visibility (CSI 0 p = hide, CSI p = show)
  - *c64:* Set cursor flash flag via BLNSW ($00CC: 0 = enabled, 1 = disabled).
  - *cpm:* Hide/show cursor using tnylpo VT52 extension (`ESC a` invisible, `ESC b` visible).
  - *x16:* No-op on X16 (no single KERNAL cursor visibility toggle)
  - *x16gs:* Enable (*visible* <> 0) or disable (*visible* = 0) text cursor display & blinking.

- **termfg** ( c :i )

  Set foreground text color *c* using ANSI color index (0..7, 8..15 bright; ANSI default)

- **termgoto** ( x :i y :i ) — Move text cursor to 0-based column *x*, row *y* (ANSI default)
  - *zx81:* Updates DF_CC (`$400E`) and S_POSN (`$4039`/`$403A`) directly in D_FILE (clamped to 32x22).

- **termheight** ( -> :i ) — Return terminal height in rows (default: 24)
- **termreset** ( ) — Reset text attributes and colors to terminal defaults (ANSI default)
- **termwidth** ( -> :i ) — Return terminal width in columns (default: 80)
- **termx** ( -> :i )

  Return current 0-based cursor column, or < 0 if cursor readback is unsupported

- **termy** ( -> :i )

  Return current 0-based cursor row, or < 0 if cursor readback is unsupported

## Platform Specifics

### agon

Agon Light VDP text screen & cursor control

### amiga

AmigaOS console.device terminal overrides for IR4th (ACTION_DISK_INFO / CSI 6 n)

### arm64

POSIX ARM64 terminal size via ioctl(TIOCGWINSZ) and alternate screen

### atari

Atari ST VT52 terminal control for IR4th

### bc32

Web runtime terminal

### c64

Commodore 64 KERNAL text screen & cursor control

Color mapping: termfg/termbg map ANSI 0..15 to the closest visual VIC-II color
(0..7: 0,2,5,8,6,4,3,15; 8..15: 11,10,13,7,14,4,3,1).

### cpm

CP/M VT52 terminal screen & cursor control

### msx2

MSX2 V9938 SCREEN 0 WIDTH 80 (80x24) terminal & R#7/R#12 color control

### spectrum

ZX Spectrum 48K 32x24 text screen & attribute control

### x16

Commander X16 KERNAL text screen & cursor control

Color mapping: termfg/termbg map ANSI 0..15 to the closest visual PETSCII/C64 color.

### x16gs

Commander X16GS KERNAL text screen & cursor control

Color mapping: termfg/termbg map ANSI 0..15 to the closest visual PETSCII/C64 color.

### zx81

Sinclair ZX81 D_FILE text screen & cursor control

### zxnext

ZX Spectrum Next 80x32 hardware tilemap text & ANSI color control
