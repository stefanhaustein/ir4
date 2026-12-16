/* i4o.c - .i4o compiled unit object format reader/writer */
#include "i4o.h"

#if defined(IR4_TARGETED) && IR4_TARGET_AGON
#include <agon/mos.h>
#elif defined(__unix__) || defined(__APPLE__)
#include <sys/stat.h>
#endif

#define I4O_ENDIAN_TAG 0x01020304UL

typedef struct {
    char magic[4];
    u32 build_tag;
    u32 endian_tag;
    u32 flags;
    u32 iface_hash;
    u32 base_addr;
    u32 code_len;
    u16 self_uid;
    u16 target_len;
    u16 plat_len;
    u32 src_count;
    u32 dep_count;
    size_t cleanup_dispatch_idx;
    size_t bss_len;
    u8 init_align;
    u8 bss_align;
    u8 has_rt_init_relocs;
    u32 code_off;
    u32 data_off;
    u32 secs_off;
    u32 init_data_len;
    u32 data_init_relocs_len;
    u32 fwd_calls_len;
    u32 secs_len;
    u32 ext_names_len;
    u32 relocs_len;
} I4oDiskHdr;

static u32 compute_build_tag(void) {
    static const u8 sizes[] = {
        (u8)sizeof(size_t),      (u8)sizeof(I4oDiskHdr), (u8)sizeof(FnSig),
        (u8)sizeof(BufferSym),   (u8)sizeof(ConstSym),   (u8)sizeof(UnitFwdCall),
        (u8)sizeof(CbCodeSec),   (u8)sizeof(CbReloc),    (u8)sizeof(CbDataInitReloc)
    };
    const u8 *p = sizes;
    const u8 *end = sizes + sizeof(sizes);
    const char *s = __DATE__ " " __TIME__;
    u32 h = 5381UL;
    while (p < end)
        h = (((h << 5) + h) ^ (u32)*p++) & 0xFFFFFFFFUL;
    while (*s)
        h = (((h << 5) + h) ^ (u32)(unsigned char)*s++) & 0xFFFFFFFFUL;
    return h;
}

#define FN_IFACE_FLAGS \
    (FN_FL_EXTERN | FN_FL_DEFINED | FN_FL_DEFAULT | FN_FL_HOT | FN_FL_IS_CODE | \
     FN_FL_DOES_ICALL | FN_FL_INIT | FN_FL_CLEANUP)

static u32 hash_u8(u32 h, u8 b) {
    return (((h << 5) + h) ^ (u32)b) & 0xFFFFFFFFUL;
}

static u32 hash_bytes(u32 h, const void *buf, size_t n) {
    const u8 *p = (const u8 *)buf;
    const u8 *end = p + n;
    while (p < end)
        h = (((h << 5) + h) ^ (u32)*p++) & 0xFFFFFFFFUL;
    return h;
}

static u32 hash_u32(u32 h, u32 v) {
    h = hash_u8(h, (u8)(v & 0xFFU));
    h = hash_u8(h, (u8)((v >> 8) & 0xFFU));
    h = hash_u8(h, (u8)((v >> 16) & 0xFFU));
    return hash_u8(h, (u8)((v >> 24) & 0xFFU));
}

static u32 hash_pool_str(u32 h, const IrUnit *ir, u32 off) {
    const char *s;
    if (!ir->str_pool.data || (size_t)off >= ir->str_pool.len)
        return hash_u8(h, 0);
    s = (const char *)(ir->str_pool.data + off);
    while (*s)
        h = hash_u8(h, (u8)*s++);
    return hash_u8(h, 0);
}

