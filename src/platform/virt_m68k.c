/* virt_m68k.c - ELF32 ET_EXEC (-t virt-m68k) writer for QEMU m68k virt */
#include "codebuf.h"
#include "frontend.h"
#include "backend/m68k.h"

#define VIRT_M68K_BASE 0x00010000UL
#define VIRT_M68K_TTY  0xFF008000UL
#define VIRT_M68K_CTRL 0xFF009000UL

static void init_m68k_elf32_hdr(u8 *hdr, u16 e_type) {
    memset(hdr, 0, 52);
    hdr[0] = 0x7F;
    hdr[1] = 'E';
    hdr[2] = 'L';
    hdr[3] = 'F';
    hdr[4] = 1; /* ELFCLASS32 */
    hdr[5] = 2; /* ELFDATA2MSB */
    hdr[6] = 1; /* EV_CURRENT */
    cb_put_be16(hdr + 16, e_type);
    cb_put_be16(hdr + 18, 4); /* EM_68K */
    cb_put_be32(hdr + 20, 1); /* EV_CURRENT */
    cb_put_be16(hdr + 40, 52);
}

static void virt_m68k_begin(size_t base) {
    (void)base;
    be_m68k_set_load_base((u32)VIRT_M68K_BASE);
    /* Placeholder JMP abs32; patched by virt_m68k_end() */
    cb_emit_be16(0x4EF9U);
    cb_emit_be32(0);
}

static int virt_m68k_write(FILE *fp, size_t base) {
    u8 hdr[84];
    u32 filesz = (u32)cb_pc() + (u32)cb_init_data_size();
    u32 memsz = (u32)cb_pc() + (u32)cb_data_size();
    (void)base;

    init_m68k_elf32_hdr(hdr, 2); /* ET_EXEC */
    cb_put_be32(hdr + 24, VIRT_M68K_BASE);
    cb_put_be32(hdr + 28, 52);
    cb_put_be16(hdr + 42, 32);
    cb_put_be16(hdr + 44, 1);

    memset(hdr + 52, 0, 32);
    cb_put_be32(hdr + 52, 1); /* PT_LOAD */
    cb_put_be32(hdr + 56, 84);
    cb_put_be32(hdr + 60, VIRT_M68K_BASE);
    cb_put_be32(hdr + 64, VIRT_M68K_BASE);
    cb_put_be32(hdr + 68, filesz);
    cb_put_be32(hdr + 72, memsz);
    cb_put_be32(hdr + 76, 7); /* PF_R|PF_W|PF_X */
    cb_put_be32(hdr + 80, 4);

    if (fwrite(hdr, 1, sizeof(hdr), fp) != sizeof(hdr))
        return 0;
    return cb_write_raw(fp, 1);
}

