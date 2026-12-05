/* i4o.c - .i4o compiled unit object format reader/writer */
#include "i4o.h"

#if defined(__unix__) || defined(__APPLE__)
#include <sys/stat.h>
#endif

static int wr_bytes(FILE *fp, const void *buf, size_t n) {
    if (n == 0)
        return 0;
    return fwrite(buf, 1, n, fp) == n ? 0 : -1;
}

static int wr_u8(FILE *fp, u8 v) { return wr_bytes(fp, &v, 1); }

static int wr_u16(FILE *fp, u16 v) {
    u8 b[2];
    b[0] = (u8)(v & 0xFFU);
    b[1] = (u8)((v >> 8) & 0xFFU);
    return wr_bytes(fp, b, 2);
}

static int wr_u32(FILE *fp, u32 v) {
    u8 b[4];
    b[0] = (u8)(v & 0xFFUL);
    b[1] = (u8)((v >> 8) & 0xFFUL);
    b[2] = (u8)((v >> 16) & 0xFFUL);
    b[3] = (u8)((v >> 24) & 0xFFUL);
    return wr_bytes(fp, b, 4);
}

static int wr_i32(FILE *fp, i32 v) { return wr_u32(fp, (u32)v); }

static int wr_f64(FILE *fp, double v) {
    u8 b[8];
    memcpy(b, &v, 8);
    return wr_bytes(fp, b, 8);
}

static int wr_str16(FILE *fp, const char *s) {
    size_t len = s ? strlen(s) : 0;
    if (len > 0xFFFFU)
        return -1;
    if (wr_u16(fp, (u16)len) != 0)
        return -1;
    return wr_bytes(fp, s, len);
}

static int rd_bytes(FILE *fp, void *buf, size_t n) {
    if (n == 0)
        return 0;
    return fread(buf, 1, n, fp) == n ? 0 : -1;
}

static int rd_u8(FILE *fp, u8 *out) { return rd_bytes(fp, out, 1); }

static int rd_u16(FILE *fp, u16 *out) {
    u8 b[2];
    if (rd_bytes(fp, b, 2) != 0)
        return -1;
    *out = (u16)((u16)b[0] | ((u16)b[1] << 8));
    return 0;
}

static int rd_u32(FILE *fp, u32 *out) {
    u8 b[4];
    if (rd_bytes(fp, b, 4) != 0)
        return -1;
    *out = (u32)b[0] | ((u32)b[1] << 8) | ((u32)b[2] << 16) | ((u32)b[3] << 24);
    return 0;
}

static int rd_i32(FILE *fp, i32 *out) {
    u32 u;
    if (rd_u32(fp, &u) != 0)
        return -1;
    *out = (i32)u;
    return 0;
}

static int rd_f64(FILE *fp, double *out) {
    u8 b[8];
    if (rd_bytes(fp, b, 8) != 0)
        return -1;
    memcpy(out, b, 8);
    return 0;
}

static char *rd_str16_alloc(FILE *fp, u16 *len_out) {
    u16 len;
    char *s;
    if (rd_u16(fp, &len) != 0)
        return NULL;
    s = (char *)malloc((size_t)len + 1);
    if (!s)
        return NULL;
    if (rd_bytes(fp, s, len) != 0) {
        free(s);
        return NULL;
    }
    s[len] = '\0';
    if (len_out)
        *len_out = len;
    return s;
}

static void *alloc_array(size_t count, size_t elem_size) {
    if (count == 0)
        return NULL;
    return calloc(count, elem_size);
}

static int rd_alloc_array(FILE *fp, size_t elem_size, void **out, u32 *len_out) {
    u32 len;
    void *p;
    if (rd_u32(fp, &len) != 0)
        return -1;
    p = alloc_array(len, elem_size);
    if (len > 0 && !p)
        return -1;
    *out = p;
    *len_out = len;
    return 0;
}

static size_t unpack_data_off(u32 v) {
    return (v == 0xFFFFFFFFUL) ? CB_HEAP_START_OFF : (size_t)v;
}