u32 i4o_compute_iface_hash(const IrUnit *ir) {
    u32 h = 5381UL;
    size_t i;
    if (!ir)
        return 1UL;

    h = hash_u8(h, 1);
    for (i = 0; i < ir->fn_sigs.len; i++) {
        const FnSig *s = &ir->fn_sigs.data[i];
        size_t ntypes;
        if (FN_FLAG(s, FN_FL_IMPORT))
            continue;
        h = hash_u32(h, (u32)i);
        h = hash_pool_str(h, ir, s->name_off);
        h = hash_u32(h, (u32)(s->flags & FN_IFACE_FLAGS));
        h = hash_u8(h, s->req_rank);
        h = hash_u32(h, (u32)s->bank);
        h = hash_u8(h, s->in_cnt);
        h = hash_u8(h, s->out_cnt);
        ntypes = (size_t)s->in_cnt + (size_t)s->out_cnt;
        if (ntypes > 0 && ir->type_pool.data && (size_t)s->type_off + ntypes <= ir->type_pool.len)
            h = hash_bytes(h, ir->type_pool.data + s->type_off, ntypes);
        if (s->ext_off != 0 && ir->ext_pool.data) {
            size_t k, ext_len = ir->ext_pool.len;
            u32 out_r = ((size_t)s->ext_off < ext_len) ? ir->ext_pool.data[s->ext_off] : 0;
            h = hash_u8(h, 1);
            h = hash_pool_str(h, ir, out_r);
            for (k = 0; k < (size_t)s->in_cnt; k++) {
                size_t idx = (size_t)s->ext_off + 1 + k;
                u32 in_r = (idx < ext_len) ? ir->ext_pool.data[idx] : 0;
                h = hash_pool_str(h, ir, in_r);
            }
        } else {
            h = hash_u8(h, 0);
        }
    }

    h = hash_u8(h, 2);
    for (i = 0; i < ir->buffers.len; i++) {
        const BufferSym *b = &ir->buffers.data[i];
        if (!b->name_off)
            continue;
        h = hash_u32(h, (u32)i);
        h = hash_pool_str(h, ir, b->name_off);
        h = hash_u32(h, (u32)b->offset);
        h = hash_u8(h, (u8)b->type);
        h = hash_u8(h, b->is_bss);
    }

    h = hash_u8(h, 3);
    for (i = 0; i < ir->consts.len; i++) {
        const ConstSym *c = &ir->consts.data[i];
        if (!c->name_off)
            continue;
        h = hash_pool_str(h, ir, c->name_off);
        h = hash_u8(h, (u8)c->type);
        h = hash_u8(h, c->req_rank);
        h = hash_u8(h, c->is_default);
        if (c->type == TY_F) {
            h = hash_bytes(h, &c->f_val, sizeof(c->f_val));
        } else if (c->type == TY_A) {
            h = hash_u32(h, c->a_val);
        } else {
            h = hash_u32(h, (u32)c->w_val);
        }
    }

    return h ? h : 1UL;
}

static int wr_raw(FILE *fp, const void *buf, size_t n) {
    return n == 0 || fwrite(buf, 1, n, fp) == n ? 0 : -1;
}

static int wr_arr(FILE *fp, const void *data, size_t elem_size, size_t len) {
    u32 n = (u32)len;
    if (fwrite(&n, sizeof(n), 1, fp) != 1)
        return -1;
    return (len == 0 || fwrite(data, elem_size, len, fp) == len) ? 0 : -1;
}

static int rd_raw(FILE *fp, void *buf, size_t n) {
    return n == 0 || fread(buf, 1, n, fp) == n ? 0 : -1;
}

static int rd_arr(FILE *fp, size_t elem_size, void **out, size_t *len_out, size_t *cap_out) {
    u32 n;
    void *p = NULL;
    if (fread(&n, sizeof(n), 1, fp) != 1)
        return -1;
    if (n > 0) {
        p = malloc((size_t)n * elem_size);
        if (!p || fread(p, elem_size, n, fp) != n) {
            free(p);
            return -1;
        }
    }
    *out = p;
    *len_out = n;
    if (cap_out)
        *cap_out = n;
    return 0;
}

