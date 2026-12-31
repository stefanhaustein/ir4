# joystick

[← Library Index](README.md) · Source: [lib/joystick.ir4](../../lib/joystick.ir4)

Joystick and gamepad input
Bitmask returned by joystate:
1 = Up, 2 = Down, 4 = Left, 8 = Right, 16 = Fire/Btn1, 32 = Btn2, 64 = Select, 128 = Start

## Functions

- **joycount** ( -> :i )

  Query number of hardware joystick/gamepad ports (0 = hardware joysticks unsupported)

- **joystate** ( port :i -> :i )

  Read current button bitmask for *port* (0..joycount-1 = hardware ports, -1 = keyboard-as-joystick; returns 0 if unsupported)

## Platform Specifics

### agon

Agon Light keyboard-mapped joystick (via MOS $1E mos_getkbmap)

### atari

Atari ST/TT/Falcon IKBD joystick support (XBIOS Kbdvbase + Ikbdws)
Port 0 = Atari joystick 1 ($FF, dedicated joystick port)
Port 1 = Atari joystick 0 ($FE, shared mouse port)

### bc32

Web keyboard/gamepad joystick driver

### c64

Commodore 64 joystick ports (port 0 = CIA1 Port 2 `$DC00`, port 1 = Port 1 `$DC01`, port -1 = keyboard)

### msx2

MSX2 PSG joystick ports (0, 1) and PPI keyboard-as-joystick (-1)

### spectrum

ZX Spectrum Kempston joystick ($1F) and keyboard-as-joystick

### x16

Commander X16 / X16GS KERNAL hardware joysticks (ports 0..3 -> KERNAL 1..4) + Bank-0 KEYHDL keyboard-as-joystick (port -1)

### x16gs

Commander X16GS Bank-0 IRQ pump override for KEYHDL polling

### zxnext

ZX Spectrum Next Kempston ports ($1F, $37) and keyboard-as-joystick