int i4o_stat_file(const char *path, u32 *size_out, u32 *mtime_lo_out, u32 *mtime_hi_out) {
#if defined(__unix__) || defined(__APPLE__)
    struct stat st;
    if (!path || stat(path, &st) != 0)
        return -1;
    if (size_out)
        *size_out = (u32)st.st_size;
    if (mtime_lo_out)
        *mtime_lo_out = (u32)st.st_mtime;
    if (mtime_hi_out)
        *mtime_hi_out = (sizeof(st.st_mtime) > 4) ? (u32)((unsigned long)st.st_mtime >> 32) : 0U;
    return 0;
#else
    FILE *fp;
    long sz;
    if (!path)
        return -1;
    fp = fopen(path, "rb");
    if (!fp)
        return -1;
    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        return -1;
    }
    sz = ftell(fp);
    fclose(fp);
    if (sz < 0)
        return -1;
    if (size_out)
        *size_out = (u32)sz;
    if (mtime_lo_out)
        *mtime_lo_out = 0;
    if (mtime_hi_out)
        *mtime_hi_out = 0;
    return 0;
#endif
}

static int write_u32_vec(FILE *fp, const u32 *data, size_t len) {
    size_t i;
    if (wr_u32(fp, (u32)len) != 0)
        return -1;
    for (i = 0; i < len; i++) {
        if (wr_u32(fp, data[i]) != 0)
            return -1;
    }
    return 0;
}

static int write_size_vec_as_u32(FILE *fp, const size_t *data, size_t len) {
    size_t i;
    if (wr_u32(fp, (u32)len) != 0)
        return -1;
    for (i = 0; i < len; i++) {
        if (wr_u32(fp, (u32)data[i]) != 0)
            return -1;
    }
    return 0;
}

static int write_byte_blob(FILE *fp, const u8 *data, size_t len) {
    if (wr_u32(fp, (u32)len) != 0)
        return -1;
    return wr_bytes(fp, data, len);
}

static int write_ir_unit(FILE *fp, const IrUnit *ir) {
    size_t i;
    if (wr_u32(fp, (u32)ir->fn_sigs.len) != 0)
        return -1;
    for (i = 0; i < ir->fn_sigs.len; i++) {
        const FnSig *s = &ir->fn_sigs.data[i];
        if (wr_u32(fp, s->name_off) != 0 || wr_u32(fp, (u32)s->addr) != 0 ||
            wr_u32(fp, s->type_off) != 0 || wr_u32(fp, s->ext_off) != 0 ||
            wr_u8(fp, s->flags) != 0 || wr_u8(fp, s->req_rank) != 0 ||
            wr_u16(fp, s->req_group) != 0 || wr_u16(fp, s->bank) != 0 ||
            wr_u16(fp, s->import_unit) != 0 || wr_u32(fp, s->import_idx) != 0 ||
            wr_u8(fp, s->in_cnt) != 0 || wr_u8(fp, s->out_cnt) != 0)
            return -1;
    }
    if (write_size_vec_as_u32(fp, ir->init_fns.data, ir->init_fns.len) != 0)
        return -1;
    if (write_size_vec_as_u32(fp, ir->cleanup_fns.data, ir->cleanup_fns.len) != 0)
        return -1;
    if (wr_u32(fp, (u32)ir->cleanup_dispatch_idx) != 0)
        return -1;
    if (wr_u32(fp, (u32)ir->buffers.len) != 0)
        return -1;
    for (i = 0; i < ir->buffers.len; i++) {
        const BufferSym *b = &ir->buffers.data[i];
        if (wr_u32(fp, b->name_off) != 0 || wr_u32(fp, (u32)b->offset) != 0 ||
            wr_u8(fp, (u8)b->type) != 0 || wr_u8(fp, b->is_bss) != 0)
            return -1;
    }
    if (wr_u32(fp, (u32)ir->consts.len) != 0)
        return -1;
    for (i = 0; i < ir->consts.len; i++) {
        const ConstSym *c = &ir->consts.data[i];
        if (wr_u32(fp, c->name_off) != 0 || wr_u8(fp, (u8)c->type) != 0 ||
            wr_i32(fp, c->w_val) != 0 || wr_u32(fp, c->a_val) != 0 ||
            wr_f64(fp, c->f_val) != 0 || wr_u16(fp, c->req_group) != 0 ||
            wr_u8(fp, c->req_rank) != 0 || wr_u8(fp, c->is_default) != 0)
            return -1;
    }
    if (write_byte_blob(fp, ir->type_pool.data, ir->type_pool.len) != 0)
        return -1;
    if (write_byte_blob(fp, ir->str_pool.data, ir->str_pool.len) != 0)
        return -1;
    if (write_u32_vec(fp, ir->ext_pool.data, ir->ext_pool.len) != 0)
        return -1;
    if (write_u32_vec(fp, ir->src_paths.data, ir->src_paths.len) != 0)
        return -1;
    return 0;
}

