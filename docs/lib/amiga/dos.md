# amiga/dos

[← Library Index](../README.md) · [Target Overview](../../target/amiga/README.md) · Source: [lib/amiga/dos.ir4](../../../lib/amiga/dos.ir4)

Include with `require "amiga/dos.ir4"`.

AmigaOS dos.library bindings

## Bindings

- **dos_allocdosobj** ( objtype :i tags :a -> :a )
- **dos_base** ( -> :a )
- **dos_close** ( fh :i -> :i )
- **dos_createdir** ( name0 :a -> :i )
- **dos_createnewproc** ( tags :a -> :a )
- **dos_currentdir** ( lock :i -> :i )
- **dos_datestamp** ( ds :a -> :i )
- **dos_delay** ( ticks :i )
- **dos_delete** ( name0 :a -> :i )
- **dos_duplock** ( lock :i -> :i )
- **dos_examine** ( lock :i fib :a -> :i )
- **dos_exnext** ( lock :i fib :a -> :i )
- **dos_flush** ( fh :i -> :i )
- **dos_freedosobj** ( objtype :i ptr :a )
- **dos_getcwdname** ( buf :a len :i -> :i )
- **dos_getprogname** ( buf :a len :i -> :i )
- **dos_getvar** ( name0 :a buf :a size :i flags :i -> :i )
- **dos_input** ( -> :a )
- **dos_ioerr** ( -> :i )
- **dos_isinteractive** ( fh :i -> :i )
- **dos_lock** ( name0 :a mode :i -> :i )
- **dos_open** ( name0 :a mode :i -> :i )
- **dos_output** ( -> :a )
- **dos_read** ( fh :i buf :a len :i -> :i )
- **dos_rename** ( old0 :a new0 :a -> :i )
- **dos_seek** ( fh :i pos :i mode :i -> :i )
- **dos_setmode** ( fh :i mode :i -> :i )
- **dos_systemtags** ( cmd0 :a tags :a -> :i )
- **dos_unlock** ( lock :i )
- **dos_waitforchar** ( fh :i timeout :i -> :i )
- **dos_write** ( fh :i buf :a len :i -> :i )
- **MODE_NEWFILE** ( -> :i )
- **MODE_OLDFILE** ( -> :i )
- **MODE_READWRITE** ( -> :i )
- **OFFSET_BEGINNING** ( -> :i )
- **OFFSET_CURRENT** ( -> :i )
- **OFFSET_END** ( -> :i )
