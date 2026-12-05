/* i4o.h - .i4o compiled unit object format reader/writer */
#ifndef I4O_H
#define I4O_H

#include "internal.h"

#define I4O_MAGIC   "I4O\0"
#define I4O_VERSION 1U

typedef enum {
    I4O_OK = 0,
    I4O_ERR_IO,
    I4O_ERR_FORMAT,
    I4O_ERR_VERSION,
    I4O_ERR_TARGET,
    I4O_ERR_STALE
} I4oStatus;

typedef struct {
    u32 version;
    u32 flags;
    u32 base_addr;
    u32 code_len;
    const char *target_name;
    const char *platform_name;
} I4oHeader;

typedef struct {
    const char *path;
    u32 file_size;
    u32 mtime_lo;
    u32 mtime_hi;
} I4oSrcStat;

/* Query file size and mtime (0/0 when unavailable on the host). Returns 0 on success, -1 on error. */
int i4o_stat_file(const char *path, u32 *size_out, u32 *mtime_lo_out, u32 *mtime_hi_out);

/* Write IrUnit (interface/link metadata) and CompiledUnit (with raw code at end) to path.
 * If code_file_off_out != NULL, stores the file offset where the raw code blob starts. */
I4oStatus i4o_write(const char *path, const I4oHeader *hdr, const IrUnit *ir,
                    const CompiledUnit *cu, const I4oSrcStat *src_stats, size_t src_stats_len,
                    long *code_file_off_out);

/* Read a .i4o file into ir and cu (both zero-initialized by i4o_read).
 * - If expected != NULL, verifies target_name, platform_name, and base_addr.
 * - If check_fresh != 0, verifies every recorded source file's (size, mtime) with stat().
 * - If load_code != 0, loads cu->cb.code into memory; otherwise leaves cu->cb.code == NULL
 *   and sets *code_file_off_out (when non-NULL) to the file offset of the raw code blob. */
I4oStatus i4o_read(const char *path, const I4oHeader *expected, int check_fresh, int load_code,
                   IrUnit *ir, CompiledUnit *cu, long *code_file_off_out);

/* Free all allocations inside an IrUnit and CompiledUnit populated by i4o_read. */
void i4o_free_unit(IrUnit *ir, CompiledUnit *cu);

#endif /* I4O_H */
