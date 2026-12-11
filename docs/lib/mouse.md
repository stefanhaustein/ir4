# mouse

[← Library Index](README.md) · Source: [lib/mouse.ir4](../../lib/mouse.ir4)

Mouse input (pixel coordinates, text cell coordinates, buttons, and key_mouse events)

## Functions

- **mousebtn** ( -> :i )

  Current or last-event button bitmask (`1` = left, `2` = right, `4` = middle)

- **mousecol** ( -> :i )

  Current or last-event 0-based text cell column (`-1` if unavailable)

- **mousecount** ( -> :i )

  Query number of mouse devices (0 = mouse unsupported, 1 = supported)

- **mouseenable** ( on :i )

  Enable (1) or disable (0) `key_mouse` events in `key` (disabled by default)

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
