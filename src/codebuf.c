/* codebuf.c - Shared binary code & data emission buffer for IR4th */
#include "codebuf.h"

typedef CbDataReloc DataReloc;
typedef CbExternReloc ExternReloc;
typedef CbCodeReloc CodeReloc;
typedef CbSecCodeReloc SecCodeReloc;
typedef CbHelperReloc HelperReloc;
typedef CbCodeSec CodeSec;

typedef struct {
    size_t patch_data_off;
    size_t target_val;
    u16 unit_id;
    u8 addr_bytes;
    Bool is_code;
} DataInitReloc;

VEC_OF(ByteVec, u8);
VEC_OF(DataRelocVec, DataReloc);
VEC_OF(DataInitRelocVec, DataInitReloc);
VEC_OF(ExternRelocVec, ExternReloc);
VEC_OF(CodeRelocVec, CodeReloc);
VEC_OF(SecCodeRelocVec, SecCodeReloc);
VEC_OF(HelperRelocVec, HelperReloc);
VEC_OF(BankDescVec, BankDesc);
VEC_OF(CodeSecVec, CodeSec);

static ByteVec code_buf;
static size_t flushed_len = 0;
static size_t flush_watermark = 0;
static FILE *spill_fp = NULL;
static size_t base_addr = 0x0100; /* Default: CP/M .COM load address */
static Bool target_big_endian = false;
static ByteVec data_buf;
static size_t data_init_size = 0;
static size_t heap_ptr_off = CB_HEAP_START_OFF;
static DataRelocVec relocs;
static DataInitRelocVec data_init_relocs;
static ExternRelocVec ext_relocs;
static CodeRelocVec code_relocs;
static SecCodeRelocVec sec_relocs;
static HelperRelocVec helper_relocs;
static u8 helper_forced[CB_MAX_HELPERS];
static size_t helper_addrs[CB_MAX_HELPERS];
static BankDescVec banks;
static CodeSecVec secs;
static u32 cur_sec_id = CB_NO_SEC;
static size_t cur_sec_start = 0;
static u16 cur_unit_id = 0;
static size_t cfg_bank_base = 0;
static size_t cfg_bank_size = 0;
static u16 cur_bank_id = 0;
static Bool in_unit_emit = false;
static u16 virtual_bank = 0;
static u8 *prefix_bytes = NULL;
static size_t prefix_len = 0;
static FILE *saved_spill_fp = NULL;

/* Code buffer & emission */

void cb_cleanup(void) {
    spill_fp = NULL;
    saved_spill_fp = NULL;
    free(prefix_bytes);
    prefix_bytes = NULL;
    prefix_len = 0;
    in_unit_emit = false;
    virtual_bank = 0;
    flushed_len = 0;
    flush_watermark = 0;
}

void cb_set_spill_file(FILE *fp) {
    cb_cleanup();
    spill_fp = fp;
}

void cb_reset(size_t base, Bool big_endian) {
    BankDesc *b0;
    cb_cleanup();
    code_buf.len = 0;
    base_addr = base;
    target_big_endian = big_endian;
    data_buf.len = 0;
    data_init_size = 0;
    heap_ptr_off = CB_HEAP_START_OFF;
    relocs.len = 0;
    data_init_relocs.len = 0;
    ext_relocs.len = 0;
    code_relocs.len = 0;
    sec_relocs.len = 0;
    helper_relocs.len = 0;
    memset(helper_forced, 0, sizeof(helper_forced));
    memset(helper_addrs, 0, sizeof(helper_addrs));
    banks.len = 0;
    secs.len = 0;
    cur_sec_id = CB_NO_SEC;
    cur_sec_start = 0;
    cur_unit_id = 0;
    cfg_bank_base = 0;
    cfg_bank_size = 0;
    cur_bank_id = 0;
    b0 = VEC_ADD(banks);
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

void cb_flush(void) {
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

#define CB_RESERVE(p, n)                                                                           \
    do {                                                                                           \
        size_t _len = code_buf.len;                                                                \
        (p) = VEC_ENSURE(code_buf, _len + (n)) + _len;                                             \
        code_buf.len = _len + (n);                                                                 \
    } while (0)

void cb_emit8(u8 b) { VEC_PUSH(code_buf, b); }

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
           relocs.data[relocs.len - 1].off1 >= rel_pc) {
        relocs.len--;
    }
}

