# c64/kernal

[← Library Index](../README.md) · [Target Overview](../../target/c64/README.md) · Source: [lib/c64/kernal.ir4](../../../lib/c64/kernal.ir4)

Include with `require "c64/kernal.ir4"`.

Commodore 64 KERNAL API bindings

## Bindings

- **kernal_chkin** ( lfn :i -> :i ) — -> CHKIN $FFC6 (0 ok, -1 on C=1)
- **kernal_chrin** ( -> A :i ) — Address `0xFFCF`
- **kernal_chrout** ( A :i ) — Address `0xFFD2`
- **kernal_ckout** ( lfn :i -> :i ) — -> CKOUT $FFC9 (0 ok, -1 on C=1)
- **kernal_close** ( A :i ) — Address `0xFFC3`
- **kernal_clrchn** ( ) — Address `0xFFCC`
- **kernal_getin** ( -> A :i ) — Address `0xFFE4`
- **kernal_open** ( -> :i ) — -> OPEN $FFC0 (0 ok, -1 on C=1)
- **kernal_plot** ( x :i y :i ) — Set KERNAL cursor via PLOT ($FFF0, C=0: X=row, Y=col).
- **kernal_plot_get** ( -> :i )

  Read KERNAL cursor via PLOT ($FFF0, C=1 -> X=row, Y=col -> (col<<8)|row).
- **kernal_rdtim32** ( -> :i32 ) — RDTIM $FFDE: A=LSB, X=mid, Y=MSB -> 4-byte :i32
- **kernal_readst** ( -> A :i ) — Address `0xFFB7`
- **kernal_screen** ( -> :i ) — Query KERNAL screen size via SCREEN ($FFED: X=cols, Y=rows)
- **kernal_setlfs** ( lfn :i dev :i sa :i ) — -> SETLFS $FFBA (A=lfn, X=dev, Y=sa)
- **kernal_setnam** ( addr :a len :i ) — -> SETNAM $FFBD (A=len, X=lo, Y=hi)