static int write_compiled_unit(FILE *fp, const IrUnit *ir, const CompiledUnit *cu) {
    size_t i;
    size_t num_fns = ir->fn_sigs.len;
    const CbUnitCode *cb = &cu->cb;

    for (i = 0; i < num_fns; i++) {
        if (wr_u32(fp, cu->fn_sec_id[i]) != 0)
            return -1;
    }
    if (wr_bytes(fp, cu->fn_is_code, num_fns) != 0)
        return -1;
    if (wr_bytes(fp, cu->fn_does_icall, num_fns) != 0)
        return -1;

    if (wr_u32(fp, (u32)cu->fwd_calls_len) != 0)
        return -1;
    for (i = 0; i < cu->fwd_calls_len; i++) {
        const UnitFwdCall *fc = &cu->fwd_calls[i];
        if (wr_u16(fp, fc->target_unit) != 0 || wr_u32(fp, fc->target_fn) != 0 ||
            wr_u32(fp, fc->sec_id) != 0 || wr_u32(fp, (u32)fc->call_pc) != 0 ||
            wr_u32(fp, (u32)fc->call_addr) != 0 || wr_u8(fp, fc->is_fn_ptr) != 0)
            return -1;
    }

    if (wr_u32(fp, (u32)cb->bss_len) != 0 || wr_u8(fp, cb->init_align) != 0 ||
        wr_u8(fp, cb->bss_align) != 0)
        return -1;

    if (wr_u32(fp, (u32)cb->secs_len) != 0)
        return -1;
    for (i = 0; i < cb->secs_len; i++) {
        const CbCodeSec *s = &cb->secs[i];
        if (wr_u32(fp, (u32)s->start_pc) != 0 || wr_u32(fp, (u32)s->start_addr) != 0 ||
            wr_u32(fp, (u32)s->len) != 0)
            return -1;
    }

    if (wr_u32(fp, (u32)cb->relocs_len) != 0)
        return -1;
    for (i = 0; i < cb->relocs_len; i++) {
        const CbDataReloc *r = &cb->relocs[i];
        if (wr_u8(fp, r->split) != 0 || wr_u8(fp, r->width) != 0 ||
            wr_u8(fp, r->rel_kind) != 0 || wr_u8(fp, r->target_region) != 0 ||
            wr_u16(fp, r->target_unit) != 0 || wr_u32(fp, r->sec_id) != 0 ||
            wr_u32(fp, (u32)r->off1) != 0 || wr_u32(fp, (u32)r->off2) != 0 ||
            wr_u32(fp, (u32)r->data_offset) != 0)
            return -1;
    }

    if (wr_u32(fp, (u32)cb->data_init_relocs_len) != 0)
        return -1;
    for (i = 0; i < cb->data_init_relocs_len; i++) {
        const CbDataInitReloc *r = &cb->data_init_relocs[i];
        if (wr_u32(fp, (u32)r->patch_data_off) != 0 || wr_u32(fp, (u32)r->target_val) != 0 ||
            wr_u16(fp, r->target_unit) != 0 || wr_u8(fp, r->target_region) != 0 ||
            wr_u8(fp, r->addr_bytes) != 0 || wr_u8(fp, r->is_code) != 0)
            return -1;
    }

    if (wr_u32(fp, (u32)cb->ext_relocs_len) != 0)
        return -1;
    for (i = 0; i < cb->ext_relocs_len; i++) {
        const CbExternReloc *r = &cb->ext_relocs[i];
        if (wr_u32(fp, r->sec_id) != 0 || wr_u32(fp, (u32)r->patch_offset) != 0 ||
            wr_u32(fp, r->name_off) != 0)
            return -1;
    }

    if (write_byte_blob(fp, (const u8 *)cb->ext_names, cb->ext_names_len) != 0)
        return -1;

    if (wr_u32(fp, (u32)cb->code_relocs_len) != 0)
        return -1;
    for (i = 0; i < cb->code_relocs_len; i++) {
        const CbCodeReloc *r = &cb->code_relocs[i];
        if (wr_u32(fp, r->sec_id) != 0 || wr_u32(fp, (u32)r->patch_offset) != 0 ||
            wr_u8(fp, r->target_hunk) != 0)
            return -1;
    }

    if (wr_u32(fp, (u32)cb->sec_relocs_len) != 0)
        return -1;
    for (i = 0; i < cb->sec_relocs_len; i++) {
        const CbSecCodeReloc *r = &cb->sec_relocs[i];
        if (wr_u32(fp, r->sec_id) != 0 || wr_u8(fp, r->width) != 0 ||
            wr_u8(fp, r->split) != 0 || wr_u32(fp, (u32)r->off1) != 0 ||
            wr_u32(fp, (u32)r->off2) != 0 || wr_u32(fp, (u32)r->target_sec_off) != 0)
            return -1;
    }

    if (wr_u32(fp, (u32)cb->helper_relocs_len) != 0)
        return -1;
    for (i = 0; i < cb->helper_relocs_len; i++) {
        const CbHelperReloc *r = &cb->helper_relocs[i];
        if (wr_u32(fp, r->sec_id) != 0 || wr_u32(fp, (u32)r->call_pc) != 0 ||
            wr_u32(fp, (u32)r->call_addr) != 0 || wr_u16(fp, r->helper_id) != 0 ||
            wr_u16(fp, r->entry_off) != 0)
            return -1;
    }

    if (write_byte_blob(fp, cb->init_data, cb->init_data_len) != 0)
        return -1;

    return 0;
}

