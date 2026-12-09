/* i4o.h - .i4o compiled unit object format reader/writer */
#ifndef I4O_H
#define I4O_H

#include "internal.h"

#define I4O_MAGIC   "I4O\0"

typedef enum {
    I4O_OK = 0,
    I4O_ERR_IO,
    I4O_ERR_FORMAT,
    I4O_ERR_VERSION,
    I4O_ERR_TARGET,
    I4O_ERR_STALE
} I4oStatus;

typedef struct {
    u32 flags;
    u32 base_addr;
    u32 code_len;
    u16 self_uid;
    const char *target_name;
    const char *platform_name;
} I4oHeader;

typedef struct {
    const char *path;
    u32 file_size;
    u32 mtime_lo;
    u32 mtime_hi;
} I4oSrcStat;

typedef struct {
    u16 saved_uid;
    u32 iface_hash;
    char *path;
} I4oDep;

typedef struct {
    FILE *fp;
    long fn_sigs_off;
    long code_off;
    long data_off;
    long secs_off;
    u16 target_len;
    u16 plat_len;
    u32 src_count;
    u32 dep_count;
} I4oWriter;

/* Compute a non-zero 32-bit shift/xor fingerprint over a unit's exported ABI
 * (non-import function indices/signatures/flags, named buffers/offsets, and named constants). */
u32 i4o_compute_iface_hash(const IrUnit *ir);

/* Query file size and mtime (0/0 when unavailable on the host). Returns 0 on success, -1 on error. */
int i4o_stat_file(const char *path, u32 *size_out, u32 *mtime_lo_out, u32 *mtime_hi_out);

/* Streaming .i4o writer:
 * 1. i4o_begin_write opens path, writes placeholder header + compile-time interface,
 *    and leaves w->fp positioned at w->code_off for per-function [code_i, relocs_i] writes.
 * 2. i4o_end_write appends init_data/data_init_relocs, fwd_calls, secs/ext_names,
 *    rewrites fn_sigs, patches I4oDiskHdr at offset 0, and closes w->fp. */
I4oStatus i4o_begin_write(I4oWriter *w, const char *path, const I4oHeader *hdr, const IrUnit *ir,
                          const I4oSrcStat *src_stats, size_t src_stats_len, const I4oDep *deps,
                          size_t deps_len);
I4oStatus i4o_end_write(I4oWriter *w, const I4oHeader *hdr, const IrUnit *ir);

/* Write IrUnit (interface + interleaved [code_i, relocs_i] + link metadata) to path. */
I4oStatus i4o_write(const char *path, const I4oHeader *hdr, const IrUnit *ir,
                    const I4oSrcStat *src_stats, size_t src_stats_len, const I4oDep *deps,
                    size_t deps_len, long *code_file_off_out);

/* Read a .i4o file into ir (zero-initialized by i4o_read).
 * - If expected != NULL, verifies target_name, platform_name, and base_addr.
 * - If expected_root != NULL, verifies src_stats[0].path matches expected_root.
 * - If check_fresh != 0, verifies every recorded source file's (size, mtime) with stat().
 * - If load_code != 0, loads ir->cb.code, relocs, secs, data, and fwd_calls into memory;
 *   otherwise stops after the compile-time interface and records sub-block file offsets.
 * - If deps_out != NULL, returns the saved dependency (saved_uid, path) list (free with i4o_free_deps). */
I4oStatus i4o_read(const char *path, const I4oHeader *expected, const char *expected_root,
                   int check_fresh, int load_code, IrUnit *ir, long *code_file_off_out,
                   u16 *self_uid_out, I4oDep **deps_out, size_t *deps_len_out);

/* Free all allocations inside an IrUnit populated by i4o_read. */
void i4o_free_unit(IrUnit *ir);
void i4o_free_deps(I4oDep *deps, size_t deps_len);

/* Load link-payload sub-blocks on demand from cb->code_path (applying unit_remap if set). */
int i4o_load_unit_data(CbUnitCode *cb);
int i4o_load_unit_secs(CbUnitCode *cb);

#endif /* I4O_H */
