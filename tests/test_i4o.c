/* test_i4o.c - Unit tests for .i4o object serialization and deserialization */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "frontend/i4o.h"

static void fail(const char *msg) {
    fprintf(stderr, "FAIL: %s\n", msg);
    exit(1);
}

void ir4_die(const char *msg) { fail(msg); }

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            fprintf(stderr, "FAIL (%s:%d): %s\n", __FILE__, __LINE__, #cond);                      \
            exit(1);                                                                               \
        }                                                                                          \
    } while (0)

static void fill_sample_unit(IrUnit *ir) {
    static const char strs[] = "main\0helper\0buf0\0PI\0puts\0";
    static const u8 types[] = {TY_NONE, TY_W, TY_A, TY_F};
    static const u32 exts[] = {0, 12};
    static const u8 code_bytes[] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77};
    static const u8 init_bytes[] = {0xAA, 0xBB, 0xCC, 0xDD};
    static const char ext_names[] = "puts\0printf\0";

    memset(ir, 0, sizeof(*ir));

    ir->str_pool.data = (u8 *)malloc(sizeof(strs));
    memcpy(ir->str_pool.data, strs, sizeof(strs));
    ir->str_pool.len = ir->str_pool.cap = sizeof(strs);

    ir->type_pool.data = (u8 *)malloc(sizeof(types));
    memcpy(ir->type_pool.data, types, sizeof(types));
    ir->type_pool.len = ir->type_pool.cap = sizeof(types);

    ir->ext_pool.data = (u32 *)malloc(sizeof(exts));
    memcpy(ir->ext_pool.data, exts, sizeof(exts));
    ir->ext_pool.len = ir->ext_pool.cap = 2;

    ir->fn_sigs.data = (FnSig *)calloc(2, sizeof(FnSig));
    ir->fn_sigs.len = ir->fn_sigs.cap = 2;
    ir->fn_sigs.data[0].name_off = 0;
    ir->fn_sigs.data[0].addr = 0x1000;
    ir->fn_sigs.data[0].sec_id = 0;
    ir->fn_sigs.data[0].type_off = 0;
    ir->fn_sigs.data[0].flags = FN_FL_DEFINED | FN_FL_IS_CODE | FN_FL_INIT;
    ir->fn_sigs.data[0].in_cnt = 1;
    ir->fn_sigs.data[0].out_cnt = 1;
    ir->fn_sigs.data[1].name_off = 5;
    ir->fn_sigs.data[1].addr = 0x1020;
    ir->fn_sigs.data[1].sec_id = CB_NO_SEC;
    ir->fn_sigs.data[1].type_off = 2;
    ir->fn_sigs.data[1].ext_off = 1;
    ir->fn_sigs.data[1].flags = FN_FL_EXTERN | FN_FL_IMPORT | FN_FL_DOES_ICALL | FN_FL_CLEANUP;
    ir->fn_sigs.data[1].req_rank = 2;
    ir->fn_sigs.data[1].req_group = 3;
    ir->fn_sigs.data[1].bank = 1;
    ir->fn_sigs.data[1].import_unit = 4;
    ir->fn_sigs.data[1].import_idx = 7;
    ir->fn_sigs.data[1].in_cnt = 1;
    ir->fn_sigs.data[1].out_cnt = 1;

    ir->cleanup_dispatch_idx = 1;

    ir->buffers.data = (BufferSym *)calloc(1, sizeof(BufferSym));
    ir->buffers.len = ir->buffers.cap = 1;
    ir->buffers.data[0].name_off = 12;
    ir->buffers.data[0].offset = 64;
    ir->buffers.data[0].type = TY_A;
    ir->buffers.data[0].is_bss = 1;

    ir->consts.data = (ConstSym *)calloc(1, sizeof(ConstSym));
    ir->consts.len = ir->consts.cap = 1;
    ir->consts.data[0].name_off = 17;
    ir->consts.data[0].type = TY_F;
    ir->consts.data[0].w_val = -42;
    ir->consts.data[0].a_val = 0x1234;
    ir->consts.data[0].f_val = 3.14159265358979;
    ir->consts.data[0].req_group = 2;
    ir->consts.data[0].req_rank = 1;
    ir->consts.data[0].is_default = 1;

    ir->deps.data = (u16 *)malloc(2 * sizeof(u16));
    ir->deps.data[0] = 1;
    ir->deps.data[1] = 3;
    ir->deps.len = ir->deps.cap = 2;

    ir->src_paths.data = (u32 *)malloc(sizeof(u32));
    ir->src_paths.data[0] = 20;
    ir->src_paths.len = ir->src_paths.cap = 1;

    ir->fwd_calls = (UnitFwdCall *)calloc(1, sizeof(UnitFwdCall));
    ir->fwd_calls_len = 1;
    ir->fwd_calls[0].target_unit = 2;
    ir->fwd_calls[0].target_fn = 5;
    ir->fwd_calls[0].sec_id = 0;
    ir->fwd_calls[0].call_pc = 3;
    ir->fwd_calls[0].call_addr = 0x1003;
    ir->fwd_calls[0].is_fn_ptr = 1;

    ir->cb.code = (u8 *)malloc(sizeof(code_bytes));
    memcpy(ir->cb.code, code_bytes, sizeof(code_bytes));
    ir->cb.code_len = sizeof(code_bytes);

    ir->cb.secs = (CbCodeSec *)calloc(2, sizeof(CbCodeSec));
    ir->cb.secs_len = 2;
    ir->cb.secs[0].start_pc = 0;
    ir->cb.secs[0].start_addr = 0x1000;
    ir->cb.secs[0].len = 4;
    ir->cb.secs[0].relocs_len = 3;
    ir->cb.secs[0].fwd_len = 1;
    ir->cb.secs[0].helpers_mask = 0;
    ir->cb.secs[0].has_abs_data = 1;
    ir->cb.secs[1].start_pc = 4;
    ir->cb.secs[1].start_addr = 0x1004;
    ir->cb.secs[1].len = 3;
    ir->cb.secs[1].relocs_len = 3;
    ir->cb.secs[1].fwd_len = 0;
    ir->cb.secs[1].helpers_mask = (u16)(1U << 9);
    ir->cb.secs[1].has_abs_data = 0;

    ir->cb.relocs = (CbReloc *)calloc(6, sizeof(CbReloc));
    ir->cb.relocs_len = 6;
    ir->cb.relocs[0].kind = CB_REL_DATA;
    ir->cb.relocs[0].sec_id = 0;
    ir->cb.relocs[0].off = 2;
    ir->cb.relocs[0].u.data.sub_kind = CB_DREL_LO8;
    ir->cb.relocs[0].u.data.width = 1;
    ir->cb.relocs[0].u.data.target_region = CB_DATA_BSS;
    ir->cb.relocs[0].u.data.target_unit = 1;
    ir->cb.relocs[0].u.data.data_off = 64;
    ir->cb.relocs[1].kind = CB_REL_DATA;
    ir->cb.relocs[1].sec_id = 0;
    ir->cb.relocs[1].off = 3;
    ir->cb.relocs[1].u.data.sub_kind = CB_DREL_ABS;
    ir->cb.relocs[1].u.data.width = 4;
    ir->cb.relocs[1].u.data.target_region = CB_DATA_BSS;
    ir->cb.relocs[1].u.data.target_unit = 0;
    ir->cb.relocs[1].u.data.data_off = CB_HEAP_START_OFF;
    ir->cb.relocs[2].kind = CB_REL_EXTERN;
    ir->cb.relocs[2].sec_id = 0;
    ir->cb.relocs[2].off = 1;
    ir->cb.relocs[2].u.ext.name_off = 5;
    ir->cb.relocs[3].kind = CB_REL_CODE;
    ir->cb.relocs[3].sec_id = 1;
    ir->cb.relocs[3].off = 1;
    ir->cb.relocs[3].u.code.target_hunk = 2;
    ir->cb.relocs[4].kind = CB_REL_SEC;
    ir->cb.relocs[4].sec_id = 1;
    ir->cb.relocs[4].off = 1;
    ir->cb.relocs[4].u.sec.sub_kind = CB_DREL_HI8;
    ir->cb.relocs[4].u.sec.width = 1;
    ir->cb.relocs[4].u.sec.target_sec_off = 2;
    ir->cb.relocs[5].kind = CB_REL_HELPER;
    ir->cb.relocs[5].sec_id = 1;
    ir->cb.relocs[5].off = 2;
    ir->cb.relocs[5].u.helper.helper_id = 9;
    ir->cb.relocs[5].u.helper.entry_off = 4;

    ir->cb.data_init_relocs = (CbDataInitReloc *)calloc(2, sizeof(CbDataInitReloc));
    ir->cb.data_init_relocs_len = 2;
    ir->cb.data_init_relocs[0].patch_data_off = 0;
    ir->cb.data_init_relocs[0].target_val = 4;
    ir->cb.data_init_relocs[0].target_unit = 0;
    ir->cb.data_init_relocs[0].target_region = CB_DATA_INIT;
    ir->cb.data_init_relocs[0].addr_bytes = 4;
    ir->cb.data_init_relocs[0].is_code = 1;
    ir->cb.data_init_relocs[1].patch_data_off = 2;
    ir->cb.data_init_relocs[1].target_val = CB_HEAP_START_OFF;
    ir->cb.data_init_relocs[1].target_unit = 0;
    ir->cb.data_init_relocs[1].target_region = CB_DATA_BSS;
    ir->cb.data_init_relocs[1].addr_bytes = 4;
    ir->cb.data_init_relocs[1].is_code = 0;

    ir->cb.ext_names = (char *)malloc(sizeof(ext_names));
    memcpy(ir->cb.ext_names, ext_names, sizeof(ext_names));
    ir->cb.ext_names_len = sizeof(ext_names);

    ir->cb.init_data = (u8 *)malloc(sizeof(init_bytes));
    memcpy(ir->cb.init_data, init_bytes, sizeof(init_bytes));
    ir->cb.init_data_len = sizeof(init_bytes);
    ir->cb.bss_len = 128;
    ir->cb.init_align = 4;
    ir->cb.bss_align = 8;
}

