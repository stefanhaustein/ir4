/* zxnext.c - Sinclair ZX Spectrum Next (.nex v1.2) 8 KB MMU-banked startup stub & writer */
#include "codebuf.h"
#include "frontend.h"
#include "backend/z80.h"

#define ZXNEXT_BASE      0x6000 /* Common Bank 0: Bank 5 hi (0x6000..0x7FFF) + Bank 2 (0x8000..0xBCFF) */
#define ZXNEXT_IM2_PAGE  0xBD   /* 0xBD00..0xBE00 vector table (all 0xBF -> JP at 0xBFBF) */
#define ZXNEXT_IM2_VEC   0xBFBF
#define ZXNEXT_STACK_TOP 0xBCFE /* below IM2 vector table */
#define ZXNEXT_FRAMES    0xBF04 /* 32-bit 50 Hz frame counter */
#define ZXNEXT_ISR_ADDR  0xBF08 /* 25-byte IM2 ISR */
#define ZXNEXT_WIN_BASE  0xC000 /* MMU6 8 KB code bank window (NEXTREG 0x56) */
#define ZXNEXT_WIN_SIZE  8192
#define ZXNEXT_MAX_BANKS 128

#define Z80_LD_C_A   0x4F
#define Z80_LD_MDE_A 0x12
#define Z80_INC_DE   0x13
#define Z80_DEC_BC   0x0B
#define Z80_CP_MHL   0xBE

static u16 zxn_jp_off = 0;
static u16 zxn_cur_bank_addr = 0;
static u16 zxn_ret_tmp_addr = 0;
static u16 zxn_target_tmp_addr = 0;
static u16 zxn_rsp_addr = 0;
static u16 zxn_rstack_addr = 0;
static u16 zxn_page_tbl_pc = 0;
static u16 zxn_page_tbl_addr = 0;
static u16 zxn_bank_call_addr = 0;
static u16 zxn_bss_sz_pc = 0;
static u16 zxn_bss_addr_pc = 0;
static u16 zxn_main_call_pc = 0;
static u16 zxn_main_bank_pc = 0;
static u16 zxn_after_main_jp_pc = 0;
static u16 zxn_park_addr = 0;
static u16 zxn_pop_park_addr = 0;

static void zxn_emit_ed(u8 op) {
    cb_emit8(0xED);
    cb_emit8(op);
}

