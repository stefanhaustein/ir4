# PASTA/84 RTL Extensions

[← PASTA/80 Frontend](README.md) · Base API: [PASTA/80 Library Reference](https://github.com/pleumann/pasta80/blob/master/docs/rtl-reference.md)

This page documents only the Pascal RTL includes and cross-target extensions added in PASTA/84 beyond upstream PASTA/80. Because PASTA/80 does not have `uses` units, each module is pulled in with `{$i <name>.pas}`.

## Built-in Differences

- **Target-neutral compilation**: `pasta80` emits target-independent `.i4g` IR4(th) output rather than target-specific Z80/eZ80 assembly; `SYS_*` compile-time conditionals are not used for portable code (use `HasSystemTarget` in `sysutils.pas` when runtime target checks are needed).
- **SetGraphMode(Mode: Integer)**: On all targets, `0` exits graphics back to text mode (`gfxdone`), `2` requests `(320, 240, 6 bpp)`, and any other non-zero value (or lazy auto-init on `Plot`/`Draw`/`Circle`/`SetColor`) requests `(256, 176, 4 bpp)` via `gfxinit`.
- **Border(Color: Integer)**: Sets overscan/border color where supported (e.g. ZX Spectrum, C64); no-op on targets without a border.

## `graph.pas`

Source: `pasta84/rtl/graph.pas` · Backed by `graph_p.ir4` and [lib/graphics.ir4](../../lib/graphics.md)

Standard Turbo/Free Pascal BGI-style routines alongside the built-in PASTA/80 `Plot`/`Draw` primitives.

- **CloseGraph** — Exit graphics mode and restore text mode (equivalent to `SetGraphMode(0)`).
- **GetColor**: Integer — Return the active foreground color index set by `SetColor`.
- **GetMaxColor**: Integer — Return the highest color index in the active mode (`(1 shl gfxdepth) - 1`).
- **GetMaxX**: Integer — Return the maximum horizontal pixel coordinate (`gfxwidth - 1`).
- **GetMaxY**: Integer — Return the maximum vertical pixel coordinate (`gfxheight - 1`).
- **GetPixel**(X, Y: Integer): Integer — Return the native pixel value at (*X*, *Y*), or `< 0` if out of bounds or unsupported.
- **Line**(X1, Y1, X2, Y2: Integer) — Draw a line from (*X1*, *Y1*) to (*X2*, *Y2*) and update the graphics cursor to (*X2*, *Y2*).
- **LineRel**(DX, DY: Integer) — Draw a line from the current graphics cursor by relative offset (*DX*, *DY*) and update the cursor.
- **LineTo**(X, Y: Integer) — Draw a line from the current graphics cursor to (*X*, *Y*) and update the cursor to (*X*, *Y*).
- **MoveTo**(X, Y: Integer) — Move the graphics cursor to (*X*, *Y*) without drawing.
- **OpenGraph**(Width, Height, Colors: Integer) — Switch into (or re-open) the closest target mode matching (*Width*, *Height*, *Colors*). Passing `(0, 0, 0)` selects the target's default graphics mode.
- **PutPixel**(X, Y, Color: Integer) — Plot a pixel at (*X*, *Y*) in *Color* without changing the active `SetColor` foreground color.
- **WaitVSync** — Wait for the next vertical blanking interval (no-op if unsupported).

## `sprites.pas`

Source: `pasta84/rtl/sprites.pas` · Backed by `graph_p.ir4` and [lib/sprite.ir4](../../lib/sprite.md)

Hardware sprite API for targets with sprite support (Agon, Amiga, C64, Commander X16/X16GS, ZX Spectrum Next).

- **DefineSprite**(Img, W, H: Integer; var Data, Pal; NColors: Integer): Boolean — Define sprite image slot *Img* of size *W* × *H* from indexed pixel *Data* and an *NColors*-entry RGBI *Pal* array.
- **MoveSprite**(Id, X, Y: Integer) — Move hardware sprite *Id* to screen coordinates (*X*, *Y*).
- **SetSprite**(Id, Img: Integer) — Assign image slot *Img* to hardware sprite *Id*.
- **ShowSprite**(Id: Integer; Visible: Boolean) — Show or hide hardware sprite *Id*.
- **SpriteCount**: Integer — Maximum number of simultaneous hardware sprites (`0` if unsupported).
- **SpriteImgCount**: Integer — Maximum number of sprite image slots.
- **SpriteMaxHeight**: Integer — Maximum sprite height in pixels.
- **SpriteMaxWidth**: Integer — Maximum sprite width in pixels.

## `sound.pas`

Source: `pasta84/rtl/sound.pas` · Backed by `sound_p.ir4` and [lib/sound.ir4](../../lib/sound.md)

Multi-channel PSG / chip sound effects beyond the built-in `Sound`, `NoSound`, and `Beep`.

- **SfxPlay**(Ch, Freq, Vol, Env, Dur: Integer) — Play a sound effect on channel *Ch* with frequency *Freq* (Hz), volume *Vol*, envelope/waveform *Env*, and duration *Dur* (ms).
- **SfxStop**(Ch: Integer) — Stop playback on channel *Ch*.

## `sysutils.pas`

Source: `pasta84/rtl/sysutils.pas` · Backed by `sysutils_p.ir4` and [lib/system.ir4](../../lib/system.md)

- **TSystemTarget** — Enum of IR4(th) CPU and platform targets (`SystemTargetZ80`, `SystemTargetEz80`, `SystemTarget6502`, `SystemTarget65816`, `SystemTargetArm64`, `SystemTargetRv32`, `SystemTargetM68k`, `SystemTargetBc`, `SystemTargetBc32`, `SystemTargetCpm`, `SystemTargetZx81`, `SystemTargetSpectrum`, `SystemTargetZxNext`, `SystemTargetAgon`, `SystemTargetSim65`, `SystemTargetSim65816`, `SystemTargetX16GS`, `SystemTargetC64`, `SystemTargetX16`, `SystemTargetVirt`, `SystemTargetWeb`, `SystemTargetAmiga`).
- **DeleteFile**(Name: String): Boolean — Delete file *Name*; returns `True` on success.
- **ExeExt**: String — Return the target's default executable filename extension (e.g. `.com`, `.prg`, `.bin`, `.nex`, or `''`).
- **FileExists**(Name: String): Boolean — Return `True` if file *Name* can be opened for reading.
- **GetTickCount**: Real — Return monotonic milliseconds since start as `Real` (Delphi/FPC return `DWORD`/`Cardinal`; stored in `Real` to avoid 16-bit `Integer` wraparound).
- **HasSystemTarget**(T: TSystemTarget): Boolean — Return `True` when compiled/running on target *T*.
- **IncludeTrailingPathDelimiter**(Path: String): String — Append `'/'` to *Path* unless it already ends with `'/'`, `'\'`, or `':'`.

## `dos.pas`

Source: `pasta84/rtl/dos.pas` · Backed by `dos_p.ir4` and [lib/system.ir4](../../lib/system.md) / [lib/file.ir4](../../lib/file.md)

Turbo Pascal `Dos` unit subset.

- **Constants**: `ReadOnly` (`$01`), `Hidden` (`$02`), `SysFile` (`$04`), `VolumeID` (`$08`), `Directory` (`$10`), `Archive` (`$20`), `AnyFile` (`$3F`).
- **Types & Variables**: `SearchRec` (`Handle`, `ReqAttr`, `Attr`, `Size`, `Pattern`, `Name`), `DosError: Integer`.
- **FExpand**(Path: String): String — Expand *Path* to a full path.
- **FindClose**(var F: SearchRec) — Release directory search state opened by `FindFirst`.
- **FindFirst**(Path: String; Attr: Integer; var F: SearchRec) — Start matching files for *Path* and attribute mask *Attr*, storing the first match in *F* and status in `DosError`.
- **FindNext**(var F: SearchRec) — Advance directory search *F* to the next matching entry (`DosError = 18` when exhausted).
- **GetDir**(Drive: Byte; var S: String) — Return the current directory for *Drive* (`0` = current) in *S*.
- **GetEnv**(Name: String): String — Return the value of environment variable *Name*, or `''` if unset.

## `mouse.pas`

Source: `pasta84/rtl/mouse.pas` · Backed by `mouse_p.ir4` and [lib/mouse.ir4](../../lib/mouse.md)

Free Pascal `Mouse` unit subset.

- **Constants**: `MouseLeftButton` (`1`), `MouseRightButton` (`2`), `MouseMiddleButton` (`4`); `MouseActionDown` (`1`), `MouseActionUp` (`2`), `MouseActionMove` (`4`).
- **Types**: `TMouseEvent` (`Buttons`, `X`, `Y`, `Action: Integer`).
- **DetectMouse**: Byte — Return the number of detected mouse buttons (`0` if no mouse driver).
- **DoneMouse** — Shut down mouse input.
- **GetMouseButtons**: Integer — Return the current button bitmask.
- **GetMouseEvent**(var MouseEvent: TMouseEvent) — Populate *MouseEvent* with the current position, button mask, and `MouseAction*` transition.
- **GetMouseState**(var X, Y, Buttons: Integer) — Return pixel coordinates (*X*, *Y*) and button bitmask (*Buttons*) for graphics mode (from Free Pascal `ptcMouse`).
- **GetMouseX**: Integer — Return the current horizontal mouse coordinate.
- **GetMouseY**: Integer — Return the current vertical mouse coordinate.
- **InitMouse** — Initialize mouse tracking state.
- **PollMouseEvent**(var MouseEvent: TMouseEvent): Boolean — Non-blocking check for button or position changes; populates *MouseEvent* and returns `True` if changed.
