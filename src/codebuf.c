/* codebuf.c - Shared binary code & data emission buffer for IR4th */
#include "codebuf.h"

typedef CbDataInitReloc DataInitReloc;
typedef CbCodeSec CodeSec;

VEC_OF_LARGE(ByteVec, u8);
VEC_OF_LARGE(RelocVec, CbReloc);
VEC_OF_LARGE(DataInitRelocVec, DataInitReloc);
VEC_OF_LARGE(BankDescVec, BankDesc);
VEC_OF_LARGE(CodeSecVec, CodeSec);

typedef struct {
    ByteVec init_buf;
    DataInitRelocVec init_relocs;
    size_t bss_len;
    u8 init_align;
    u8 bss_align;
} UnitDataAcc;

VEC_OF_LARGE(UnitDataVec, UnitDataAcc);

typedef struct {
    const CbUnitCode *uc;
    u32 old_sec_id;
    u32 new_sec_id;
} LinkedAbsSec;

VEC_OF_LARGE(LinkedAbsSecVec, LinkedAbsSec);

static ByteVec code_buf;
static size_t flushed_len = 0;
static size_t flush_watermark = 0;
static FILE *spill_fp = NULL;
static FILE *unit_stream_fp = NULL;
static const CbUnitCode *unit_stream_uc = NULL;
static FILE *unit_emit_fp = NULL;
static size_t unit_stream_off = 0;
static size_t unit_total_code_len = 0;
static size_t unit_total_relocs_len = 0;
static Bool unit_has_rt_init_relocs = false;
static RelocVec sec_relocs;
static LinkedAbsSecVec linked_abs_secs;

static void close_unit_stream(void) {
    if (unit_stream_fp) {
        fclose(unit_stream_fp);
        unit_stream_fp = NULL;
    }
    unit_stream_uc = NULL;
}

static void open_unit_stream(const CbUnitCode *uc) {
    if (!uc || !uc->code_path || uc->code_file_off < 0)
        ir4_die("unit .i4o stream missing");
    if (unit_stream_uc != uc) {
        close_unit_stream();
        unit_stream_fp = fopen(uc->code_path, "rb");
        if (!unit_stream_fp)
            ir4_die("cannot reopen unit .i4o for streaming");
        unit_stream_uc = uc;
    }
}
static size_t base_addr = 0x0100; /* Default: CP/M .COM load address */
static Bool target_big_endian = false;
static ByteVec data_buf;
static size_t data_init_size = 0;
static size_t heap_ptr_off = CB_HEAP_START_OFF;
static RelocVec relocs;
static DataInitRelocVec data_init_relocs;
static ByteVec ext_names;
static u8 helper_forced[CB_MAX_HELPERS];
static size_t helper_addrs[CB_MAX_HELPERS];
static BankDescVec banks;
static CodeSecVec secs;
static u32 cur_sec_id = CB_NO_SEC;
static size_t cur_sec_start = 0;
static u16 cur_unit_id = 0;
static u16 default_reloc_unit = 0;
static u8 default_reloc_region = CB_DATA_INIT;
static u16 reloc_target_unit = 0;
static u8 reloc_target_region = CB_DATA_INIT;
static size_t cfg_bank_base = 0;
static size_t cfg_bank_size = 0;
static size_t cfg_data_base = 0;
static u16 cur_bank_id = 0;
static Bool in_unit_emit = false;
static Bool unit_data_mode = false;
static u8 *prefix_bytes = NULL;
static size_t prefix_len = 0;
static u8 *prefix_data_bytes = NULL;
static size_t prefix_data_len = 0;
static size_t prefix_data_init_len = 0;
static CbReloc *prefix_relocs = NULL;
static size_t prefix_reloc_len = 0;
static UnitDataVec unit_data;
static ByteVec rt_init_buf;
static DataInitRelocVec rt_init_relocs;
static u8 rt_init_align = 1;
static size_t rt_bss_len = 0;
static u8 rt_bss_align = 1;
static size_t *linked_unit_init_base = NULL;
static size_t *linked_unit_bss_base = NULL;
static size_t linked_num_units = 0;
static size_t linked_rt_init_base = 0;
static size_t linked_rt_bss_base = 0;
static FILE *saved_spill_fp = NULL;

static size_t align_offset(size_t off, u8 align) {
    if (align > 1) {
        if ((align & (align - 1)) == 0) {
            size_t mask = (size_t)(align - 1);
            off = (off + mask) & ~mask;
        } else {
            size_t rem = off % align;
            if (rem != 0)
                off += align - rem;
        }
    }
    return off;
}

static UnitDataAcc *get_unit_data(u16 uid) {
    while (unit_data.len <= (size_t)uid) {
        UnitDataAcc *u = VEC_ADD_L(unit_data);
        memset(u, 0, sizeof(*u));
        u->init_align = 1;
        u->bss_align = 1;
    }
    return &unit_data.data[uid];
}

static DataInitRelocVec *cur_init_reloc_vec(void) {
    return unit_data_mode ? &get_unit_data(cur_unit_id)->init_relocs : &data_init_relocs;
}

static void free_unit_data_vecs(void) {
    size_t i;
    for (i = 0; i < unit_data.len; i++) {
        free(unit_data.data[i].init_buf.data);
        free(unit_data.data[i].init_relocs.data);
    }
    free(unit_data.data);
    unit_data.data = NULL;
    unit_data.len = 0;
    unit_data.cap = 0;
    free(rt_init_buf.data);
    rt_init_buf.data = NULL;
    rt_init_buf.len = 0;
    rt_init_buf.cap = 0;
    free(rt_init_relocs.data);
    rt_init_relocs.data = NULL;
    rt_init_relocs.len = 0;
    rt_init_relocs.cap = 0;
    rt_init_align = 1;
    rt_bss_len = 0;
    rt_bss_align = 1;
}

/* Code buffer & emission */

void cb_cleanup(void) {
    spill_fp = NULL;
    saved_spill_fp = NULL;
    free(prefix_bytes);
    prefix_bytes = NULL;
    prefix_len = 0;
    free(prefix_data_bytes);
    prefix_data_bytes = NULL;
    prefix_data_len = 0;
    prefix_data_init_len = 0;
    free(prefix_relocs);
    prefix_relocs = NULL;
    prefix_reloc_len = 0;
    free_unit_data_vecs();
    free(linked_unit_init_base);
    linked_unit_init_base = NULL;
    free(linked_unit_bss_base);
    linked_unit_bss_base = NULL;
    linked_num_units = 0;
    linked_rt_init_base = 0;
    linked_rt_bss_base = 0;
    in_unit_emit = false;
    unit_data_mode = false;
    default_reloc_unit = 0;
    default_reloc_region = CB_DATA_INIT;
    reloc_target_unit = 0;
    reloc_target_region = CB_DATA_INIT;
    flushed_len = 0;
    flush_watermark = 0;
    unit_emit_fp = NULL;
    unit_stream_off = 0;
    unit_total_code_len = 0;
    unit_total_relocs_len = 0;
    unit_has_rt_init_relocs = false;
    free(sec_relocs.data);
    sec_relocs.data = NULL;
    sec_relocs.len = 0;
    sec_relocs.cap = 0;
    free(linked_abs_secs.data);
    linked_abs_secs.data = NULL;
    linked_abs_secs.len = 0;
    linked_abs_secs.cap = 0;
    close_unit_stream();
}

void cb_set_spill_file(FILE *fp) {
    cb_cleanup();
    spill_fp = fp;
}

void cb_reset(size_t base, Bool big_endian) {
    BankDesc *b0;
    close_unit_stream();
    cb_cleanup();
    code_buf.len = 0;
    base_addr = base;
    target_big_endian = big_endian;
    data_buf.len = 0;
    data_init_size = 0;
    heap_ptr_off = CB_HEAP_START_OFF;
    relocs.len = 0;
    data_init_relocs.len = 0;
    ext_names.len = 0;
    memset(helper_forced, 0, sizeof(helper_forced));
    memset(helper_addrs, 0, sizeof(helper_addrs));
    banks.len = 0;
    secs.len = 0;
    cur_sec_id = CB_NO_SEC;
    cur_sec_start = 0;
    cur_unit_id = 0;
    cfg_bank_base = 0;
    cfg_bank_size = 0;
    cfg_data_base = 0;
    cur_bank_id = 0;
    b0 = VEC_ADD_L(banks);
    b0->base = base;
    b0->start_pc = 0;
    b0->len = 0;
}