static char *rd_str16(FILE *fp, u16 len) {
    char *s = (char *)malloc((size_t)len + 1);
    if (!s || rd_raw(fp, s, len) != 0) {
        free(s);
        return NULL;
    }
    s[len] = '\0';
    return s;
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
#elif defined(IR4_TARGET_AGON)
    FILINFO fi;
    if (!path || ffs_stat(&fi, path) != 0)
        return -1;
    if (size_out)
        *size_out = (u32)fi.fsize;
    if (mtime_lo_out)
        *mtime_lo_out = ((u32)fi.fdate << 16) | (u32)fi.ftime;
    if (mtime_hi_out)
        *mtime_hi_out = 0U;
    return 0;
#elif defined(IR4_HOST_AMIGA) || defined(IR4_HOST_ATARI) || defined(IR4_HOST_X16GS) || defined(IR4_HOST_WEB)
    extern int __c_fsstat(const char *path, int len, u32 *size_out, u32 *mlo_out, u32 *mhi_out);
    u32 sz = 0, mlo = 0, mhi = 0;
    if (!path || __c_fsstat(path, (int)strlen(path), &sz, &mlo, &mhi) != 0)
        return -1;
    if (size_out)
        *size_out = sz;
    if (mtime_lo_out)
        *mtime_lo_out = mlo;
    if (mtime_hi_out)
        *mtime_hi_out = mhi;
    return 0;
#else
    FILE *fp;
    long sz;
    if (!path)
        return -1;
    fp = fopen(path, "rb");
    if (!fp)
        return -1;
    if (fseek(fp, 0, SEEK_END) != 0 || (sz = ftell(fp)) < 0) {
        fclose(fp);
        return -1;
    }
    fclose(fp);
    if (size_out)
        *size_out = (u32)sz;
    if (mtime_lo_out)
        *mtime_lo_out = 0;
    if (mtime_hi_out)
        *mtime_hi_out = 0;
    return 0;
#endif
}

I4oStatus i4o_begin_write(I4oWriter *w, const char *path, const I4oHeader *hdr, const IrUnit *ir,
                          const I4oSrcStat *src_stats, size_t src_stats_len, const I4oDep *deps,
                          size_t deps_len) {
    FILE *fp;
    I4oDiskHdr zero_dh;
    const char *tgt, *plat;
    size_t i;

    if (!w)
        return I4O_ERR_FORMAT;
    memset(w, 0, sizeof(*w));
    w->fn_sigs_off = -1;
    w->code_off = -1;
    w->data_off = -1;
    w->secs_off = -1;

    if (!path || !hdr || !ir)
        return I4O_ERR_FORMAT;

    tgt = hdr->target_name ? hdr->target_name : "";
    plat = hdr->platform_name ? hdr->platform_name : "";
    if (strlen(tgt) > 0xFFFFU || strlen(plat) > 0xFFFFU)
        return I4O_ERR_FORMAT;

    w->target_len = (u16)strlen(tgt);
    w->plat_len = (u16)strlen(plat);
    w->src_count = (u32)src_stats_len;
    w->dep_count = (u32)deps_len;

    fp = fopen(path, "wb");
    if (!fp)
        return I4O_ERR_IO;

    memset(&zero_dh, 0, sizeof(zero_dh));
    if (wr_raw(fp, &zero_dh, sizeof(zero_dh)) != 0 || wr_raw(fp, tgt, w->target_len) != 0 ||
        wr_raw(fp, plat, w->plat_len) != 0)
        goto io_err;

    for (i = 0; i < src_stats_len; i++) {
        const char *sp = src_stats[i].path ? src_stats[i].path : "";
        u16 slen = (u16)strlen(sp);
        u32 meta[3];
        meta[0] = src_stats[i].file_size;
        meta[1] = src_stats[i].mtime_lo;
        meta[2] = src_stats[i].mtime_hi;
        if (wr_raw(fp, &slen, sizeof(slen)) != 0 || wr_raw(fp, sp, slen) != 0 ||
            wr_raw(fp, meta, sizeof(meta)) != 0)
            goto io_err;
    }

    for (i = 0; i < deps_len; i++) {
        const char *dp = deps[i].path ? deps[i].path : "";
        u16 dlen = (u16)strlen(dp);
        if (wr_raw(fp, &deps[i].saved_uid, sizeof(u16)) != 0 ||
            wr_raw(fp, &deps[i].iface_hash, sizeof(u32)) != 0 ||
            wr_raw(fp, &dlen, sizeof(dlen)) != 0 || wr_raw(fp, dp, dlen) != 0)
            goto io_err;
    }

    if (wr_arr(fp, ir->deps.data, sizeof(u16), ir->deps.len) != 0)
        goto io_err;
    w->fn_sigs_off = ftell(fp);
    if (w->fn_sigs_off < 0 ||
        wr_arr(fp, ir->fn_sigs.data, sizeof(FnSig), ir->fn_sigs.len) != 0 ||
        wr_arr(fp, ir->buffers.data, sizeof(BufferSym), ir->buffers.len) != 0 ||
        wr_arr(fp, ir->consts.data, sizeof(ConstSym), ir->consts.len) != 0 ||
        wr_arr(fp, ir->type_pool.data, 1, ir->type_pool.len) != 0 ||
        wr_arr(fp, ir->str_pool.data, 1, ir->str_pool.len) != 0 ||
        wr_arr(fp, ir->ext_pool.data, sizeof(u32), ir->ext_pool.len) != 0 ||
        wr_arr(fp, ir->src_paths.data, sizeof(u32), ir->src_paths.len) != 0)
        goto io_err;

    w->code_off = ftell(fp);
    if (w->code_off < 0)
        goto io_err;
    w->fp = fp;
    return I4O_OK;

io_err:
    fclose(fp);
    remove(path);
    return I4O_ERR_IO;
}

