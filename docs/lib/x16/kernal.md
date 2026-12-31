# x16/kernal

[← Library Index](../README.md) · [Target Overview](../../target/x16/README.md) · Source: [lib/x16/kernal.ir4](../../../lib/x16/kernal.ir4)

Include with `require "x16/kernal.ir4"`.

Commander X16 KERNAL bindings ($FF5F..$FFF0)

## Bindings

- **kernal_chkin** ( lfn :i -> :i ) — -> CHKIN $FFC6 (0 ok, -1 on C=1)
- **kernal_chrin** ( -> A :i ) — Address `$FFCF`
- **kernal_chrout** ( A :i ) — Address `$FFD2`
- **kernal_ckout** ( lfn :i -> :i ) — -> CKOUT $FFC9 (0 ok, -1 on C=1)
- **kernal_close** ( A :i ) — Address `$FFC3`
- **kernal_clrchn** ( ) — Address `$FFCC`
- **kernal_getin** ( -> A :i ) — Address `$FFE4`
- **kernal_joy_get** ( port :i -> :i )

  JOYSTICK_GET $FF56 -> active-high (byte1<<8)|byte0 or 0
- **kernal_macptr** ( buf :a cnt :i -> :i )

  MACPTR $FF44 (C=0, A=cnt 1..128, X/Y=buf) -> count or -1 Capped at 128 bytes: X16 KERNAL MACPTR treats A=0 as "up to 512 bytes" (unlike MCIOUT where A=0 is 256), so 128 avoids the A=0 special case, prevents overflowing 128/256 B buffers, stays aligned to 512 B SD sectors (4 x 128), and matches x16gs's Bank-0 $0700 bounce buffer.
- **kernal_mciout** ( buf :a cnt :i -> :i )

  MCIOUT $FEB1 (C=0, A=cnt 1..128, X/Y=buf) -> count or -1 Capped at 128 bytes to match kernal_macptr (sector-aligned 4 x 128 = 512 B, no A=0 special case).
- **kernal_mouse_cfg** ( mode :i cols :i rows :i )

  MOUSE_CONFIG $FF68 (A=mode, X=cols, Y=rows)
- **kernal_mouse_get** ( -> :i :i :i )

  MOUSE_GET $FF6B (X=$02 -> ZP $02..$05 = x,y; A = buttons)
- **kernal_mouse_scan** ( ) — Address `$FF71`
- **kernal_open** ( -> :i ) — -> OPEN $FFC0 (0 ok, -1 on C=1)
- **kernal_plot** ( x :i y :i ) — PLOT $FFF0, C=0: X=row, Y=col
- **kernal_plot_get** ( -> :i ) — PLOT $FFF0, C=1 -> X=row, Y=col -> (col<<8)|row
- **kernal_rdtim** ( -> A :i ) — Address `$FFDE`
- **kernal_rdtim32** ( -> :i32 ) — RDTIM $FFDE: A=LSB, X=mid, Y=MSB -> 4-byte :i32
- **kernal_readst** ( -> A :i ) — Address `$FFB7`
- **kernal_screen** ( -> :i ) — SCREEN $FFED: X=cols, Y=rows -> (rows<<8)|cols
- **kernal_screen_mode** ( mode :i ) — SCREEN_MODE $FF5F (C=0, A=mode)
- **kernal_set_charset** ( A :i ) — Address `$FF62`
- **kernal_setlfs** ( lfn :i dev :i sa :i ) — -> SETLFS $FFBA (A=lfn, X=dev, Y=sa)
- **kernal_setnam** ( addr :a len :i ) — -> SETNAM $FFBD (A=len, X=lo, Y=hi)