size_t cb_pc(void) { return flushed_len + code_buf.len; }

size_t cb_cur_addr(void) {
    size_t pc = cb_pc();
    if (in_unit_emit || cfg_bank_size == 0 || cur_bank_id == 0) {
        return base_addr + pc;
    }
    return banks.data[cur_bank_id].base + (pc - banks.data[cur_bank_id].start_pc);
}

u8 cb_read_u8(size_t offset) {
    u8 b = 0;
    cb_read_code(&b, offset, 1);
    return b;
}

void cb_read_code(void *dst, size_t offset, size_t len) {
    size_t total = cb_pc();
    u8 *out = (u8 *)dst;
    if (offset + len > total)
        ir4_die("code read out of bounds");
    if (len == 0)
        return;
    if (offset < flushed_len) {
        size_t file_n = flushed_len - offset;
        u8 buf[512];
        if (file_n > len)
            file_n = len;
        if (fseek(spill_fp, (long)offset, SEEK_SET) != 0)
            ir4_die("failed seeking code spill file");
        len -= file_n;
        offset += file_n;
        while (file_n > 0) {
            size_t chunk = (file_n > sizeof(buf)) ? sizeof(buf) : file_n;
            if (fread(buf, 1, chunk, spill_fp) != chunk)
                ir4_die("failed reading code spill file");
            memcpy(out, buf, chunk);
            out += chunk;
            file_n -= chunk;
        }
    }
    if (len > 0) {
        memcpy(out, code_buf.data + (offset - flushed_len), len);
    }
}

Bool cb_write_code(FILE *fp, size_t len) {
    size_t total = cb_pc();
    size_t rem;
    if (len > total)
        ir4_die("code write out of bounds");
    rem = len;
    if (rem > 0 && flushed_len > 0) {
        size_t file_rem = (rem < flushed_len) ? rem : flushed_len;
        u8 buf[512];
        if (fseek(spill_fp, 0, SEEK_SET) != 0)
            return false;
        while (file_rem > 0) {
            size_t chunk = (file_rem > sizeof(buf)) ? sizeof(buf) : file_rem;
            if (fread(buf, 1, chunk, spill_fp) != chunk || fwrite(buf, 1, chunk, fp) != chunk)
                return false;
            file_rem -= chunk;
            rem -= chunk;
        }
    }
    if (rem > 0 && fwrite(code_buf.data, 1, rem, fp) != rem)
        return false;
    return true;
}

static void flush_code_buf_internal(void) {
    if (!spill_fp) {
        flush_watermark = code_buf.len;
        return;
    }
    if (code_buf.len == 0)
        return;
    if (fseek(spill_fp, (long)flushed_len, SEEK_SET) != 0 ||
        fwrite(code_buf.data, 1, code_buf.len, spill_fp) != code_buf.len) {
        ir4_die("failed writing code spill file");
    }
    flushed_len += code_buf.len;
    code_buf.len = 0;
    flush_watermark = 0;
}

void cb_flush(void) {
    close_unit_stream();
    flush_code_buf_internal();
}

#define CB_RESERVE(p, n)                                                                           \
    do {                                                                                           \
        size_t _len = code_buf.len;                                                                \
        (p) = VEC_ENSURE_L(code_buf, _len + (n)) + _len;                                             \
        code_buf.len = _len + (n);                                                                 \
    } while (0)

void cb_emit8(u8 b) { VEC_PUSH_L(code_buf, b); }

void cb_emit16(u16 w) {
    u8 *p;
    CB_RESERVE(p, 2);
    p[0] = (u8)(w & 0xFFU);        /* Little-endian low byte */
    p[1] = (u8)((w >> 8) & 0xFFU); /* Little-endian high byte */
}

void cb_emit24(u32 w) {
    u8 *p;
    CB_RESERVE(p, 3);
    p[0] = (u8)(w & 0xFFU);
    p[1] = (u8)((w >> 8) & 0xFFU);
    p[2] = (u8)((w >> 16) & 0xFFU);
}

void cb_emit32(u32 w) {
    u8 *p;
    CB_RESERVE(p, 4);
    cb_put_le32(p, w);
}

void cb_emit_be16(u16 w) {
    u8 *p;
    CB_RESERVE(p, 2);
    cb_put_be16(p, w);
}

void cb_emit_be32(u32 w) {
    u8 *p;
    CB_RESERVE(p, 4);
    cb_put_be32(p, w);
}

void cb_align(u8 align, u8 fill) {
    size_t pc;
    size_t rem;
    if (align <= 1)
        return;
    pc = cb_pc();
    rem = pc % align;
    if (rem != 0) {
        size_t pad = align - rem;
        while (pad--)
            cb_emit8(fill);
    }
}

void cb_emit8_8(u8 a, u8 b) {
    u8 *p;
    CB_RESERVE(p, 2);
    p[0] = a;
    p[1] = b;
}

void cb_emit8_16(u8 a, u16 w) {
    u8 *p;
    CB_RESERVE(p, 3);
    p[0] = a;
    p[1] = (u8)(w & 0xFFU);
    p[2] = (u8)((w >> 8) & 0xFFU);
}

void cb_emit8_8_8(u8 a, u8 b, u8 c) {
    u8 *p;
    CB_RESERVE(p, 3);
    p[0] = a;
    p[1] = b;
    p[2] = c;
}

void cb_rewind(size_t n) {
    size_t rel_pc;
    if (n > code_buf.len || code_buf.len - n < flush_watermark) {
        ir4_die("code buffer underflow");
    }
    code_buf.len -= n;
    rel_pc = cb_pc() - cur_sec_start;
    while (relocs.len > 0 && relocs.data[relocs.len - 1].sec_id == cur_sec_id &&
           relocs.data[relocs.len - 1].off >= rel_pc) {
        relocs.len--;
    }
}

CbCheckpoint cb_checkpoint(void) {
    CbCheckpoint cp;
    cp.code_len = cb_pc();
    cp.data_len = unit_data_mode ? get_unit_data(cur_unit_id)->bss_len : data_buf.len;
    cp.data_init_relocs_len = cur_init_reloc_vec()->len;
    cp.relocs_len = relocs.len;
    cp.ext_names_len = ext_names.len;
    cp.secs_len = secs.len;
    cp.cur_sec_id = cur_sec_id;
    cp.cur_sec_start = cur_sec_start;
    return cp;
}

void cb_restore(CbCheckpoint cp) {
    if (cp.code_len < flushed_len + flush_watermark)
        ir4_die("code restore before flush watermark");
    code_buf.len = cp.code_len - flushed_len;
    if (unit_data_mode)
        get_unit_data(cur_unit_id)->bss_len = cp.data_len;
    else
        data_buf.len = cp.data_len;
    cur_init_reloc_vec()->len = cp.data_init_relocs_len;
    relocs.len = cp.relocs_len;
    ext_names.len = cp.ext_names_len;
    secs.len = cp.secs_len;
    cur_sec_id = cp.cur_sec_id;
    cur_sec_start = cp.cur_sec_start;
}

static void patch_global_bytes(size_t patch_offset, const u8 *bytes, size_t len) {
    size_t total = cb_pc();
    if (patch_offset + len > total)
        ir4_die("patch offset out of bounds");
    if (patch_offset < flushed_len) {
        size_t file_n = flushed_len - patch_offset;
        if (file_n > len)
            file_n = len;
        if (fseek(spill_fp, (long)patch_offset, SEEK_SET) != 0 ||
            fwrite(bytes, 1, file_n, spill_fp) != file_n) {
            ir4_die("failed patching code spill file");
        }
        bytes += file_n;
        patch_offset += file_n;
        len -= file_n;
    }
    if (len > 0) {
        memcpy(code_buf.data + (patch_offset - flushed_len), bytes, len);
    }
}

void cb_patch_globally8(size_t patch_offset, u8 val) {
    patch_global_bytes(patch_offset, &val, 1);
}