static I4oStatus i4o_end_write_secs(I4oWriter *w, const I4oHeader *hdr, const IrUnit *ir,
                                    const CbCodeSec *secs, size_t secs_len) {
    FILE *fp;
    I4oDiskHdr dh;
    const CbUnitCode *cb;

    if (!w || !w->fp || !hdr || !ir)
        return I4O_ERR_FORMAT;
    fp = w->fp;
    w->fp = NULL;
    cb = &ir->cb;

    w->data_off = ftell(fp);
    if (w->data_off < 0 ||
        wr_arr(fp, cb->init_data, 1, cb->init_data_len) != 0 ||
        wr_arr(fp, cb->data_init_relocs, sizeof(CbDataInitReloc), cb->data_init_relocs_len) != 0)
        goto io_err;

    w->secs_off = ftell(fp);
    if (w->secs_off < 0 ||
        wr_arr(fp, secs, sizeof(CbCodeSec), secs_len) != 0 ||
        wr_arr(fp, cb->ext_names, 1, cb->ext_names_len) != 0)
        goto io_err;

    if (fseek(fp, w->fn_sigs_off, SEEK_SET) != 0 ||
        wr_arr(fp, ir->fn_sigs.data, sizeof(FnSig), ir->fn_sigs.len) != 0)
        goto io_err;

    memset(&dh, 0, sizeof(dh));
    memcpy(dh.magic, I4O_MAGIC, 4);
    dh.build_tag = compute_build_tag();
    dh.endian_tag = I4O_ENDIAN_TAG;
    dh.flags = hdr->flags;
    dh.iface_hash = ir->iface_hash ? ir->iface_hash : i4o_compute_iface_hash(ir);
    dh.base_addr = hdr->base_addr;
    dh.code_len = (u32)cb->code_len;
    dh.self_uid = hdr->self_uid;
    dh.target_len = w->target_len;
    dh.plat_len = w->plat_len;
    dh.src_count = w->src_count;
    dh.dep_count = w->dep_count;
    dh.cleanup_dispatch_idx = ir->cleanup_dispatch_idx;
    dh.bss_len = cb->bss_len;
    dh.init_align = cb->init_align;
    dh.bss_align = cb->bss_align;
    dh.has_rt_init_relocs = cb->has_rt_init_relocs ? 1 : 0;
    dh.code_off = (u32)w->code_off;
    dh.data_off = (u32)w->data_off;
    dh.secs_off = (u32)w->secs_off;
    dh.init_data_len = (u32)cb->init_data_len;
    dh.data_init_relocs_len = (u32)cb->data_init_relocs_len;
    dh.fwd_calls_len = (u32)ir->fwd_calls_len;
    dh.secs_len = (u32)secs_len;
    dh.ext_names_len = (u32)cb->ext_names_len;
    dh.relocs_len = (u32)cb->relocs_len;

    if (fseek(fp, 0, SEEK_SET) != 0 || wr_raw(fp, &dh, sizeof(dh)) != 0)
        goto io_err;
    if (fclose(fp) != 0)
        return I4O_ERR_IO;
    return I4O_OK;

io_err:
    fclose(fp);
    return I4O_ERR_IO;
}

I4oStatus i4o_end_write(I4oWriter *w, const I4oHeader *hdr, const IrUnit *ir) {
    if (!ir)
        return I4O_ERR_FORMAT;
    return i4o_end_write_secs(w, hdr, ir, ir->cb.secs, ir->cb.secs_len);
}

