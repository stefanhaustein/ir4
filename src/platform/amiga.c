/* amiga.c - AmigaOS Hunk executable (-t amiga) writer */
#include "codebuf.h"
#include "frontend.h"
#include "backend/m68k.h"

#define HUNK_CODE    0x000003E9UL
#define HUNK_DATA    0x000003EAUL
#define HUNK_RELOC32 0x000003ECUL
#define HUNK_END     0x000003F2UL
#define HUNK_HEADER  0x000003F3UL

static int write_be32(FILE *fp, u32 v) {
    u8 b[4];
    cb_put_be32(b, v);
    return fwrite(b, 1, 4, fp) == 4;
}

static void amiga_begin(size_t base) {
    (void)base;
    be_m68k_set_hunk(1);
    (void)cb_alloc_data(12, 4); /* 0: arg_len, 4: arg_ptr, 8: saved_sp */
    /* Placeholder JMP abs32; patched by amiga_end() */
    cb_add_code_reloc32(2, 0);
    cb_emit_be16(0x4EF9U);
    cb_emit_be32(0);
}

static void amiga_end(int main_idx) {
    const FnSig *sig = ir4_fn_sig(main_idx);
    size_t entry_off = cb_pc();
    size_t db_patch_off;
    size_t jsr_off;

    if (sig->in_cnt != 0 || sig->out_cnt > 1) {
        fprintf(stderr, "-t amiga requires 'main' with 0 inputs and at most 1 output\n");
        exit(1);
    }

    cb_patch_globally_be32(2, (u32)entry_off);

    /* MOVEA.L #0, A5 (data_base = Hunk 1 + 0) */
    db_patch_off = cb_pc();
    cb_add_code_reloc32(db_patch_off + 2, 1);
    cb_emit_be16(0x2A7CU);
    cb_emit_be32(0);

    /* Capture AmigaDOS CLI D0 (arg_len), A0 (arg_ptr), and entry A7 (saved_sp) */
    cb_emit_be16(0x2A80U); /* MOVE.L D0, (A5) */
    cb_emit_be16(0x2B48U); /* MOVE.L A0, 4(A5) */
    cb_emit_be16(0x0004U);
    cb_emit_be16(0x2B4FU); /* MOVE.L A7, 8(A5) */
    cb_emit_be16(0x0008U);

    {
        int idx = ir4_find_fn("__ami_get_a5");
        if (idx >= 0 && ir4_fn_addr(idx) > 0) {
            size_t addr = ir4_fn_addr(idx);
            cb_patch_globally_be32(addr, 0x204D4E75U); /* MOVEA.L A5, A0; RTS */
        }
        idx = ir4_find_fn("__ami_exit_stub");
        if (idx >= 0 && ir4_fn_addr(idx) > 0) {
            size_t addr = ir4_fn_addr(idx);
            cb_patch_globally_be32(addr, 0x2E6D0008U); /* MOVEA.L 8(A5), A7 */
            cb_patch_globally_be16(addr + 4, 0x4E75U); /* RTS */
        }
    }

    /* JSR main */
    jsr_off = cb_pc();
    cb_add_code_reloc32(jsr_off + 2, 0);
    cb_emit_be16(0x4EB9U);
    cb_emit_be32((u32)sig->addr);

    if (sig->out_cnt == 0)
        cb_emit_be16(0x7000U); /* MOVEQ #0, D0 */

    cb_emit_be16(0x4E75U); /* RTS */

    cb_align(4, 0);
    (void)cb_alloc_data(0, 4);
    cb_patch_data_init_relocs_base(0, 0);
}

typedef void (*RelocGetFn)(size_t idx, size_t *off, u8 *hunk);

static size_t code_reloc_cursor;
static void get_code_reloc_adapter(size_t idx, size_t *off, u8 *hunk) {
    const CbReloc *r;
    if (idx == 0)
        code_reloc_cursor = 0;
    r = cb_next_reloc(CB_REL_CODE, &code_reloc_cursor);
    *off = cb_sec_pc(r->sec_id) + r->off;
    *hunk = r->u.code.target_hunk;
}

static void get_data_reloc_adapter(size_t idx, size_t *off, u8 *hunk) {
    size_t tgt;
    u8 ab;
    Bool is_code;
    cb_get_data_init_reloc(idx, off, &tgt, &ab, &is_code);
    *hunk = is_code ? 0 : 1;
}

static int write_hunk_reloc32(FILE *fp, size_t count, RelocGetFn get_fn) {
    u32 counts[2] = {0, 0};
    size_t i;
    u8 h;

    for (i = 0; i < count; i++) {
        size_t off;
        get_fn(i, &off, &h);
        if (h < 2)
            counts[h]++;
    }
    if (counts[0] == 0 && counts[1] == 0)
        return 1;
    if (!write_be32(fp, HUNK_RELOC32))
        return 0;
    for (h = 0; h < 2; h++) {
        if (counts[h] == 0)
            continue;
        if (!write_be32(fp, counts[h]) || !write_be32(fp, (u32)h))
            return 0;
        for (i = 0; i < count; i++) {
            size_t off;
            u8 th;
            get_fn(i, &off, &th);
            if (th == h && !write_be32(fp, (u32)off))
                return 0;
        }
    }
    return write_be32(fp, 0);
}

static int amiga_write(FILE *fp, size_t base) {
    size_t code_bytes = cb_pc();
    u32 code_longs = (u32)(code_bytes / 4);
    size_t data_init_bytes = cb_init_data_size();
    u32 data_init_longs = (u32)((data_init_bytes + 3) / 4);
    u32 data_total_longs = (u32)((cb_data_size() + 3) / 4);
    (void)base;

    /* HUNK_HEADER */
    if (!write_be32(fp, HUNK_HEADER) ||
        !write_be32(fp, 0) ||
        !write_be32(fp, 2) ||
        !write_be32(fp, 0) ||
        !write_be32(fp, 1) ||
        !write_be32(fp, code_longs) ||
        !write_be32(fp, data_total_longs))
        return 0;

    /* Hunk 0: HUNK_CODE */
    if (!write_be32(fp, HUNK_CODE) ||
        !write_be32(fp, code_longs) ||
        !cb_write_code(fp, code_bytes) ||
        !write_hunk_reloc32(fp, cb_reloc_count(CB_REL_CODE), get_code_reloc_adapter) ||
        !write_be32(fp, HUNK_END))
        return 0;

    /* Hunk 1: HUNK_DATA */
    if (!write_be32(fp, HUNK_DATA) || !write_be32(fp, data_init_longs))
        return 0;
    if (data_init_bytes > 0 &&
        fwrite(cb_init_data(), 1, data_init_bytes, fp) != data_init_bytes)
        return 0;
    if ((data_init_bytes & 3) != 0) {
        u8 pad[3] = {0, 0, 0};
        size_t p = 4 - (data_init_bytes & 3);
        if (fwrite(pad, 1, p, fp) != p)
            return 0;
    }

    return write_hunk_reloc32(fp, cb_data_init_reloc_count(), get_data_reloc_adapter) &&
           write_be32(fp, HUNK_END);
}

const Platform plat_m68k_amiga = {"--amiga", &be_m68k, 0x0000, "amiga", true,
                                  amiga_begin, amiga_end, amiga_write, NULL, ""};