CbCheckpoint cb_checkpoint(void) {
    CbCheckpoint cp;
    cp.code_len = cb_pc();
    cp.data_len = data_buf.len;
    cp.relocs_len = relocs.len;
    cp.data_init_relocs_len = data_init_relocs.len;
    cp.ext_relocs_len = ext_relocs.len;
    cp.code_relocs_len = code_relocs.len;
    cp.sec_relocs_len = sec_relocs.len;
    cp.helper_relocs_len = helper_relocs.len;
    cp.secs_len = secs.len;
    cp.cur_sec_id = cur_sec_id;
    cp.cur_sec_start = cur_sec_start;
    return cp;
}

void cb_restore(CbCheckpoint cp) {
    if (cp.code_len < flushed_len + flush_watermark)
        ir4_die("code restore before flush watermark");
    code_buf.len = cp.code_len - flushed_len;
    data_buf.len = cp.data_len;
    relocs.len = cp.relocs_len;
    data_init_relocs.len = cp.data_init_relocs_len;
    ext_relocs.len = cp.ext_relocs_len;
    code_relocs.len = cp.code_relocs_len;
    sec_relocs.len = cp.sec_relocs_len;
    helper_relocs.len = cp.helper_relocs_len;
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

size_t cb_alloc_data(size_t size, u8 align) {
    size_t aligned = data_buf.len;
    size_t new_len;
    if (align > 1) {
        if ((align & (align - 1)) == 0) {
            size_t mask = (size_t)(align - 1);
            aligned = (aligned + mask) & ~mask;
        } else {
            size_t rem = aligned % align;
            if (rem != 0)
                aligned += align - rem;
        }
    }
    new_len = aligned + size;
    if (new_len > data_buf.len) {
        VEC_ENSURE(data_buf, new_len);
        memset(data_buf.data + data_buf.len, 0, new_len - data_buf.len);
        data_buf.len = new_len;
    }
    return aligned;
}

size_t cb_data_size(void) { return data_buf.len; }

void cb_emit_data_u8(u8 b) {
    VEC_PUSH(data_buf, b);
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
        u8 i;
        heap_ptr_off = cb_alloc_data(0, word_bytes);
        for (i = 0; i < word_bytes; i++)
            cb_emit_data_u8(0);
        cb_add_data_init_reloc(heap_ptr_off, CB_HEAP_START_OFF, word_bytes, false);
    }
    return heap_ptr_off;
}

/* Relocations */

u32 cb_begin_sec(size_t start_addr) {
    CodeSec *s = VEC_ADD(secs);
    s->start_pc = cb_pc();
    s->start_addr = start_addr;
    s->len = 0;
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
    cur_unit_id = 0;
}

u32 cb_cur_sec_id(void) { return cur_sec_id; }

size_t cb_sec_pc(u32 sec_id) {
    return (sec_id != CB_NO_SEC && sec_id < secs.len) ? secs.data[sec_id].start_pc : 0;
}

size_t cb_sec_addr(u32 sec_id) {
    return (sec_id != CB_NO_SEC && sec_id < secs.len) ? secs.data[sec_id].start_addr : 0;
}

void cb_add_data_reloc(size_t patch_offset, size_t data_offset) {
    DataReloc *r = VEC_ADD(relocs);
    r->split = false;
    r->width = 2;
    r->sec_id = cur_sec_id;
    r->off1 = patch_offset - cur_sec_start;
    r->off2 = 0;
    r->data_offset = data_offset;
}

void cb_add_data_reloc24(size_t patch_offset, size_t data_offset) {
    DataReloc *r = VEC_ADD(relocs);
    r->split = false;
    r->width = 3;
    r->sec_id = cur_sec_id;
    r->off1 = patch_offset - cur_sec_start;
    r->off2 = 0;
    r->data_offset = data_offset;
}

void cb_add_data_reloc32(size_t patch_offset, size_t data_offset) {
    DataReloc *r = VEC_ADD(relocs);
    r->split = false;
    r->width = 4;
    r->sec_id = cur_sec_id;
    r->off1 = patch_offset - cur_sec_start;
    r->off2 = 0;
    r->data_offset = data_offset;
}