I4oStatus i4o_write(const char *path, const I4oHeader *hdr, const IrUnit *ir,
                    const I4oSrcStat *src_stats, size_t src_stats_len, const I4oDep *deps,
                    size_t deps_len, long *code_file_off_out) {
    I4oWriter w;
    I4oStatus st;
    const CbUnitCode *cb;
    CbCodeSec *disk_secs = NULL;
    size_t s, r_idx, f_idx, stream_off = 0;

    if (code_file_off_out)
        *code_file_off_out = -1;
    if (!path || !hdr || !ir)
        return I4O_ERR_FORMAT;

    st = i4o_begin_write(&w, path, hdr, ir, src_stats, src_stats_len, deps, deps_len);
    if (st != I4O_OK)
        return st;

    cb = &ir->cb;
    if (cb->secs_len > 0) {
        disk_secs = (CbCodeSec *)malloc(cb->secs_len * sizeof(CbCodeSec));
        if (!disk_secs) {
            fclose(w.fp);
            w.fp = NULL;
            remove(path);
            return I4O_ERR_IO;
        }
        memcpy(disk_secs, cb->secs, cb->secs_len * sizeof(CbCodeSec));
        for (s = 0; s < cb->secs_len; s++) {
            u32 rcnt = 0, fcnt = 0;
            u16 hmask = 0;
            u8 has_abs = 0;
            size_t slen = cb->secs[s].len;
            if (slen > 0 && wr_raw(w.fp, cb->code + cb->secs[s].start_pc, slen) != 0) {
                free(disk_secs);
                fclose(w.fp);
                w.fp = NULL;
                remove(path);
                return I4O_ERR_IO;
            }
            for (r_idx = 0; r_idx < cb->relocs_len; r_idx++) {
                const CbReloc *r = &cb->relocs[r_idx];
                if (r->sec_id != (u32)s)
                    continue;
                if (r->kind == CB_REL_HELPER && r->u.helper.helper_id < CB_MAX_HELPERS)
                    hmask |= (u16)(1U << r->u.helper.helper_id);
                else if (r->kind == CB_REL_DATA &&
                         (r->u.data.sub_kind == CB_DREL_ABS || r->u.data.sub_kind == CB_DREL_LO8 ||
                          r->u.data.sub_kind == CB_DREL_HI8))
                    has_abs = 1;
                if (wr_raw(w.fp, r, sizeof(CbReloc)) != 0) {
                    free(disk_secs);
                    fclose(w.fp);
                    w.fp = NULL;
                    remove(path);
                    return I4O_ERR_IO;
                }
                rcnt++;
            }
            for (f_idx = 0; f_idx < ir->fwd_calls_len; f_idx++) {
                const UnitFwdCall *fc = &ir->fwd_calls[f_idx];
                if (fc->sec_id != (u32)s)
                    continue;
                if (wr_raw(w.fp, fc, sizeof(UnitFwdCall)) != 0) {
                    free(disk_secs);
                    fclose(w.fp);
                    w.fp = NULL;
                    remove(path);
                    return I4O_ERR_IO;
                }
                fcnt++;
            }
            disk_secs[s].start_pc = stream_off;
            disk_secs[s].relocs_len = rcnt;
            disk_secs[s].fwd_len = fcnt;
            disk_secs[s].helpers_mask = hmask;
            disk_secs[s].has_abs_data = has_abs;
            stream_off +=
                slen + (size_t)rcnt * sizeof(CbReloc) + (size_t)fcnt * sizeof(UnitFwdCall);
        }
    }

    st = i4o_end_write_secs(&w, hdr, ir, disk_secs, cb->secs_len);
    free(disk_secs);
    if (st != I4O_OK) {
        remove(path);
        return st;
    }
    if (code_file_off_out)
        *code_file_off_out = w.code_off;
    return I4O_OK;
}

