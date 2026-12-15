/* atari.c - Atari ST GEMDOS (.tos) executable writer */
#include "codebuf.h"
#include "frontend.h"
#include "backend/m68k.h"

#define GEMDOS_MAGIC 0x601AU

static size_t atari_jmp_pc = 0;

static int write_be16(FILE *fp, u16 v) {
    u8 b[2];
    cb_put_be16(b, v);
    return fwrite(b, 1, 2, fp) == 2;
}

static int write_be32(FILE *fp, u32 v) {
    u8 b[4];
    cb_put_be32(b, v);
    return fwrite(b, 1, 4, fp) == 4;
}

static void atari_begin(size_t base) {
    (void)base;
    be_m68k_set_hunk(1);
    /* 0: basepage ptr, 4: saved_sp, 8: reserved */
    (void)cb_alloc_data(12, 4);

    /* MOVEA.L 4(A7), A0  ; Basepage */
    cb_emit_be16(0x206FU);
    cb_emit_be16(0x0004U);
    /* MOVEA.L 16(A0), A5 ; p_dbase -> A5 */
    cb_emit_be16(0x2A68U);
    cb_emit_be16(0x0010U);
    /* MOVE.L A0, (A5)    ; save Basepage */
    cb_emit_be16(0x2A88U);

    /* D0 = p_tlen + p_dlen + p_blen + 0x10100 (256B basepage + 64KB stack) */
    cb_emit_be16(0x2028U); /* MOVE.L 12(A0), D0 */
    cb_emit_be16(0x000CU);
    cb_emit_be16(0xD0A8U); /* ADD.L 20(A0), D0 */
    cb_emit_be16(0x0014U);
    cb_emit_be16(0xD0A8U); /* ADD.L 28(A0), D0 */
    cb_emit_be16(0x001CU);
    cb_emit_be16(0x0680U); /* ADDI.L #$10100, D0 */
    cb_emit_be32(0x00010100UL);

    /* LEA 0(A0, D0.L), A7 ; new stack top */
    cb_emit_be16(0x4FF0U);
    cb_emit_be16(0x0800U);
    /* MOVE.L A7, 4(A5)    ; save initial stack */
    cb_emit_be16(0x2B4FU);
    cb_emit_be16(0x0004U);

    /* Mshrink(0, bp, D0) */
    cb_emit_be16(0x2F00U); /* MOVE.L D0, -(A7) */
    cb_emit_be16(0x2F08U); /* MOVE.L A0, -(A7) */
    cb_emit_be16(0x4267U); /* CLR.W -(A7) */
    cb_emit_be16(0x3F3CU); /* MOVE.W #$4A, -(A7) */
    cb_emit_be16(0x004AU);
    cb_emit_be16(0x4E41U); /* TRAP #1 */
    cb_emit_be16(0x4FEFU); /* LEA 12(A7), A7 */
    cb_emit_be16(0x000CU);

    /* JMP main (patched in atari_end) */
    atari_jmp_pc = cb_pc();
    cb_add_code_reloc32(atari_jmp_pc + 2, 0);
    cb_emit_be16(0x4EF9U);
    cb_emit_be32(0);
}

static void patch_tos_trap(size_t addr) {
    static const u16 code[] = {
        0x2F0AU,          /* MOVE.L A2, -(A7) */
        0x2F03U,          /* MOVE.L D3, -(A7) */
        0x206FU, 0x000CU, /* MOVEA.L 12(A7), A0 */
        0x2601U,          /* MOVE.L D1, D3 */
        0xD1C1U,          /* ADDA.L D1, A0 */
        0xE249U,          /* LSR.W #1, D1 */
        0x6002U,          /* BRA.S +2 (to DBRA) */
        0x3F20U,          /* MOVE.W -(A0), -(A7) */
        0x51C9U, 0xFFFCU, /* DBRA D1, -4 */
        0x0C40U, 0x0001U, /* CMPI.W #1, D0 */
        0x670AU,          /* BEQ.S +10 (TRAP #1) */
        0x0C40U, 0x000DU, /* CMPI.W #13, D0 */
        0x6708U,          /* BEQ.S +8 (TRAP #13) */
        0x4E4EU,          /* TRAP #14 */
        0x6006U,          /* BRA.S +6 (after traps) */
        0x4E41U,          /* TRAP #1 */
        0x6002U,          /* BRA.S +2 (after traps) */
        0x4E4DU,          /* TRAP #13 */
        0xDEC3U,          /* ADDA.W D3, A7 */
        0x261FU,          /* MOVE.L (A7)+, D3 */
        0x245FU,          /* MOVE.L (A7)+, A2 */
        0x4E75U           /* RTS */
    };
    size_t i;
    for (i = 0; i < sizeof(code) / sizeof(code[0]); i++)
        cb_patch_globally_be16(addr + i * 2, code[i]);
}

