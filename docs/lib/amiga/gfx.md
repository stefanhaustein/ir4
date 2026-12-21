# amiga/gfx

[← Library Index](../README.md) · [Target Overview](../../target/amiga/README.md) · Source: [lib/amiga/gfx.ir4](../../../lib/amiga/gfx.ir4)

Include with `require "amiga/gfx.ir4"`.

AmigaOS graphics.library bindings

## Bindings

- **gfx_base** ( -> :a )
- **gfx_draw** ( rp :a x :i y :i )
- **gfx_initbitmap** ( bm :a depth :i w :i h :i )
- **gfx_initrastport** ( rp :a )
- **gfx_loadview** ( view :a )
- **gfx_move** ( rp :a x :i y :i )
- **gfx_readpixel** ( rp :a x :i y :i -> :i )
- **gfx_rectfill** ( rp :a x1 :i y1 :i x2 :i y2 :i )
- **gfx_scrollraster** ( rp :a dx :i dy :i xmin :i ymin :i xmax :i ymax :i )
- **gfx_setapen** ( rp :a pen :i )
- **gfx_setbpen** ( rp :a pen :i )
- **gfx_setdrmd** ( rp :a mode :i )
- **gfx_text** ( rp :a s :a count :i )
- **gfx_waittof** ( )
