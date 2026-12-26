/* codebuf.h - Shared code & data emission buffer API
 *
 * Manages the target machine-code buffer, initialized/BSS data segment,
 * data-offset relocations (patched once data placement is known), and
 * named external symbol relocations (resolved by JIT or ELF .o output).
 */
#ifndef CODEBUF_H
#define CODEBUF_H

#include "ir4.h"

void cb_reset(size_t base, Bool big_endian);
void cb_set_spill_file(FILE *fp);
void cb_cleanup(void);
size_t cb_pc(void);
size_t cb_cur_addr(void);
u8 cb_read_u8(size_t offset);
void cb_read_code(void *dst, size_t offset, size_t len);
Bool cb_write_code(FILE *fp, size_t len);
void cb_flush(void);

void cb_emit8(u8 b);
void cb_emit16(u16 w);
void cb_emit24(u32 w);
void cb_emit32(u32 w);
void cb_emit_be16(u16 w);
void cb_emit_be32(u32 w);
/* Pads code_buf with `fill` so cb_pc() (section offset) is a multiple of `align`. */
void cb_align(u8 align, u8 fill);
void cb_emit8_8(u8 a, u8 b);
void cb_emit8_16(u8 a, u16 w);
void cb_emit8_8_8(u8 a, u8 b, u8 c);
void cb_rewind(size_t n);

typedef struct {
    size_t code_len;
    size_t data_len;
    size_t relocs_len;
    size_t data_init_relocs_len;
    size_t ext_names_len;
    size_t secs_len;
    u32 cur_sec_id;
    size_t cur_sec_start;
} CbCheckpoint;

CbCheckpoint cb_checkpoint(void);
void cb_restore(CbCheckpoint cp);

void cb_patch_locally8(size_t patch_offset, u8 val);
void cb_patch_locally16(size_t patch_offset, u16 target_addr);
void cb_patch_locally24(size_t patch_offset, u32 target_addr);
void cb_patch_locally32(size_t patch_offset, u32 val);
void cb_patch_globally8(size_t patch_offset, u8 val);
void cb_patch_globally16(size_t patch_offset, u16 target_addr);
void cb_patch_globally24(size_t patch_offset, u32 target_addr);
void cb_patch_globally32(size_t patch_offset, u32 val);
void cb_patch_locally_be16(size_t patch_offset, u16 target_addr);
void cb_patch_locally_be32(size_t patch_offset, u32 val);
void cb_patch_globally_be16(size_t patch_offset, u16 target_addr);
void cb_patch_globally_be32(size_t patch_offset, u32 val);
void cb_put_le16(u8 *p, u16 v);
void cb_put_le32(u8 *p, u32 v);
void cb_put_be16(u8 *p, u16 v);
void cb_put_be32(u8 *p, u32 v);
Bool cb_write_raw(FILE *fp, Bool include_data);

enum {
    CB_DATA_INIT = 0,
    CB_DATA_BSS = 1,
    CB_DATA_RT_INIT = 2,
    CB_DATA_RT_BSS = 3
};

enum {
    CB_DREL_ABS = 0,
    CB_DREL_M68K_OFF32 = 1,
    CB_DREL_ARM64_OFF32 = 2,
    CB_DREL_RV32_OFF32 = 3,
    CB_DREL_LO8 = 4,
    CB_DREL_HI8 = 5,
    CB_DREL_VPAGE = 6,
    CB_DREL_WIN16 = 7
};

size_t cb_alloc_data(size_t size, u8 align);
size_t cb_align_init_data(u8 align);
size_t cb_unit_init_data_size(void);
size_t cb_alloc_bss(size_t size, u8 align);
size_t cb_alloc_rt_bss(size_t size, u8 align);
size_t cb_rt_bss_off(size_t rt_off);
size_t cb_data_size(void);
void cb_emit_data_u8(u8 b);
void cb_emit_data_u16(u16 w);
void cb_emit_data_u32(u32 w);
void cb_emit_data_word(i32 val, u8 word_bytes);
const u8 *cb_init_data(void);
size_t cb_init_data_size(void);

