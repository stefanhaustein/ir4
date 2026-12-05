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

static void fill_sample_unit(IrUnit *ir, CompiledUnit *cu) {
    static const char strs[] = "main\0helper\0buf0\0PI\0puts\0";
    static const u8 types[] = {TY_NONE, TY_W, TY_A, TY_F};
    static const u32 exts[] = {0, 12};
    static const u8 code_bytes[] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77};
    static const u8 init_bytes[] = {0xAA, 0xBB, 0xCC, 0xDD};
    static const char ext_names[] = "puts\0printf\0";

    memset(ir, 0, sizeof(*ir));
    memset(cu, 0, sizeof(*cu));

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
    ir->fn_sigs.data[0].type_off = 0;
    ir->fn_sigs.data[0].flags = FN_FL_DEFINED;
    ir->fn_sigs.data[0].in_cnt = 1;
    ir->fn_sigs.data[0].out_cnt = 1;
    ir->fn_sigs.data[1].name_off = 5;
    ir->fn_sigs.data[1].addr = 0x1020;
    ir->fn_sigs.data[1].type_off = 2;
    ir->fn_sigs.data[1].ext_off = 1;
    ir->fn_sigs.data[1].flags = FN_FL_EXTERN | FN_FL_IMPORT;
    ir->fn_sigs.data[1].req_rank = 2;
    ir->fn_sigs.data[1].req_group = 3;
    ir->fn_sigs.data[1].bank = 1;
    ir->fn_sigs.data[1].import_unit = 4;
    ir->fn_sigs.data[1].import_idx = 7;
    ir->fn_sigs.data[1].in_cnt = 1;
    ir->fn_sigs.data[1].out_cnt = 1;

    ir->init_fns.data = (size_t *)malloc(sizeof(size_t));
    ir->init_fns.data[0] = 0;
    ir->init_fns.len = ir->init_fns.cap = 1;

    ir->cleanup_fns.data = (size_t *)malloc(sizeof(size_t));
    ir->cleanup_fns.data[0] = 1;
    ir->cleanup_fns.len = ir->cleanup_fns.cap = 1;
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

    cu->fn_sec_id = (u32 *)malloc(2 * sizeof(u32));
    cu->fn_sec_id[0] = 0;
    cu->fn_sec_id[1] = CB_NO_SEC;
    cu->fn_is_code = (u8 *)malloc(2);
    cu->fn_is_code[0] = 1;
    cu->fn_is_code[1] = 0;
    cu->fn_does_icall = (u8 *)malloc(2);
    cu->fn_does_icall[0] = 0;
    cu->fn_does_icall[1] = 1;

    cu->fwd_calls = (UnitFwdCall *)calloc(1, sizeof(UnitFwdCall));
    cu->fwd_calls_len = 1;
    cu->fwd_calls[0].target_unit = 2;
    cu->fwd_calls[0].target_fn = 5;
    cu->fwd_calls[0].sec_id = 0;
    cu->fwd_calls[0].call_pc = 3;
    cu->fwd_calls[0].call_addr = 0x1003;
    cu->fwd_calls[0].is_fn_ptr = 1;

    cu->cb.code = (u8 *)malloc(sizeof(code_bytes));
    memcpy(cu->cb.code, code_bytes, sizeof(code_bytes));
    cu->cb.code_len = sizeof(code_bytes);

    cu->cb.secs = (CbCodeSec *)calloc(1, sizeof(CbCodeSec));
    cu->cb.secs_len = 1;
    cu->cb.secs[0].start_pc = 0;
    cu->cb.secs[0].start_addr = 0x1000;
    cu->cb.secs[0].len = sizeof(code_bytes);

    cu->cb.relocs = (CbDataReloc *)calloc(2, sizeof(CbDataReloc));
    cu->cb.relocs_len = 2;
    cu->cb.relocs[0].split = 1;
    cu->cb.relocs[0].width = 3;
    cu->cb.relocs[0].rel_kind = CB_DREL_ABS;
    cu->cb.relocs[0].target_region = CB_DATA_BSS;
    cu->cb.relocs[0].target_unit = 1;
    cu->cb.relocs[0].sec_id = 0;
    cu->cb.relocs[0].off1 = 2;
    cu->cb.relocs[0].off2 = 4;
    cu->cb.relocs[0].data_offset = 64;
    cu->cb.relocs[1].split = 0;
    cu->cb.relocs[1].width = 4;
    cu->cb.relocs[1].rel_kind = CB_DREL_ABS;
    cu->cb.relocs[1].target_region = CB_DATA_BSS;
    cu->cb.relocs[1].target_unit = 0;
    cu->cb.relocs[1].sec_id = 0;
    cu->cb.relocs[1].off1 = 5;
    cu->cb.relocs[1].data_offset = CB_HEAP_START_OFF;

    cu->cb.data_init_relocs = (CbDataInitReloc *)calloc(2, sizeof(CbDataInitReloc));
    cu->cb.data_init_relocs_len = 2;
    cu->cb.data_init_relocs[0].patch_data_off = 0;
    cu->cb.data_init_relocs[0].target_val = 4;
    cu->cb.data_init_relocs[0].target_unit = 0;
    cu->cb.data_init_relocs[0].target_region = CB_DATA_INIT;
    cu->cb.data_init_relocs[0].addr_bytes = 4;
    cu->cb.data_init_relocs[0].is_code = 1;
    cu->cb.data_init_relocs[1].patch_data_off = 2;
    cu->cb.data_init_relocs[1].target_val = CB_HEAP_START_OFF;
    cu->cb.data_init_relocs[1].target_unit = 0;
    cu->cb.data_init_relocs[1].target_region = CB_DATA_BSS;
    cu->cb.data_init_relocs[1].addr_bytes = 4;
    cu->cb.data_init_relocs[1].is_code = 0;

    cu->cb.ext_relocs = (CbExternReloc *)calloc(1, sizeof(CbExternReloc));
    cu->cb.ext_relocs_len = 1;
    cu->cb.ext_relocs[0].sec_id = 0;
    cu->cb.ext_relocs[0].patch_offset = 4;
    cu->cb.ext_relocs[0].name_off = 5;

    cu->cb.ext_names = (char *)malloc(sizeof(ext_names));
    memcpy(cu->cb.ext_names, ext_names, sizeof(ext_names));
    cu->cb.ext_names_len = sizeof(ext_names);

    cu->cb.code_relocs = (CbCodeReloc *)calloc(1, sizeof(CbCodeReloc));
    cu->cb.code_relocs_len = 1;
    cu->cb.code_relocs[0].sec_id = 0;
    cu->cb.code_relocs[0].patch_offset = 1;
    cu->cb.code_relocs[0].target_hunk = 2;

    cu->cb.sec_relocs = (CbSecCodeReloc *)calloc(1, sizeof(CbSecCodeReloc));
    cu->cb.sec_relocs_len = 1;
    cu->cb.sec_relocs[0].sec_id = 0;
    cu->cb.sec_relocs[0].width = 4;
    cu->cb.sec_relocs[0].split = 1;
    cu->cb.sec_relocs[0].off1 = 1;
    cu->cb.sec_relocs[0].off2 = 3;
    cu->cb.sec_relocs[0].target_sec_off = 5;

    cu->cb.helper_relocs = (CbHelperReloc *)calloc(1, sizeof(CbHelperReloc));
    cu->cb.helper_relocs_len = 1;
    cu->cb.helper_relocs[0].sec_id = 0;
    cu->cb.helper_relocs[0].call_pc = 2;
    cu->cb.helper_relocs[0].call_addr = 0x1002;
    cu->cb.helper_relocs[0].helper_id = 9;
    cu->cb.helper_relocs[0].entry_off = 4;

    cu->cb.init_data = (u8 *)malloc(sizeof(init_bytes));
    memcpy(cu->cb.init_data, init_bytes, sizeof(init_bytes));
    cu->cb.init_data_len = sizeof(init_bytes);
    cu->cb.bss_len = 128;
    cu->cb.init_align = 4;
    cu->cb.bss_align = 8;
}