static void atari_end(int main_idx) {
    const FnSig *sig = ir4_fn_sig(main_idx);
    size_t entry_off = cb_pc();
    size_t jsr_off, text_size;
    size_t cur = 0;
    const CbReloc *r;

    if (sig->in_cnt != 0 || sig->out_cnt > 1) {
        fprintf(stderr, "--atari requires 'main' with 0 inputs and at most 1 output\n");
        exit(1);
    }

    cb_patch_globally_be32(atari_jmp_pc + 2, (u32)entry_off);

    {
        int idx = ir4_find_fn("__tos_get_a5");
        if (idx >= 0 && ir4_fn_addr(idx) > 0) {
            size_t addr = ir4_fn_addr(idx);
            cb_patch_globally_be32(addr, 0x204D4E75UL); /* MOVEA.L A5, A0; RTS */
        }
        idx = ir4_find_fn("__tos_trap");
        if (idx >= 0 && ir4_fn_addr(idx) > 0)
            patch_tos_trap(ir4_fn_addr(idx));
    }

    /* JSR main */
    jsr_off = cb_pc();
    cb_add_code_reloc32(jsr_off + 2, 0);
    cb_emit_be16(0x4EB9U);
    cb_emit_be32((u32)sig->addr);

    if (sig->out_cnt == 0)
        cb_emit_be16(0x7000U); /* MOVEQ #0, D0 */

    /* Pterm(D0) */
    cb_emit_be16(0x3F00U); /* MOVE.W D0, -(A7) */
    cb_emit_be16(0x3F3CU); /* MOVE.W #$4C, -(A7) */
    cb_emit_be16(0x004CU);
    cb_emit_be16(0x4E41U); /* TRAP #1 */

    cb_align(4, 0);
    (void)cb_alloc_data(0, 4);

    /* In GEMDOS, DATA immediately follows TEXT at offset text_size */
    text_size = cb_pc();
    while ((r = cb_next_reloc(CB_REL_CODE, &cur)) != NULL) {
        if (r->u.code.target_hunk == 1) {
            size_t off = cb_sec_pc(r->sec_id) + r->off;
            u8 buf[4];
            u32 v;
            cb_read_code(buf, off, 4);
            v = ((u32)buf[0] << 24) | ((u32)buf[1] << 16) | ((u32)buf[2] << 8) | (u32)buf[3];
            cb_patch_globally_be32(off, v + (u32)text_size);
        }
    }
    cb_patch_data_init_relocs_base(0, (u32)text_size);
}

static int cmp_u32(const void *a, const void *b) {
    u32 va = *(const u32 *)a;
    u32 vb = *(const u32 *)b;
    if (va < vb)
        return -1;
    return (va > vb) ? 1 : 0;
}

static int atari_write(FILE *fp, size_t base) {
    size_t text_bytes = cb_pc();
    size_t data_init_bytes = cb_init_data_size();
    size_t data_pad = (4 - (data_init_bytes & 3)) & 3;
    size_t data_bytes = data_init_bytes + data_pad;
    size_t total_data = (cb_data_size() + 3) & ~(size_t)3;
    size_t bss_bytes = (total_data > data_bytes) ? (total_data - data_bytes) : 0;
    size_t n_code = cb_reloc_count(CB_REL_CODE);
    size_t n_data = cb_data_init_reloc_count();
    size_t n_rel = n_code + n_data;
    u32 *rels = NULL;
    size_t idx = 0, cur = 0, i;
    const CbReloc *r;
    (void)base;

    /* 28-byte GEMDOS header */
    if (!write_be16(fp, GEMDOS_MAGIC) ||
        !write_be32(fp, (u32)text_bytes) ||
        !write_be32(fp, (u32)data_bytes) ||
        !write_be32(fp, (u32)bss_bytes) ||
        !write_be32(fp, 0) ||
        !write_be32(fp, 0) ||
        !write_be32(fp, 0) ||
        !write_be16(fp, 0))
        return 0;

    if (!cb_write_code(fp, text_bytes))
        return 0;

    if (data_init_bytes > 0 &&
        fwrite(cb_init_data(), 1, data_init_bytes, fp) != data_init_bytes)
        return 0;
    if (data_pad > 0) {
        u8 z[3] = {0, 0, 0};
        if (fwrite(z, 1, data_pad, fp) != data_pad)
            return 0;
    }

    if (n_rel == 0)
        return write_be32(fp, 0);

    rels = (u32 *)malloc(n_rel * sizeof(u32));
    if (!rels)
        return 0;
    while ((r = cb_next_reloc(CB_REL_CODE, &cur)) != NULL)
        rels[idx++] = (u32)(cb_sec_pc(r->sec_id) + r->off);
    for (i = 0; i < n_data; i++) {
        size_t po, tv;
        u8 ab;
        Bool ic;
        cb_get_data_init_reloc(i, &po, &tv, &ab, &ic);
        rels[idx++] = (u32)(text_bytes + po);
    }
    qsort(rels, idx, sizeof(u32), cmp_u32);

    if (!write_be32(fp, rels[0])) {
        free(rels);
        return 0;
    }
    for (i = 1; i < idx; i++) {
        u32 diff = rels[i] - rels[i - 1];
        while (diff > 254U) {
            u8 one = 1;
            if (fwrite(&one, 1, 1, fp) != 1) {
                free(rels);
                return 0;
            }
            diff -= 254U;
        }
        {
            u8 d = (u8)diff;
            if (fwrite(&d, 1, 1, fp) != 1) {
                free(rels);
                return 0;
            }
        }
    }
    free(rels);
    {
        u8 end = 0;
        return fwrite(&end, 1, 1, fp) == 1;
    }
}

const Platform plat_m68k_atari = {"--atari", &be_m68k, 0x0000, "atari", true,
                                  atari_begin, atari_end, atari_write, NULL, "tos"};