I4oStatus i4o_read(const char *path, const I4oHeader *expected, const char *expected_root,
                   int check_fresh, int load_code, IrUnit *ir, long *code_file_off_out,
                   u16 *self_uid_out, I4oDep **deps_out, size_t *deps_len_out) {
    FILE *fp;
    I4oDiskHdr dh;
    char *tgt = NULL, *plat = NULL;
    I4oDep *deps = NULL;
    u32 i;
    CbUnitCode *cb;
    long code_off;
    I4oStatus st = I4O_ERR_FORMAT;

    if (!path || !ir)
        return I4O_ERR_FORMAT;

    memset(ir, 0, sizeof(*ir));
    if (code_file_off_out)
        *code_file_off_out = -1;
    if (self_uid_out)
        *self_uid_out = 0;
    if (deps_out)
        *deps_out = NULL;
    if (deps_len_out)
        *deps_len_out = 0;

    fp = fopen(path, "rb");
    if (!fp)
        return I4O_ERR_IO;

    if (rd_raw(fp, &dh, sizeof(dh)) != 0 || memcmp(dh.magic, I4O_MAGIC, 4) != 0)
        goto fail;
    if (dh.build_tag != compute_build_tag() || dh.endian_tag != I4O_ENDIAN_TAG) {
        st = I4O_ERR_VERSION;
        goto fail;
    }

    tgt = rd_str16(fp, dh.target_len);
    plat = rd_str16(fp, dh.plat_len);
    if (!tgt || !plat)
        goto fail;

    if (expected) {
        const char *exp_tgt = expected->target_name ? expected->target_name : "";
        const char *exp_plat = expected->platform_name ? expected->platform_name : "";
        if (strcmp(tgt, exp_tgt) != 0 || strcmp(plat, exp_plat) != 0 ||
            dh.base_addr != expected->base_addr || dh.flags != expected->flags) {
            st = I4O_ERR_TARGET;
            goto fail;
        }
    }
    free(tgt);
    free(plat);
    tgt = NULL;
    plat = NULL;

    if ((check_fresh || expected_root) && dh.src_count == 0) {
        st = I4O_ERR_STALE;
        goto fail;
    }
    for (i = 0; i < dh.src_count; i++) {
        u16 slen;
        u32 meta[3];
        char *sp;
        if (rd_raw(fp, &slen, sizeof(slen)) != 0)
            goto fail;
        sp = rd_str16(fp, slen);
        if (!sp || rd_raw(fp, meta, sizeof(meta)) != 0) {
            free(sp);
            goto fail;
        }
        if (i == 0 && expected_root && strcmp(sp, expected_root) != 0) {
            free(sp);
            st = I4O_ERR_STALE;
            goto fail;
        }
        if (check_fresh) {
            u32 cur_sz, cur_mlo, cur_mhi;
            if ((meta[1] == 0 && meta[2] == 0) ||
                i4o_stat_file(sp, &cur_sz, &cur_mlo, &cur_mhi) != 0 ||
                cur_sz != meta[0] || cur_mlo != meta[1] || cur_mhi != meta[2]) {
                free(sp);
                st = I4O_ERR_STALE;
                goto fail;
            }
        }
        free(sp);
    }

    if (dh.dep_count > 0) {
        deps = (I4oDep *)calloc(dh.dep_count, sizeof(I4oDep));
        if (!deps)
            goto fail;
        for (i = 0; i < dh.dep_count; i++) {
            u16 dlen;
            if (rd_raw(fp, &deps[i].saved_uid, sizeof(u16)) != 0 ||
                rd_raw(fp, &deps[i].iface_hash, sizeof(u32)) != 0 ||
                rd_raw(fp, &dlen, sizeof(dlen)) != 0)
                goto fail;
            deps[i].path = rd_str16(fp, dlen);
            if (!deps[i].path)
                goto fail;
        }
    }

    ir->iface_hash = dh.iface_hash;
    ir->cleanup_dispatch_idx = dh.cleanup_dispatch_idx;
    cb = &ir->cb;
    cb->bss_len = dh.bss_len;
    cb->init_align = dh.init_align;
    cb->bss_align = dh.bss_align;
    cb->has_rt_init_relocs = dh.has_rt_init_relocs ? true : false;

    if (rd_arr(fp, sizeof(u16), (void **)&ir->deps.data, &ir->deps.len, &ir->deps.cap) != 0 ||
        rd_arr(fp, sizeof(FnSig), (void **)&ir->fn_sigs.data, &ir->fn_sigs.len, &ir->fn_sigs.cap) != 0 ||
        rd_arr(fp, sizeof(BufferSym), (void **)&ir->buffers.data, &ir->buffers.len, &ir->buffers.cap) != 0 ||
        rd_arr(fp, sizeof(ConstSym), (void **)&ir->consts.data, &ir->consts.len, &ir->consts.cap) != 0 ||
        rd_arr(fp, 1, (void **)&ir->type_pool.data, &ir->type_pool.len, &ir->type_pool.cap) != 0 ||
        rd_arr(fp, 1, (void **)&ir->str_pool.data, &ir->str_pool.len, &ir->str_pool.cap) != 0 ||
        rd_arr(fp, sizeof(u32), (void **)&ir->ext_pool.data, &ir->ext_pool.len, &ir->ext_pool.cap) != 0 ||
        rd_arr(fp, sizeof(u32), (void **)&ir->src_paths.data, &ir->src_paths.len, &ir->src_paths.cap) != 0)
        goto fail;

    cb->code_len = dh.code_len;
    cb->init_data_len = dh.init_data_len;
    cb->data_init_relocs_len = dh.data_init_relocs_len;
    ir->fwd_calls_len = dh.fwd_calls_len;
    cb->secs_len = dh.secs_len;
    cb->ext_names_len = dh.ext_names_len;
    cb->relocs_len = dh.relocs_len;
    code_off = (long)dh.code_off;
    cb->code_file_off = code_off;
    cb->data_file_off = (long)dh.data_off;
    cb->secs_file_off = (long)dh.secs_off;
    if (code_file_off_out)
        *code_file_off_out = code_off;
    if (load_code) {
        size_t s, cpos = 0, rpos = 0, fpos = 0;
        if (fseek(fp, cb->data_file_off, SEEK_SET) != 0 ||
            rd_arr(fp, 1, (void **)&cb->init_data, &cb->init_data_len, NULL) != 0 ||
            rd_arr(fp, sizeof(CbDataInitReloc), (void **)&cb->data_init_relocs,
                   &cb->data_init_relocs_len, NULL) != 0 ||
            fseek(fp, cb->secs_file_off, SEEK_SET) != 0 ||
            rd_arr(fp, sizeof(CbCodeSec), (void **)&cb->secs, &cb->secs_len, NULL) != 0 ||
            rd_arr(fp, 1, (void **)&cb->ext_names, &cb->ext_names_len, NULL) != 0)
            goto fail;
        if (dh.code_len > 0) {
            cb->code = (u8 *)malloc(dh.code_len);
            if (!cb->code)
                goto fail;
        }
        if (dh.relocs_len > 0) {
            cb->relocs = (CbReloc *)malloc((size_t)dh.relocs_len * sizeof(CbReloc));
            if (!cb->relocs)
                goto fail;
        }
        if (dh.fwd_calls_len > 0) {
            ir->fwd_calls = (UnitFwdCall *)malloc((size_t)dh.fwd_calls_len * sizeof(UnitFwdCall));
            if (!ir->fwd_calls)
                goto fail;
        }
        for (s = 0; s < cb->secs_len; s++) {
            size_t slen = cb->secs[s].len;
            size_t rlen = cb->secs[s].relocs_len;
            size_t flen = cb->secs[s].fwd_len;
            if (cpos + slen > dh.code_len || rpos + rlen > dh.relocs_len ||
                fpos + flen > dh.fwd_calls_len)
                goto fail;
            if (fseek(fp, code_off + (long)cb->secs[s].start_pc, SEEK_SET) != 0)
                goto fail;
            cb->secs[s].start_pc = cpos;
            if (slen > 0 && rd_raw(fp, cb->code + cpos, slen) != 0)
                goto fail;
            if (rlen > 0 && rd_raw(fp, cb->relocs + rpos, rlen * sizeof(CbReloc)) != 0)
                goto fail;
            if (flen > 0 && rd_raw(fp, ir->fwd_calls + fpos, flen * sizeof(UnitFwdCall)) != 0)
                goto fail;
            cpos += slen;
            rpos += rlen;
            fpos += flen;
        }
        if (cpos != dh.code_len || rpos != dh.relocs_len || fpos != dh.fwd_calls_len)
            goto fail;
    }

    fclose(fp);
    if (self_uid_out)
        *self_uid_out = dh.self_uid;
    if (deps_out) {
        *deps_out = deps;
        if (deps_len_out)
            *deps_len_out = dh.dep_count;
    } else {
        i4o_free_deps(deps, dh.dep_count);
    }
    return I4O_OK;

fail:
    free(tgt);
    free(plat);
    i4o_free_deps(deps, dh.dep_count);
    fclose(fp);
    i4o_free_unit(ir);
    return st;
}

