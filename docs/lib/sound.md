# sound

[← Library Index](README.md) · Source: [lib/sound.ir4](../../lib/sound.ir4)

Sound effects
Waveforms: 0 = pulse/square, 1 = sawtooth, 2 = triangle, 3 = noise.

## Functions

- **sfxcount** ( -> :i ) — Query number of hardware sound channels (0 = sound unsupported)
- **sfxplay** ( ch :i freq :i vol :i wave :i dur_ms :i )

  Play a tone on channel *ch* at *freq* Hz, volume *vol* (0..15), waveform *wave* (0..3), for *dur_ms* ms (0 = until sfxstop; default: no-op).

- **sfxstop** ( ch :i ) — Silence channel *ch* (default: no-op).

## Platform Specifics

### agon

Agon VDP sound effects (VDU 23, 0, &85)

### amiga

Amiga Paula 4-channel sound effects ($DFF0A0..$DFF0DF)

### atari

Atari ST YM2149 PSG sound for IR4th

### bc32

WebAudio sound driver

### c64

Commodore 64 SID sound effects (3 voices at $D400)

### msx2

MSX2 PSG (AY-3-8910 / YM2149 on ports $A0/$A1, 3 channels)

### spectrum

ZX Spectrum 48K 1-bit beeper sound (port $FE bit 4)

### x16

Commander X16 VERA PSG sound effects (16 channels at VRAM $1F9C0)

### x16gs

Commander X16GS VERA PSG sound effects (16 channels at VRAM $1F9C0)

### zxnext

ZX Spectrum Next TurboSound (3x AY-3-8910 = 9 channels)