void cb_patch_globally16(size_t patch_offset, u16 target_addr) {
    u8 b[2];
    b[0] = (u8)(target_addr & 0xFFU);
    b[1] = (u8)((target_addr >> 8) & 0xFFU);
    patch_global_bytes(patch_offset, b, 2);
}

void cb_patch_globally24(size_t patch_offset, u32 target_addr) {
    u8 b[3];
    b[0] = (u8)(target_addr & 0xFFU);
    b[1] = (u8)((target_addr >> 8) & 0xFFU);
    b[2] = (u8)((target_addr >> 16) & 0xFFU);
    patch_global_bytes(patch_offset, b, 3);
}

void cb_patch_globally32(size_t patch_offset, u32 val) {
    u8 b[4];
    cb_put_le32(b, val);
    patch_global_bytes(patch_offset, b, 4);
}

void cb_patch_globally_be16(size_t patch_offset, u16 target_addr) {
    u8 b[2];
    cb_put_be16(b, target_addr);
    patch_global_bytes(patch_offset, b, 2);
}

void cb_patch_globally_be32(size_t patch_offset, u32 val) {
    u8 b[4];
    cb_put_be32(b, val);
    patch_global_bytes(patch_offset, b, 4);
}

void cb_patch_locally8(size_t patch_offset, u8 val) {
    size_t min_off = flushed_len + flush_watermark;
    if (patch_offset < min_off || patch_offset - flushed_len >= code_buf.len) {
        ir4_die("local patch offset out of bounds");
    }
    code_buf.data[patch_offset - flushed_len] = val;
}

void cb_patch_locally16(size_t patch_offset, u16 target_addr) {
    size_t loc;
    size_t min_off = flushed_len + flush_watermark;
    if (patch_offset < min_off || patch_offset - flushed_len + 1 >= code_buf.len) {
        ir4_die("local patch offset out of bounds");
    }
    loc = patch_offset - flushed_len;
    code_buf.data[loc] = (u8)(target_addr & 0xFF);
    code_buf.data[loc + 1] = (u8)((target_addr >> 8) & 0xFF);
}

void cb_patch_locally24(size_t patch_offset, u32 target_addr) {
    size_t loc;
    size_t min_off = flushed_len + flush_watermark;
    if (patch_offset < min_off || patch_offset - flushed_len + 2 >= code_buf.len) {
        ir4_die("local patch offset out of bounds");
    }
    loc = patch_offset - flushed_len;
    code_buf.data[loc] = (u8)(target_addr & 0xFFU);
    code_buf.data[loc + 1] = (u8)((target_addr >> 8) & 0xFFU);
    code_buf.data[loc + 2] = (u8)((target_addr >> 16) & 0xFFU);
}

void cb_patch_locally32(size_t patch_offset, u32 val) {
    cb_patch_locally16(patch_offset, (u16)(val & 0xFFFFU));
    cb_patch_locally16(patch_offset + 2, (u16)((val >> 16) & 0xFFFFU));
}

void cb_patch_locally_be16(size_t patch_offset, u16 target_addr) {
    size_t loc;
    size_t min_off = flushed_len + flush_watermark;
    if (patch_offset < min_off || patch_offset - flushed_len + 1 >= code_buf.len) {
        ir4_die("local patch offset out of bounds");
    }
    loc = patch_offset - flushed_len;
    cb_put_be16(&code_buf.data[loc], target_addr);
}

void cb_patch_locally_be32(size_t patch_offset, u32 val) {
    size_t loc;
    size_t min_off = flushed_len + flush_watermark;
    if (patch_offset < min_off || patch_offset - flushed_len + 3 >= code_buf.len) {
        ir4_die("local patch offset out of bounds");
    }
    loc = patch_offset - flushed_len;
    cb_put_be32(&code_buf.data[loc], val);
}

void cb_put_le16(u8 *p, u16 v) {
    p[0] = (u8)(v & 0xFFU);
    p[1] = (u8)((v >> 8) & 0xFFU);
}

void cb_put_le32(u8 *p, u32 v) {
    p[0] = (u8)(v & 0xFFUL);
    p[1] = (u8)((v >> 8) & 0xFFUL);
    p[2] = (u8)((v >> 16) & 0xFFUL);
    p[3] = (u8)((v >> 24) & 0xFFUL);
}

void cb_put_be16(u8 *p, u16 v) {
    p[0] = (u8)((v >> 8) & 0xFFU);
    p[1] = (u8)(v & 0xFFU);
}

void cb_put_be32(u8 *p, u32 v) {
    p[0] = (u8)((v >> 24) & 0xFFUL);
    p[1] = (u8)((v >> 16) & 0xFFUL);
    p[2] = (u8)((v >> 8) & 0xFFUL);
    p[3] = (u8)(v & 0xFFUL);
}

Bool cb_write_raw(FILE *fp, Bool include_data) {
    if (spill_fp && fp == spill_fp) {
        cb_flush();
        if (fseek(fp, (long)flushed_len, SEEK_SET) != 0)
            return false;
    } else if (!cb_write_code(fp, cb_pc())) {
        return false;
    }
    if (include_data && data_init_size > 0 &&
        fwrite(data_buf.data, 1, data_init_size, fp) != data_init_size) {
        return false;
    }
    return true;
}

/* Data segment */

static size_t alloc_byte_vec(ByteVec *v, size_t size, u8 align, u8 *max_align) {
    size_t aligned = align_offset(v->len, align);
    size_t new_len = aligned + size;
    if (max_align && align > *max_align)
        *max_align = align;
    if (new_len > v->len) {
        VEC_ENSURE_L(*v, new_len);
        memset(v->data + v->len, 0, new_len - v->len);
        v->len = new_len;
    }
    return aligned;
}

size_t cb_alloc_bss(size_t size, u8 align) {
    if (unit_data_mode) {
        UnitDataAcc *u = get_unit_data(cur_unit_id);
        size_t aligned = align_offset(u->bss_len, align);
        if (align > u->bss_align)
            u->bss_align = align;
        u->bss_len = aligned + size;
        return aligned;
    }
    return alloc_byte_vec(&data_buf, size, align, NULL);
}

size_t cb_alloc_data(size_t size, u8 align) {
    return unit_data_mode ? cb_alloc_bss(size, align) : alloc_byte_vec(&data_buf, size, align, NULL);
}

size_t cb_align_init_data(u8 align) {
    if (unit_data_mode) {
        UnitDataAcc *u = get_unit_data(cur_unit_id);
        return alloc_byte_vec(&u->init_buf, 0, align, &u->init_align);
    }
    return alloc_byte_vec(&data_buf, 0, align, NULL);
}

size_t cb_unit_init_data_size(void) {
    return unit_data_mode ? get_unit_data(cur_unit_id)->init_buf.len : data_buf.len;
}

size_t cb_alloc_rt_bss(size_t size, u8 align) {
    if (unit_data_mode) {
        size_t aligned = align_offset(rt_bss_len, align);
        if (align > rt_bss_align)
            rt_bss_align = align;
        rt_bss_len = aligned + size;
        return aligned;
    }
    return alloc_byte_vec(&data_buf, size, align, NULL);
}

size_t cb_rt_bss_off(size_t rt_off) {
    return unit_data_mode ? rt_off : (linked_rt_bss_base + rt_off);
}

size_t cb_data_size(void) { return data_buf.len; }

void cb_emit_data_u8(u8 b) {
    if (unit_data_mode) {
        UnitDataAcc *u = get_unit_data(cur_unit_id);
        VEC_PUSH_L(u->init_buf, b);
        return;
    }
    VEC_PUSH_L(data_buf, b);
    data_init_size = data_buf.len;
}

void cb_emit_data_u16(u16 w) {
    if (target_big_endian) {
        cb_emit_data_u8((u8)((w >> 8) & 0xFFU));
        cb_emit_data_u8((u8)(w & 0xFFU));
    } else {
        cb_emit_data_u8((u8)(w & 0xFFU));
        cb_emit_data_u8((u8)((w >> 8) & 0xFFU));
    }
}