I4oStatus i4o_write(const char *path, const I4oHeader *hdr, const IrUnit *ir,
                    const CompiledUnit *cu, const I4oSrcStat *src_stats, size_t src_stats_len) {
    FILE *fp;
    size_t i;
    u32 code_len;

    if (!path || !hdr || !ir || !cu)
        return I4O_ERR_FORMAT;

    code_len = (u32)cu->cb.code_len;
    fp = fopen(path, "wb");
    if (!fp)
        return I4O_ERR_IO;

    /* 1. Fixed header */
    if (wr_bytes(fp, I4O_MAGIC, 4) != 0 ||
        wr_u32(fp, I4O_VERSION) != 0 ||
        wr_u32(fp, hdr->flags) != 0 ||
        wr_u32(fp, hdr->base_addr) != 0 ||
        wr_str16(fp, hdr->target_name) != 0 ||
        wr_str16(fp, hdr->platform_name) != 0 ||
        wr_u32(fp, code_len) != 0) {
        fclose(fp);
        return I4O_ERR_IO;
    }

    /* 2. Invalidation block */
    if (wr_u32(fp, (u32)src_stats_len) != 0) {
        fclose(fp);
        return I4O_ERR_IO;
    }
    for (i = 0; i < src_stats_len; i++) {
        if (wr_str16(fp, src_stats[i].path) != 0 ||
            wr_u32(fp, src_stats[i].file_size) != 0 ||
            wr_u32(fp, src_stats[i].mtime_lo) != 0 ||
            wr_u32(fp, src_stats[i].mtime_hi) != 0) {
            fclose(fp);
            return I4O_ERR_IO;
        }
    }
    if (wr_u32(fp, (u32)ir->deps.len) != 0) {
        fclose(fp);
        return I4O_ERR_IO;
    }
    for (i = 0; i < ir->deps.len; i++) {
        if (wr_u16(fp, ir->deps.data[i]) != 0) {
            fclose(fp);
            return I4O_ERR_IO;
        }
    }

    /* 3. IrUnit interface & CompiledUnit relocs/init_data */
    if (write_ir_unit(fp, ir) != 0 || write_compiled_unit(fp, ir, cu) != 0) {
        fclose(fp);
        return I4O_ERR_IO;
    }

    /* 4. Raw code blob at the end */
    if (wr_bytes(fp, cu->cb.code, code_len) != 0) {
        fclose(fp);
        return I4O_ERR_IO;
    }

    if (fclose(fp) != 0)
        return I4O_ERR_IO;
    return I4O_OK;
}

static int read_u32_vec(FILE *fp, U32Vec *v) {
    u32 len, i;
    if (rd_u32(fp, &len) != 0)
        return -1;
    v->data = (u32 *)alloc_array(len, sizeof(u32));
    if (len > 0 && !v->data)
        return -1;
    v->len = len;
    v->cap = len;
    for (i = 0; i < len; i++) {
        if (rd_u32(fp, &v->data[i]) != 0)
            return -1;
    }
    return 0;
}

