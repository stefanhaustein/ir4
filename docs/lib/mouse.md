# mouse

[← Library Index](README.md) · Source: [lib/mouse.ir4](../../lib/mouse.ir4)

Mouse input (pixel coordinates, text cell coordinates, buttons, and key_mousedown/key_mouseup events)

Event contract:
- Disabled by default; call `1 mouseenable` to receive `key_mousedown` (`0x6000`) / `key_mouseup` (`0x6100`)
  from `key` / `keyavail`, and `0 mouseenable` before exit to restore terminal state (e.g. XTerm SGR mode on `arm64`).
- `key_mousedown` (`0x6000`) is emitted on button-down and `key_mouseup` (`0x6100`) on button-up;
  check `mousebtn` for the currently held button mask (`0` when all buttons are released).
- `mousecol` / `mouserow` return 0-based text cell coordinates (`-1` if unavailable).
- `mousex` / `mousey` return 0-based pixel coordinates (`-1` on text-only targets such as `arm64`).
- `mousebtn` returns a bitmask (`1` = left, `2` = right, `4` = middle).

## Functions

- **mousebtn** ( -> :i )

  Current or last-event button bitmask (`1` = left, `2` = right, `4` = middle)

- **mousecol** ( -> :i )

  Current or last-event 0-based text cell column (`-1` if unavailable)

- **mousecount** ( -> :i )

  Query number of mouse devices (0 = mouse unsupported, 1 = supported)

- **mouseenable** ( on :i )

  Enable (1) or disable (0) `key_mousedown` (`0x6000`) / `key_mouseup` (`0x6100`) events in `key` (disabled by default; call `0 mouseenable` on exit)

- **mouserow** ( -> :i ) — Current or last-event 0-based text cell row (`-1` if unavailable)
- **mousex** ( -> :i )

  Current or last-event pixel X coordinate (`-1` if pixel coordinates are unavailable)

- **mousey** ( -> :i )

  Current or last-event pixel Y coordinate (`-1` if pixel coordinates are unavailable)

## Platform Specifics

### amiga

AmigaOS mouse support (CON: raw mouse events + Window/CIA hardware state)

### arm64

macOS/Unix terminal XTerm SGR (?1006h) mouse support

### atari

Atari ST/TT/Falcon IKBD mouse support via XBIOS Initmous (0)

### bc32

Web terminal mouse support

### x16

Commander X16 KERNAL PS/2 mouse support ($FF68 / $FF6B)

### x16gs

Commander X16GS KERNAL PS/2 mouse support ($FF68 / $FF6B)