void cb_emit_data_u32(u32 w) {
    if (target_big_endian) {
        cb_emit_data_u8((u8)((w >> 24) & 0xFFUL));
        cb_emit_data_u8((u8)((w >> 16) & 0xFFUL));
        cb_emit_data_u8((u8)((w >> 8) & 0xFFUL));
        cb_emit_data_u8((u8)(w & 0xFFUL));
    } else {
        cb_emit_data_u8((u8)(w & 0xFFUL));
        cb_emit_data_u8((u8)((w >> 8) & 0xFFUL));
        cb_emit_data_u8((u8)((w >> 16) & 0xFFUL));
        cb_emit_data_u8((u8)((w >> 24) & 0xFFUL));
    }
}

void cb_emit_data_word(i32 val, u8 word_bytes) {
    u32 lo = (u32)val;
    u8 fill = (val < 0) ? 0xFF : 0x00;
    u8 i;
    if (target_big_endian) {
        u8 n = (word_bytes < 4) ? word_bytes : 4;
        for (i = 4; i < word_bytes; i++) {
            cb_emit_data_u8(fill);
        }
        for (i = 0; i < n; i++) {
            cb_emit_data_u8((u8)((lo >> ((n - 1 - i) * 8)) & 0xFF));
        }
    } else {
        for (i = 0; i < word_bytes && i < 4; i++) {
            cb_emit_data_u8((u8)(lo & 0xFF));
            lo >>= 8;
        }
        for (; i < word_bytes; i++) {
            cb_emit_data_u8(fill);
        }
    }
}

const u8 *cb_init_data(void) { return data_buf.data; }

size_t cb_init_data_size(void) { return data_init_size; }

size_t cb_heap_ptr_off(u8 word_bytes) {
    if (heap_ptr_off == CB_HEAP_START_OFF) {
        if (unit_data_mode) {
            DataInitReloc *r;
            heap_ptr_off = alloc_byte_vec(&rt_init_buf, word_bytes, word_bytes, &rt_init_align);
            r = VEC_ADD_L(rt_init_relocs);
            r->patch_data_off = heap_ptr_off;
            r->target_val = CB_HEAP_START_OFF;
            r->target_unit = 0;
            r->target_region = CB_DATA_RT_INIT;
            r->addr_bytes = word_bytes;
            r->is_code = false;
        } else {
            u8 i;
            heap_ptr_off = cb_alloc_data(0, word_bytes);
            for (i = 0; i < word_bytes; i++)
                cb_emit_data_u8(0);
            cb_add_data_init_reloc(heap_ptr_off, CB_HEAP_START_OFF, word_bytes, false);
        }
    }
    return heap_ptr_off;
}

/* Relocations */

u32 cb_begin_sec(size_t start_addr) {
    CodeSec *s = VEC_ADD_L(secs);
    s->start_pc = cb_pc();
    s->start_addr = start_addr;
    s->len = 0;
    s->relocs_len = 0;
    s->fwd_len = 0;
    s->helpers_mask = 0;
    s->flags = 0;
    cur_sec_id = (u32)(secs.len - 1);
    cur_sec_start = s->start_pc;
    return cur_sec_id;
}

void cb_end_sec(void) {
    if (cur_sec_id != CB_NO_SEC && cur_sec_id < secs.len) {
        secs.data[cur_sec_id].len = cb_pc() - cur_sec_start;
    }
    cur_sec_id = CB_NO_SEC;
    cur_sec_start = 0;
}

u32 cb_cur_sec_id(void) { return cur_sec_id; }

size_t cb_sec_pc(u32 sec_id) {
    return (sec_id != CB_NO_SEC && sec_id < secs.len) ? secs.data[sec_id].start_pc : 0;
}

size_t cb_sec_addr(u32 sec_id) {
    return (sec_id != CB_NO_SEC && sec_id < secs.len) ? secs.data[sec_id].start_addr : 0;
}

void cb_set_data_default(u16 unit_id, u8 region) {
    default_reloc_unit = unit_id;
    default_reloc_region = region;
    reloc_target_unit = unit_id;
    reloc_target_region = region;
}

void cb_set_data_target(u16 unit_id, u8 region) {
    reloc_target_unit = unit_id;
    reloc_target_region = region;
}

void cb_reset_data_target(void) {
    reloc_target_unit = default_reloc_unit;
    reloc_target_region = default_reloc_region;
}

u16 cb_get_data_target_unit(void) { return reloc_target_unit; }

u8 cb_get_data_target_region(void) { return reloc_target_region; }

static CbReloc *alloc_reloc(u8 kind) {
    CbReloc *r = VEC_ADD_L(relocs);
    memset(r, 0, sizeof(*r));
    r->kind = kind;
    r->sec_id = cur_sec_id;
    return r;
}

static CbReloc *alloc_data_reloc(u8 width, u8 rel_kind, size_t off, u8 reg, size_t data_offset) {
    CbReloc *r = alloc_reloc(CB_REL_DATA);
    r->off = off;
    r->u.data.sub_kind = rel_kind;
    r->u.data.width = width;
    r->u.data.target_region = reloc_target_region;
    r->u.data.reg = reg;
    r->u.data.target_unit = reloc_target_unit;
    r->u.data.data_off = data_offset;
    return r;
}

void cb_add_data_reloc(size_t patch_offset, size_t data_offset) {
    (void)alloc_data_reloc(2, CB_DREL_ABS, patch_offset - cur_sec_start, 0, data_offset);
}

void cb_add_rt_bss_reloc(size_t patch_offset, size_t data_offset) {
    size_t off = unit_data_mode ? data_offset : cb_rt_bss_off(data_offset);
    CbReloc *r = alloc_data_reloc(2, CB_DREL_ABS, patch_offset - cur_sec_start, 0, off);
    r->u.data.target_unit = 0;
    r->u.data.target_region = unit_data_mode ? CB_DATA_RT_BSS : CB_DATA_INIT;
}

void cb_add_data_reloc24(size_t patch_offset, size_t data_offset) {
    (void)alloc_data_reloc(3, CB_DREL_ABS, patch_offset - cur_sec_start, 0, data_offset);
}

void cb_add_data_reloc32(size_t patch_offset, size_t data_offset) {
    (void)alloc_data_reloc(4, CB_DREL_ABS, patch_offset - cur_sec_start, 0, data_offset);
}

void cb_add_data_reloc_bank(size_t patch_offset, size_t data_offset) {
    (void)alloc_data_reloc(1, CB_DREL_ABS, patch_offset - cur_sec_start, 0, data_offset);
}

void cb_add_data_reloc_split(size_t lo_offset, size_t hi_offset, size_t data_offset) {
    (void)alloc_data_reloc(1, CB_DREL_LO8, lo_offset - cur_sec_start, 0, data_offset);
    (void)alloc_data_reloc(1, CB_DREL_HI8, hi_offset - cur_sec_start, 0, data_offset);
}

void cb_add_data_reloc_vpage(size_t patch_offset, u8 page_shift, size_t data_offset) {
    (void)alloc_data_reloc(1, CB_DREL_VPAGE, patch_offset - cur_sec_start, page_shift, data_offset);
}

void cb_add_data_reloc_win16(size_t patch_offset, u8 page_shift, u8 win_base_hi,
                             size_t data_offset) {
    (void)alloc_data_reloc(win_base_hi, CB_DREL_WIN16, patch_offset - cur_sec_start, page_shift,
                           data_offset);
}

void cb_add_data_reloc_kind(u8 rel_kind, size_t off1, size_t off2, size_t data_offset) {
    (void)alloc_data_reloc(4, rel_kind, off1 - cur_sec_start, (u8)(off2 & 0x1FU), data_offset);
}

void cb_patch_data_init_relocs_base(u32 code_base, u32 data_base) {
    size_t i;
    size_t heap_off = cb_data_size();
    const DataInitReloc *dr = data_init_relocs.data;
    for (i = data_init_relocs.len; i > 0; i--, dr++) {
        size_t tv = dr->target_val;
        size_t val = dr->is_code
                         ? ((size_t)code_base + tv)
                         : ((size_t)data_base + (tv == CB_HEAP_START_OFF ? heap_off : tv));
        size_t off = dr->patch_data_off;
        u8 n = dr->addr_bytes;
        u8 b;
        if (target_big_endian) {
            u8 *p = data_buf.data + off + n;
            for (b = n; b > 0; b--) {
                *--p = (u8)(val & 0xFF);
                val >>= 8;
            }
        } else {
            u8 *p = data_buf.data + off;
            for (b = n; b > 0; b--) {
                *p++ = (u8)(val & 0xFF);
                val >>= 8;
            }
        }
    }
}

