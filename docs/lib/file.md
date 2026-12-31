# file

[← Library Index](README.md) · Source: [lib/file.ir4](../../lib/file.ir4)

Sequential file I/O (fallback stubs + convenience wrappers)

## Functions

- **fs_eof** ( -> :i )

- **fs_more** ( -> :i )

- **fs_ok** ( -> :i )

  Status codes returned on top of stack by file operations (< 0 = error): fs_ok   (0): completed normally fs_eof  (1): end of file or directory reached fs_more (2): buffer full, unread bytes remain

- **fsattr_dir** ( -> :i )

- **fsattr_readonly** ( -> :i )

- **fsclose** ( fd :i -> :i )

  Close file descriptor fd; returns 0 on success or < 0 on error

- **fscwd** ( buf :a max :i -> :i :i )

  Copy current working directory path into buf (at most max bytes); returns (len, fs_ok) or (0, -1) on error

- **fsdelete** ( path :a len :i -> :i )

  Delete existing file at (path, len); fails if missing; returns 0 on success or < 0 on error

- **fsdelete0** ( path0 :a -> :i )

  Delete file at NUL-terminated path0; returns 0 on success or < 0 on error

- **fsdirclose** ( dd :i -> :i )

  Close directory descriptor dd; returns 0 on success or < 0 on error

- **fsdiropen** ( path :a len :i -> :i :i )

  Open directory at (path, len) for iteration ("" and "." denote current directory); returns (dd, fs_ok) or (-1, -1) on error

- **fsdiropen0** ( path0 :a -> :i :i )

  Open directory at NUL-terminated path0; returns (dd, fs_ok) or (-1, -1) on error

- **fsdirread** ( dd :i buf :a max :i -> :i :i :i32 :i )

  Read next directory entry into buf (up to max bytes); returns (namelen, flags, size, fs_ok), (0, 0, 0:i32, fs_eof) at end, or (0, 0, 0:i32, -1) on error (including name > max)

- **fsflush** ( fd :i -> :i )

  Flush buffered writes on fd; returns 0 on success or < 0 on error

- **fsgetc** ( fd :i -> :i :i )

  Read a single byte from fd; returns (byte, fs_ok) with 0..255, (0, fs_eof) on EOF, or (0, -1) on error

- **fsgranularity** ( -> :i )

  Byte granularity of fssize (1 on byte-exact filesystems, 128 on CP/M, 254 on C64 1541)
  - *c64:* CBM 1541 DOS reports directory sizes in 254-byte blocks
  - *cpm:* CP/M BDOS stores file lengths in 128-byte records
  - *x16:* CMDR-DOS $=L provides exact 1-byte file sizes
  - *x16gs:* CMDR-DOS $=L provides exact 1-byte file sizes

- **fsmkdir** ( path :a len :i -> :i )

  Create directory at (path, len); returns 0 on success or < 0 on error

- **fsmkdir0** ( path0 :a -> :i )

  Create directory at NUL-terminated path0; returns 0 on success or < 0 on error

- **fsmode_append** ( -> :i )

- **fsmode_read** ( -> :i )

  Open-mode constants for fsopen: fsmode_read      (0): open existing file for reading at offset 0; fail (< 0) if missing fsmode_write     (1): create new file or truncate existing file to 0 bytes for writing (reading may work on some targets, discouraged) fsmode_append    (2): open existing file at EOF for writing (appending), or create if missing (reading may work on some targets, discouraged) fsmode_readwrite (3): open existing file for reading and writing at offset 0; fail (< 0) if missing (sequential-only targets like C64 1541 return < 0)

- **fsmode_readwrite** ( -> :i )

- **fsmode_write** ( -> :i )

- **fsopen** ( path :a len :i mode :i -> :i :i )

  Open file at (path, len) with mode (fsmode_read..fsmode_readwrite); returns (fd, fs_ok) or (-1, -1) on invalid mode / error

- **fsopen0** ( path0 :a mode :i -> :i :i )

  Open NUL-terminated path0 with mode; returns (fd, fs_ok) or (-1, -1) on error