static void zxnext_begin(size_t base) {
    static const u8 isr_code[25] = {
        0xF5,             /* PUSH AF */
        0xE5,             /* PUSH HL */
        0x2A, 0x04, 0xBF, /* LD HL, (0xBF04) */
        0x23,             /* INC HL */
        0x22, 0x04, 0xBF, /* LD (0xBF04), HL */
        0x7C,             /* LD A, H */
        0xB5,             /* OR L */
        0x20, 0x07,       /* JR NZ, +7 */
        0x2A, 0x06, 0xBF, /* LD HL, (0xBF06) */
        0x23,             /* INC HL */
        0x22, 0x06, 0xBF, /* LD (0xBF06), HL */
        0xE1,             /* POP HL */
        0xF1,             /* POP AF */
        0xFB,             /* EI */
        0xED, 0x4D        /* RETI */
    };
    size_t i;
    u16 zxn_ret_addr;
    u16 entry_addr;
    size_t isr_ref_off;
    u16 isr_src_addr;
    u16 p_jr_ret1, p_jr_ret2, p_skip_bss1, p_skip_bss2;
    (void)base;

    cb_set_bank_config(ZXNEXT_WIN_BASE, ZXNEXT_WIN_SIZE);

    /* LD SP, ZXNEXT_STACK_TOP */
    cb_emit8(0x31);
    cb_emit16(ZXNEXT_STACK_TOP);
    /* JP entry_addr (patched below) */
    zxn_jp_off = (u16)cb_pc() + 1;
    cb_emit8_16(Z80_JP, 0x0000);

    /* Resident bank-switch state in Bank 0 */
    zxn_cur_bank_addr = (u16)cb_cur_addr();
    cb_emit8(0);
    zxn_ret_tmp_addr = (u16)cb_cur_addr();
    cb_emit16(0);
    zxn_target_tmp_addr = (u16)cb_cur_addr();
    cb_emit16(0);
    zxn_rsp_addr = (u16)cb_cur_addr();
    cb_emit16(0);
    zxn_rstack_addr = (u16)cb_cur_addr();
    cb_patch_globally16((size_t)(zxn_rsp_addr - ZXNEXT_BASE), zxn_rstack_addr);
    for (i = 0; i < 64 * 3; i++) {
        cb_emit8(0);
    }

    zxn_page_tbl_pc = (u16)cb_pc();
    zxn_page_tbl_addr = (u16)cb_cur_addr();
    for (i = 0; i < ZXNEXT_MAX_BANKS; i++) {
        cb_emit8(0);
    }

    /* __zxn_bank_ret: restore caller bank if needed and jump to caller_ret_addr */
    zxn_ret_addr = (u16)cb_cur_addr();
    cb_emit8_16(Z80_LD_HL_MNN, zxn_rsp_addr);
    cb_emit8(Z80_DEC_HL);
    cb_emit8(Z80_LD_D_MHL);
    cb_emit8(Z80_DEC_HL);
    cb_emit8(Z80_LD_E_MHL);
    cb_emit8(Z80_DEC_HL);
    cb_emit8(Z80_LD_A_MHL);
    cb_emit8_16(Z80_LD_NN_HL, zxn_rsp_addr);
    zxn_emit_ed(0x53); /* LD (zxn_ret_tmp), DE */
    cb_emit16(zxn_ret_tmp_addr);
    cb_emit8_16(Z80_LD_NN_A, zxn_cur_bank_addr);
    cb_emit8(Z80_OR_A);
    cb_emit8(Z80_JR_Z);
    p_jr_ret1 = (u16)cb_pc();
    cb_emit8(0);
    cb_emit8(Z80_LD_L_A);
    cb_emit8_8(Z80_LD_H_N, 0);
    cb_emit8_16(Z80_LD_DE_NN, zxn_page_tbl_addr);
    cb_emit8(Z80_ADD_HL_DE);
    cb_emit8(Z80_LD_A_MHL);
    zxn_emit_ed(0x92); /* NEXTREG 0x56, A */
    cb_emit8(0x56);
    cb_patch_locally8(p_jr_ret1, (u8)(cb_pc() - (p_jr_ret1 + 1)));
    cb_emit8_16(Z80_LD_HL_MNN, zxn_ret_tmp_addr);
    cb_emit8(Z80_JP_HL);

    /* __zxn_bank_call: CALL __zxn_bank_call; .db target_bank; .dw target_addr */
    zxn_bank_call_addr = (u16)cb_cur_addr();
    cb_emit8(Z80_POP_HL);
    cb_emit8(Z80_LD_A_MHL);
    cb_emit8(Z80_INC_HL);
    cb_emit8(Z80_LD_E_MHL);
    cb_emit8(Z80_INC_HL);
    cb_emit8(Z80_LD_D_MHL);
    cb_emit8(Z80_INC_HL);
    zxn_emit_ed(0x53); /* LD (zxn_target_tmp), DE */
    cb_emit16(zxn_target_tmp_addr);
    zxn_emit_ed(0x5B); /* LD DE, (zxn_rsp) */
    cb_emit16(zxn_rsp_addr);
    cb_emit8(Z80_LD_C_A);
    cb_emit8_16(Z80_LD_A_MNN, zxn_cur_bank_addr);
    cb_emit8(Z80_LD_MDE_A);
    cb_emit8(Z80_INC_DE);
    cb_emit8(Z80_LD_A_L);
    cb_emit8(Z80_LD_MDE_A);
    cb_emit8(Z80_INC_DE);
    cb_emit8(Z80_LD_A_H);
    cb_emit8(Z80_LD_MDE_A);
    cb_emit8(Z80_INC_DE);
    zxn_emit_ed(0x53); /* LD (zxn_rsp), DE */
    cb_emit16(zxn_rsp_addr);
    cb_emit8(Z80_LD_A_C);
    cb_emit8_16(Z80_LD_HL_NN, zxn_cur_bank_addr);
    cb_emit8(Z80_CP_MHL);
    cb_emit8(Z80_JR_Z);
    p_jr_ret2 = (u16)cb_pc();
    cb_emit8(0);
    cb_emit8(Z80_LD_MHL_A);
    cb_emit8(Z80_LD_L_A);
    cb_emit8_8(Z80_LD_H_N, 0);
    cb_emit8_16(Z80_LD_DE_NN, zxn_page_tbl_addr);
    cb_emit8(Z80_ADD_HL_DE);
    cb_emit8(Z80_LD_A_MHL);
    zxn_emit_ed(0x92); /* NEXTREG 0x56, A */
    cb_emit8(0x56);
    cb_patch_locally8(p_jr_ret2, (u8)(cb_pc() - (p_jr_ret2 + 1)));
    cb_emit8_16(Z80_LD_HL_NN, zxn_ret_addr);
    cb_emit8(Z80_PUSH_HL);
    cb_emit8_16(Z80_LD_HL_MNN, zxn_target_tmp_addr);
    cb_emit8(Z80_JP_HL);

    /* Startup entry stub in Bank 0 */
    entry_addr = (u16)cb_cur_addr();
    cb_patch_globally16(zxn_jp_off, entry_addr);

    /* DI; NEXTREG 0x07, 3 (28 MHz) */
    cb_emit8(0xF3);
    zxn_emit_ed(0x91);
    cb_emit8(0x07);
    cb_emit8(0x03);
    /* Fill 0xBD00..0xBE00 (257 bytes) with 0xBF */
    cb_emit8(0x21);
    cb_emit16((u16)ZXNEXT_IM2_PAGE << 8);
    cb_emit8(0x11);
    cb_emit16((u16)((ZXNEXT_IM2_PAGE << 8) + 1));
    cb_emit8(0x01);
    cb_emit16(0x0100);
    cb_emit8(0x36);
    cb_emit8(0xBF);
    zxn_emit_ed(0xB0);
    /* Zero 32-bit frame counter at 0xBF04..0xBF07 */
    cb_emit8(0x21);
    cb_emit16(ZXNEXT_FRAMES);
    cb_emit8(0x11);
    cb_emit16(ZXNEXT_FRAMES + 1);
    cb_emit8(0x01);
    cb_emit16(3);
    cb_emit8(0x36);
    cb_emit8(0x00);
    zxn_emit_ed(0xB0);
    /* Write JP ZXNEXT_ISR_ADDR at 0xBFBF */
    cb_emit8(0x3E);
    cb_emit8(0xC3);
    cb_emit8(0x32);
    cb_emit16(ZXNEXT_IM2_VEC);
    cb_emit8(0x21);
    cb_emit16(ZXNEXT_ISR_ADDR);
    cb_emit8(0x22);
    cb_emit16(ZXNEXT_IM2_VEC + 1);
    /* Copy ISR to ZXNEXT_ISR_ADDR */
    cb_emit8(0x21);
    isr_ref_off = cb_pc();
    cb_emit16(0x0000);
    cb_emit8(0x11);
    cb_emit16(ZXNEXT_ISR_ADDR);
    cb_emit8(0x01);
    cb_emit16((u16)sizeof(isr_code));
    zxn_emit_ed(0xB0);
    /* LD A, ZXNEXT_IM2_PAGE; LD I, A; IM 2; EI */
    cb_emit8(0x3E);
    cb_emit8(ZXNEXT_IM2_PAGE);
    zxn_emit_ed(0x47);
    zxn_emit_ed(0x5E);
    cb_emit8(0xFB);

    /* Zero BSS (patched in zxnext_write) */
    cb_emit8(Z80_LD_BC_NN);
    zxn_bss_sz_pc = (u16)cb_pc();
    cb_emit16(0x0000);
    cb_emit8(Z80_LD_A_B);
    cb_emit8(Z80_OR_C);
    cb_emit8(Z80_JR_Z);
    p_skip_bss1 = (u16)cb_pc();
    cb_emit8(0);
    cb_emit8(Z80_LD_HL_NN);
    zxn_bss_addr_pc = (u16)cb_pc();
    cb_emit16(0x0000);
    cb_emit8_8(Z80_LD_MHL_N, 0x00);
    cb_emit8(Z80_DEC_BC);
    cb_emit8(Z80_LD_A_B);
    cb_emit8(Z80_OR_C);
    cb_emit8(Z80_JR_Z);
    p_skip_bss2 = (u16)cb_pc();
    cb_emit8(0);
    cb_emit8(Z80_LD_D_H);
    cb_emit8(Z80_LD_E_L);
    cb_emit8(Z80_INC_DE);
    zxn_emit_ed(0xB0);
    cb_patch_locally8(p_skip_bss1, (u8)(cb_pc() - (p_skip_bss1 + 1)));
    cb_patch_locally8(p_skip_bss2, (u8)(cb_pc() - (p_skip_bss2 + 1)));

    /* Call main via bank trampoline (bank 0 or banked) */
    cb_emit8_16(Z80_CALL, zxn_bank_call_addr);
    zxn_main_bank_pc = (u16)cb_pc();
    cb_emit8(0);
    zxn_main_call_pc = (u16)cb_pc();
    cb_emit16(0x0000);
    cb_emit8(Z80_JP);
    zxn_after_main_jp_pc = (u16)cb_pc();
    cb_emit16(0x0000);

    zxn_pop_park_addr = (u16)cb_cur_addr();
    cb_emit8(0xC1); /* POP BC (return value) */

    zxn_park_addr = (u16)cb_cur_addr();
    cb_emit8(0xFB); /* EI */
    cb_emit8(0x76); /* HALT */
    cb_emit8(0x18); /* JR -3 */
    cb_emit8(0xFD);

    isr_src_addr = (u16)cb_cur_addr();
    cb_patch_globally16(isr_ref_off, isr_src_addr);
    for (i = 0; i < sizeof(isr_code); i++) {
        cb_emit8(isr_code[i]);
    }

    be_z80_set_trampoline(zxn_bank_call_addr);
}

