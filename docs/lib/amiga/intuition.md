# amiga/intuition

[← Library Index](../README.md) · [Target Overview](../../target/amiga/README.md) · Source: [lib/amiga/intuition.ir4](../../../lib/amiga/intuition.ir4)

Include with `require "amiga/intuition.ir4"`.

AmigaOS intuition.library bindings

## Bindings

- **IDCMP_CLOSEWINDOW** ( -> :i )
- **IDCMP_GADGETUP** ( -> :i )
- **IDCMP_MENUPICK** ( -> :i )
- **IDCMP_MOUSEBUTTONS** ( -> :i )
- **IDCMP_MOUSEMOVE** ( -> :i )
- **IDCMP_NEWSIZE** ( -> :i )
- **IDCMP_RAWKEY** ( -> :i )
- **IDCMP_REFRESHWINDOW** ( -> :i )
- **IDCMP_VANILLAKEY** ( -> :i )
- **int_activatewin** ( win :a )
- **int_addgadget** ( win :a gad :a pos :i -> :i )
- **int_base** ( -> :a )
- **int_closewin** ( win :a )
- **int_clrmenu** ( win :a )
- **int_openwin** ( nw :a -> :a )
- **int_refreshframe** ( win :a )
- **int_refreshgads** ( gads :a win :a req :a )
- **int_removegad** ( win :a gad :a -> :i )
- **int_rethinkdisplay** ( )
- **int_setmenu** ( win :a menu :a -> :i )
- **int_setwintitles** ( win :a wtitle :a stitle :a )
- **int_sizewin** ( win :a dx :i dy :i )
- **int_wintofront** ( win :a )
- **WFLG_ACTIVATE** ( -> :i )
- **WFLG_CLOSEGADGET** ( -> :i )
- **WFLG_DEPTHGADGET** ( -> :i )
- **WFLG_DRAGBAR** ( -> :i )
- **WFLG_GIMMEZEROZERO** ( -> :i )
- **WFLG_SIZEGADGET** ( -> :i )
- **WFLG_SMART_REFRESH** ( -> :i )