void i4o_free_unit(IrUnit *ir) {
    if (ir) {
        free(ir->fn_sigs.data);
        free(ir->fn_irs.data);
        free(ir->jtab_targets.data);
        free(ir->raw_code_buf.data);
        free(ir->code_relocs.data);
        free(ir->buffers.data);
        free(ir->consts.data);
        free(ir->type_pool.data);
        free(ir->str_pool.data);
        free(ir->ext_pool.data);
        free(ir->deps.data);
        free(ir->src_paths.data);
        cb_free_unit_code(&ir->cb);
        free(ir->fwd_calls);
        memset(ir, 0, sizeof(*ir));
    }
}

void i4o_free_deps(I4oDep *deps, size_t deps_len) {
    size_t i;
    if (!deps)
        return;
    for (i = 0; i < deps_len; i++)
        free(deps[i].path);
    free(deps);
}

static int ensure_link_offsets(FILE *fp, CbUnitCode *cb) {
    I4oDiskHdr dh;
    if (cb->data_file_off >= 0 && cb->secs_file_off >= 0 && cb->code_file_off >= 0)
        return 0;
    if (fseek(fp, 0, SEEK_SET) != 0 || rd_raw(fp, &dh, sizeof(dh)) != 0)
        return -1;
    cb->code_file_off = (long)dh.code_off;
    cb->data_file_off = (long)dh.data_off;
    cb->secs_file_off = (long)dh.secs_off;
    return 0;
}

