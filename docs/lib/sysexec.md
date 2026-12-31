# sysexec

[← Library Index](README.md) · Source: [lib/sysexec.ir4](../../lib/sysexec.ir4)

Synchronous child process execution

## Functions

- **sysexec** ( prog :a plen :i args :a alen :i -> :i )

  Execute program *prog* (*plen* bytes) with argument string *args* (*alen* bytes). Returns child exit code (>= 0) on success, or < 0 if unsupported or launch failed.

- **sysexec0** ( prog0 :a args0 :a -> :i )

  Execute NUL-terminated program *prog0* with NUL-terminated argument string *args0*.

## Platform Specifics

### agon

Agon MOS synchronous child execution

### amiga

AmigaOS dos.library synchronous child execution

### arm64

macOS ARM64 synchronous child process execution

### atari

Atari ST GEMDOS synchronous child execution (Pexec $4B)

### bc32

Web VM synchronous child execution

### msx2_24

lib/msx2/sysexec.ir4 - MSX2 / MSX-DOS 2 synchronous .COM child execution via _FORK/_DEFAB/_JOIN

### x16gs

Commander X16GS resident Bank $F0 child execution

### zxnext_24

lib/zxnext/sysexec.ir4 - ZX Spectrum Next in-RAM .nex child execution with high-page parent snapshot
