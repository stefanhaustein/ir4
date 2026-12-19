# heap

[← Library Index](README.md) · Source: [lib/heap.ir4](../../lib/heap.ir4)

First-fit dynamic memory allocator starting at __heap_start

## Functions

- **heapalloc** ( bytes :i32 -> :a )

  Allocate at least *bytes* bytes on the heap; returns block address or 0 on OOM

- **heapfree** ( p :a )

  Free block *p* previously returned by heapalloc (coalesces adjacent free blocks)

- **heapinfo** ( -> :i32 :i32 )

  Return ( total_free max_block ) in bytes by walking __heap_free once

- **heaprealloc** ( p :a bytes :i32 -> :a )

  Resize heap block *p* to *bytes*, growing/shrinking in place when possible

- **heapreset** ( ) — Reset the heap to empty (invalidates all prior allocations)
  - *amiga:* Unlink and free all blocks still tracked in __ami_heap_head

- **heaptail** ( -> :i32 )

  Return unallocated bytes between __heap_ptr and __heap_end (O(1) watermark)

## Platform Specifics

### amiga

AmigaOS exec.library dynamic heap (AllocMem / FreeMem / AvailMem) for IR4th

### atari

Atari ST GEMDOS arena sub-allocator (chunked Malloc / Mfree) for IR4th