static int read_size_vec_from_u32(FILE *fp, SizeVec *v) {
    u32 len, i;
    if (rd_u32(fp, &len) != 0)
        return -1;
    v->data = (size_t *)alloc_array(len, sizeof(size_t));
    if (len > 0 && !v->data)
        return -1;
    v->len = len;
    v->cap = len;
    for (i = 0; i < len; i++) {
        u32 tmp;
        if (rd_u32(fp, &tmp) != 0)
            return -1;
        v->data[i] = tmp;
    }
    return 0;
}

static int read_byte_vec(FILE *fp, ByteVec *v) {
    u32 len;
    if (rd_u32(fp, &len) != 0)
        return -1;
    v->data = (u8 *)alloc_array(len, 1);
    if (len > 0 && !v->data)
        return -1;
    v->len = len;
    v->cap = len;
    return rd_bytes(fp, v->data, len);
}

static int read_raw_blob(FILE *fp, u8 **out, size_t *len_out) {
    u32 len;
    u8 *buf;
    if (rd_u32(fp, &len) != 0)
        return -1;
    buf = (u8 *)alloc_array(len, 1);
    if (len > 0 && !buf)
        return -1;
    if (rd_bytes(fp, buf, len) != 0) {
        free(buf);
        return -1;
    }
    *out = buf;
    *len_out = len;
    return 0;
}

static int read_ir_unit(FILE *fp, IrUnit *ir) {
    u32 len, i;
    if (rd_alloc_array(fp, sizeof(FnSig), (void **)&ir->fn_sigs.data, &len) != 0)
        return -1;
    ir->fn_sigs.len = ir->fn_sigs.cap = len;
    for (i = 0; i < len; i++) {
        FnSig *s = &ir->fn_sigs.data[i];
        u32 addr32;
        if (rd_u32(fp, &s->name_off) != 0 || rd_u32(fp, &addr32) != 0 ||
            rd_u32(fp, &s->type_off) != 0 || rd_u32(fp, &s->ext_off) != 0 ||
            rd_u8(fp, &s->flags) != 0 || rd_u8(fp, &s->req_rank) != 0 ||
            rd_u16(fp, &s->req_group) != 0 || rd_u16(fp, &s->bank) != 0 ||
            rd_u16(fp, &s->import_unit) != 0 || rd_u32(fp, &s->import_idx) != 0 ||
            rd_u8(fp, &s->in_cnt) != 0 || rd_u8(fp, &s->out_cnt) != 0)
            return -1;
        s->addr = addr32;
    }
    if (read_size_vec_from_u32(fp, &ir->init_fns) != 0)
        return -1;
    if (read_size_vec_from_u32(fp, &ir->cleanup_fns) != 0)
        return -1;
    {
        u32 idx32;
        if (rd_u32(fp, &idx32) != 0)
            return -1;
        ir->cleanup_dispatch_idx = idx32;
    }
    if (rd_alloc_array(fp, sizeof(BufferSym), (void **)&ir->buffers.data, &len) != 0)
        return -1;
    ir->buffers.len = ir->buffers.cap = len;
    for (i = 0; i < len; i++) {
        BufferSym *b = &ir->buffers.data[i];
        u32 off32;
        u8 ty;
        if (rd_u32(fp, &b->name_off) != 0 || rd_u32(fp, &off32) != 0 ||
            rd_u8(fp, &ty) != 0 || rd_u8(fp, &b->is_bss) != 0)
            return -1;
        b->offset = off32;
        b->type = (StackType)ty;
    }
    if (rd_alloc_array(fp, sizeof(ConstSym), (void **)&ir->consts.data, &len) != 0)
        return -1;
    ir->consts.len = ir->consts.cap = len;
    for (i = 0; i < len; i++) {
        ConstSym *c = &ir->consts.data[i];
        u8 ty;
        if (rd_u32(fp, &c->name_off) != 0 || rd_u8(fp, &ty) != 0 ||
            rd_i32(fp, &c->w_val) != 0 || rd_u32(fp, &c->a_val) != 0 ||
            rd_f64(fp, &c->f_val) != 0 || rd_u16(fp, &c->req_group) != 0 ||
            rd_u8(fp, &c->req_rank) != 0 || rd_u8(fp, &c->is_default) != 0)
            return -1;
        c->type = (StackType)ty;
    }
    if (read_byte_vec(fp, &ir->type_pool) != 0)
        return -1;
    if (read_byte_vec(fp, &ir->str_pool) != 0)
        return -1;
    if (read_u32_vec(fp, &ir->ext_pool) != 0)
        return -1;
    if (read_u32_vec(fp, &ir->src_paths) != 0)
        return -1;
    return 0;
}

