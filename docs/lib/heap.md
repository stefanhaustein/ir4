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

- **heapreset** ( ) — Reset the heap to empty (invalidates all prior allocations)
- **heaptail** ( -> :i32 )

  Return unallocated bytes between __heap_ptr and __heap_end (O(1) watermark)