void cb_add_data_reloc_bank(size_t patch_offset, size_t data_offset) {
    DataReloc *r = VEC_ADD(relocs);
    r->split = false;
    r->width = 1;
    r->sec_id = cur_sec_id;
    r->off1 = patch_offset - cur_sec_start;
    r->off2 = 0;
    r->data_offset = data_offset;
}

void cb_add_data_reloc_split(size_t lo_offset, size_t hi_offset, size_t data_offset) {
    DataReloc *r = VEC_ADD(relocs);
    r->split = true;
    r->width = 2;
    r->sec_id = cur_sec_id;
    r->off1 = lo_offset - cur_sec_start;
    r->off2 = hi_offset - cur_sec_start;
    r->data_offset = data_offset;
}

void cb_patch_data_init_relocs_base(u32 code_base, u32 data_base) {
    size_t i;
    size_t heap_off = cb_data_size();
    for (i = 0; i < data_init_relocs.len; i++) {
        size_t tv = data_init_relocs.data[i].target_val;
        size_t val = data_init_relocs.data[i].is_code
                         ? ((size_t)code_base + tv)
                         : ((size_t)data_base + (tv == CB_HEAP_START_OFF ? heap_off : tv));
        size_t off = data_init_relocs.data[i].patch_data_off;
        u8 n = data_init_relocs.data[i].addr_bytes;
        u8 b;
        if (target_big_endian) {
            for (b = 0; b < n; b++) {
                data_buf.data[off + n - 1 - b] = (u8)(val & 0xFF);
                val >>= 8;
            }
        } else {
            for (b = 0; b < n; b++) {
                data_buf.data[off + b] = (u8)(val & 0xFF);
                val >>= 8;
            }
        }
    }
}

void cb_patch_data_relocs(size_t data_base) {
    size_t i;
    size_t heap_off = cb_data_size();
    for (i = 0; i < relocs.len; i++) {
        size_t off = relocs.data[i].data_offset;
        size_t addr = data_base + (off == CB_HEAP_START_OFF ? heap_off : off);
        size_t sec_base = cb_sec_pc(relocs.data[i].sec_id);
        size_t p1 = sec_base + relocs.data[i].off1;
        size_t p2 = sec_base + relocs.data[i].off2;
        if (relocs.data[i].split) {
            cb_patch_globally8(p1, (u8)(addr & 0xFF));
            cb_patch_globally8(p2, (u8)((addr >> 8) & 0xFF));
        } else if (relocs.data[i].width == 1) {
            cb_patch_globally8(p1, (u8)(((u32)addr >> 16) & 0xFF));
        } else if (relocs.data[i].width == 4) {
            if (target_big_endian)
                cb_patch_globally_be32(p1, (u32)addr);
            else
                cb_patch_globally32(p1, (u32)addr);
        } else if (relocs.data[i].width == 3) {
            cb_patch_globally24(p1, (u32)addr);
        } else {
            if (target_big_endian)
                cb_patch_globally_be16(p1, (u16)addr);
            else
                cb_patch_globally16(p1, (u16)addr);
        }
    }
    cb_patch_data_init_relocs_base(0, (u32)data_base);
}

void cb_set_cur_unit(u16 unit_id) { cur_unit_id = unit_id; }

void cb_add_data_init_reloc(size_t patch_data_off, size_t target_val, u8 addr_bytes, Bool is_code) {
    DataInitReloc *r = VEC_ADD(data_init_relocs);
    r->patch_data_off = patch_data_off;
    r->target_val = target_val;
    r->unit_id = cur_unit_id;
    r->addr_bytes = addr_bytes;
    r->is_code = is_code;
}

u16 cb_get_data_init_reloc_unit(size_t idx) { return data_init_relocs.data[idx].unit_id; }

void cb_remap_data_init_reloc(size_t idx, size_t new_target_val) {
    data_init_relocs.data[idx].target_val = new_target_val;
}

size_t cb_data_init_reloc_count(void) { return data_init_relocs.len; }