static int read_compiled_unit(FILE *fp, const IrUnit *ir, CompiledUnit *cu) {
    u32 len, i;
    size_t num_fns = ir->fn_sigs.len;
    CbUnitCode *cb = &cu->cb;

    if (num_fns > 0) {
        cu->fn_sec_id = (u32 *)alloc_array(num_fns, sizeof(u32));
        cu->fn_is_code = (u8 *)alloc_array(num_fns, 1);
        cu->fn_does_icall = (u8 *)alloc_array(num_fns, 1);
        if (!cu->fn_sec_id || !cu->fn_is_code || !cu->fn_does_icall)
            return -1;
        for (i = 0; i < num_fns; i++) {
            if (rd_u32(fp, &cu->fn_sec_id[i]) != 0)
                return -1;
        }
        if (rd_bytes(fp, cu->fn_is_code, num_fns) != 0)
            return -1;
        if (rd_bytes(fp, cu->fn_does_icall, num_fns) != 0)
            return -1;
    }

    if (rd_alloc_array(fp, sizeof(UnitFwdCall), (void **)&cu->fwd_calls, &len) != 0)
        return -1;
    cu->fwd_calls_len = len;
    for (i = 0; i < len; i++) {
        UnitFwdCall *fc = &cu->fwd_calls[i];
        u32 cp, ca;
        if (rd_u16(fp, &fc->target_unit) != 0 || rd_u32(fp, &fc->target_fn) != 0 ||
            rd_u32(fp, &fc->sec_id) != 0 || rd_u32(fp, &cp) != 0 ||
            rd_u32(fp, &ca) != 0 || rd_u8(fp, &fc->is_fn_ptr) != 0)
            return -1;
        fc->call_pc = cp;
        fc->call_addr = ca;
    }

    {
        u32 bss32;
        if (rd_u32(fp, &bss32) != 0 || rd_u8(fp, &cb->init_align) != 0 ||
            rd_u8(fp, &cb->bss_align) != 0)
            return -1;
        cb->bss_len = bss32;
    }

    if (rd_alloc_array(fp, sizeof(CbCodeSec), (void **)&cb->secs, &len) != 0)
        return -1;
    cb->secs_len = len;
    for (i = 0; i < len; i++) {
        CbCodeSec *s = &cb->secs[i];
        u32 sp, sa, sl;
        if (rd_u32(fp, &sp) != 0 || rd_u32(fp, &sa) != 0 || rd_u32(fp, &sl) != 0)
            return -1;
        s->start_pc = sp;
        s->start_addr = sa;
        s->len = sl;
    }

    if (rd_alloc_array(fp, sizeof(CbDataReloc), (void **)&cb->relocs, &len) != 0)
        return -1;
    cb->relocs_len = len;
    for (i = 0; i < len; i++) {
        CbDataReloc *r = &cb->relocs[i];
        u32 o1, o2, doff;
        if (rd_u8(fp, &r->split) != 0 || rd_u8(fp, &r->width) != 0 ||
            rd_u8(fp, &r->rel_kind) != 0 || rd_u8(fp, &r->target_region) != 0 ||
            rd_u16(fp, &r->target_unit) != 0 || rd_u32(fp, &r->sec_id) != 0 ||
            rd_u32(fp, &o1) != 0 || rd_u32(fp, &o2) != 0 || rd_u32(fp, &doff) != 0)
            return -1;
        r->off1 = o1;
        r->off2 = o2;
        r->data_offset = unpack_data_off(doff);
    }

    if (rd_alloc_array(fp, sizeof(CbDataInitReloc), (void **)&cb->data_init_relocs, &len) != 0)
        return -1;
    cb->data_init_relocs_len = len;
    for (i = 0; i < len; i++) {
        CbDataInitReloc *r = &cb->data_init_relocs[i];
        u32 po, tv;
        if (rd_u32(fp, &po) != 0 || rd_u32(fp, &tv) != 0 ||
            rd_u16(fp, &r->target_unit) != 0 || rd_u8(fp, &r->target_region) != 0 ||
            rd_u8(fp, &r->addr_bytes) != 0 || rd_u8(fp, &r->is_code) != 0)
            return -1;
        r->patch_data_off = po;
        r->target_val = unpack_data_off(tv);
    }

    if (rd_alloc_array(fp, sizeof(CbExternReloc), (void **)&cb->ext_relocs, &len) != 0)
        return -1;
    cb->ext_relocs_len = len;
    for (i = 0; i < len; i++) {
        CbExternReloc *r = &cb->ext_relocs[i];
        u32 po;
        if (rd_u32(fp, &r->sec_id) != 0 || rd_u32(fp, &po) != 0 || rd_u32(fp, &r->name_off) != 0)
            return -1;
        r->patch_offset = po;
    }

    {
        u8 *names = NULL;
        size_t nlen = 0;
        if (read_raw_blob(fp, &names, &nlen) != 0)
            return -1;
        cb->ext_names = (char *)names;
        cb->ext_names_len = nlen;
    }

    if (rd_alloc_array(fp, sizeof(CbCodeReloc), (void **)&cb->code_relocs, &len) != 0)
        return -1;
    cb->code_relocs_len = len;
    for (i = 0; i < len; i++) {
        CbCodeReloc *r = &cb->code_relocs[i];
        u32 po;
        if (rd_u32(fp, &r->sec_id) != 0 || rd_u32(fp, &po) != 0 || rd_u8(fp, &r->target_hunk) != 0)
            return -1;
        r->patch_offset = po;
    }

    if (rd_alloc_array(fp, sizeof(CbSecCodeReloc), (void **)&cb->sec_relocs, &len) != 0)
        return -1;
    cb->sec_relocs_len = len;
    for (i = 0; i < len; i++) {
        CbSecCodeReloc *r = &cb->sec_relocs[i];
        u32 o1, o2, toff;
        if (rd_u32(fp, &r->sec_id) != 0 || rd_u8(fp, &r->width) != 0 ||
            rd_u8(fp, &r->split) != 0 || rd_u32(fp, &o1) != 0 ||
            rd_u32(fp, &o2) != 0 || rd_u32(fp, &toff) != 0)
            return -1;
        r->off1 = o1;
        r->off2 = o2;
        r->target_sec_off = toff;
    }

    if (rd_alloc_array(fp, sizeof(CbHelperReloc), (void **)&cb->helper_relocs, &len) != 0)
        return -1;
    cb->helper_relocs_len = len;
    for (i = 0; i < len; i++) {
        CbHelperReloc *r = &cb->helper_relocs[i];
        u32 cp, ca;
        if (rd_u32(fp, &r->sec_id) != 0 || rd_u32(fp, &cp) != 0 ||
            rd_u32(fp, &ca) != 0 || rd_u16(fp, &r->helper_id) != 0 ||
            rd_u16(fp, &r->entry_off) != 0)
            return -1;
        r->call_pc = cp;
        r->call_addr = ca;
    }

    if (read_raw_blob(fp, &cb->init_data, &cb->init_data_len) != 0)
        return -1;

    return 0;
}