static void assert_units_equal(const IrUnit *a_ir, const CompiledUnit *a_cu,
                               const IrUnit *b_ir, const CompiledUnit *b_cu, int check_code) {
    CHECK(a_ir->fn_sigs.len == b_ir->fn_sigs.len);
    CHECK(memcmp(a_ir->fn_sigs.data, b_ir->fn_sigs.data, a_ir->fn_sigs.len * sizeof(FnSig)) == 0);
    CHECK(a_ir->init_fns.len == b_ir->init_fns.len);
    CHECK(memcmp(a_ir->init_fns.data, b_ir->init_fns.data, a_ir->init_fns.len * sizeof(size_t)) == 0);
    CHECK(a_ir->cleanup_fns.len == b_ir->cleanup_fns.len);
    CHECK(memcmp(a_ir->cleanup_fns.data, b_ir->cleanup_fns.data, a_ir->cleanup_fns.len * sizeof(size_t)) == 0);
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

    if (a_ir->fn_sigs.len > 0) {
        CHECK(memcmp(a_cu->fn_sec_id, b_cu->fn_sec_id, a_ir->fn_sigs.len * sizeof(u32)) == 0);
        CHECK(memcmp(a_cu->fn_is_code, b_cu->fn_is_code, a_ir->fn_sigs.len) == 0);
        CHECK(memcmp(a_cu->fn_does_icall, b_cu->fn_does_icall, a_ir->fn_sigs.len) == 0);
    }
    CHECK(a_cu->fwd_calls_len == b_cu->fwd_calls_len);
    if (a_cu->fwd_calls_len > 0)
        CHECK(memcmp(a_cu->fwd_calls, b_cu->fwd_calls, a_cu->fwd_calls_len * sizeof(UnitFwdCall)) == 0);

    CHECK(a_cu->cb.code_len == b_cu->cb.code_len);
    if (check_code && a_cu->cb.code_len > 0)
        CHECK(memcmp(a_cu->cb.code, b_cu->cb.code, a_cu->cb.code_len) == 0);
    CHECK(a_cu->cb.secs_len == b_cu->cb.secs_len);
    if (a_cu->cb.secs_len > 0)
        CHECK(memcmp(a_cu->cb.secs, b_cu->cb.secs, a_cu->cb.secs_len * sizeof(CbCodeSec)) == 0);
    CHECK(a_cu->cb.relocs_len == b_cu->cb.relocs_len);
    if (a_cu->cb.relocs_len > 0)
        CHECK(memcmp(a_cu->cb.relocs, b_cu->cb.relocs, a_cu->cb.relocs_len * sizeof(CbDataReloc)) == 0);
    CHECK(a_cu->cb.data_init_relocs_len == b_cu->cb.data_init_relocs_len);
    if (a_cu->cb.data_init_relocs_len > 0)
        CHECK(memcmp(a_cu->cb.data_init_relocs, b_cu->cb.data_init_relocs,
                     a_cu->cb.data_init_relocs_len * sizeof(CbDataInitReloc)) == 0);
    CHECK(a_cu->cb.ext_relocs_len == b_cu->cb.ext_relocs_len);
    if (a_cu->cb.ext_relocs_len > 0)
        CHECK(memcmp(a_cu->cb.ext_relocs, b_cu->cb.ext_relocs,
                     a_cu->cb.ext_relocs_len * sizeof(CbExternReloc)) == 0);
    CHECK(a_cu->cb.ext_names_len == b_cu->cb.ext_names_len);
    if (a_cu->cb.ext_names_len > 0)
        CHECK(memcmp(a_cu->cb.ext_names, b_cu->cb.ext_names, a_cu->cb.ext_names_len) == 0);
    CHECK(a_cu->cb.code_relocs_len == b_cu->cb.code_relocs_len);
    if (a_cu->cb.code_relocs_len > 0)
        CHECK(memcmp(a_cu->cb.code_relocs, b_cu->cb.code_relocs,
                     a_cu->cb.code_relocs_len * sizeof(CbCodeReloc)) == 0);
    CHECK(a_cu->cb.sec_relocs_len == b_cu->cb.sec_relocs_len);
    if (a_cu->cb.sec_relocs_len > 0)
        CHECK(memcmp(a_cu->cb.sec_relocs, b_cu->cb.sec_relocs,
                     a_cu->cb.sec_relocs_len * sizeof(CbSecCodeReloc)) == 0);
    CHECK(a_cu->cb.helper_relocs_len == b_cu->cb.helper_relocs_len);
    if (a_cu->cb.helper_relocs_len > 0)
        CHECK(memcmp(a_cu->cb.helper_relocs, b_cu->cb.helper_relocs,
                     a_cu->cb.helper_relocs_len * sizeof(CbHelperReloc)) == 0);
    CHECK(a_cu->cb.init_data_len == b_cu->cb.init_data_len);
    if (a_cu->cb.init_data_len > 0)
        CHECK(memcmp(a_cu->cb.init_data, b_cu->cb.init_data, a_cu->cb.init_data_len) == 0);
    CHECK(a_cu->cb.bss_len == b_cu->cb.bss_len);
    CHECK(a_cu->cb.init_align == b_cu->cb.init_align);
    CHECK(a_cu->cb.bss_align == b_cu->cb.bss_align);
}