static void patch_one_rel_data_reloc(const CbReloc *r, size_t heap_off) {
    size_t off = (r->u.data.data_off == CB_HEAP_START_OFF) ? heap_off : r->u.data.data_off;
    size_t p1 = cb_sec_pc(r->sec_id) + r->off;
    if (r->u.data.sub_kind == CB_DREL_M68K_OFF32) {
        cb_patch_globally_be32(p1, (u32)off);
    } else if (r->u.data.sub_kind == CB_DREL_ARM64_OFF32) {
        u32 lo = (u32)off & 0xFFFFUL;
        u32 hi = ((u32)off >> 16) & 0xFFFFUL;
        cb_patch_globally32(p1, 0xD280000FUL | (lo << 5));
        cb_patch_globally32(p1 + 4, 0xF2A0000FUL | (hi << 5));
    } else if (r->u.data.sub_kind == CB_DREL_RV32_OFF32) {
        u32 d = (u32)(r->u.data.reg & 0x1FU);
        u32 hi = ((u32)off + 0x800UL) & 0xFFFFF000UL;
        u32 lo = ((u32)off - hi) & 0xFFFUL;
        cb_patch_globally32(p1, hi | (d << 7) | 0x37UL);
        cb_patch_globally32(p1 + 4, (lo << 20) | (d << 15) | (d << 7) | 0x13UL);
    }
}

void cb_patch_rel_data_relocs(void) {
    size_t i;
    size_t heap_off = cb_data_size();
    const CbReloc *r = relocs.data;
    for (i = relocs.len; i > 0; i--, r++) {
        if (r->kind == CB_REL_DATA &&
            (r->u.data.sub_kind == CB_DREL_M68K_OFF32 ||
             r->u.data.sub_kind == CB_DREL_ARM64_OFF32 ||
             r->u.data.sub_kind == CB_DREL_RV32_OFF32))
            patch_one_rel_data_reloc(r, heap_off);
    }
}

static size_t resolve_linked_data_off(u16 target_unit, u8 target_region, size_t off);

static void patch_one_abs_data_reloc(const CbReloc *r, size_t data_base, size_t heap_off) {
    size_t off, addr, p1;
    u8 sk;
    if (r->kind != CB_REL_DATA)
        return;
    sk = r->u.data.sub_kind;
    if (sk != CB_DREL_ABS && sk != CB_DREL_LO8 && sk != CB_DREL_HI8 &&
        sk != CB_DREL_VPAGE && sk != CB_DREL_WIN16)
        return;
    off = r->u.data.data_off;
    if (off != CB_HEAP_START_OFF) {
        if (r->u.data.target_region == CB_DATA_RT_BSS)
            off = cb_rt_bss_off(off);
        else if (r->u.data.target_region == CB_DATA_RT_INIT)
            off = linked_rt_init_base + off;
    }
    addr = data_base + (off == CB_HEAP_START_OFF ? heap_off : off);
    p1 = cb_sec_pc(r->sec_id) + r->off;
    if (sk == CB_DREL_LO8) {
        cb_patch_globally8(p1, (u8)(addr & 0xFF));
    } else if (sk == CB_DREL_HI8) {
        cb_patch_globally8(p1, (u8)((addr >> 8) & 0xFF));
    } else if (sk == CB_DREL_VPAGE) {
        cb_patch_globally8(p1, (u8)(((u32)addr >> r->u.data.reg) & 0xFFU));
    } else if (sk == CB_DREL_WIN16) {
        u8 add_b[2];
        u16 delta, win_mask, win_base;
        cb_read_code(add_b, p1, 2);
        delta = (u16)((u16)add_b[0] | ((u16)add_b[1] << 8));
        win_mask = (u16)((1U << r->u.data.reg) - 1U);
        win_base = (u16)((u16)r->u.data.width << 8);
        cb_patch_globally16(p1, (u16)((win_base | ((u16)addr & win_mask)) + delta));
    } else if (r->u.data.width == 1) {
        cb_patch_globally8(p1, (u8)(((u32)addr >> 16) & 0xFF));
    } else if (r->u.data.width == 4) {
        if (target_big_endian)
            cb_patch_globally_be32(p1, (u32)addr);
        else
            cb_patch_globally32(p1, (u32)addr);
    } else if (r->u.data.width == 3) {
        cb_patch_globally24(p1, (u32)addr);
    } else {
        if (target_big_endian)
            cb_patch_globally_be16(p1, (u16)addr);
        else
            cb_patch_globally16(p1, (u16)addr);
    }
}

void cb_patch_data_relocs(size_t data_base) {
    size_t i, k;
    size_t heap_off = cb_data_size();
    const CbReloc *r = relocs.data;
    const LinkedAbsSec *ls;
    for (i = relocs.len; i > 0; i--, r++)
        patch_one_abs_data_reloc(r, data_base, heap_off);
    ls = linked_abs_secs.data;
    for (k = linked_abs_secs.len; k > 0; k--, ls++) {
        size_t rlen = 0;
        const CbReloc *rarr;
        if (!ls->uc)
            continue;
        rarr = cb_read_unit_sec_relocs(ls->uc, ls->old_sec_id, &rlen);
        r = rarr;
        for (i = rlen; i > 0; i--, r++) {
            CbReloc tmp;
            if (r->kind != CB_REL_DATA)
                continue;
            tmp = *r;
            tmp.sec_id = ls->new_sec_id;
            tmp.u.data.data_off = resolve_linked_data_off(
                tmp.u.data.target_unit, tmp.u.data.target_region, tmp.u.data.data_off);
            tmp.u.data.target_region = CB_DATA_INIT;
            patch_one_abs_data_reloc(&tmp, data_base, heap_off);
        }
    }
    close_unit_stream();
    free(sec_relocs.data);
    sec_relocs.data = NULL;
    sec_relocs.len = 0;
    sec_relocs.cap = 0;
    free(linked_abs_secs.data);
    linked_abs_secs.data = NULL;
    linked_abs_secs.len = 0;
    linked_abs_secs.cap = 0;
    cb_patch_data_init_relocs_base(0, (u32)data_base);
}

void cb_set_cur_unit(u16 unit_id) {
    cur_unit_id = unit_id;
    if (unit_data_mode)
        (void)get_unit_data(unit_id);
}

u16 cb_get_cur_unit(void) { return cur_unit_id; }

void cb_add_data_init_reloc_ex(size_t patch_data_off, size_t target_val, u16 target_unit,
                               u8 target_region, u8 addr_bytes, Bool is_code) {
    DataInitRelocVec *v = cur_init_reloc_vec();
    DataInitReloc *r = VEC_ADD_L(*v);
    r->patch_data_off = patch_data_off;
    r->target_val = target_val;
    r->target_unit = target_unit;
    r->target_region = target_region;
    r->addr_bytes = addr_bytes;
    r->is_code = is_code;
}

void cb_add_data_init_reloc(size_t patch_data_off, size_t target_val, u8 addr_bytes, Bool is_code) {
    cb_add_data_init_reloc_ex(patch_data_off, target_val, cur_unit_id, CB_DATA_INIT, addr_bytes,
                              is_code);
}

u16 cb_get_data_init_reloc_unit(size_t idx) {
    return cur_init_reloc_vec()->data[idx].target_unit;
}

size_t cb_data_init_reloc_count(void) { return cur_init_reloc_vec()->len; }

void cb_get_data_init_reloc(size_t idx, size_t *patch_data_off, size_t *target_val, u8 *addr_bytes,
                            Bool *is_code) {
    const DataInitReloc *r = &cur_init_reloc_vec()->data[idx];
    *patch_data_off = r->patch_data_off;
    *target_val = r->target_val;
    *addr_bytes = r->addr_bytes;
    *is_code = r->is_code;
}

void cb_patch_data_init_reloc(size_t idx, size_t code_addr) {
    data_init_relocs.data[idx].target_val = code_addr;
}

static u32 add_ext_name(const char *s) {
    size_t off = ext_names.len;
    size_t len = s ? (strlen(s) + 1) : 1;
    if (!s)
        s = "";
    VEC_ENSURE_L(ext_names, off + len);
    memcpy(ext_names.data + off, s, len);
    ext_names.len = off + len;
    return (u32)off;
}