I4oStatus i4o_read(const char *path, const I4oHeader *expected, int check_fresh, int load_code,
                   IrUnit *ir, CompiledUnit *cu, long *code_file_off_out) {
    FILE *fp;
    u8 magic[4];
    u32 version, flags, base_addr, code_len;
    u32 src_count, dep_count, i;
    char *target_name = NULL;
    char *platform_name = NULL;
    I4oStatus st = I4O_ERR_FORMAT;

    if (!path || !ir || !cu)
        return I4O_ERR_FORMAT;

    memset(ir, 0, sizeof(*ir));
    memset(cu, 0, sizeof(*cu));
    if (code_file_off_out)
        *code_file_off_out = -1;

    fp = fopen(path, "rb");
    if (!fp)
        return I4O_ERR_IO;

    /* 1. Fixed header */
    if (rd_bytes(fp, magic, 4) != 0 || memcmp(magic, I4O_MAGIC, 4) != 0) {
        st = I4O_ERR_FORMAT;
        goto fail;
    }
    if (rd_u32(fp, &version) != 0) {
        st = I4O_ERR_FORMAT;
        goto fail;
    }
    if (version != I4O_VERSION) {
        st = I4O_ERR_VERSION;
        goto fail;
    }
    if (rd_u32(fp, &flags) != 0 || rd_u32(fp, &base_addr) != 0) {
        st = I4O_ERR_FORMAT;
        goto fail;
    }
    target_name = rd_str16_alloc(fp, NULL);
    platform_name = rd_str16_alloc(fp, NULL);
    if (!target_name || !platform_name || rd_u32(fp, &code_len) != 0) {
        st = I4O_ERR_FORMAT;
        goto fail;
    }

    if (expected) {
        const char *exp_tgt = expected->target_name ? expected->target_name : "";
        const char *exp_plat = expected->platform_name ? expected->platform_name : "";
        if (strcmp(target_name, exp_tgt) != 0 || strcmp(platform_name, exp_plat) != 0 ||
            base_addr != expected->base_addr || flags != expected->flags) {
            st = I4O_ERR_TARGET;
            goto fail;
        }
    }
    free(target_name);
    free(platform_name);
    target_name = NULL;
    platform_name = NULL;

    /* 2. Invalidation block */
    if (rd_u32(fp, &src_count) != 0) {
        st = I4O_ERR_FORMAT;
        goto fail;
    }
    if (check_fresh && src_count == 0) {
        st = I4O_ERR_STALE;
        goto fail;
    }
    for (i = 0; i < src_count; i++) {
        char *spath = rd_str16_alloc(fp, NULL);
        u32 fsz, mlo, mhi;
        if (!spath || rd_u32(fp, &fsz) != 0 || rd_u32(fp, &mlo) != 0 || rd_u32(fp, &mhi) != 0) {
            free(spath);
            st = I4O_ERR_FORMAT;
            goto fail;
        }
        if (check_fresh) {
            u32 cur_sz, cur_mlo, cur_mhi;
            if ((mlo == 0 && mhi == 0) ||
                i4o_stat_file(spath, &cur_sz, &cur_mlo, &cur_mhi) != 0 ||
                cur_sz != fsz || cur_mlo != mlo || cur_mhi != mhi) {
                free(spath);
                st = I4O_ERR_STALE;
                goto fail;
            }
        }
        free(spath);
    }

    if (rd_u32(fp, &dep_count) != 0) {
        st = I4O_ERR_FORMAT;
        goto fail;
    }
    ir->deps.data = (u16 *)alloc_array(dep_count, sizeof(u16));
    if (dep_count > 0 && !ir->deps.data) {
        st = I4O_ERR_FORMAT;
        goto fail;
    }
    ir->deps.len = dep_count;
    ir->deps.cap = dep_count;
    for (i = 0; i < dep_count; i++) {
        if (rd_u16(fp, &ir->deps.data[i]) != 0) {
            st = I4O_ERR_FORMAT;
            goto fail;
        }
    }

    /* 3. IrUnit interface & CompiledUnit */
    if (read_ir_unit(fp, ir) != 0 || read_compiled_unit(fp, ir, cu) != 0) {
        st = I4O_ERR_FORMAT;
        goto fail;
    }

    /* 4. Raw code blob at the end */
    cu->cb.code_len = code_len;
    {
        long code_off = ftell(fp);
        if (code_off < 0) {
            st = I4O_ERR_IO;
            goto fail;
        }
        if (code_file_off_out)
            *code_file_off_out = code_off;
    }
    if (load_code && code_len > 0) {
        cu->cb.code = (u8 *)malloc(code_len);
        if (!cu->cb.code || rd_bytes(fp, cu->cb.code, code_len) != 0) {
            st = I4O_ERR_FORMAT;
            goto fail;
        }
    }

    fclose(fp);
    return I4O_OK;

fail:
    free(target_name);
    free(platform_name);
    fclose(fp);
    i4o_free_unit(ir, cu);
    return st;
}

void i4o_free_unit(IrUnit *ir, CompiledUnit *cu) {
    if (ir) {
        free(ir->fn_sigs.data);
        free(ir->fn_irs.data);
        free(ir->jtab_targets.data);
        free(ir->raw_code_buf.data);
        free(ir->code_relocs.data);
        free(ir->init_fns.data);
        free(ir->cleanup_fns.data);
        free(ir->buffers.data);
        free(ir->consts.data);
        free(ir->type_pool.data);
        free(ir->ir_pool.data);
        free(ir->local_pool.data);
        free(ir->str_pool.data);
        free(ir->ext_pool.data);
        free(ir->deps.data);
        free(ir->src_paths.data);
        memset(ir, 0, sizeof(*ir));
    }
    if (cu) {
        cb_free_unit_code(&cu->cb);
        free(cu->fn_sec_id);
        free(cu->fn_is_code);
        free(cu->fn_does_icall);
        free(cu->fwd_calls);
        memset(cu, 0, sizeof(*cu));
    }
}