#define CB_HEAP_START_OFF ((size_t)-1)
size_t cb_heap_ptr_off(u8 word_bytes);

void cb_set_cur_unit(u16 unit_id);
u16 cb_get_cur_unit(void);
void cb_set_data_default(u16 unit_id, u8 region);
void cb_set_data_target(u16 unit_id, u8 region);
void cb_reset_data_target(void);
u16 cb_get_data_target_unit(void);
u8 cb_get_data_target_region(void);

void cb_add_data_reloc(size_t patch_offset, size_t data_offset);
void cb_add_rt_bss_reloc(size_t patch_offset, size_t data_offset);
void cb_add_data_reloc24(size_t patch_offset, size_t data_offset);
void cb_add_data_reloc32(size_t patch_offset, size_t data_offset);
void cb_add_data_reloc_bank(size_t patch_offset, size_t data_offset);
void cb_add_data_reloc_split(size_t lo_offset, size_t hi_offset, size_t data_offset);
void cb_add_data_reloc_vpage(size_t patch_offset, u8 page_shift, size_t data_offset);
void cb_add_data_reloc_win16(size_t patch_offset, u8 page_shift, u8 win_base_hi,
                             size_t data_offset);
void cb_add_data_reloc_kind(u8 rel_kind, size_t off1, size_t off2, size_t data_offset);
void cb_patch_rel_data_relocs(void);
void cb_patch_data_relocs(size_t data_base);

void cb_add_data_init_reloc(size_t patch_data_off, size_t target_val, u8 addr_bytes, Bool is_code);
void cb_add_data_init_reloc_ex(size_t patch_data_off, size_t target_val, u16 target_unit,
                               u8 target_region, u8 addr_bytes, Bool is_code);
u16 cb_get_data_init_reloc_unit(size_t idx);
size_t cb_data_init_reloc_count(void);
void cb_get_data_init_reloc(size_t idx, size_t *patch_data_off, size_t *target_val, u8 *addr_bytes,
                            Bool *is_code);
void cb_patch_data_init_reloc(size_t idx, size_t code_addr);
void cb_patch_data_init_relocs_base(u32 code_base, u32 data_base);

void cb_add_extern_reloc(size_t patch_offset, const char *name);
void cb_add_code_reloc32(size_t patch_offset, u8 target_hunk);

typedef struct {
    size_t base;
    size_t start_pc;
    size_t len;
} BankDesc;

#define CB_NO_SEC ((u32)-1)

u32 cb_begin_sec(size_t start_addr);
void cb_end_sec(void);
u32 cb_cur_sec_id(void);
size_t cb_sec_pc(u32 sec_id);
size_t cb_sec_addr(u32 sec_id);

void cb_add_sec_reloc(u8 width, size_t patch_offset, size_t target_addr);
void cb_add_sec_reloc_split(size_t lo_offset, size_t hi_offset, size_t target_addr);
void cb_patch_sec_relocs(u32 sec_id);

#define CB_MAX_HELPERS 16

void cb_add_helper_reloc(u16 helper_id, u16 entry_off, size_t call_pc, size_t call_addr);
void cb_require_helper(u16 helper_id);
Bool cb_helper_needed(u16 helper_id);
void cb_set_helper_addr(u16 helper_id, size_t addr);
size_t cb_helper_addr(u16 helper_id);

enum {
    CB_REL_DATA = 0,
    CB_REL_EXTERN,
    CB_REL_CODE,
    CB_REL_SEC,
    CB_REL_HELPER
};