void cb_add_extern_reloc(size_t patch_offset, const char *name) {
    CbReloc *r = alloc_reloc(CB_REL_EXTERN);
    r->off = patch_offset - cur_sec_start;
    r->u.ext.name_off = add_ext_name(name);
}

void cb_add_code_reloc32(size_t patch_offset, u8 target_hunk) {
    CbReloc *r = alloc_reloc(CB_REL_CODE);
    r->off = patch_offset - cur_sec_start;
    r->u.code.target_hunk = target_hunk;
}

void cb_add_sec_reloc(u8 width, size_t patch_offset, size_t target_addr) {
    CbReloc *r;
    if (cur_sec_id == CB_NO_SEC)
        return;
    r = alloc_reloc(CB_REL_SEC);
    r->off = patch_offset - cur_sec_start;
    r->u.sec.sub_kind = CB_DREL_ABS;
    r->u.sec.width = width;
    r->u.sec.target_sec_off = target_addr - cb_sec_addr(cur_sec_id);
}

void cb_add_sec_reloc_split(size_t lo_offset, size_t hi_offset, size_t target_addr) {
    CbReloc *r;
    size_t sec_off;
    if (cur_sec_id == CB_NO_SEC)
        return;
    sec_off = target_addr - cb_sec_addr(cur_sec_id);
    r = alloc_reloc(CB_REL_SEC);
    r->off = lo_offset - cur_sec_start;
    r->u.sec.sub_kind = CB_DREL_LO8;
    r->u.sec.width = 1;
    r->u.sec.target_sec_off = sec_off;
    r = alloc_reloc(CB_REL_SEC);
    r->off = hi_offset - cur_sec_start;
    r->u.sec.sub_kind = CB_DREL_HI8;
    r->u.sec.width = 1;
    r->u.sec.target_sec_off = sec_off;
}

static void patch_one_sec_reloc(u32 sec_id, const CbReloc *r) {
    size_t base_pc = cb_sec_pc(sec_id);
    size_t base_addr = cb_sec_addr(sec_id);
    size_t target_addr = base_addr + r->u.sec.target_sec_off;
    if (r->u.sec.sub_kind == CB_DREL_LO8) {
        cb_patch_locally8(base_pc + r->off, (u8)(target_addr & 0xFFU));
    } else if (r->u.sec.sub_kind == CB_DREL_HI8) {
        cb_patch_locally8(base_pc + r->off, (u8)((target_addr >> 8) & 0xFFU));
    } else if (r->u.sec.width == 2) {
        if (target_big_endian)
            cb_patch_locally_be16(base_pc + r->off, (u16)(target_addr & 0xFFFFU));
        else
            cb_patch_locally16(base_pc + r->off, (u16)(target_addr & 0xFFFFU));
    } else if (r->u.sec.width == 3) {
        cb_patch_locally24(base_pc + r->off, (u32)target_addr);
    } else if (r->u.sec.width == 4) {
        if (target_big_endian)
            cb_patch_locally_be32(base_pc + r->off, (u32)target_addr);
        else
            cb_patch_locally32(base_pc + r->off, (u32)target_addr);
    }
}

void cb_patch_sec_relocs(u32 sec_id) {
    size_t i;
    for (i = 0; i < relocs.len; i++) {
        const CbReloc *r = &relocs.data[i];
        if (r->kind == CB_REL_SEC && r->sec_id == sec_id)
            patch_one_sec_reloc(sec_id, r);
    }
}

void cb_add_helper_reloc(u16 helper_id, u16 entry_off, size_t call_pc, size_t call_addr) {
    CbReloc *r = alloc_reloc(CB_REL_HELPER);
    (void)call_addr;
    r->off = (cur_sec_id == CB_NO_SEC) ? call_pc : (call_pc - cur_sec_start);
    r->u.helper.helper_id = helper_id;
    r->u.helper.entry_off = entry_off;
}

void cb_require_helper(u16 helper_id) {
    if (helper_id < CB_MAX_HELPERS)
        helper_forced[helper_id] = 1;
}

Bool cb_helper_needed(u16 helper_id) {
    size_t i;
    if (helper_id < CB_MAX_HELPERS && helper_forced[helper_id])
        return true;
    for (i = 0; i < relocs.len; i++) {
        if (relocs.data[i].kind == CB_REL_HELPER && relocs.data[i].u.helper.helper_id == helper_id)
            return true;
    }
    return false;
}

void cb_set_helper_addr(u16 helper_id, size_t addr) {
    if (helper_id < CB_MAX_HELPERS)
        helper_addrs[helper_id] = addr;
}

size_t cb_helper_addr(u16 helper_id) {
    return (helper_id < CB_MAX_HELPERS) ? helper_addrs[helper_id] : 0;
}

size_t cb_reloc_count(u8 kind) {
    size_t i, n = 0;
    for (i = 0; i < relocs.len; i++) {
        if (relocs.data[i].kind == kind)
            n++;
    }
    return n;
}

const CbReloc *cb_next_reloc(u8 kind, size_t *cursor) {
    while (*cursor < relocs.len) {
        const CbReloc *r = &relocs.data[(*cursor)++];
        if (r->kind == kind)
            return r;
    }
    return NULL;
}

const char *cb_reloc_ext_name(const CbReloc *r) {
    return (const char *)(ext_names.data + r->u.ext.name_off);
}

/* Banked code */

void cb_set_bank_config(size_t bank_base, size_t bank_size) {
    cfg_bank_base = bank_base;
    cfg_bank_size = bank_size;
}

void cb_set_data_base(size_t data_base) { cfg_data_base = data_base; }

size_t cb_data_base(void) { return cfg_data_base; }

Bool cb_is_banked(void) { return cfg_bank_size != 0; }

size_t cb_bank_base(void) { return cfg_bank_base; }

size_t cb_bank_size(void) { return cfg_bank_size; }

void cb_begin_bank(u16 bank_id) {
    size_t pc = cb_pc();
    if (cur_bank_id < banks.len) {
        banks.data[cur_bank_id].len = pc - banks.data[cur_bank_id].start_pc;
    }
    while (banks.len <= bank_id) {
        BankDesc *b = VEC_ADD_L(banks);
        b->base = (banks.len == 1) ? base_addr : cfg_bank_base;
        b->start_pc = pc;
        b->len = 0;
    }
    cur_bank_id = bank_id;
    banks.data[bank_id].base = (bank_id == 0) ? base_addr : cfg_bank_base;
    banks.data[bank_id].start_pc = pc;
    banks.data[bank_id].len = 0;
}

void cb_end_banks(void) {
    if (cur_bank_id < banks.len) {
        banks.data[cur_bank_id].len = cb_pc() - banks.data[cur_bank_id].start_pc;
    }
}

u16 cb_cur_bank(void) { return cur_bank_id; }

size_t cb_bank_count(void) { return banks.len; }

BankDesc cb_get_bank(u16 bank_id) {
    BankDesc d;
    if (bank_id >= banks.len) {
        d.base = 0;
        d.start_pc = 0;
        d.len = 0;
        return d;
    }
    d = banks.data[bank_id];
    if (bank_id == cur_bank_id) {
        d.len = cb_pc() - d.start_pc;
    }
    return d;
}

static void reset_unit_code_vecs(void) {
    code_buf.len = 0;
    secs.len = 0;
    relocs.len = 0;
    ext_names.len = 0;
    cur_sec_id = CB_NO_SEC;
    cur_sec_start = 0;
    flushed_len = 0;
    flush_watermark = 0;
}