void cb_get_data_init_reloc(size_t idx, size_t *patch_data_off, size_t *target_val, u8 *addr_bytes,
                            Bool *is_code) {
    *patch_data_off = data_init_relocs.data[idx].patch_data_off;
    *target_val = data_init_relocs.data[idx].target_val;
    *addr_bytes = data_init_relocs.data[idx].addr_bytes;
    *is_code = data_init_relocs.data[idx].is_code;
}

void cb_patch_data_init_reloc(size_t idx, size_t code_addr) {
    data_init_relocs.data[idx].target_val = code_addr;
}

void cb_add_extern_reloc(size_t patch_offset, const char *name) {
    ExternReloc *r = VEC_ADD(ext_relocs);
    r->sec_id = cur_sec_id;
    r->patch_offset = patch_offset - cur_sec_start;
    r->name = intern_str(name);
}

size_t cb_extern_reloc_count(void) { return ext_relocs.len; }

const char *cb_extern_reloc_name(size_t idx, size_t *patch_offset) {
    *patch_offset = cb_sec_pc(ext_relocs.data[idx].sec_id) + ext_relocs.data[idx].patch_offset;
    return ext_relocs.data[idx].name;
}

void cb_add_code_reloc32(size_t patch_offset, u8 target_hunk) {
    CodeReloc *r = VEC_ADD(code_relocs);
    r->sec_id = cur_sec_id;
    r->patch_offset = patch_offset - cur_sec_start;
    r->target_hunk = target_hunk;
}

size_t cb_code_reloc_count(void) { return code_relocs.len; }

void cb_get_code_reloc(size_t idx, size_t *patch_offset, u8 *target_hunk) {
    *patch_offset = cb_sec_pc(code_relocs.data[idx].sec_id) + code_relocs.data[idx].patch_offset;
    *target_hunk = code_relocs.data[idx].target_hunk;
}

void cb_add_sec_reloc(u8 width, size_t patch_offset, size_t target_addr) {
    SecCodeReloc *r;
    if (cur_sec_id == CB_NO_SEC)
        return;
    r = VEC_ADD(sec_relocs);
    r->sec_id = cur_sec_id;
    r->width = width;
    r->split = false;
    r->off1 = patch_offset - cur_sec_start;
    r->off2 = 0;
    r->target_sec_off = target_addr - cb_sec_addr(cur_sec_id);
}

void cb_add_sec_reloc_split(size_t lo_offset, size_t hi_offset, size_t target_addr) {
    SecCodeReloc *r;
    if (cur_sec_id == CB_NO_SEC)
        return;
    r = VEC_ADD(sec_relocs);
    r->sec_id = cur_sec_id;
    r->width = 2;
    r->split = true;
    r->off1 = lo_offset - cur_sec_start;
    r->off2 = hi_offset - cur_sec_start;
    r->target_sec_off = target_addr - cb_sec_addr(cur_sec_id);
}

size_t cb_sec_reloc_count(void) { return sec_relocs.len; }

void cb_patch_sec_relocs(u32 sec_id) {
    size_t i;
    size_t base_pc = cb_sec_pc(sec_id);
    size_t base_addr = cb_sec_addr(sec_id);
    for (i = 0; i < sec_relocs.len; i++) {
        SecCodeReloc *r = &sec_relocs.data[i];
        size_t target_addr;
        if (r->sec_id != sec_id)
            continue;
        target_addr = base_addr + r->target_sec_off;
        if (r->split) {
            cb_patch_locally8(base_pc + r->off1, (u8)(target_addr & 0xFFU));
            cb_patch_locally8(base_pc + r->off2, (u8)((target_addr >> 8) & 0xFFU));
        } else if (r->width == 2) {
            if (target_big_endian)
                cb_patch_locally_be16(base_pc + r->off1, (u16)(target_addr & 0xFFFFU));
            else
                cb_patch_locally16(base_pc + r->off1, (u16)(target_addr & 0xFFFFU));
        } else if (r->width == 3) {
            cb_patch_locally24(base_pc + r->off1, (u32)target_addr);
        } else if (r->width == 4) {
            if (target_big_endian)
                cb_patch_locally_be32(base_pc + r->off1, (u32)target_addr);
            else
                cb_patch_locally32(base_pc + r->off1, (u32)target_addr);
        }
    }
}