static void assert_units_equal(const IrUnit *a_ir, const IrUnit *b_ir, int check_code) {
    CHECK(a_ir->fn_sigs.len == b_ir->fn_sigs.len);
    CHECK(memcmp(a_ir->fn_sigs.data, b_ir->fn_sigs.data, a_ir->fn_sigs.len * sizeof(FnSig)) == 0);
    CHECK(a_ir->cleanup_dispatch_idx == b_ir->cleanup_dispatch_idx);
    CHECK(a_ir->buffers.len == b_ir->buffers.len);
    CHECK(memcmp(a_ir->buffers.data, b_ir->buffers.data, a_ir->buffers.len * sizeof(BufferSym)) == 0);
    CHECK(a_ir->consts.len == b_ir->consts.len);
    CHECK(memcmp(a_ir->consts.data, b_ir->consts.data, a_ir->consts.len * sizeof(ConstSym)) == 0);
    CHECK(a_ir->type_pool.len == b_ir->type_pool.len);
    CHECK(memcmp(a_ir->type_pool.data, b_ir->type_pool.data, a_ir->type_pool.len) == 0);
    CHECK(a_ir->str_pool.len == b_ir->str_pool.len);
    CHECK(memcmp(a_ir->str_pool.data, b_ir->str_pool.data, a_ir->str_pool.len) == 0);
    CHECK(a_ir->ext_pool.len == b_ir->ext_pool.len);
    CHECK(memcmp(a_ir->ext_pool.data, b_ir->ext_pool.data, a_ir->ext_pool.len * sizeof(u32)) == 0);
    CHECK(a_ir->deps.len == b_ir->deps.len);
    CHECK(memcmp(a_ir->deps.data, b_ir->deps.data, a_ir->deps.len * sizeof(u16)) == 0);
    CHECK(a_ir->src_paths.len == b_ir->src_paths.len);
    CHECK(memcmp(a_ir->src_paths.data, b_ir->src_paths.data, a_ir->src_paths.len * sizeof(u32)) == 0);

    CHECK(a_ir->fwd_calls_len == b_ir->fwd_calls_len);
    if (check_code && a_ir->fwd_calls_len > 0)
        CHECK(memcmp(a_ir->fwd_calls, b_ir->fwd_calls, a_ir->fwd_calls_len * sizeof(UnitFwdCall)) == 0);

    CHECK(a_ir->cb.code_len == b_ir->cb.code_len);
    if (check_code && a_ir->cb.code_len > 0)
        CHECK(memcmp(a_ir->cb.code, b_ir->cb.code, a_ir->cb.code_len) == 0);
    CHECK(a_ir->cb.secs_len == b_ir->cb.secs_len);
    if (check_code && a_ir->cb.secs_len > 0)
        CHECK(memcmp(a_ir->cb.secs, b_ir->cb.secs, a_ir->cb.secs_len * sizeof(CbCodeSec)) == 0);
    CHECK(a_ir->cb.relocs_len == b_ir->cb.relocs_len);
    if (check_code && a_ir->cb.relocs_len > 0)
        CHECK(memcmp(a_ir->cb.relocs, b_ir->cb.relocs, a_ir->cb.relocs_len * sizeof(CbReloc)) == 0);
    CHECK(a_ir->cb.data_init_relocs_len == b_ir->cb.data_init_relocs_len);
    if (check_code && a_ir->cb.data_init_relocs_len > 0)
        CHECK(memcmp(a_ir->cb.data_init_relocs, b_ir->cb.data_init_relocs,
                     a_ir->cb.data_init_relocs_len * sizeof(CbDataInitReloc)) == 0);
    CHECK(a_ir->cb.ext_names_len == b_ir->cb.ext_names_len);
    if (check_code && a_ir->cb.ext_names_len > 0)
        CHECK(memcmp(a_ir->cb.ext_names, b_ir->cb.ext_names, a_ir->cb.ext_names_len) == 0);
    CHECK(a_ir->cb.init_data_len == b_ir->cb.init_data_len);
    if (check_code && a_ir->cb.init_data_len > 0)
        CHECK(memcmp(a_ir->cb.init_data, b_ir->cb.init_data, a_ir->cb.init_data_len) == 0);
    CHECK(a_ir->cb.bss_len == b_ir->cb.bss_len);
    CHECK(a_ir->cb.init_align == b_ir->cb.init_align);
    CHECK(a_ir->cb.bss_align == b_ir->cb.bss_align);
}

