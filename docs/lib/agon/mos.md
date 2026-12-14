# agon/mos

[← Library Index](../README.md) · [Target Overview](../../target/agon/README.md) · Source: [lib/agon/mos.ir4](../../../lib/agon/mos.ir4)

Include with `require "agon/mos.ir4"`.

Agon Light MOS and FatFS bindings (RST.LIL $08 / $18)

## Bindings

- **ffs_dclose** ( dir :a -> :i ) — MOS $92: HL=dir -> A=FRESULT
- **ffs_dopen** ( dir :a path0 :a -> :i ) — MOS $91: HL=dir, DE=path0 -> A=FRESULT
- **ffs_dread** ( dir :a filinfo :a -> :i ) — MOS $93: HL=dir, DE=filinfo -> A=FRESULT
- **ffs_getcwd** ( buf :a max :i -> :i ) — MOS $9E: HL=buf, BC=max -> A=FRESULT
- **ffs_stat** ( filinfo :a path0 :a -> :i ) — MOS $96: HL=filinfo, DE=path0 -> A=FRESULT
- **mos_del** ( path0 :a -> :i ) — MOS $05: HL=path0 -> A=status (0=ok)
- **mos_fclose** ( handle :i -> :i ) — MOS $0B: C=handle -> A=remaining open handles
- **mos_flseek** ( handle :i pos :i -> :i ) — MOS $1C: C=handle, HLU=pos, E=0 -> A=status
- **mos_fopen** ( path0 :a mode :i -> :i ) — MOS $0A: HL=path0, C=mode -> A=handle (0=err)
- **mos_fread** ( handle :i buf :a count :i -> :i )

  MOS $1A: C=handle, HL=buf, DE=count -> DE=read
- **mos_fwrite** ( handle :i buf :a count :i -> :i )

  MOS $1B: C=handle, HL=buf, DE=count -> DE=written
- **mos_getfil** ( handle :i -> :a ) — MOS $19: C=handle -> HLU=FIL*
- **mos_kbmap** ( -> :a )

  MOS $1E (mos_getkbmap) -> IXU = pointer to 32-byte live virtual key bitmap
- **mos_mkdir** ( path0 :a -> :i ) — MOS $07: HL=path0 -> A=status (0=ok)
- **mos_oscli** ( cmd0 :a -> :i )

  MOS $10 (mos_oscli) in ADL=1 with NUL-terminated command string
- **mos_puts** ( s :a len :i ) — MOS RST.LIL $18 (mos_puts): HL = buf, BC = len (> 0)
- **mos_ren** ( old0 :a new0 :a -> :i ) — MOS $06: HL=old0, DE=new0 -> A=status (0=ok)
- **mos_sysvars** ( -> :a ) — MOS $08: returns IX -> HLU