void cb_add_helper_reloc(u16 helper_id, u16 entry_off, size_t call_pc, size_t call_addr) {
    HelperReloc *r = VEC_ADD(helper_relocs);
    r->sec_id = cur_sec_id;
    if (cur_sec_id == CB_NO_SEC) {
        r->call_pc = call_pc;
        r->call_addr = call_addr;
    } else {
        r->call_pc = call_pc - cur_sec_start;
        r->call_addr = call_addr - cb_sec_addr(cur_sec_id);
    }
    r->helper_id = helper_id;
    r->entry_off = entry_off;
}

void cb_require_helper(u16 helper_id) {
    if (helper_id < CB_MAX_HELPERS)
        helper_forced[helper_id] = 1;
}

Bool cb_helper_needed(u16 helper_id) {
    size_t i;
    if (helper_id < CB_MAX_HELPERS && helper_forced[helper_id])
        return true;
    for (i = 0; i < helper_relocs.len; i++) {
        if (helper_relocs.data[i].helper_id == helper_id)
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

size_t cb_helper_reloc_count(void) { return helper_relocs.len; }

void cb_get_helper_reloc(size_t idx, size_t *abs_pc, size_t *abs_addr, u16 *helper_id,
                         u16 *entry_off) {
    HelperReloc *r = &helper_relocs.data[idx];
    if (r->sec_id == CB_NO_SEC) {
        *abs_pc = r->call_pc;
        *abs_addr = r->call_addr;
    } else {
        *abs_pc = cb_sec_pc(r->sec_id) + r->call_pc;
        *abs_addr = cb_sec_addr(r->sec_id) + r->call_addr;
    }
    *helper_id = r->helper_id;
    *entry_off = r->entry_off;
}

/* Banked code */

void cb_set_bank_config(size_t bank_base, size_t bank_size) {
    cfg_bank_base = bank_base;
    cfg_bank_size = bank_size;
}

Bool cb_is_banked(void) { return cfg_bank_size != 0; }

size_t cb_bank_base(void) { return cfg_bank_base; }

size_t cb_bank_size(void) { return cfg_bank_size; }

void cb_begin_bank(u16 bank_id) {
    size_t pc = cb_pc();
    if (cur_bank_id < banks.len) {
        banks.data[cur_bank_id].len = pc - banks.data[cur_bank_id].start_pc;
    }
    while (banks.len <= bank_id) {
        BankDesc *b = VEC_ADD(banks);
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

u16 cb_cur_bank(void) { return in_unit_emit ? virtual_bank : cur_bank_id; }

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
    ext_relocs.len = 0;
    code_relocs.len = 0;
    sec_relocs.len = 0;
    helper_relocs.len = 0;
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
    saved_spill_fp = spill_fp;
    spill_fp = NULL;
    reset_unit_code_vecs();
}

void cb_begin_unit_emit(void) {
    in_unit_emit = true;
    virtual_bank = 0;
    reset_unit_code_vecs();
}

void cb_set_virtual_bank(u16 bank) { virtual_bank = bank; }

void cb_end_unit_emit(CbUnitCode *out) {
    memset(out, 0, sizeof(*out));
    out->code = code_buf.data;
    out->code_len = code_buf.len;
    out->secs = secs.data;
    out->secs_len = secs.len;
    out->relocs = relocs.data;
    out->relocs_len = relocs.len;
    out->ext_relocs = ext_relocs.data;
    out->ext_relocs_len = ext_relocs.len;
    out->code_relocs = code_relocs.data;
    out->code_relocs_len = code_relocs.len;
    out->sec_relocs = sec_relocs.data;
    out->sec_relocs_len = sec_relocs.len;
    out->helper_relocs = helper_relocs.data;
    out->helper_relocs_len = helper_relocs.len;

    code_buf.data = NULL;
    code_buf.len = 0;
    code_buf.cap = 0;
    secs.data = NULL;
    secs.len = 0;
    secs.cap = 0;
    relocs.data = NULL;
    relocs.len = 0;
    relocs.cap = 0;
    ext_relocs.data = NULL;
    ext_relocs.len = 0;
    ext_relocs.cap = 0;
    code_relocs.data = NULL;
    code_relocs.len = 0;
    code_relocs.cap = 0;
    sec_relocs.data = NULL;
    sec_relocs.len = 0;
    sec_relocs.cap = 0;
    helper_relocs.data = NULL;
    helper_relocs.len = 0;
    helper_relocs.cap = 0;

    cur_sec_id = CB_NO_SEC;
    cur_sec_start = 0;
    in_unit_emit = false;
    virtual_bank = 0;
}

void cb_free_unit_code(CbUnitCode *uc) {
    free(uc->code);
    free(uc->secs);
    free(uc->relocs);
    free(uc->ext_relocs);
    free(uc->code_relocs);
    free(uc->sec_relocs);
    free(uc->helper_relocs);
    memset(uc, 0, sizeof(*uc));
}

void cb_begin_link(void) {
    BankDesc *b0;
    in_unit_emit = false;
    virtual_bank = 0;
    spill_fp = saved_spill_fp;
    saved_spill_fp = NULL;
    reset_unit_code_vecs();
    banks.len = 0;
    cur_bank_id = 0;
    b0 = VEC_ADD(banks);
    b0->base = base_addr;
    b0->start_pc = 0;
    b0->len = 0;
    if (prefix_len > 0) {
        size_t i;
        VEC_ENSURE(code_buf, prefix_len);
        for (i = 0; i < prefix_len; i++)
            code_buf.data[i] = prefix_bytes[i];
        code_buf.len = prefix_len;
        free(prefix_bytes);
        prefix_bytes = NULL;
        prefix_len = 0;
    }
}

u32 cb_append_unit_sec_bytes(const CbUnitCode *uc, u32 old_sec_id, size_t *out_addr) {
    const CbCodeSec *s = &uc->secs[old_sec_id];
    u32 new_sec_id = cb_begin_sec(cb_cur_addr());
    if (out_addr)
        *out_addr = cb_sec_addr(new_sec_id);
    if (s->len > 0) {
        VEC_ENSURE(code_buf, code_buf.len + s->len);
        memcpy(code_buf.data + code_buf.len, uc->code + s->start_pc, s->len);
        code_buf.len += s->len;
    }
    cb_end_sec();
    return new_sec_id;
}

void cb_copy_unit_relocs(const CbUnitCode *uc, const u32 *sec_map) {
    size_t i;
    for (i = 0; i < uc->relocs_len; i++) {
        const DataReloc *r = &uc->relocs[i];
        if (r->sec_id < uc->secs_len && sec_map[r->sec_id] != CB_NO_SEC) {
            DataReloc *nr = VEC_ADD(relocs);
            *nr = *r;
            nr->sec_id = sec_map[r->sec_id];
        }
    }
    for (i = 0; i < uc->ext_relocs_len; i++) {
        const ExternReloc *r = &uc->ext_relocs[i];
        if (r->sec_id < uc->secs_len && sec_map[r->sec_id] != CB_NO_SEC) {
            ExternReloc *nr = VEC_ADD(ext_relocs);
            *nr = *r;
            nr->sec_id = sec_map[r->sec_id];
        }
    }
    for (i = 0; i < uc->code_relocs_len; i++) {
        const CodeReloc *r = &uc->code_relocs[i];
        if (r->sec_id < uc->secs_len && sec_map[r->sec_id] != CB_NO_SEC) {
            CodeReloc *nr = VEC_ADD(code_relocs);
            *nr = *r;
            nr->sec_id = sec_map[r->sec_id];
        }
    }
    for (i = 0; i < uc->sec_relocs_len; i++) {
        const SecCodeReloc *r = &uc->sec_relocs[i];
        if (r->sec_id < uc->secs_len && sec_map[r->sec_id] != CB_NO_SEC) {
            SecCodeReloc *nr = VEC_ADD(sec_relocs);
            *nr = *r;
            nr->sec_id = sec_map[r->sec_id];
        }
    }
    for (i = 0; i < uc->helper_relocs_len; i++) {
        const HelperReloc *r = &uc->helper_relocs[i];
        if (r->sec_id < uc->secs_len && sec_map[r->sec_id] != CB_NO_SEC) {
            HelperReloc *nr = VEC_ADD(helper_relocs);
            *nr = *r;
            nr->sec_id = sec_map[r->sec_id];
        }
    }
}
