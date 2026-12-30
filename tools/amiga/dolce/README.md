# Amiga `dolce` — Native Intuition IDE Launcher & Console Host

`tools/amiga/dolce` builds the official Amiga `C:dolce` (`build/amiga/dolce`) — a standalone, ROM-only Amiga Intuition + `graphics.library` console host and IDE orchestrator for PASTA/80 (`pano`, `pasta80`, `ir4c`, and compiled user programs).

## Architecture

1. **Direct `RastPort` terminal renderer:** Opens a single Intuition `Window` (snapped to character-cell multiples via `SizeWindow`) and renders a 77×29 (resizable up to 128×64) character/attribute grid directly into `Window->RPort` via ROM-resident `graphics.library` (`Move`, `Text`, `RectFill`, `SetAPen`, `SetBPen`, `SetDrMd`), with unchanged-cell skipping, `COMPLEMENT` XOR cursor hide/show, and `IDCMP_NEWSIZE` repainting. `console.device` is opened headless (`CONU_LIBRARY = -1`) solely for `RawKeyConvert` keymap translation of `IDCMP_RAWKEY`.
2. **Integrated `PANO.TMP` IDE loop:** Runs `C:pano --ide --hybrid [file]` -> `C:pasta80` -> `C:ir4c` -> compiled executable directly without an intermediate launcher process, using a `CreateNewProc` (`NP_Cli = DOSTRUE`, `NIL:` streams, 64 KB `cli_DefaultStack`) worker while the main thread services Intuition `IDCMP` and `DosPacket`s.
3. **Dynamic OSC 777 pull-down menus & OSC 2 window titles:**
   - `ESC ] 777 ; M|<menu>|<mod><key>:<label>|... ESC \` registers a native Intuition `Menu` and its `MenuItem` list (2-byte aligned for 68k AmigaOS), injecting `key & 0x1F` for `^` items and `ESC <mod> <key>` for non-Ctrl items (`.N`, `.A`, `.M`).
   - `ESC ] 777 ; C ESC \` clears the menu strip (`ClearMenuStrip`).
   - `ESC ] 2 ; <title> ESC \` updates the Intuition window title bar (`SetWindowTitles`).
4. **ROM-only dependencies:** Uses only ROM-resident `exec.library`, `dos.library`, `intuition.library`, `graphics.library`, headless `console.device` (`CONU_LIBRARY`), and `timer.device` (no Workbench `LIBS:` or `DEVS:` disk required).

## Usage

- Launch IDE:
  `C:dolce`
  `C:dolce examples/graphics/boing.pas`
  `C:dolce --wait examples/graphics/boing.pas`
- Run an arbitrary CLI command inside the console window:
  `C:dolce -c "Echo hello"`

## Build

`make amiga` builds both `build/amiga/ir4c` and `build/amiga/dolce`.