static void zxnext_end(int main_idx) {
    const FnSig *sig = ir4_fn_sig(main_idx);
    if (sig->in_cnt != 0 || sig->out_cnt > 1) {
        fprintf(stderr, "-t zxnext requires 'main' with 0 inputs and at most 1 output\n");
        exit(1);
    }
    cb_patch_globally8(zxn_main_bank_pc, (u8)sig->bank);
    cb_patch_globally16(zxn_main_call_pc, (u16)sig->addr);
    cb_patch_globally16(zxn_after_main_jp_pc,
                        (sig->out_cnt == 1) ? zxn_pop_park_addr : zxn_park_addr);
}

/* Canonical .nex bank emission order: 5, 2, 0, 1, 3, 4, 6..111 */
static u8 nex_bank_at_order(size_t idx) {
    if (idx == 0) return 5;
    if (idx == 1) return 2;
    if (idx == 2) return 0;
    if (idx == 3) return 1;
    if (idx == 4) return 3;
    if (idx == 5) return 4;
    return (u8)idx;
}

static int zxnext_write(FILE *fp, size_t base) {
    BankDesc b0 = cb_get_bank(0);
    size_t data_addr = b0.base + b0.len;
    size_t init_sz = cb_init_data_size();
    size_t bss_sz = cb_data_size() - init_sz;
    size_t bss_addr = data_addr + init_sz;
    size_t num_banks = cb_bank_count();
    const u8 *init_ptr = cb_init_data();
    u8 hdr[512];
    u8 bank_5[16384];
    u8 bank_2[16384];
    u8 code_banks_data[ZXNEXT_MAX_BANKS / 2][16384];
    u8 code_bank_used[112];
    u8 code_nex_id[ZXNEXT_MAX_BANKS];
    u8 nex_to_slot[112];
    size_t common_raw_len;
    size_t next_free_idx = 2; /* skip 5 (idx 0) and 2 (idx 1) */
    size_t total_nex_banks = 0;
    size_t b, idx;

    if (base != ZXNEXT_BASE) {
        ir4_die("zxnext requires base address 0x6000");
    }
    if (data_addr + cb_data_size() > (size_t)(ZXNEXT_IM2_PAGE << 8)) {
        char err[128];
        sprintf(err, "ZX Spectrum Next common code + data exceeds 0x%04X (at 0x%04lX)",
                (unsigned)(ZXNEXT_IM2_PAGE << 8), (unsigned long)(data_addr + cb_data_size()));
        ir4_die(err);
    }
    if (num_banks > ZXNEXT_MAX_BANKS) {
        ir4_die("ZX Spectrum Next banked code exceeds 128 x 8 KB banks");
    }

    cb_patch_globally16(zxn_bss_sz_pc, (u16)bss_sz);
    cb_patch_globally16(zxn_bss_addr_pc, (u16)bss_addr);

    memset(code_bank_used, 0, sizeof(code_bank_used));
    memset(nex_to_slot, 0xFF, sizeof(nex_to_slot));
    memset(code_banks_data, 0, sizeof(code_banks_data));
    memset(code_nex_id, 0, sizeof(code_nex_id));

    /* Assign virtual 8 KB code banks (1..num_banks-1) to pairs inside free 16 KB .nex banks
     * (skipping Bank 5, Bank 2, and Layer 2 Banks 9..11). */
    for (b = 1; b < num_banks; b++) {
        size_t pair_idx = (b - 1) / 2;
        size_t half = (b - 1) & 1;
        BankDesc bd = cb_get_bank((u16)b);
        u8 nex_b;
        u8 mmu_page;
        if (half == 0) {
            for (;;) {
                if (next_free_idx >= 112) {
                    ir4_die("ZX Spectrum Next .nex bank limit exceeded");
                }
                nex_b = nex_bank_at_order(next_free_idx++);
                if (nex_b >= 9 && nex_b <= 11) {
                    continue; /* reserved for Layer 2 (pages 18..23) */
                }
                break;
            }
            code_bank_used[nex_b] = 1;
            nex_to_slot[nex_b] = (u8)pair_idx;
            code_nex_id[b] = nex_b;
        } else {
            nex_b = code_nex_id[b - 1];
            code_nex_id[b] = nex_b;
        }
        mmu_page = (u8)(nex_b * 2 + half);
        cb_patch_globally8(zxn_page_tbl_pc + b, mmu_page);
        if (bd.len > 0) {
            cb_read_code(code_banks_data[pair_idx] + half * 8192, bd.start_pc, bd.len);
        }
    }

    /* Assemble Bank 5 (0x4000..0x7FFF) and Bank 2 (0x8000..0xBFFF) for common Bank 0 */
    memset(bank_5, 0, sizeof(bank_5));
    memset(bank_2, 0, sizeof(bank_2));
    common_raw_len = b0.len + init_sz;
    {
        size_t part5 = (b0.len > 8192) ? 8192 : b0.len;
        if (part5 > 0) {
            cb_read_code(bank_5 + 0x2000, b0.start_pc, part5);
        }
        if (b0.len > 8192) {
            cb_read_code(bank_2, b0.start_pc + 8192, b0.len - 8192);
        }
        if (init_sz > 0 && init_ptr) {
            if (b0.len >= 8192) {
                memcpy(bank_2 + (b0.len - 8192), init_ptr, init_sz);
            } else {
                size_t rem5 = 8192 - b0.len;
                size_t ip5 = (init_sz > rem5) ? rem5 : init_sz;
                memcpy(bank_5 + 0x2000 + b0.len, init_ptr, ip5);
                if (init_sz > ip5) {
                    memcpy(bank_2, init_ptr + ip5, init_sz - ip5);
                }
            }
        }
    }

    memset(hdr, 0, sizeof(hdr));
    memcpy(hdr, "NextV1.2", 8);
    hdr[8] = 0; /* 768K+ */
    hdr[10] = 0;
    hdr[11] = 0;
    cb_put_le16(&hdr[12], ZXNEXT_STACK_TOP);
    cb_put_le16(&hdr[14], (u16)base);
    hdr[18 + 5] = 1;
    total_nex_banks = 1;
    if (common_raw_len > 8192) {
        hdr[18 + 2] = 1;
        total_nex_banks++;
    }
    for (idx = 0; idx < 112; idx++) {
        if (code_bank_used[idx]) {
            hdr[18 + idx] = 1;
            total_nex_banks++;
        }
    }
    hdr[9] = (u8)total_nex_banks;
    hdr[139] = 0; /* entry bank = 0 (default 5,2,0 mapping) */

    if (fwrite(hdr, 1, sizeof(hdr), fp) != sizeof(hdr)) {
        return 0;
    }

    /* Write banks in canonical .nex order: 5, 2, 0, 1, 3, 4, 6..111 */
    if (fwrite(bank_5, 1, sizeof(bank_5), fp) != sizeof(bank_5)) {
        return 0;
    }
    if (common_raw_len > 8192 && fwrite(bank_2, 1, sizeof(bank_2), fp) != sizeof(bank_2)) {
        return 0;
    }
    for (idx = 2; idx < 112; idx++) {
        u8 nex_b = nex_bank_at_order(idx);
        if (code_bank_used[nex_b]) {
            u8 slot = nex_to_slot[nex_b];
            if (fwrite(code_banks_data[slot], 1, 16384, fp) != 16384) {
                return 0;
            }
        }
    }
    return 1;
}

const Platform plat_z80_zxnext = {"--zxnext",   &be_z80,    ZXNEXT_BASE,  "zxnext", 1,
                                  zxnext_begin, zxnext_end, zxnext_write, NULL,     "nex"};