static I4oStatus test_write_i4o(const char *path, const I4oHeader *hdr, IrUnit *ir,
                                const I4oSrcStat *src_stats, size_t src_stats_len,
                                const I4oDep *deps, size_t deps_len, long *code_file_off_out) {
    I4oWriter w;
    I4oStatus st;
    CbUnitCode *cb = &ir->cb;
    size_t s, r_idx, f_idx, stream_off = 0;

    st = i4o_begin_write(&w, path, hdr, ir, src_stats, src_stats_len, deps, deps_len);
    if (st != I4O_OK)
        return st;
    if (code_file_off_out)
        *code_file_off_out = w.code_off;
    for (s = 0; s < cb->secs_len; s++) {
        u32 rcnt = 0, fcnt = 0;
        size_t slen = cb->secs[s].len;
        if (slen > 0)
            fwrite(cb->code + cb->secs[s].start_pc, 1, slen, w.fp);
        for (r_idx = 0; r_idx < cb->relocs_len; r_idx++) {
            if (cb->relocs[r_idx].sec_id == (u32)s) {
                fwrite(&cb->relocs[r_idx], sizeof(CbReloc), 1, w.fp);
                rcnt++;
            }
        }
        for (f_idx = 0; f_idx < ir->fwd_calls_len; f_idx++) {
            if (ir->fwd_calls[f_idx].sec_id == (u32)s) {
                fwrite(&ir->fwd_calls[f_idx], sizeof(UnitFwdCall), 1, w.fp);
                fcnt++;
            }
        }
        cb->secs[s].start_pc = stream_off;
        cb->secs[s].relocs_len = rcnt;
        cb->secs[s].fwd_len = fcnt;
        stream_off += slen + (size_t)rcnt * sizeof(CbReloc) + (size_t)fcnt * sizeof(UnitFwdCall);
    }
    return i4o_end_write(&w, hdr, ir);
}

