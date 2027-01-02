# PASTA/84 RTL Extensions

[← PASTA/80 Frontend](README.md) · Base API: [PASTA/80 Library Reference](https://github.com/pleumann/pasta80/blob/master/docs/rtl-reference.md)

This page documents only the Pascal RTL includes and cross-target extensions added in PASTA/84 beyond upstream PASTA/80. Because PASTA/80 does not have uses units, each module is pulled in with `{$i <name>.pas}`. Origin tags ([TP3]–[TP5] Turbo Pascal, [D1]/[D6] Delphi, [FP1]/[FP2] Free Pascal, [LCL] Lazarus) mark routines modeled on those dialects; untagged entries are IR4(th)-specific extensions.

## Built-in Differences

- **Target-neutral compilation**: pasta80 emits target-independent .i4g IR4(th) output rather than target-specific Z80/eZ80 assembly; SYS_* compile-time conditionals are not used for portable code (use HasSystemTarget in sysutils.pas when runtime target checks are needed).
- **Binary embedding (`{$incbin Name path}`)**: Directive that emits an IR4(th) `data` block with `incbin "<path>"` and a trailing `0` byte, and defines *Name* as a global read-only `Pointer` constant pointing to the embedded bytes (usable as `TgaOpen(Name^)`, `Move(Name^, Dst, N)`, or assigned directly to a typed pointer). Path may optionally be quoted or separated by a comma.
- **Hot-code hint (`{$hot}`)**: Local one-shot directive placed immediately before a `procedure` or `function` declaration (or its `forward` body) that emits `@hot fn` in IR4(th) output, keeping that routine compiled natively on 6502 `--compact` and banked targets instead of compact bytecode.
- **Color constants**: Built-in color constants registered by pasta80 use ANSI 0..15 (Black=0, Red=1, Green=2, Yellow=3, Blue=4, Magenta=5, Cyan=6, White=7, plus DarkGray=8..BrightWhite=15), matching TextColor/TextBackground (termfg/termbg) on all IR4(th) targets. Graphics routines (SetColor, SetFillStyle, PutPixel, GetPixel, Border) take target-native palette indices 0..GetMaxColor directly with no hidden RGB translation — use RGBToColor for portable RGB colors in graphics mode. DefineSprite and SetTilePalette take portable 3-byte RGB triples.
- **SetGraphMode(Mode: Integer)**: On all targets, 0 exits graphics back to text mode (gfxdone), 2 requests `(320, 240, 6 bpp)`, and any other non-zero value (or lazy auto-init on Plot/Draw/Circle/SetColor) requests `(256, 176, 4 bpp)` via gfxinit.
- **Border(Color: Integer)**: Sets overscan/border color where supported (e.g. ZX Spectrum, C64); no-op on targets without a border.

## dos.pas

Source: pasta84/rtl/dos.pas · Backed by dos_p.ir4 and [lib/system.ir4](../../lib/system.md) / [lib/file.ir4](../../lib/file.md)

Turbo Pascal Dos unit subset ([TP3]–[TP5]; FindClose from [D1]).

- **Constants**: ReadOnly (`$01`), Hidden (`$02`), SysFile (`$04`), VolumeID (`$08`), Directory (`$10`), Archive (`$20`), AnyFile (`$3F`).
- **Types & Variables**: SearchRec (Handle, ReqAttr, Attr, Size, Pattern, Name), DosError: Integer.
- **FExpand**(Path: String): String [TP5] — Expand *Path* to a full path.
- **FindClose**(var F: SearchRec) [D1] — Release directory search state opened by FindFirst.
- **FindFirst**(Path: String; Attr: Integer; var F: SearchRec) [TP4] — Start matching files for *Path* and attribute mask *Attr*, storing the first match in *F* and status in DosError.
- **FindNext**(var F: SearchRec) [TP4] — Advance directory search *F* to the next matching entry (`DosError = 18` when exhausted).
- **GetDir**(Drive: Byte; var S: String) [TP3] — Return the current directory for *Drive* (0 = current) in *S*.
- **GetEnv**(Name: String): String [TP5] — Return the value of environment variable *Name*, or `''` if unset.

## graph.pas

Source: pasta84/rtl/graph.pas · Backed by graph_p.ir4 and [lib/graphics.ir4](../../lib/graphics.md)

Standard Turbo/Free Pascal BGI-style routines alongside the built-in PASTA/80 Plot/Draw primitives.

- **Constants**: EmptyFill (0), SolidFill (1).
- **Bar**(X1, Y1, X2, Y2: Integer) [TP4] — Draw a filled rectangle with inclusive corners (*X1*, *Y1*)..(*X2*, *Y2*) using the fill style and color set by SetFillStyle (default: SolidFill, GetMaxColor), backed by gfxfillrect, without modifying SetColor or the graphics cursor.
- **CloseGraph** [TP4] — Exit graphics mode and restore text mode (equivalent to `SetGraphMode(0)`).
- **GetColor**: Integer [TP4] — Return the active foreground color index set by SetColor.
- **GetGlyph**(Ch: Char; var Buf): Boolean — Read the 8×8 1-bpp MSB-first system font glyph for ASCII *Ch* (`32..126`) into 8 bytes at *Buf* via gfxglyph; returns True on success, False if out of range (works without calling OpenGraph).
- **GetMaxColor**: Integer [TP4] — Return the highest color index in the active mode (`(1 shl gfxdepth) - 1`).
- **GetMaxX**: Integer [TP4] — Return the maximum horizontal pixel coordinate (`gfxwidth - 1`).
- **GetMaxY**: Integer [TP4] — Return the maximum vertical pixel coordinate (`gfxheight - 1`).
- **GetPaletteDepth**: Integer — Return the programmable hardware palette DAC depth in total RGB bits via gfxpaldepth (`0` on fixed-palette or direct-color targets).
- **GetPixel**(X, Y: Integer): Integer [TP4] — Return the native pixel value at (*X*, *Y*), or < 0 if out of bounds or unsupported.
- **GetRefreshRate**: Integer — Return the vertical refresh rate in Hz via gfxhz (`0` if WaitVSync is unsupported / no-op).
- **GetRGBPalette**(ColorNum: Integer; var RedValue, GreenValue, BlueValue: Integer) [FP1] — Retrieve the 8-bit (0..255) RGB components for palette entry *ColorNum* via gfxgetpal.
- **Line**(X1, Y1, X2, Y2: Integer) [TP4] — Draw a line from (*X1*, *Y1*) to (*X2*, *Y2*) and update the graphics cursor to (*X2*, *Y2*).
- **LineRel**(DX, DY: Integer) [TP4] — Draw a line from the current graphics cursor by relative offset (*DX*, *DY*) and update the cursor.
- **LineTo**(X, Y: Integer) [TP4] — Draw a line from the current graphics cursor to (*X*, *Y*) and update the cursor to (*X*, *Y*).
- **MoveTo**(X, Y: Integer) [TP4] — Move the graphics cursor to (*X*, *Y*) without drawing.
- **OpenGraph**(Width, Height, Colors: Integer) — Switch into (or re-open) the closest target mode matching (*Width*, *Height*, *Colors*). Passing `(0, 0, 0)` selects the target's default graphics mode.
- **OutTextXY**(X, Y: Integer; TextString: String) [TP4] — Draw *TextString* with top-left at pixel coordinates (*X*, *Y*) in the active foreground color via gfxtext.
- **PutPixel**(X, Y, Color: Integer) [TP4] — Plot a pixel at (*X*, *Y*) in native color index *Color* without changing the active SetColor foreground color.
- **Rectangle**(X1, Y1, X2, Y2: Integer) [TP4] — Draw an unfilled rectangle outline with inclusive corners (*X1*, *Y1*)..(*X2*, *Y2*) in the active SetColor foreground color without modifying the graphics cursor.
- **RGBToColor**(R, G, B: Integer): Integer [LCL] — Map 8-bit (0..255) RGB components to the closest native color index for the active mode via gfxrgb (from Lazarus Graphics).
- **SetFillStyle**(Pattern, Color: Integer) [TP4] — Set the fill pattern (EmptyFill or SolidFill) and native fill color index used by Bar.
- **SetRGBPalette**(ColorNum, RedValue, GreenValue, BlueValue: Integer) [TP5] — Program palette entry *ColorNum* to 8-bit (0..255) RGB values via gfxsetpal (no-op on fixed-palette targets).
- **TextHeight**(TextString: String): Integer [TP4] — Return the character cell height in pixels via gfxcharh.
- **TextWidth**(TextString: String): Integer [TP4] — Return the pixel width of *TextString* (`Length(TextString) * gfxcharw`).
- **WaitVSync** — Wait for the next vertical blanking interval (no-op if unsupported).

## joystick.pas

Source: pasta84/rtl/joystick.pas · Backed by [lib/joystick.ir4](../../lib/joystick.md)

Cross-target joystick and gamepad input (also supports reading keyboard-as-joystick via port JoyKeyboard).

- **Constants**: JoyUp (1), JoyDown (2), JoyLeft (4), JoyRight (8), JoyFire (16), JoyBtn1 (16), JoyBtn2 (32), JoySelect (64), JoyStart (128); JoyKeyboard (-1).
- **JoyCount**: Integer — Return the number of hardware joystick/gamepad ports (`0` if hardware joysticks are unsupported).
- **JoyState**(Port: Integer): Integer — Return the active button bitmask for *Port* (`0..JoyCount - 1` for hardware ports, `JoyKeyboard` for keyboard-as-joystick; `0` if unsupported).

## mouse.pas

Source: pasta84/rtl/mouse.pas · Backed by mouse_p.ir4 and [lib/mouse.ir4](../../lib/mouse.md)

Free Pascal Mouse unit subset ([FP1]; GetMouseState from [FP2] ptcMouse).

- **Constants**: MouseLeftButton (1), MouseRightButton (2), MouseMiddleButton (4); MouseActionDown (1), MouseActionUp (2), MouseActionMove (4).
- **Types**: TMouseEvent (Buttons, X, Y, Action: Integer).
- **DetectMouse**: Byte [FP1] — Return the number of detected mouse buttons (0 if no mouse driver).
- **DoneMouse** [FP1] — Shut down mouse input.
- **GetMouseButtons**: Integer [FP1] — Return the current button bitmask.
- **GetMouseEvent**(var MouseEvent: TMouseEvent) [FP1] — Populate *MouseEvent* with the current position, button mask, and MouseAction* transition.
- **GetMouseState**(var X, Y, Buttons: Integer) [FP2] — Return pixel coordinates (*X*, *Y*) and button bitmask (*Buttons*) for graphics mode (ptcMouse).
- **GetMouseX**: Integer [FP1] — Return the current horizontal mouse coordinate.
- **GetMouseY**: Integer [FP1] — Return the current vertical mouse coordinate.
- **InitMouse** [FP1] — Initialize mouse tracking state.
- **PollMouseEvent**(var MouseEvent: TMouseEvent): Boolean [FP1] — Non-blocking check for button or position changes; populates *MouseEvent* and returns True if changed.

## pix8.pas

Source: pasta84/rtl/pix8.pas · Backed by [lib/pix8.ir4](../../lib/pix8.md)

Portable in-place 8-bit indexed pixel-buffer utilities (1 byte per pixel/cell for tiles, sprites, and level maps).

- **Constants**: Pix8TransformRot90 (1), Pix8TransformRot180 (2), Pix8TransformRot270 (3), Pix8TransformFlipX (4), Pix8TransformTranspose (5), Pix8TransformFlipY (6).
- **Pix8Remap**(var Buf; Len: Integer; const Lut) — Remap *Len* bytes in *Buf* in-place through byte lookup table *Lut*.
- **Pix8Roll**(var Buf; W, H, DX, DY: Integer) — Cyclic-shift *W* × *H* buffer *Buf* in-place by (*DX*, *DY*) pixels (positive = right/down).
- **Pix8Transform**(var Buf; W, H, Mode: Integer) — Apply dihedral transform *Mode* (`0..7`: bits `0..1` = 0/90/180/270° CW rotation, bit `2` = post-flip horizontal) to *W* × *H* buffer *Buf* in-place; odd modes transpose dimensions to *H* × *W*.

## sound.pas

Source: pasta84/rtl/sound.pas · Backed by sound_p.ir4 and [lib/sound.ir4](../../lib/sound.md)

Multi-channel PSG / chip sound effects beyond the built-in Sound, NoSound, and Beep.

- **SfxPlay**(Ch, Freq, Vol, Env, Dur: Integer) — Play a sound effect on channel *Ch* with frequency *Freq* (Hz), volume *Vol*, envelope/waveform *Env*, and duration *Dur* (ms).
- **SfxStop**(Ch: Integer) — Stop playback on channel *Ch*.

## sprites.pas

Source: pasta84/rtl/sprites.pas · Backed by graph_p.ir4 and [lib/sprite.ir4](../../lib/sprite.md)

Hardware sprite API for targets with sprite support (Agon, Amiga, C64, Commander X16/X16GS, ZX Spectrum Next).

- **DefineSprite**(Img, W, H: Integer; var Data, Pal; NColors: Integer): Boolean — Define sprite image slot *Img* of size *W* × *H* from indexed pixel *Data* (`0` = transparent, `1..NColors` = 1-based palette index) and an *NColors*-entry RGB byte-triple *Pal* array (3 × *NColors* bytes: R, G, B in 0..255). On C64 multicolor sprites, `1..2` map to global shared colors (`$D025`/`$D026`) and `3` to the per-sprite color (`$D027`+id; pragmatically `1` = shared, `2` = per-sprite when `NColors = 2`), with horizontal pairs picking the higher logical index (`max`).
- **MoveSprite**(Id, X, Y: Integer) — Move hardware sprite *Id* to screen coordinates (*X*, *Y*).
- **SetSprite**(Id, Img: Integer) — Assign image slot *Img* to hardware sprite *Id*.
- **ShowSprite**(Id: Integer; Visible: Boolean) — Show or hide hardware sprite *Id*.
- **SpriteCount**: Integer — Maximum number of simultaneous hardware sprites (0 if unsupported).
- **SpriteImgCount**: Integer — Maximum number of sprite image slots.
- **SpriteMaxHeight**: Integer — Maximum sprite height in pixels.
- **SpriteMaxWidth**: Integer — Maximum sprite width in pixels.

## sysutils.pas

Source: pasta84/rtl/sysutils.pas · Backed by sysutils_p.ir4 and [lib/system.ir4](../../lib/system.md)

- **TSystemTarget** — Enum of IR4(th) CPU and platform targets (SystemTargetZ80, SystemTargetEz80, SystemTarget6502, SystemTarget65816, SystemTargetArm64, SystemTargetRv32, SystemTargetM68k, SystemTargetBc32, SystemTargetCpm, SystemTargetZx81, SystemTargetSpectrum, SystemTargetZxNext, SystemTargetAgon, SystemTargetSim65, SystemTargetX16GS, SystemTargetC64, SystemTargetX16, SystemTargetVirt, SystemTargetWeb, SystemTargetAmiga, SystemTargetAtari, SystemTargetMsx2).
- **DeleteFile**(Name: String): Boolean [D1] — Delete file *Name*; returns True on success.
- **ExeExt**: String — Return the target's default executable filename extension (e.g. `.com`, `.prg`, `.bin`, `.nex`, or `''`).
- **FileExists**(Name: String): Boolean [D1] — Return True if file *Name* can be opened for reading.
- **GetTickCount**: Real [D1] — Return monotonic milliseconds since start as Real (Delphi/FPC return DWORD/Cardinal; stored in Real to avoid 16-bit Integer wraparound).
- **HasSystemTarget**(T: TSystemTarget): Boolean — Return True when compiled/running on target *T*.
- **IncludeTrailingPathDelimiter**(Path: String): String [D6] — Append `'/'` to *Path* unless it already ends with `'/'`, `'\'`, or `':'`.

## tga.pas

Source: pasta84/rtl/tga.pas · Backed by [lib/tga.ir4](../../lib/tga.md)

Portable 8-bit indexed TGA decoder (uncompressed Type 1 and RLE Type 9, 24/32-bit color maps, top-down and bottom-up rows, and TELA multi-frame/transparency ID tags) operating on in-memory TGA data with module-global cursor state.

- **TgaColors**: Integer — Return the number of palette entries in the active TGA (`0` if none open).
- **TgaFrames**: Integer — Return the number of frames in the active TGA (`0` if none open).
- **TgaHeight**: Integer — Return the single-frame height in pixels (`0` if none open).
- **TgaOpen**(const Data): Boolean — Parse an 8-bit indexed TGA in memory at *Data* and reset the frame cursor to 0; returns True on success.
- **TgaPal**(var Dst): Integer — Unpack the BGR/BGRA color map into `3 * TgaColors` RGB bytes at *Dst* and return the number of colors written.
- **TgaRead**(var Dst) — Decode the next frame (`TgaWidth * TgaHeight` bytes, top-down) into *Dst* and advance the cursor (no-op when no frames remain).
- **TgaRewind** — Reset the frame cursor back to frame 0.
- **TgaSkip**(N: Integer) — Advance the cursor past up to *N* frames without writing pixels.
- **TgaTrans**: Integer — Return the transparent palette index from the TELA ID tag (`0..255`), or `-1` if none.
- **TgaWidth**: Integer — Return the frame width in pixels (`0` if none open).

## tiles.pas

Source: pasta84/rtl/tiles.pas · Backed by [lib/tile.ir4](../../lib/tile.md)

Non-scrolling 8×8 opaque tilemap API with its own 16-entry RGB palette, compatible with sprites.pas and WaitVSync across all targets (hardware tile/character mode where available, bitmap fallback on pixel targets, and glyph mode on text terminals).

- **ClearTiles**(Id: Integer) — Fill the entire tile grid with tile *Id*.
- **DefineTile**(Id: Integer; const Data; Flags: Integer): Boolean — Define opaque 8×8 pixel tile *Id* from 64 bytes at *Data* indexing the active tile palette (`0..15`) with *Flags* (`0` = default, `TileFlagHiRes` = preserve full 8×8 horizontal resolution over extra colors, e.g. forcing hires 8×8 on C64 for custom fonts); copied on call and not retained, and only guaranteed to affect subsequent `DrawTile`/`WriteTiles`/`ClearTiles` calls (no-op returning True on text terminals).
- **DefineTile1**(Id: Integer; const Bits; Fg: Integer): Boolean — Define opaque 8×8 1-bpp tile *Id* from 8 MSB-first row bytes at *Bits* (set bits use tile palette index *Fg*, clear bits use palette slot 0; always hires 8×8 on C64; no-op returning True on text terminals).
- **DefineTileGlyph**(Id: Integer; C0, C1: Char; Fg, Bg: Integer) — Define text-terminal fallback glyph pair (*C0*, *C1*) for tile *Id* using tile palette indices *Fg* and *Bg* (uses *C0* on 1-column/ZX81 screens; no-op on pixel targets).
- **DoneTiles** — Leave tile mode, release tile resources, and restore text mode.
- **DrawTile**(Col, Row, Id: Integer) — Draw tile *Id* at cell (*Col*, *Row*).
- **GetRefreshRate**: Integer — Return the vertical refresh rate in Hz via gfxhz (`0` if WaitVSync is unsupported / no-op).
- **InitTiles** — Enter tile mode, load the default 16-color palette, clear slot 0 to solid palette slot 0, fill slots `1..TileCount - 1` with default placeholders, and clear the screen to slot 0.
- **LoadTileFont**(Dst, First, Count, Fg: Integer) — Load *Count* 8×8 system font glyphs for ASCII *First*..*First + Count - 1* via gfxglyph into tile slots *Dst*..*Dst + Count - 1* in tile palette index *Fg* over palette slot 0 (and register matching text-terminal fallback glyphs).
- **SetTileBorder**(ColorIdx: Integer) — Set hardware border/overscan color to tile palette index *ColorIdx* (`0..15`; no-op if unsupported).
- **SetTilePalette**(const Pal; NColors: Integer) — Set up to 16 tile palette entries from *Pal* (3 × *NColors* unsigned RGB bytes: R, G, B in 0..255; slot 0 is global background, slots 1..2 are C64 shared multicolor registers; copied on call and not retained; configure before `DefineTile`/`DefineTile1`/`LoadTileFont` and redraw to apply changes portably).
- **TileCols**: Integer — Number of tile columns on screen (at least 32).
- **TileCount**: Integer — Number of uniform tile slots available (at least 256; valid IDs are `0..TileCount - 1`).
- **TileFlagHiRes** — Constant (`1`) for `DefineTile` *Flags* requesting full 8×8 horizontal resolution over extra colors.
- **TileRows**: Integer — Number of tile rows on screen (at least 24).
- **WaitVSync** — Wait for the next vertical blanking interval (no-op if unsupported).
- **WriteTiles**(Col, Row: Integer; const Data; Len: Integer) — Draw *Len* unsigned-byte tile IDs from *Data* horizontally starting at cell (*Col*, *Row*), clipping against screen edges.