int i4o_load_unit_data(CbUnitCode *cb) {
    FILE *fp;
    size_t i;
    if (!cb)
        return -1;
    if ((cb->init_data || cb->init_data_len == 0) &&
        (cb->data_init_relocs || cb->data_init_relocs_len == 0))
        return 0;
    if (!cb->code_path)
        return -1;
    fp = fopen(cb->code_path, "rb");
    if (!fp)
        return -1;
    if (ensure_link_offsets(fp, cb) != 0 || fseek(fp, cb->data_file_off, SEEK_SET) != 0 ||
        rd_arr(fp, 1, (void **)&cb->init_data, &cb->init_data_len, NULL) != 0 ||
        rd_arr(fp, sizeof(CbDataInitReloc), (void **)&cb->data_init_relocs,
               &cb->data_init_relocs_len, NULL) != 0) {
        fclose(fp);
        return -1;
    }
    fclose(fp);
    if (cb->unit_remap) {
        for (i = 0; i < cb->data_init_relocs_len; i++) {
            if (cb->data_init_relocs[i].target_unit < cb->unit_remap_len)
                cb->data_init_relocs[i].target_unit =
                    cb->unit_remap[cb->data_init_relocs[i].target_unit];
        }
    }
    return 0;
}

int i4o_load_unit_secs(CbUnitCode *cb) {
    FILE *fp;
    if (!cb)
        return -1;
    if ((cb->secs || cb->secs_len == 0) && (cb->ext_names || cb->ext_names_len == 0))
        return 0;
    if (!cb->code_path)
        return -1;
    fp = fopen(cb->code_path, "rb");
    if (!fp)
        return -1;
    if (ensure_link_offsets(fp, cb) != 0 || fseek(fp, cb->secs_file_off, SEEK_SET) != 0) {
        fclose(fp);
        return -1;
    }
    free(cb->secs);
    cb->secs = NULL;
    free(cb->ext_names);
    cb->ext_names = NULL;
    if (rd_arr(fp, sizeof(CbCodeSec), (void **)&cb->secs, &cb->secs_len, NULL) != 0 ||
        rd_arr(fp, 1, (void **)&cb->ext_names, &cb->ext_names_len, NULL) != 0) {
        fclose(fp);
        return -1;
    }
    fclose(fp);
    return 0;
}
