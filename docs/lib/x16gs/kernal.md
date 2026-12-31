# x16gs/kernal

[← Library Index](../README.md) · [Target Overview](../../target/x16gs/README.md) · Source: [lib/x16gs/kernal.ir4](../../../lib/x16gs/kernal.ir4)

Include with `require "x16gs/kernal.ir4"`.

Commander X16GS Bank-0 KERNAL trampolines and wrappers

## Bindings

- **kernal_block_io** ( cnt_a :i addr :i -> :i )

  Call Bank-0 KERNAL MACPTR ($FF44) or MCIOUT ($FEB1) on $00:0700..$00:07FF with C=0, A=cnt_a; returns (Y_out << 8) | X_out on C=0, or -1 if Carry=1 (unsupported).
- **kernal_call** ( a_in :i addr :i -> :i )

  Write 10-byte Bank-0 KERNAL trampoline in Golden RAM at $00:0450..$00:0459 (entered via JSL in E=0 so SEC;XCE / CLC;XCE execute with PB = $00; D = $0400 uses $0400..$043F; $0440..$0441 holds entry S; DBR = $07): SEC; XCE; CLI; JSR <addr>; SEI; CLC; XCE; RTL Call with ( a_in :i addr :i -> a_out :i ).
- **kernal_call_xy_out** ( c_in :i x_in :i y_in :i addr :i -> :i )

  Call Bank-0 KERNAL routine at addr with Carry = (c_in != 0), 8-bit X = x_in, 8-bit Y = y_in; returns 16-bit (Y_out << 8) | X_out.
- **kernal_call_xyc** ( a_in :i x_in :i y_in :i addr :i -> :i )

  Call Bank-0 KERNAL routine at addr with 8-bit A, X, Y via $00:0450 trampoline; returns Carry flag (0 = ok, 1 = error).
- **kernal_chkin** ( lfn :i -> :i )
- **kernal_chrin** ( -> :i )
- **kernal_chrout** ( c :i )
- **kernal_ckout** ( lfn :i -> :i )
- **kernal_close** ( lfn :i )
- **kernal_clrchn** ( )
- **kernal_getin** ( -> :i )
- **kernal_joy_get** ( port :i -> :i )

  Calls Bank-0 KERNAL JOYSTICK_GET ($FF56). Returns active-high (byte1 << 8) | byte0, or 0 if not present (Y == $FF).
- **kernal_macptr** ( buf :a cnt :i -> :i )

  Read up to cnt bytes (1..128) via MACPTR ($FF44, C=0) into buf (returns count or -1 on C=1). Capped at 128 bytes: X16 KERNAL MACPTR treats A=0 as "up to 512 bytes" (which would overflow the Bank-0 $00:0700 bounce buffer into $0800), while 128 aligns to 512 B SD sectors (4 x 128) and matches lib/x16/kernal.ir4.
- **kernal_mciout** ( buf :a cnt :i -> :i )

  Write up to cnt bytes (1..128) via MCIOUT ($FEB1, C=0) from buf (returns count or -1 on C=1). Capped at 128 bytes to match kernal_macptr (sector-aligned 4 x 128 = 512 B, fits in $00:0700).
- **kernal_mouse_cfg** ( mode :i cols :i rows :i )

  Call Bank-0 KERNAL MOUSE_CONFIG ($FF68: A = mode, X = width_chars, Y = height_chars).
- **kernal_mouse_get** ( -> :i :i :i )

  Call Bank-0 KERNAL MOUSE_GET ($FF6B, X = $02 -> ZP $02..$05 = x,y; A = buttons).
- **kernal_mouse_scan** ( )
- **kernal_open** ( -> :i )
- **kernal_plot** ( x :i y :i ) — Set KERNAL cursor via PLOT ($FFF0, C=0: X=row, Y=col)
- **kernal_plot_get** ( -> :i )

  Read KERNAL cursor via PLOT ($FFF0, C=1 -> X=row, Y=col -> (col<<8)|row)
- **kernal_rdtim** ( -> :i )
- **kernal_rdtim32** ( -> :i32 )

  RDTIM ($FFDE): returns 24-bit jiffy counter (A=LSB, X=mid, Y=MSB) as 4-byte :i32
- **kernal_readst** ( -> :i )
- **kernal_rtc_i2c** ( val :i reg :i addr :i -> :i )

  I2C RTC helper via Bank-0 KERNAL $FEC6 (i2c_read_byte) / $FEC9 (i2c_write_byte)
- **kernal_screen** ( -> :i ) — Query KERNAL screen size via SCREEN ($FFED: X=cols, Y=rows)
- **kernal_screen_mode** ( mode :i )
- **kernal_set_charset** ( mode :i )
- **kernal_setlfs** ( lfn :i dev :i sa :i )
- **kernal_setnam** ( addr :a len :i )

  Copy name to Bank-0 Golden RAM ($00:0700) so emulation-mode SETNAM can read it