static void virt_m68k_end(int main_idx) {
    const FnSig *sig = ir4_fn_sig(main_idx);
    size_t entry_off = cb_pc();
    size_t db_patch_off;
    u32 data_addr;

    if (sig->in_cnt != 0 || sig->out_cnt > 1) {
        fprintf(stderr, "-t virt-m68k requires 'main' with 0 inputs and at most 1 output\n");
        exit(1);
    }

    cb_patch_globally_be32(2, (u32)(VIRT_M68K_BASE + entry_off));

    /* MOVEA.L #0x00400000, A7 (SP) */
    cb_emit_be16(0x2E7CU);
    cb_emit_be32(0x00400000UL);

    /* MOVEA.L #data_base, A5 (patched after stub) */
    db_patch_off = cb_pc();
    cb_emit_be16(0x2A7CU);
    cb_emit_be32(0);

    /* JSR main */
    cb_emit_be16(0x4EB9U);
    cb_emit_be32((u32)(VIRT_M68K_BASE + sig->addr));

    if (sig->out_cnt == 1) {
        size_t pos_br, div_loop, print_loop;
        /* A0 = VIRT_M68K_TTY, A1 = digit stack base */
        cb_emit_be16(0x207CU); cb_emit_be32(VIRT_M68K_TTY);  /* MOVEA.L #TTY, A0 */
        cb_emit_be16(0x4A80U);                               /* TST.L D0 */
        pos_br = cb_pc();
        cb_emit_be16(0x6A00U); cb_emit_be16(0);              /* BPL.W pos */
        cb_emit_be16(0x722DU);                               /* MOVEQ #'-', D1 */
        cb_emit_be16(0x2081U);                               /* MOVE.L D1, (A0) */
        cb_emit_be16(0x4480U);                               /* NEG.L D0 */
        cb_patch_locally_be16(pos_br + 2, (u16)(i16)((i32)cb_pc() - (i32)(pos_br + 2)));

        cb_emit_be16(0x224FU);                               /* MOVEA.L A7, A1 */
        div_loop = cb_pc();
        /* 32-bit unsigned div by 10 using two DIVU.W #10:
         * D1 = D0 >> 16; DIVU #10, D1 -> q_hi in D1.W, rem_hi in D1[31:16]
         * D2 = D1.W (save q_hi); D1.W = D0.W; DIVU #10, D1 -> q_lo in D1.W, rem in D1[31:16] */
        cb_emit_be16(0x2200U);                               /* MOVE.L D0, D1 */
        cb_emit_be16(0x4241U);                               /* CLR.W D1 */
        cb_emit_be16(0x4841U);                               /* SWAP D1 (D1 = D0 >> 16) */
        cb_emit_be16(0x82FCU); cb_emit_be16(10);             /* DIVU.W #10, D1 */
        cb_emit_be16(0x3401U);                               /* MOVE.W D1, D2 (q_hi) */
        cb_emit_be16(0x3200U);                               /* MOVE.W D0, D1 */
        cb_emit_be16(0x82FCU); cb_emit_be16(10);             /* DIVU.W #10, D1 */
        cb_emit_be16(0x4842U);                               /* SWAP D2 */
        cb_emit_be16(0x3401U);                               /* MOVE.W D1, D2 */
        cb_emit_be16(0x2002U);                               /* MOVE.L D2, D0 (new quotient) */
        cb_emit_be16(0x4841U);                               /* SWAP D1 (D1.W = rem 0..9) */
        cb_emit_be16(0x0281U); cb_emit_be32(0x0000FFFFUL);   /* ANDI.L #$FFFF, D1 */
        cb_emit_be16(0x0641U); cb_emit_be16('0');            /* ADDI.W #'0', D1 */
        cb_emit_be16(0x1F01U);                               /* MOVE.B D1, -(A7) */
        cb_emit_be16(0x4A80U);                               /* TST.L D0 */
        cb_emit_be16(0x6600U);                               /* BNE.W div_loop */
        cb_emit_be16((u16)(i16)((i32)div_loop - (i32)cb_pc()));

        print_loop = cb_pc();
        cb_emit_be16(0x7200U);                               /* MOVEQ #0, D1 */
        cb_emit_be16(0x121FU);                               /* MOVE.B (A7)+, D1 */
        cb_emit_be16(0x2081U);                               /* MOVE.L D1, (A0) */
        cb_emit_be16(0xB3CFU);                               /* CMPA.L A7, A1 */
        cb_emit_be16(0x6600U);                               /* BNE.W print_loop */
        cb_emit_be16((u16)(i16)((i32)print_loop - (i32)cb_pc()));

        cb_emit_be16(0x720AU);                               /* MOVEQ #'\n', D1 */
        cb_emit_be16(0x2081U);                               /* MOVE.L D1, (A0) */
    }

    /* Halt QEMU virt via virt-ctrl (0xFF009000 + 4 = CMD_HALT=2) */
    cb_emit_be16(0x207CU); cb_emit_be32(VIRT_M68K_CTRL);     /* MOVEA.L #CTRL, A0 */
    cb_emit_be16(0x7002U);                                   /* MOVEQ #2, D0 */
    cb_emit_be16(0x2140U); cb_emit_be16(4);                  /* MOVE.L D0, 4(A0) */
    cb_emit_be16(0x4E72U); cb_emit_be16(0x2700U);            /* STOP #$2700 */
    cb_emit_be16(0x60FCU);                                   /* BRA.S -4 */

    cb_align(4, 0);
    (void)cb_alloc_data(0, 4);
    data_addr = (u32)(VIRT_M68K_BASE + cb_cur_addr());
    cb_patch_globally_be32(db_patch_off + 2, data_addr);
    cb_patch_data_relocs(data_addr);
    cb_patch_data_init_relocs_base(VIRT_M68K_BASE, data_addr);
}

const Platform plat_m68k_virt = {"--virt-m68k", &be_m68k, 0x0000, "virt-m68k", true,
                                 virt_m68k_begin, virt_m68k_end, virt_m68k_write, NULL, ".elf"};
