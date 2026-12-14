# amiga/exec

[← Library Index](../README.md) · [Target Overview](../../target/amiga/README.md) · Source: [lib/amiga/exec.ir4](../../../lib/amiga/exec.ir4)

Include with `require "amiga/exec.ir4"`.

AmigaOS exec.library bindings

## Bindings

- **exec_abortio** ( ior :a )
- **exec_allocmem** ( bytes :i flags :i -> :a )
- **exec_allocsig** ( sig :i -> :i )
- **exec_availmem** ( flags :i -> :i )
- **exec_base** ( -> :a ) — Return ExecBase pointer (SysBase at $4)
- **exec_cacheclearu** ( )
- **exec_closedev** ( ior :a )
- **exec_closelib** ( lib :a )
- **exec_doio** ( ior :a -> :i )
- **exec_findtask** ( name0 :a -> :a )
- **exec_freemem** ( ptr :a bytes :i )
- **exec_freesig** ( sig :i )
- **exec_getmsg** ( port :a -> :a )
- **exec_opendev** ( name0 :a unit :i ior :a flags :i -> :i )
- **exec_openlib** ( name0 :a ver :i -> :a )
- **exec_putmsg** ( port :a msg :a )
- **exec_rawkeyconv** ( A6 :a A0 :a A1 :a D1 :i A2 :a -> D0 :i )

  console.device RawKeyConvert (A6 = ConsoleDevice)
- **exec_replymsg** ( msg :a )
- **exec_sendio** ( ior :a )
- **exec_setsignal** ( newsig :i mask :i -> :i )
- **exec_signal** ( task :a sigs :i )
- **exec_wait** ( mask :i -> :i )
- **exec_waitio** ( ior :a -> :i )
- **MEMF_CHIP** ( -> :i )
- **MEMF_CLEAR** ( -> :i )
- **MEMF_FAST** ( -> :i )
- **MEMF_PUBLIC** ( -> :i )
- **SIGBREAKF_CTRL_C** ( -> :i )
- **SIGBREAKF_CTRL_D** ( -> :i )
- **SIGBREAKF_CTRL_E** ( -> :i )
- **SIGBREAKF_CTRL_F** ( -> :i )