void cb_save_prefix(void) {
    free(prefix_bytes);
    prefix_bytes = NULL;
    prefix_len = code_buf.len;
    if (prefix_len > 0) {
        prefix_bytes = (u8 *)malloc(prefix_len);
        if (!prefix_bytes)
            ir4_die("out of memory saving code prefix");
        memcpy(prefix_bytes, code_buf.data, prefix_len);
    }
    free(prefix_data_bytes);
    prefix_data_bytes = NULL;
    prefix_data_len = data_buf.len;
    prefix_data_init_len = data_init_size;
    if (prefix_data_len > 0) {
        prefix_data_bytes = (u8 *)malloc(prefix_data_len);
        if (!prefix_data_bytes)
            ir4_die("out of memory saving data prefix");
        memcpy(prefix_data_bytes, data_buf.data, prefix_data_len);
    }
    free(prefix_relocs);
    prefix_relocs = NULL;
    prefix_reloc_len = relocs.len;
    if (prefix_reloc_len > 0) {
        prefix_relocs = (CbReloc *)malloc(prefix_reloc_len * sizeof(CbReloc));
        if (!prefix_relocs)
            ir4_die("out of memory saving reloc prefix");
        memcpy(prefix_relocs, relocs.data, prefix_reloc_len * sizeof(CbReloc));
    }
    data_buf.len = 0;
    data_init_size = 0;
    data_init_relocs.len = 0;
    free_unit_data_vecs();
    unit_data_mode = true;
    cur_unit_id = 0;
    (void)get_unit_data(0);
    saved_spill_fp = spill_fp;
    spill_fp = NULL;
    reset_unit_code_vecs();
}

void cb_begin_unit_emit(FILE *i4o_fp) {
    if (!i4o_fp)
        ir4_die("missing .i4o stream in cb_begin_unit_emit");
    in_unit_emit = true;
    reset_unit_code_vecs();
    unit_emit_fp = i4o_fp;
    unit_stream_off = 0;
    unit_total_code_len = 0;
    unit_total_relocs_len = 0;
    unit_has_rt_init_relocs = false;
}

void cb_flush_unit_sec(u32 sec_id, const void *fwd_data, size_t fwd_elem_sz, u32 fwd_len,
                       u8 extra_flags) {
    CodeSec *s;
    u16 hmask = 0;
    u8 flags = extra_flags;
    size_t i;
    if (!unit_emit_fp || sec_id >= secs.len)
        ir4_die("invalid section flush in cb_flush_unit_sec");
    s = &secs.data[sec_id];
    {
        const CbReloc *r = relocs.data;
        for (i = relocs.len; i > 0; i--, r++) {
            if (r->kind == CB_REL_HELPER && r->u.helper.helper_id < CB_MAX_HELPERS) {
                hmask |= (u16)(1U << r->u.helper.helper_id);
            } else if (r->kind == CB_REL_DATA) {
                u8 sk = r->u.data.sub_kind;
                if (r->u.data.target_region == CB_DATA_RT_INIT)
                    unit_has_rt_init_relocs = true;
                if (sk == CB_DREL_ABS || sk == CB_DREL_LO8 || sk == CB_DREL_HI8 ||
                    sk == CB_DREL_VPAGE || sk == CB_DREL_WIN16)
                    flags |= CB_SEC_HAS_ABS_DATA;
            }
        }
    }
    s->start_pc = unit_stream_off;
    s->len = code_buf.len;
    s->relocs_len = (u32)relocs.len;
    s->fwd_len = fwd_len;
    s->helpers_mask = hmask;
    s->flags = flags;
    if (code_buf.len > 0 &&
        fwrite(code_buf.data, 1, code_buf.len, unit_emit_fp) != code_buf.len) {
        ir4_die("failed writing section code to .i4o");
    }
    if (relocs.len > 0 &&
        fwrite(relocs.data, sizeof(CbReloc), relocs.len, unit_emit_fp) != relocs.len) {
        ir4_die("failed writing section relocs to .i4o");
    }
    if (fwd_len > 0 &&
        fwrite(fwd_data, fwd_elem_sz, fwd_len, unit_emit_fp) != fwd_len) {
        ir4_die("failed writing section fwd_calls to .i4o");
    }
    unit_stream_off += code_buf.len + relocs.len * sizeof(CbReloc) + (size_t)fwd_len * fwd_elem_sz;
    unit_total_code_len += code_buf.len;
    unit_total_relocs_len += relocs.len;
    flushed_len += code_buf.len;
    code_buf.len = 0;
    relocs.len = 0;
    flush_watermark = 0;
}

void cb_end_unit_emit(CbUnitCode *out) {
    memset(out, 0, sizeof(*out));
    out->code = NULL;
    out->code_len = unit_total_code_len;
    out->secs = secs.data;
    out->secs_len = secs.len;
    out->relocs = NULL;
    out->relocs_len = unit_total_relocs_len;
    out->has_rt_init_relocs = unit_has_rt_init_relocs;
    out->ext_names = (char *)ext_names.data;
    out->ext_names_len = ext_names.len;
    if (unit_data_mode) {
        UnitDataAcc *u = get_unit_data(cur_unit_id);
        out->init_data = u->init_buf.data;
        out->init_data_len = u->init_buf.len;
        out->bss_len = u->bss_len;
        out->init_align = u->init_align;
        out->bss_align = u->bss_align;
        out->data_init_relocs = u->init_relocs.data;
        out->data_init_relocs_len = u->init_relocs.len;
        u->init_buf.data = NULL;
        u->init_buf.len = 0;
        u->init_buf.cap = 0;
        u->init_relocs.data = NULL;
        u->init_relocs.len = 0;
        u->init_relocs.cap = 0;
        u->bss_len = 0;
        u->init_align = 1;
        u->bss_align = 1;
    }

    free(code_buf.data);
    code_buf.data = NULL;
    code_buf.len = 0;
    code_buf.cap = 0;
    secs.data = NULL;
    secs.len = 0;
    secs.cap = 0;
    free(relocs.data);
    relocs.data = NULL;
    relocs.len = 0;
    relocs.cap = 0;
    ext_names.data = NULL;
    ext_names.len = 0;
    ext_names.cap = 0;

    cur_sec_id = CB_NO_SEC;
    cur_sec_start = 0;
    flushed_len = 0;
    flush_watermark = 0;
    unit_emit_fp = NULL;
    in_unit_emit = false;
}

void cb_free_unit_code(CbUnitCode *uc) {
    size_t i;
    if (uc == unit_stream_uc)
        close_unit_stream();
    for (i = 0; i < linked_abs_secs.len; i++) {
        if (linked_abs_secs.data[i].uc == uc)
            linked_abs_secs.data[i].uc = NULL;
    }
    free(uc->code);
    free(uc->code_path);
    free(uc->secs);
    free(uc->relocs);
    free(uc->unit_remap);
    free(uc->ext_names);
    free(uc->init_data);
    free(uc->data_init_relocs);
    memset(uc, 0, sizeof(*uc));
}

static size_t resolve_linked_data_off(u16 target_unit, u8 target_region, size_t off) {
    if (off == CB_HEAP_START_OFF)
        return CB_HEAP_START_OFF;
    if (target_region == CB_DATA_RT_INIT)
        return linked_rt_init_base + off;
    if (target_region == CB_DATA_RT_BSS)
        return linked_rt_bss_base + off;
    if ((size_t)target_unit >= linked_num_units)
        return off;
    if (target_region == CB_DATA_BSS)
        return linked_unit_bss_base[target_unit] + off;
    return linked_unit_init_base[target_unit] + off;
}

void cb_begin_data_link(size_t num_units) {
    free(linked_unit_init_base);
    free(linked_unit_bss_base);
    linked_unit_init_base = NULL;
    linked_unit_bss_base = NULL;
    linked_num_units = num_units;
    if (num_units > 0) {
        linked_unit_init_base = (size_t *)vec_calloc(num_units, sizeof(size_t));
        linked_unit_bss_base = (size_t *)vec_calloc(num_units, sizeof(size_t));
    }
    data_buf.len = 0;
    data_init_size = 0;
    data_init_relocs.len = 0;
    if (prefix_data_len > 0) {
        VEC_ENSURE_L(data_buf, prefix_data_len);
        memcpy(data_buf.data, prefix_data_bytes, prefix_data_len);
        data_buf.len = prefix_data_len;
        data_init_size = prefix_data_init_len;
        free(prefix_data_bytes);
        prefix_data_bytes = NULL;
        prefix_data_len = 0;
        prefix_data_init_len = 0;
    }
}

static size_t append_init_buf(const u8 *src, size_t len, u8 align) {
    size_t base;
    if (len == 0)
        return data_buf.len;
    base = alloc_byte_vec(&data_buf, len, align ? align : 1, NULL);
    memcpy(data_buf.data + base, src, len);
    data_init_size = data_buf.len;
    return base;
}