- **fspos** ( fd :i -> :i32 :i )

  Return current 32-bit byte offset in fd as (pos, fs_ok) or (0:i32, -1) on error

- **fsputc** ( fd :i c :i -> :i )

  Write a single byte c to fd; returns 0 on success or < 0 on error

- **fsread** ( fd :i buf :a len :i -> :i :i )

  Read up to len bytes from fd into buf; returns (n, fs_ok) on read (n > 0 or len = 0), (0, fs_eof) at EOF, or (0, -1) on error

- **fsreaduntil** ( fd :i buf :a max :i delim :i -> :i :i )

  Read bytes from fd into buf (at most max bytes) until byte delim (0..255), max bytes, or EOF. Returns (len, status) with status on top of stack: (len, fs_ok)   — delim found and consumed (not stored in buf); 0 <= len <= max (max, fs_more) — max bytes stored without hitting delim; remaining bytes stay unread in fd (len, fs_eof)  — EOF before delim (len = 0 on immediate EOF, len > 0 on trailing chunk) (0, -1)        — error (invalid fd, write-only mode, max <= 0, or OS read error)

- **fsrename** ( oldp :a oldlen :i newp :a newlen :i -> :i )

  Rename file from (oldp, oldlen) to (newp, newlen); fails if source missing or target exists; returns 0 on success or < 0 on error

- **fsrename0** ( old0 :a new0 :a -> :i )

  Rename NUL-terminated old0 to NUL-terminated new0; returns 0 on success or < 0 on error

- **fsrmdir** ( path :a len :i -> :i )

  Remove empty directory at (path, len); returns 0 on success or < 0 on error

- **fsrmdir0** ( path0 :a -> :i )

  Remove empty directory at NUL-terminated path0; returns 0 on success or < 0 on error

- **fsseek** ( fd :i pos :i32 -> :i )

  Seek fd to 32-bit byte offset pos >= 0 from start (portable within 0..fssize; past-EOF is target-dependent; sequential-only targets like C64 succeed only when pos equals fspos); returns 0 on success or < 0 on error

- **fssize** ( fd :i -> :i32 :i )

  Return total 32-bit size of open fd in bytes (rounded up to fsgranularity bytes on block-based targets) as (size, fs_ok) or (0:i32, -1) on error

- **fsstat** ( path :a len :i -> :i32 :i32 :i )

  Stat file at (path, len); returns (size, mtime, fs_ok) or (0:i32, 0:i32, -1) on error; mtime = 0 when modification times are unavailable on the target

- **fsstat0** ( path0 :a -> :i32 :i32 :i )

  Stat NUL-terminated path0; returns (size, mtime, fs_ok) or (0:i32, 0:i32, -1) on error

- **fswrite** ( fd :i buf :a len :i -> :i :i )

  Write len bytes from buf to fd; returns (n, fs_ok) on success or (n, -1) on error / short write

## Platform Specifics

### agon

Agon Light MOS file I/O (8 open file slots via RST.LIL $08)

### amiga

AmigaOS dos.library file and directory I/O for IR4th

### arm64

File I/O via C stdio

### atari

Atari ST GEMDOS sequential file I/O for IR4th

### bc32

Web VM virtual filesystem I/O

### c64

Commodore 64 KERNAL / 1541 sequential file & directory I/O

### cpm

CP/M BDOS random/sequential file I/O (4 static FCB + 128-byte slots)

### msx2

MSX-DOS 2 native file handle & directory I/O (BDOS $40..$59)

### msx2_24

MSX2 24-bit MSX-DOS 2 BDOS file-handle & directory overrides

### x16

Commander X16 KERNAL / CMDR-DOS file & directory I/O

### x16gs

Commander X16GS KERNAL / CMDR-DOS file & directory I/O

### zxnext

ZX Spectrum Next ESXDOS / NextZXOS (RST $08) file & directory I/O

### zxnext_24

ZX Spectrum Next 24-bit ESXDOS banking & materialization overrides
