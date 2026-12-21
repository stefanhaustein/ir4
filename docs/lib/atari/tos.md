# atari/tos

[← Library Index](../README.md) · [Target Overview](../../target/atari/README.md) · Source: [lib/atari/tos.ir4](../../../lib/atari/tos.ir4)

Include with `require "atari/tos.ir4"`.

Atari ST TOS (GEMDOS / BIOS / XBIOS) trap bindings for IR4th

## Bindings

- **tos_bios1w** ( op :i a0 :i -> :i )
- **tos_bios2w** ( op :i a0 :i a1 :i -> :i )
- **tos_gemdos0** ( op :i -> :i )
- **tos_gemdos1l** ( op :i a0 :i -> :i )
- **tos_gemdos1l1w** ( op :i a0 :i a1 :i -> :i )
- **tos_gemdos1l1w1w** ( op :i a0 :i a1 :i a2 :i -> :i )
- **tos_gemdos1w** ( op :i a0 :i -> :i )
- **tos_gemdos1w1l1l** ( op :i a0 :i a1 :i a2 :i -> :i )
- **tos_gemdos1w1l1l1l** ( op :i a0 :i a1 :i a2 :i a3 :i -> :i )
- **tos_gemdos1w1l1l_p** ( op :i a0 :i a1 :i a2 :i -> :i )
- **tos_xbios0** ( op :i -> :i )
- **tos_xbios1l** ( op :i a0 :i -> :i )
- **tos_xbios1w** ( op :i a0 :i -> :i )
- **tos_xbios1w1l** ( op :i a0 :i a1 :i -> :i )
- **tos_xbios1w2l** ( op :i a0 :i a1 :i a2 :i -> :i )
- **tos_xbios2l1w** ( op :i a0 :i a1 :i a2 :i -> :i )
- **tos_xbios2l2w** ( op :i a0 :i a1 :i a2 :i a3 :i -> :i )
- **tos_xbios2w** ( op :i a0 :i a1 :i -> :i )
- **tos_xbios2w1l** ( op :i a0 :i a1 :i a2 :i -> :i )