typedef struct {
    u8 kind;              /* CB_REL_* */
    u32 sec_id;
    size_t off;           /* primary patch offset / call_pc */
    union {
        struct {
            u8 sub_kind;  /* CB_DREL_* */
            u8 width;
            u8 target_region; /* CB_DATA_* */
            u8 reg;       /* 5-bit RV32 register for CB_DREL_RV32_OFF32 */
            u16 target_unit;
            size_t data_off;
        } data;
        struct {
            u8 sub_kind;  /* CB_DREL_ABS / CB_DREL_LO8 / CB_DREL_HI8 */
            u8 width;
            size_t target_sec_off;
        } sec;
        struct {
            u16 helper_id;
            u16 entry_off;
        } helper;
        struct {
            size_t name_off;
        } ext;
        struct {
            u8 target_hunk;
        } code;
    } u;
} CbReloc;

size_t cb_reloc_count(u8 kind);
const CbReloc *cb_next_reloc(u8 kind, size_t *cursor);
/* Returned pointer points into the extern-name pool and is invalidated if
 * more extern relocs are added, cb_restore() rewinds it, or cb_reset() runs. */
const char *cb_reloc_ext_name(const CbReloc *r);

void cb_set_bank_config(size_t bank_base, size_t bank_size);
void cb_set_data_base(size_t data_base);
size_t cb_data_base(void);
Bool cb_is_banked(void);
size_t cb_bank_base(void);
size_t cb_bank_size(void);
void cb_begin_bank(u16 bank_id);
void cb_end_banks(void);
u16 cb_cur_bank(void);
size_t cb_bank_count(void);
BankDesc cb_get_bank(u16 bank_id);

typedef struct {
    size_t patch_data_off;
    size_t target_val;
    u16 target_unit;
    u8 target_region;
    u8 addr_bytes;
    Bool is_code;
} CbDataInitReloc;

#define CB_SEC_HAS_ABS_DATA 0x01U
#define CB_SEC_HAS_RAW_FN   0x02U

typedef struct {
    size_t start_pc;
    size_t start_addr;
    size_t len;
    u32 relocs_len;
    u32 fwd_len;
    u16 helpers_mask;
    u8 flags;
} CbCodeSec;

typedef struct {
    u8 *code;
    size_t code_len;
    char *code_path;
    long code_file_off;
    long data_file_off;
    long secs_file_off;
    CbCodeSec *secs;
    size_t secs_len;
    CbReloc *relocs;
    size_t relocs_len;
    u16 *unit_remap;
    size_t unit_remap_len;
    Bool has_rt_init_relocs;
    char *ext_names;
    size_t ext_names_len;
    u8 *init_data;
    size_t init_data_len;
    size_t bss_len;
    u8 init_align;
    u8 bss_align;
    CbDataInitReloc *data_init_relocs;
    size_t data_init_relocs_len;
} CbUnitCode;

void cb_save_prefix(void);
void cb_begin_unit_emit(FILE *i4o_fp);
void cb_flush_unit_sec(u32 sec_id, const void *fwd_data, size_t fwd_elem_sz, u32 fwd_len,
                       u8 extra_flags);
void cb_end_unit_emit(CbUnitCode *out);
void cb_free_unit_code(CbUnitCode *uc);
void cb_begin_link(void);
void cb_begin_data_link(size_t num_units);
void cb_link_unit_init(u16 uid, const CbUnitCode *uc);
void cb_link_rt_data(void);
void cb_link_unit_bss(u16 uid, const CbUnitCode *uc);
void cb_link_unit_init_relocs(u16 uid, const CbUnitCode *uc);
void cb_finalize_data_link(void);
u32 cb_append_unit_sec_bytes(const CbUnitCode *uc, u32 old_sec_id, size_t *out_addr);
const CbReloc *cb_read_unit_sec_relocs(const CbUnitCode *uc, u32 old_sec_id, size_t *out_len);
void cb_read_unit_sec_tail(const CbUnitCode *uc, u32 old_sec_id, size_t tail_off, void *dst,
                           size_t nbytes);

#endif /* CODEBUF_H */