int main(void) {
    const char *obj_path = "build/test_unit.i4o";
    const char *src_path = "build/test_i4o_src.ir4";
    IrUnit ir_w, ir_r;
    CompiledUnit cu_w, cu_r;
    I4oHeader hdr, bad_hdr;
    I4oSrcStat st;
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

    fill_sample_unit(&ir_w, &cu_w);
    hdr.version = I4O_VERSION;
    hdr.flags = 0;
    hdr.base_addr = 0x0801;
    hdr.code_len = (u32)cu_w.cb.code_len;
    hdr.target_name = "6502";
    hdr.platform_name = "c64";

    /* 1. Write and read back with load_code = 1 */
    CHECK(i4o_write(obj_path, &hdr, &ir_w, &cu_w, &st, 1) == I4O_OK);
    CHECK(i4o_read(obj_path, &hdr, 1, 1, &ir_r, &cu_r, &code_off) == I4O_OK);
    CHECK(code_off > 0);
    assert_units_equal(&ir_w, &cu_w, &ir_r, &cu_r, 1);
    i4o_free_unit(&ir_r, &cu_r);

    /* 2. Read back with load_code = 0 and verify disk code offset */
    code_off = -1;
    CHECK(i4o_read(obj_path, &hdr, 1, 0, &ir_r, &cu_r, &code_off) == I4O_OK);
    CHECK(cu_r.cb.code == NULL);
    CHECK(code_off > 0);
    assert_units_equal(&ir_w, &cu_w, &ir_r, &cu_r, 0);
    fp = fopen(obj_path, "rb");
    CHECK(fp != NULL);
    CHECK(fseek(fp, code_off, SEEK_SET) == 0);
    CHECK(fread(disk_code, 1, cu_w.cb.code_len, fp) == cu_w.cb.code_len);
    fclose(fp);
    CHECK(memcmp(disk_code, cu_w.cb.code, cu_w.cb.code_len) == 0);
    i4o_free_unit(&ir_r, &cu_r);

    /* 3. Target / platform / base_addr mismatch */
    bad_hdr = hdr;
    bad_hdr.target_name = "z80";
    CHECK(i4o_read(obj_path, &bad_hdr, 0, 1, &ir_r, &cu_r, NULL) == I4O_ERR_TARGET);
    bad_hdr = hdr;
    bad_hdr.platform_name = "sim65";
    CHECK(i4o_read(obj_path, &bad_hdr, 0, 1, &ir_r, &cu_r, NULL) == I4O_ERR_TARGET);
    bad_hdr = hdr;
    bad_hdr.base_addr = 0x0100;
    CHECK(i4o_read(obj_path, &bad_hdr, 0, 1, &ir_r, &cu_r, NULL) == I4O_ERR_TARGET);

    /* 4. Stale detection when source changes size */
    fp = fopen(src_path, "wb");
    CHECK(fp != NULL);
    fwrite(": main 1 ;\n ", 1, 12, fp);
    fclose(fp);
    CHECK(i4o_read(obj_path, &hdr, 1, 1, &ir_r, &cu_r, NULL) == I4O_ERR_STALE);
    /* With check_fresh = 0 (explicit mode), still loads */
    CHECK(i4o_read(obj_path, &hdr, 0, 1, &ir_r, &cu_r, NULL) == I4O_OK);
    i4o_free_unit(&ir_r, &cu_r);

    /* 5. Version mismatch and truncation checks */
    {
        u8 buf[4096];
        size_t n;
        fp = fopen(obj_path, "rb");
        CHECK(fp != NULL);
        n = fread(buf, 1, sizeof(buf), fp);
        fclose(fp);
        CHECK(n > 16);

        /* Bump version byte */
        buf[4] = 99;
        fp = fopen(obj_path, "wb");
        CHECK(fp != NULL);
        fwrite(buf, 1, n, fp);
        fclose(fp);
        CHECK(i4o_read(obj_path, &hdr, 0, 1, &ir_r, &cu_r, NULL) == I4O_ERR_VERSION);

        /* Restore version, truncate file */
        buf[4] = 1;
        fp = fopen(obj_path, "wb");
        CHECK(fp != NULL);
        fwrite(buf, 1, n - 10, fp);
        fclose(fp);
        CHECK(i4o_read(obj_path, &hdr, 0, 1, &ir_r, &cu_r, NULL) == I4O_ERR_FORMAT);
    }

    /* 6. Empty unit round-trip */
    i4o_free_unit(&ir_w, &cu_w);
    memset(&ir_w, 0, sizeof(ir_w));
    memset(&cu_w, 0, sizeof(cu_w));
    hdr.code_len = 0;
    CHECK(i4o_write(obj_path, &hdr, &ir_w, &cu_w, NULL, 0) == I4O_OK);
    CHECK(i4o_read(obj_path, &hdr, 0, 1, &ir_r, &cu_r, &code_off) == I4O_OK);
    assert_units_equal(&ir_w, &cu_w, &ir_r, &cu_r, 1);
    /* Empty src_stats must fail check_fresh = 1 */
    i4o_free_unit(&ir_r, &cu_r);
    CHECK(i4o_read(obj_path, &hdr, 1, 1, &ir_r, &cu_r, NULL) == I4O_ERR_STALE);

    remove(obj_path);
    remove(src_path);
    printf("OK: test_i4o\n");
    return 0;
}