void cb_link_unit_init(u16 uid, const CbUnitCode *uc) {
    linked_unit_init_base[uid] = append_init_buf(uc->init_data, uc->init_data_len, uc->init_align);
}

void cb_link_rt_data(void) {
    linked_rt_init_base = append_init_buf(rt_init_buf.data, rt_init_buf.len, rt_init_align);
    linked_rt_bss_base =
        rt_bss_len ? alloc_byte_vec(&data_buf, rt_bss_len, rt_bss_align ? rt_bss_align : 1, NULL)
                   : data_buf.len;
}

void cb_link_unit_bss(u16 uid, const CbUnitCode *uc) {
    linked_unit_bss_base[uid] =
        uc->bss_len
            ? alloc_byte_vec(&data_buf, uc->bss_len, uc->bss_align ? uc->bss_align : 1, NULL)
            : data_buf.len;
}

void cb_link_unit_init_relocs(u16 uid, const CbUnitCode *uc) {
    size_t i;
    size_t ubase = linked_unit_init_base[uid];
    const DataInitReloc *src = uc->data_init_relocs;
    for (i = uc->data_init_relocs_len; i > 0; i--, src++) {
        DataInitReloc dr = *src;
        dr.patch_data_off = ubase + dr.patch_data_off;
        if (!dr.is_code)
            dr.target_val = resolve_linked_data_off(dr.target_unit, dr.target_region, dr.target_val);
        dr.target_unit = uid;
        VEC_PUSH_L(data_init_relocs, dr);
    }
}

void cb_finalize_data_link(void) {
    size_t i;
    const DataInitReloc *src = rt_init_relocs.data;
    for (i = rt_init_relocs.len; i > 0; i--, src++) {
        DataInitReloc dr = *src;
        dr.patch_data_off = linked_rt_init_base + dr.patch_data_off;
        dr.target_unit = 0;
        VEC_PUSH_L(data_init_relocs, dr);
    }
    free_unit_data_vecs();
    unit_data_mode = false;
    cb_set_data_default(0, CB_DATA_INIT);
}

void cb_begin_link(void) {
    BankDesc *b0;
    in_unit_emit = false;
    spill_fp = saved_spill_fp;
    saved_spill_fp = NULL;
    linked_abs_secs.len = 0;
    reset_unit_code_vecs();
    banks.len = 0;
    cur_bank_id = 0;
    b0 = VEC_ADD_L(banks);
    b0->base = base_addr;
    b0->start_pc = 0;
    b0->len = 0;
    if (prefix_len > 0) {
        size_t i;
        VEC_ENSURE_L(code_buf, prefix_len);
        for (i = 0; i < prefix_len; i++)
            code_buf.data[i] = prefix_bytes[i];
        code_buf.len = prefix_len;
        free(prefix_bytes);
        prefix_bytes = NULL;
        prefix_len = 0;
    }
    if (prefix_reloc_len > 0) {
        size_t i;
        for (i = 0; i < prefix_reloc_len; i++)
            VEC_PUSH_L(relocs, prefix_relocs[i]);
        free(prefix_relocs);
        prefix_relocs = NULL;
        prefix_reloc_len = 0;
    }
}

static void read_stream_sec_relocs(const CbUnitCode *uc, u32 rlen) {
    size_t i;
    VEC_ENSURE_L(sec_relocs, rlen);
    if (rlen > 0 && fread(sec_relocs.data, sizeof(CbReloc), rlen, unit_stream_fp) != rlen)
        ir4_die("error reading section relocs from .i4o");
    sec_relocs.len = rlen;
    if (uc->unit_remap) {
        CbReloc *r = sec_relocs.data;
        const u16 *rm = uc->unit_remap;
        size_t rmlen = uc->unit_remap_len;
        for (i = rlen; i > 0; i--, r++) {
            if (r->kind == CB_REL_DATA && r->u.data.target_unit < rmlen)
                r->u.data.target_unit = rm[r->u.data.target_unit];
        }
    }
}

const CbReloc *cb_read_unit_sec_relocs(const CbUnitCode *uc, u32 old_sec_id, size_t *out_len) {
    const CbCodeSec *s = &uc->secs[old_sec_id];
    if (s->relocs_len == 0) {
        if (out_len)
            *out_len = 0;
        return NULL;
    }
    open_unit_stream(uc);
    if (fseek(unit_stream_fp, uc->code_file_off + (long)(s->start_pc + s->len), SEEK_SET) != 0)
        ir4_die("error seeking section relocs in .i4o");
    read_stream_sec_relocs(uc, s->relocs_len);
    if (out_len)
        *out_len = sec_relocs.len;
    return sec_relocs.data;
}

void cb_read_unit_sec_tail(const CbUnitCode *uc, u32 old_sec_id, size_t tail_off, void *dst,
                           size_t nbytes) {
    const CbCodeSec *s = &uc->secs[old_sec_id];
    if (nbytes == 0)
        return;
    open_unit_stream(uc);
    if (fseek(unit_stream_fp, uc->code_file_off + (long)(s->start_pc + tail_off), SEEK_SET) != 0 ||
        fread(dst, 1, nbytes, unit_stream_fp) != nbytes)
        ir4_die("error reading section tail from .i4o");
}

u32 cb_append_unit_sec_bytes(const CbUnitCode *uc, u32 old_sec_id, size_t *out_addr) {
    const CbCodeSec *s = &uc->secs[old_sec_id];
    u32 new_sec_id = cb_begin_sec(cb_cur_addr());
    size_t i, heap_off;
    if (out_addr)
        *out_addr = cb_sec_addr(new_sec_id);
    if (s->len > 0 || s->relocs_len > 0) {
        open_unit_stream(uc);
        if (fseek(unit_stream_fp, uc->code_file_off + (long)s->start_pc, SEEK_SET) != 0)
            ir4_die("error seeking section code in .i4o");
        if (s->len > 0) {
            VEC_ENSURE_L(code_buf, code_buf.len + s->len);
            if (fread(code_buf.data + code_buf.len, 1, s->len, unit_stream_fp) != s->len)
                ir4_die("error reading unit code from .i4o");
            code_buf.len += s->len;
        }
        cb_end_sec();
        if (s->relocs_len > 0) {
            const CbReloc *r;
            read_stream_sec_relocs(uc, s->relocs_len);
            heap_off = cb_data_size();
            r = sec_relocs.data;
            for (i = sec_relocs.len; i > 0; i--, r++) {
                if (r->kind == CB_REL_SEC) {
                    patch_one_sec_reloc(new_sec_id, r);
                } else if (r->kind == CB_REL_DATA &&
                           (r->u.data.sub_kind == CB_DREL_M68K_OFF32 ||
                            r->u.data.sub_kind == CB_DREL_ARM64_OFF32 ||
                            r->u.data.sub_kind == CB_DREL_RV32_OFF32)) {
                    CbReloc tmp = *r;
                    tmp.sec_id = new_sec_id;
                    tmp.u.data.data_off = resolve_linked_data_off(
                        tmp.u.data.target_unit, tmp.u.data.target_region, tmp.u.data.data_off);
                    tmp.u.data.target_region = CB_DATA_INIT;
                    patch_one_rel_data_reloc(&tmp, heap_off);
                } else if (r->kind == CB_REL_CODE) {
                    CbReloc *nr = VEC_ADD_L(relocs);
                    *nr = *r;
                    nr->sec_id = new_sec_id;
                } else if (r->kind == CB_REL_EXTERN) {
                    CbReloc *nr = VEC_ADD_L(relocs);
                    *nr = *r;
                    nr->sec_id = new_sec_id;
                    nr->u.ext.name_off = add_ext_name(uc->ext_names + r->u.ext.name_off);
                }
            }
            if (s->flags & CB_SEC_HAS_ABS_DATA) {
                LinkedAbsSec *ls = VEC_ADD_L(linked_abs_secs);
                ls->uc = uc;
                ls->old_sec_id = old_sec_id;
                ls->new_sec_id = new_sec_id;
            }
        }
    } else {
        cb_end_sec();
    }
    if (spill_fp && code_buf.len >= 4096)
        flush_code_buf_internal();
    return new_sec_id;
}