int main(void) {
    const char *obj_path = "build/test_unit.i4o";
    const char *src_path = "build/test_i4o_src.ir4";
    IrUnit ir_w, ir_r;
    I4oHeader hdr, bad_hdr;
    I4oSrcStat st;
    I4oDep dep_in, *deps_out = NULL;
    size_t deps_out_len = 0;
    u16 self_uid = 0;
    FILE *fp;
    long code_off = -1;
    u8 disk_code[7];

    /* Create a temporary source file for freshness testing */
    fp = fopen(src_path, "wb");
    if (!fp)
        fail("create temp source file");
    fwrite(": main 0 ;\n", 1, 11, fp);
    fclose(fp);

    st.path = src_path;
    CHECK(i4o_stat_file(src_path, &st.file_size, &st.mtime_lo, &st.mtime_hi) == 0);
    CHECK(st.file_size == 11);

    fill_sample_unit(&ir_w);
    ir_w.iface_hash = i4o_compute_iface_hash(&ir_w);
    CHECK(ir_w.iface_hash != 0);
    hdr.flags = 0;
    hdr.base_addr = 0x0801;
    hdr.code_len = (u32)ir_w.cb.code_len;
    hdr.self_uid = 3;
    hdr.target_name = "6502";
    hdr.platform_name = "c64";
    dep_in.saved_uid = 1;
    dep_in.iface_hash = 0xCAFEBABEUL;
    dep_in.path = (char *)"lib/stdio.ir4";

    /* 1. Write and read back interface */
    {
        long write_code_off = -1;
        CHECK(test_write_i4o(obj_path, &hdr, &ir_w, &st, 1, &dep_in, 1, &write_code_off) == I4O_OK);
        CHECK(i4o_read(obj_path, &hdr, src_path, 1, &ir_r, &code_off, &self_uid, &deps_out,
                       &deps_out_len) == I4O_OK);
        CHECK(code_off > 0 && code_off == write_code_off);
        CHECK(self_uid == 3);
        CHECK(ir_r.iface_hash == ir_w.iface_hash);
        CHECK(deps_out_len == 1 && deps_out[0].saved_uid == 1 &&
              deps_out[0].iface_hash == 0xCAFEBABEUL &&
              strcmp(deps_out[0].path, "lib/stdio.ir4") == 0);
        i4o_free_deps(deps_out, deps_out_len);
    }

    /* Verify iface_hash sensitivity to ABI vs link-only fields */
    {
        u32 h0 = i4o_compute_iface_hash(&ir_w);
        u16 orig_flags = ir_w.fn_sigs.data[0].flags;
        u16 orig_bank = ir_w.fn_sigs.data[0].bank;
        size_t orig_addr = ir_w.fn_sigs.data[0].addr;
        size_t orig_off = ir_w.buffers.data[0].offset;
        i32 orig_cval = ir_w.consts.data[0].w_val;
        double orig_fval = ir_w.consts.data[0].f_val;

        /* Non-ABI link/caller mutations (and unused union-like ConstSym fields)
         * must NOT alter iface_hash */
        ir_w.fn_sigs.data[0].addr ^= 0x1234U;
        ir_w.fn_sigs.data[0].bank ^= 3U;
        ir_w.fn_sigs.data[0].flags |= FN_FL_ADDR_TAKEN | FN_FL_HAS_ADDR;
        ir_w.consts.data[0].w_val += 1;
        CHECK(i4o_compute_iface_hash(&ir_w) == h0);
        ir_w.fn_sigs.data[0].addr = orig_addr;
        ir_w.fn_sigs.data[0].bank = orig_bank;
        ir_w.fn_sigs.data[0].flags = orig_flags;
        ir_w.consts.data[0].w_val = orig_cval;

        /* ABI changes MUST alter iface_hash */
        ir_w.fn_sigs.data[0].flags ^= FN_FL_DOES_ICALL;
        CHECK(i4o_compute_iface_hash(&ir_w) != h0);
        ir_w.fn_sigs.data[0].flags = orig_flags;

        ir_w.fn_sigs.data[0].flags ^= FN_FL_PINNED;
        CHECK(i4o_compute_iface_hash(&ir_w) != h0);
        ir_w.fn_sigs.data[0].flags = orig_flags;

        ir_w.buffers.data[0].offset += 4;
        CHECK(i4o_compute_iface_hash(&ir_w) != h0);
        ir_w.buffers.data[0].offset = orig_off;

        ir_w.consts.data[0].f_val += 1.0;
        CHECK(i4o_compute_iface_hash(&ir_w) != h0);
        ir_w.consts.data[0].f_val = orig_fval;
    }
    assert_units_equal(&ir_w, &ir_r, 0);
    i4o_free_unit(&ir_r);

    /* Root path mismatch must fail with I4O_ERR_STALE */
    CHECK(i4o_read(obj_path, &hdr, "other/dir.ir4", 1, &ir_r, NULL, NULL, NULL, NULL) ==
          I4O_ERR_STALE);

    /* 2. Read back interface and verify on-demand disk sub-blocks */
    code_off = -1;
    CHECK(i4o_read(obj_path, &hdr, src_path, 1, &ir_r, &code_off, NULL, NULL, NULL) == I4O_OK);
    CHECK(ir_r.cb.code == NULL);
    CHECK(ir_r.cb.relocs == NULL);
    CHECK(code_off > 0);
    assert_units_equal(&ir_w, &ir_r, 0);
    {
        size_t plen = strlen(obj_path) + 1;
        size_t rlen = 0;
        const CbReloc *rarr;
        UnitFwdCall disk_fc;
        ir_r.cb.code_path = (char *)malloc(plen);
        memcpy(ir_r.cb.code_path, obj_path, plen);
        ir_r.cb.code_file_off = code_off;
        CHECK(i4o_load_unit_data(&ir_r.cb) == 0);
        CHECK(i4o_load_unit_secs(&ir_r.cb) == 0);
        CHECK(ir_r.cb.secs_len == 2);
        CHECK(ir_r.cb.secs[0].start_pc == 0);
        CHECK(ir_r.cb.secs[1].start_pc == 4 + 3 * sizeof(CbReloc) + sizeof(UnitFwdCall));
        rarr = cb_read_unit_sec_relocs(&ir_r.cb, 0, &rlen);
        CHECK(rlen == 3 && memcmp(ir_w.cb.relocs, rarr, 3 * sizeof(CbReloc)) == 0);
        rarr = cb_read_unit_sec_relocs(&ir_r.cb, 1, &rlen);
        CHECK(rlen == 3 && memcmp(ir_w.cb.relocs + 3, rarr, 3 * sizeof(CbReloc)) == 0);
        cb_read_unit_sec_tail(&ir_r.cb, 0, 4 + 3 * sizeof(CbReloc), &disk_fc, sizeof(UnitFwdCall));
        CHECK(memcmp(ir_w.fwd_calls, &disk_fc, sizeof(UnitFwdCall)) == 0);
    }
    fp = fopen(obj_path, "rb");
    CHECK(fp != NULL);
    CHECK(fseek(fp, code_off + (long)ir_r.cb.secs[0].start_pc, SEEK_SET) == 0);
    CHECK(fread(disk_code, 1, 4, fp) == 4);
    CHECK(fseek(fp, code_off + (long)ir_r.cb.secs[1].start_pc, SEEK_SET) == 0);
    CHECK(fread(disk_code + 4, 1, 3, fp) == 3);
    fclose(fp);
    CHECK(memcmp(disk_code, ir_w.cb.code, ir_w.cb.code_len) == 0);
    i4o_free_unit(&ir_r);
    cb_cleanup();

    /* 3. Target / platform / base_addr mismatch */
    bad_hdr = hdr;
    bad_hdr.target_name = "z80";
    CHECK(i4o_read(obj_path, &bad_hdr, NULL, 0, &ir_r, NULL, NULL, NULL, NULL) == I4O_ERR_TARGET);
    bad_hdr = hdr;
    bad_hdr.platform_name = "sim65";
    CHECK(i4o_read(obj_path, &bad_hdr, NULL, 0, &ir_r, NULL, NULL, NULL, NULL) == I4O_ERR_TARGET);
    bad_hdr = hdr;
    bad_hdr.base_addr = 0x0100;
    CHECK(i4o_read(obj_path, &bad_hdr, NULL, 0, &ir_r, NULL, NULL, NULL, NULL) == I4O_ERR_TARGET);

    /* 4. Stale detection when source changes size */
    fp = fopen(src_path, "wb");
    CHECK(fp != NULL);
    fwrite(": main 1 ;\n ", 1, 12, fp);
    fclose(fp);
    CHECK(i4o_read(obj_path, &hdr, src_path, 1, &ir_r, NULL, NULL, NULL, NULL) == I4O_ERR_STALE);
    /* With check_fresh = 0 (explicit mode), still loads */
    CHECK(i4o_read(obj_path, &hdr, NULL, 0, &ir_r, NULL, NULL, NULL, NULL) == I4O_OK);
    i4o_free_unit(&ir_r);

    /* 5. Version mismatch and truncation checks */
    {
        u8 buf[4096];
        size_t n;
        u8 orig_b4;
        fp = fopen(obj_path, "rb");
        CHECK(fp != NULL);
        n = fread(buf, 1, sizeof(buf), fp);
        fclose(fp);
        CHECK(n > 16);

        /* Corrupt build_tag byte */
        orig_b4 = buf[4];
        buf[4] ^= 0xFF;
        fp = fopen(obj_path, "wb");
        CHECK(fp != NULL);
        fwrite(buf, 1, n, fp);
        fclose(fp);
        CHECK(i4o_read(obj_path, &hdr, NULL, 0, &ir_r, NULL, NULL, NULL, NULL) == I4O_ERR_VERSION);

        /* Restore build_tag, truncate file */
        buf[4] = orig_b4;
        fp = fopen(obj_path, "wb");
        CHECK(fp != NULL);
        fwrite(buf, 1, n - 10, fp);
        fclose(fp);
        if (i4o_read(obj_path, &hdr, NULL, 0, &ir_r, NULL, NULL, NULL, NULL) == I4O_OK) {
            ir_r.cb.code_path = (char *)obj_path;
            CHECK(i4o_load_unit_data(&ir_r.cb) != 0 || i4o_load_unit_secs(&ir_r.cb) != 0);
            ir_r.cb.code_path = NULL;
            i4o_free_unit(&ir_r);
        }
    }

    /* 6. Empty unit round-trip */
    i4o_free_unit(&ir_w);
    memset(&ir_w, 0, sizeof(ir_w));
    hdr.code_len = 0;
    CHECK(test_write_i4o(obj_path, &hdr, &ir_w, NULL, 0, NULL, 0, NULL) == I4O_OK);
    CHECK(i4o_read(obj_path, &hdr, NULL, 0, &ir_r, &code_off, NULL, NULL, NULL) == I4O_OK);
    assert_units_equal(&ir_w, &ir_r, 0);
    /* Empty src_stats must fail check_fresh = 1 */
    i4o_free_unit(&ir_r);
    CHECK(i4o_read(obj_path, &hdr, NULL, 1, &ir_r, NULL, NULL, NULL, NULL) == I4O_ERR_STALE);

    remove(obj_path);
    remove(src_path);
    printf("OK: test_i4o\n");
    return 0;
}
