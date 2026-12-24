/* zxnext24.c - ZX Spectrum Next (.nex v1.2) 24-bit virtual data & 16 KB code-banked writer */
#include "codebuf.h"
#include "frontend.h"
#include "backend/z80_24.h"

/* Fixed pinned-RAM layout in MMU3 ($53 = $6000..$7FFF, Physical Page 11 = Bank 5 hi) */
#define ZXN24_BASE          0x6000U
#define ZXN24_RET_TMP       0x6006U /* u16: bank_ret scratch (shared with lib/zxnext24/rt.ir4) */
#define ZXN24_TARGET_TMP    0x6008U /* u16: far_enter scratch */
#define ZXN24_RSP           0x600AU /* u16: return-bank stack pointer */
#define ZXN24_RSTACK        0x600CU /* 96 * 3-byte return-bank stack ($600C..$612B) */
#define ZXN24_CODE_TBL      0x612CU /* 108-byte code bank -> physical page table ($612C..$6197) */
#define ZXN24_STACK_TOP     0x7AFEU /* Hardware SP grows downward from $7AFE */
#define ZXN24_ESX_BUF       0x7B00U /* 256-byte pinned ESXDOS bounce buffer ($7B00..$7BFF) */
#define ZXN24_VPAGE_PAGE    0x7CU   /* Page-aligned vpage_to_phys[256] ($7C00..$7CFF) */
#define ZXN24_VPAGE_TBL     0x7C00U
#define ZXN24_IM2_PAGE      0x7DU   /* 257-byte IM2 vector table ($7D00..$7E00, all 0x7F) */
#define ZXN24_CUR_VPAGE     0x7E02U /* u8: active vpage in MMU4..5 ($8000..$BFFF), 0xFF = none */
#define ZXN24_CUR_BANK      0x7E03U /* u8: active IR4 code bank in MMU6..7 ($C000..$FFFF) */
#define ZXN24_FRAMES        0x7E04U /* u32: 50 Hz monotonic frame counter */
#define ZXN24_HEAP_END      0x7E08U /* u32: 24-bit dynamic __heap_end */
#define ZXN24_CUR_P0        0x7E0CU /* u8: active physical 8 KB page in MMU6 ($56) */
#define ZXN24_CUR_P1        0x7E0DU /* u8: active physical 8 KB page in MMU7 ($57) */
#define ZXN24_CON_TX        0x7E0EU /* u8: shared ULA console cursor column across sysexec */
#define ZXN24_CON_TY        0x7E0FU /* u8: shared ULA console cursor row across sysexec */
#define ZXN24_RET_SCRATCH   0x7E10U /* 10-byte scratch for >8-byte multi-value fn returns */
#define ZXN24_ARG_MAILBOX   0x7E1AU /* 230-byte "IR4A" command-line argument mailbox */
#define ZXN24_EXEC_MAGIC    0x7F70U /* "NX" (0x4E, 0x58) when launched by sysexec */
#define ZXN24_EXEC_LIMIT    0x7F72U /* u8: child physical 8 KB page ceiling under sysexec */
#define ZXN24_EXIT_VEC      0x7F76U /* 8-byte exit vector (LD SP,$7AFE; JP park, or sysexec hook) */
#define ZXN24_IM2_VEC       0x7F7FU /* JP ZXN24_ISR_ADDR */
#define ZXN24_ISR_ADDR      0x7F84U /* 25-byte IM2 50 Hz ISR */

#define ZXN24_WIN_CODE      0xC000U /* MMU6..7 16 KB Code Window ($C000..$FFFF) */
#define ZXN24_WIN_SIZE      16384U
#define ZXN24_MAX_WIN_OFF   8188U
#define ZXN24_DATA_VBASE    0x008000UL /* Virtual 24-bit data/BSS/heap base (vpage 4+) */

#define ZXN24_MAX_CODE_BANKS 108
#define ZXN24_RSTACK_DEPTH   96

static u16 zxn_jp_off = 0;
static u16 zxn_code_tbl_pc = 0;
static u16 zxn_map_bank_call_pc = 0;

static u16 zxn_bss_vpage_pc = 0;
static u16 zxn_bss_off_pc = 0;
static u16 zxn_bss_len1_pc = 0;
static u16 zxn_bss_pages_pc = 0;
static u16 zxn_bss_len2_pc = 0;

static u16 zxn_main_bank_pc = 0;
static u16 zxn_main_call_pc = 0;
static u16 zxn_after_main_jp_pc = 0;
static u16 zxn_no_out_exit_addr = 0;
static u16 zxn_park_addr = 0;
static u16 zxn_pop_park_addr = 0;

static void zxn24_nextreg_imm(u8 reg, u8 val) {
    cb_emit8_8(Z80_PFX_ED, Z80_ED_NEXTREG_NN);
    cb_emit8_8(reg, val);
}

static void zxn24_nextreg_a(u8 reg) {
    cb_emit8_8_8(Z80_PFX_ED, Z80_ED_NEXTREG_A, reg);
}

static void zxnext24_begin(size_t base) {
    static const u8 isr_code[25] = {
        0xF5,             /* PUSH AF */
        0xE5,             /* PUSH HL */
        0x2A, 0x04, 0x7E, /* LD HL, (ZXN24_FRAMES) */
        0x23,             /* INC HL */
        0x22, 0x04, 0x7E, /* LD (ZXN24_FRAMES), HL */
        0x7C,             /* LD A, H */
        0xB5,             /* OR L */
        0x20, 0x07,       /* JR NZ, +7 */
        0x2A, 0x06, 0x7E, /* LD HL, (ZXN24_FRAMES + 2) */
        0x23,             /* INC HL */
        0x22, 0x06, 0x7E, /* LD (ZXN24_FRAMES + 2), HL */
        0xE1,             /* POP HL */
        0xF1,             /* POP AF */
        0xFB,             /* EI */
        0xED, 0x4D        /* RETI */
    };
    BeZ80_24Config cfg;
    size_t i, isr_ref_off;
    u16 zero_hl_bc_addr, entry_addr, isr_src_addr;
    size_t p_1m_a, p_1m_b, p_1m_c, p_1m_d, p_1m_e, p_1m_f, p_scan_loop, p_scan_done;
    size_t p_keep_frames, p_no_clamp, p_keep_exit;
    size_t p_no_full_pages, p_bss_page_loop, p_skip_main_bank, p_exit_park_pc;
    (void)base;

    cb_set_bank_config(ZXN24_WIN_CODE, ZXN24_WIN_SIZE);
    cb_set_data_base(ZXN24_DATA_VBASE);

    /* $6000: LD SP, ZXN24_STACK_TOP; JP entry_addr */
    cb_emit8_16(Z80_LD_SP_NN, ZXN24_STACK_TOP);
    zxn_jp_off = (u16)(cb_pc() + 1);
    cb_emit8_16(Z80_JP, 0x0000);

    /* Resident state in pinned $53 at fixed addresses $6006..$6197 (used by lib/zxnext24/rt.ir4) */
    cb_emit16(0);            /* $6006: ZXN24_RET_TMP */
    cb_emit16(0);            /* $6008: ZXN24_TARGET_TMP */
    cb_emit16(ZXN24_RSTACK); /* $600A: ZXN24_RSP */
    for (i = 0; i < (size_t)(ZXN24_RSTACK_DEPTH * 3); i++)
        cb_emit8(0);         /* $600C..$612B: ZXN24_RSTACK */

    zxn_code_tbl_pc = (u16)cb_pc();
    if (cb_cur_addr() != ZXN24_CODE_TBL)
        ir4_die("zxnext24 resident table layout mismatch");
    for (i = 0; i < ZXN24_MAX_CODE_BANKS; i++)
        cb_emit8(0);         /* $612C..$6197: ZXN24_CODE_TBL */

    /* Helper zero_hl_bc: zero BC bytes at HL (no-op if BC == 0) */
    zero_hl_bc_addr = (u16)cb_cur_addr();
    cb_emit8(Z80_LD_A_B);
    cb_emit8(Z80_OR_C);
    cb_emit8(Z80_RET_Z);
    cb_emit8_8(Z80_LD_MHL_N, 0x00);
    cb_emit8(Z80_DEC_BC);
    cb_emit8(Z80_LD_A_B);
    cb_emit8(Z80_OR_C);
    cb_emit8(Z80_RET_Z);
    cb_emit8(Z80_LD_D_H);
    cb_emit8(Z80_LD_E_L);
    cb_emit8(Z80_INC_DE);
    cb_emit8_8(Z80_PFX_ED, Z80_ED_LDIR);
    cb_emit8(Z80_RET);

    /* Boot entry stub */
    entry_addr = (u16)cb_cur_addr();
    cb_patch_globally16(zxn_jp_off, entry_addr);

    cb_emit8(Z80_DI);
    zxn24_nextreg_imm(0x07, 0x03); /* 28 MHz */
    zxn24_nextreg_imm(0x50, 0xFF);
    zxn24_nextreg_imm(0x51, 0xFF);
    zxn24_nextreg_imm(0x52, 10);
    zxn24_nextreg_imm(0x53, 11);

    cb_emit8_8(Z80_LD_A_N, 0xFF);
    cb_emit8_16(Z80_LD_NN_A, ZXN24_CUR_VPAGE);
    cb_emit8(Z80_XOR_A);
    cb_emit8_16(Z80_LD_NN_A, ZXN24_CUR_BANK);
    cb_emit8_16(Z80_LD_NN_A, ZXN24_CUR_P0);
    cb_emit8(Z80_INC_A);
    cb_emit8_16(Z80_LD_NN_A, ZXN24_CUR_P1);

    /* Preserve ZXN24_FRAMES & console cursor when launched via sysexec ("NX" at $7F70) */
    cb_emit8_16(Z80_LD_HL_MNN, ZXN24_EXEC_MAGIC);
    cb_emit8_16(Z80_LD_DE_NN, 0x584EU); /* "NX" */
    cb_emit8(Z80_OR_A);
    cb_emit8_8(Z80_PFX_ED, Z80_ED_SBC_HL_DE);
    cb_emit8(Z80_JR_Z);
    p_keep_frames = cb_pc();
    cb_emit8(0);
    cb_emit8_16(Z80_LD_HL_NN, 0x0000);
    cb_emit8_16(Z80_LD_NN_HL, ZXN24_FRAMES);
    cb_emit8_16(Z80_LD_NN_HL, ZXN24_FRAMES + 2);
    cb_emit8_16(Z80_LD_NN_HL, ZXN24_CON_TX);
    cb_patch_locally8(p_keep_frames, (u8)(cb_pc() - (p_keep_frames + 1)));

    /* Non-destructive 1 MB (96 pages) vs 2 MB (224 pages) physical RAM probe:
     * verify page 0xDF (223) is writable RAM and aliases neither 0xDE (clamp) nor 0x5F (wrap). */
    zxn24_nextreg_imm(0x54, 0x5F);
    cb_emit8_16(Z80_LD_A_MNN, 0x8000);
    cb_emit8(Z80_LD_B_A);
    zxn24_nextreg_imm(0x54, 0xDE);
    cb_emit8_16(Z80_LD_A_MNN, 0x8000);
    cb_emit8(Z80_LD_H_A);
    zxn24_nextreg_imm(0x54, 0xDF);
    cb_emit8_16(Z80_LD_A_MNN, 0x8000);
    cb_emit8(Z80_LD_C_A);

    cb_emit8_8(Z80_XOR_N, 0x55);
    cb_emit8(Z80_LD_D_A);
    cb_emit8_16(Z80_LD_NN_A, 0x8000);
    cb_emit8_16(Z80_LD_A_MNN, 0x8000);
    cb_emit8(Z80_CP_D);
    cb_emit8(Z80_JR_NZ);
    p_1m_a = cb_pc();
    cb_emit8(0);
    zxn24_nextreg_imm(0x54, 0xDE);
    cb_emit8_16(Z80_LD_A_MNN, 0x8000);
    cb_emit8(Z80_CP_H);
    cb_emit8(Z80_JR_NZ);
    p_1m_b = cb_pc();
    cb_emit8(0);
    zxn24_nextreg_imm(0x54, 0x5F);
    cb_emit8_16(Z80_LD_A_MNN, 0x8000);
    cb_emit8(Z80_CP_B);
    cb_emit8(Z80_JR_NZ);
    p_1m_c = cb_pc();
    cb_emit8(0);

    zxn24_nextreg_imm(0x54, 0xDF);
    cb_emit8(Z80_LD_A_C);
    cb_emit8_8(Z80_XOR_N, 0xAA);
    cb_emit8(Z80_LD_D_A);
    cb_emit8_16(Z80_LD_NN_A, 0x8000);
    cb_emit8_16(Z80_LD_A_MNN, 0x8000);
    cb_emit8(Z80_CP_D);
    cb_emit8(Z80_JR_NZ);
    p_1m_d = cb_pc();
    cb_emit8(0);
    zxn24_nextreg_imm(0x54, 0xDE);
    cb_emit8_16(Z80_LD_A_MNN, 0x8000);
    cb_emit8(Z80_CP_H);
    cb_emit8(Z80_JR_NZ);
    p_1m_e = cb_pc();
    cb_emit8(0);
    zxn24_nextreg_imm(0x54, 0x5F);
    cb_emit8_16(Z80_LD_A_MNN, 0x8000);
    cb_emit8(Z80_CP_B);
    cb_emit8(Z80_JR_NZ);
    p_1m_f = cb_pc();
    cb_emit8(0);

    cb_emit8_8(Z80_LD_E_N, 224);
    cb_emit8_8(Z80_JR, 2);
    cb_patch_locally8(p_1m_a, (u8)(cb_pc() - (p_1m_a + 1)));
    cb_patch_locally8(p_1m_b, (u8)(cb_pc() - (p_1m_b + 1)));
    cb_patch_locally8(p_1m_c, (u8)(cb_pc() - (p_1m_c + 1)));
    cb_patch_locally8(p_1m_d, (u8)(cb_pc() - (p_1m_d + 1)));
    cb_patch_locally8(p_1m_e, (u8)(cb_pc() - (p_1m_e + 1)));
    cb_patch_locally8(p_1m_f, (u8)(cb_pc() - (p_1m_f + 1)));
    cb_emit8_8(Z80_LD_E_N, 96);

    zxn24_nextreg_imm(0x54, 0xDF);
    cb_emit8(Z80_LD_A_C);
    cb_emit8_16(Z80_LD_NN_A, 0x8000);
    zxn24_nextreg_imm(0x54, 0xDE);
    cb_emit8(Z80_LD_A_H);
    cb_emit8_16(Z80_LD_NN_A, 0x8000);
    zxn24_nextreg_imm(0x54, 0x5F);
    cb_emit8(Z80_LD_A_B);
    cb_emit8_16(Z80_LD_NN_A, 0x8000);

    /* Clamp physical page ceiling E if launched by sysexec ("NX" at $7F70) */
    cb_emit8_16(Z80_LD_HL_MNN, ZXN24_EXEC_MAGIC);
    cb_emit8_16(Z80_LD_BC_NN, 0x584EU);
    cb_emit8(Z80_OR_A);
    cb_emit8_8(Z80_PFX_ED, Z80_ED_SBC_HL_BC);
    cb_emit8(Z80_JR_NZ);
    p_no_clamp = cb_pc();
    cb_emit8(0);
    cb_emit8_16(Z80_LD_A_MNN, ZXN24_EXEC_LIMIT);
    cb_emit8(Z80_CP_E);
    cb_emit8_8(Z80_JR_NC, 1);
    cb_emit8(Z80_LD_E_A);
    cb_patch_locally8(p_no_clamp, (u8)(cb_pc() - (p_no_clamp + 1)));

    cb_emit8_16(Z80_LD_HL_NN, ZXN24_VPAGE_TBL + 4);
    p_scan_loop = cb_pc();
    cb_emit8(Z80_LD_A_MHL);
    cb_emit8(Z80_CP_E);
    cb_emit8(Z80_JR_NC);
    p_scan_done = cb_pc();
    cb_emit8(0);
    cb_emit8(Z80_INC_L);
    cb_emit8_8(Z80_JR_NZ, (u8)(p_scan_loop - (cb_pc() + 2)));
    cb_patch_locally8(p_scan_done, (u8)(cb_pc() - (p_scan_done + 1)));

    cb_emit8(Z80_LD_A_L);
    cb_emit8(Z80_DEC_A);
    cb_emit8(Z80_RRCA);
    cb_emit8(Z80_RRCA);
    cb_emit8(Z80_RRCA);
    cb_emit8(Z80_LD_E_A);
    cb_emit8_8(Z80_AND_N, 0xE0);
    cb_emit8(Z80_LD_H_A);
    cb_emit8_8(Z80_LD_L_N, 0x00);
    cb_emit8_16(Z80_LD_NN_HL, ZXN24_HEAP_END);
    cb_emit8(Z80_LD_A_E);
    cb_emit8_8(Z80_AND_N, 0x1F);
    cb_emit8(Z80_LD_L_A);
    cb_emit8_8(Z80_LD_H_N, 0x00);
    cb_emit8_16(Z80_LD_NN_HL, ZXN24_HEAP_END + 2);

    /* Zero multi-page 24-bit BSS across vpage_to_phys[] via MMU4 ($8000..$9FFF) */
    cb_emit8(Z80_LD_L_N);
    zxn_bss_vpage_pc = (u16)cb_pc();
    cb_emit8(4);
    cb_emit8_8(Z80_LD_H_N, ZXN24_VPAGE_PAGE);
    cb_emit8(Z80_LD_A_MHL);
    zxn24_nextreg_a(0x54);
    cb_emit8(Z80_PUSH_HL);
    cb_emit8(Z80_LD_HL_NN);
    zxn_bss_off_pc = (u16)cb_pc();
    cb_emit16(0x8000);
    cb_emit8(Z80_LD_BC_NN);
    zxn_bss_len1_pc = (u16)cb_pc();
    cb_emit16(0x0000);
    cb_emit8_16(Z80_CALL, zero_hl_bc_addr);
    cb_emit8(Z80_POP_HL);
    cb_emit8(Z80_INC_L);

    cb_emit8(Z80_LD_A_N);
    zxn_bss_pages_pc = (u16)cb_pc();
    cb_emit8(0x00);
    cb_emit8(Z80_OR_A);
    cb_emit8(Z80_JR_Z);
    p_no_full_pages = cb_pc();
    cb_emit8(0);
    p_bss_page_loop = cb_pc();
    cb_emit8(Z80_PUSH_AF);
    cb_emit8(Z80_LD_A_MHL);
    zxn24_nextreg_a(0x54);
    cb_emit8(Z80_PUSH_HL);
    cb_emit8_16(Z80_LD_HL_NN, 0x8000);
    cb_emit8_16(Z80_LD_BC_NN, 0x2000);
    cb_emit8_16(Z80_CALL, zero_hl_bc_addr);
    cb_emit8(Z80_POP_HL);
    cb_emit8(Z80_INC_L);
    cb_emit8(Z80_POP_AF);
    cb_emit8(Z80_DEC_A);
    cb_emit8_8(Z80_JR_NZ, (u8)(p_bss_page_loop - (cb_pc() + 2)));
    cb_patch_locally8(p_no_full_pages, (u8)(cb_pc() - (p_no_full_pages + 1)));

    cb_emit8(Z80_LD_A_MHL);
    zxn24_nextreg_a(0x54);
    cb_emit8_16(Z80_LD_HL_NN, 0x8000);
    cb_emit8(Z80_LD_BC_NN);
    zxn_bss_len2_pc = (u16)cb_pc();
    cb_emit16(0x0000);
    cb_emit8_16(Z80_CALL, zero_hl_bc_addr);

    zxn24_nextreg_imm(0x54, 0x04);
    cb_emit8_8(Z80_LD_A_N, 0xFF);
    cb_emit8_16(Z80_LD_NN_A, ZXN24_CUR_VPAGE);

    /* Configure IM 2 in pinned $53 ($7D00..$7E00 -> $7F7F -> $7F84) */
    cb_emit8_16(Z80_LD_HL_NN, (u16)(ZXN24_IM2_PAGE << 8));
    cb_emit8_16(Z80_LD_DE_NN, (u16)((ZXN24_IM2_PAGE << 8) + 1));
    cb_emit8_16(Z80_LD_BC_NN, 0x0100);
    cb_emit8_8(Z80_LD_MHL_N, 0x7F);
    cb_emit8_8(Z80_PFX_ED, Z80_ED_LDIR);

    cb_emit8_8(Z80_LD_A_N, Z80_JP);
    cb_emit8_16(Z80_LD_NN_A, ZXN24_IM2_VEC);
    cb_emit8_16(Z80_LD_HL_NN, ZXN24_ISR_ADDR);
    cb_emit8_16(Z80_LD_NN_HL, ZXN24_IM2_VEC + 1);

    cb_emit8(Z80_LD_HL_NN);
    isr_ref_off = cb_pc();
    cb_emit16(0x0000);
    cb_emit8_16(Z80_LD_DE_NN, ZXN24_ISR_ADDR);
    cb_emit8_16(Z80_LD_BC_NN, (u16)sizeof(isr_code));
    cb_emit8_8(Z80_PFX_ED, Z80_ED_LDIR);

    cb_emit8_8(Z80_LD_A_N, ZXN24_IM2_PAGE);
    cb_emit8_8(Z80_PFX_ED, Z80_ED_LD_I_A);
    cb_emit8_8(Z80_PFX_ED, Z80_ED_IM2);
    cb_emit8(Z80_EI);

    /* Install default sysexit vector at $7F76 unless sysexec ("NX") hooked it */
    cb_emit8_16(Z80_LD_HL_MNN, ZXN24_EXEC_MAGIC);
    cb_emit8_16(Z80_LD_DE_NN, 0x584EU);
    cb_emit8(Z80_OR_A);
    cb_emit8_8(Z80_PFX_ED, Z80_ED_SBC_HL_DE);
    cb_emit8(Z80_JR_Z);
    p_keep_exit = cb_pc();
    cb_emit8(0);
    cb_emit8_8(Z80_LD_A_N, Z80_LD_SP_NN);
    cb_emit8_16(Z80_LD_NN_A, ZXN24_EXIT_VEC);
    cb_emit8_16(Z80_LD_HL_NN, ZXN24_STACK_TOP);
    cb_emit8_16(Z80_LD_NN_HL, ZXN24_EXIT_VEC + 1);
    cb_emit8_8(Z80_LD_A_N, Z80_JP);
    cb_emit8_16(Z80_LD_NN_A, ZXN24_EXIT_VEC + 3);
    cb_emit8(Z80_LD_HL_NN);
    p_exit_park_pc = cb_pc();
    cb_emit16(0x0000);
    cb_emit8_16(Z80_LD_NN_HL, ZXN24_EXIT_VEC + 4);
    cb_patch_locally8(p_keep_exit, (u8)(cb_pc() - (p_keep_exit + 1)));

    /* Map main's bank if banked, then CALL main */
    cb_emit8(Z80_LD_A_N);
    zxn_main_bank_pc = (u16)cb_pc();
    cb_emit8(0x00);
    cb_emit8(Z80_OR_A);
    cb_emit8(Z80_JR_Z);
    p_skip_main_bank = cb_pc();
    cb_emit8(0);
    cb_emit8(Z80_CALL);
    zxn_map_bank_call_pc = (u16)cb_pc();
    cb_emit16(0x0000);
    cb_patch_locally8(p_skip_main_bank, (u8)(cb_pc() - (p_skip_main_bank + 1)));

    cb_emit8(Z80_CALL);
    zxn_main_call_pc = (u16)cb_pc();
    cb_emit16(0x0000);
    cb_emit8(Z80_JP);
    zxn_after_main_jp_pc = (u16)cb_pc();
    cb_emit16(0x0000);

    zxn_no_out_exit_addr = (u16)cb_cur_addr();
    cb_emit8_16(Z80_LD_BC_NN, 0x0000);
    cb_emit8_16(Z80_JP, ZXN24_EXIT_VEC);

    zxn_pop_park_addr = (u16)cb_cur_addr();
    cb_emit8(Z80_POP_BC);
    cb_emit8_16(Z80_JP, ZXN24_EXIT_VEC);

    zxn_park_addr = (u16)cb_cur_addr();
    cb_patch_globally16(p_exit_park_pc, zxn_park_addr);
    cb_emit8(Z80_EI);
    cb_emit8(Z80_HALT);
    cb_emit8_8(Z80_JR, 0xFD); /* JR -3 */

    isr_src_addr = (u16)cb_cur_addr();
    cb_patch_globally16(isr_ref_off, isr_src_addr);
    for (i = 0; i < sizeof(isr_code); i++)
        cb_emit8(isr_code[i]);

    /* Runtime helpers (__rt_materialize, __rt_bcopy, __rt_bank_call, __rt_icall) live in
     * lib/zxnext24/rt.ir4 as pinned Bank 0 code and bind via be_z80_24 helper relocs. */
    cfg.bank_call_addr = 0;
    cfg.icall_addr = 0;
    cfg.materialize_addr = 0;
    cfg.bcopy_addr = 0;
    cfg.ret_scratch_addr = ZXN24_RET_SCRATCH;
    cfg.max_win_off = ZXN24_MAX_WIN_OFF;
    cfg.has_z80n_mul = 1;
    be_z80_24_configure(&cfg);
}

static void zxnext24_end(int main_idx) {
    const FnSig *sig = ir4_fn_sig(main_idx);
    int map_idx;
    if (sig->in_cnt != 0 || sig->out_cnt > 1 ||
        (sig->out_cnt == 1 && FN_OUT_TYPE(sig, 0) != TY_W)) {
        fprintf(stderr, "-t zxnext24 requires 'main' with 0 inputs and at most 1 ':i' output\n");
        exit(1);
    }
    map_idx = ir4_find_fn("__rt_map_code_bank");
    if (map_idx < 0 || ir4_fn_addr(map_idx) == 0)
        ir4_die("-t zxnext24 requires lib/zxnext24/rt.ir4 (__rt_map_code_bank)");
    cb_patch_globally16(zxn_map_bank_call_pc, (u16)ir4_fn_addr(map_idx));
    cb_patch_globally8(zxn_main_bank_pc, (u8)sig->bank);
    cb_patch_globally16(zxn_main_call_pc, (u16)sig->addr);
    cb_patch_globally16(zxn_after_main_jp_pc,
                        (sig->out_cnt == 1) ? zxn_pop_park_addr : zxn_no_out_exit_addr);
}

/* Canonical .nex bank emission order: 5, 2, 0, 1, 3, 4, 6..111 */
static u8 nex24_bank_at_order(size_t idx) {
    if (idx == 0) return 5;
    if (idx == 1) return 2;
    if (idx == 2) return 0;
    if (idx == 3) return 1;
    if (idx == 4) return 3;
    if (idx == 5) return 4;
    return (u8)idx;
}

static int nex24_is_reserved_bank(u8 nex_b) {
    return nex_b == 5 || nex_b == 7 || (nex_b >= 9 && nex_b <= 11);
}

static int zxnext24_write(FILE *fp, size_t base) {
    static u8 bank_buf[16384];
    BankDesc b0 = cb_get_bank(0);
    size_t init_sz = cb_init_data_size();
    size_t total_data_sz = cb_data_size();
    size_t bss_sz = (total_data_sz > init_sz) ? (total_data_sz - init_sz) : 0;
    size_t num_banks = cb_bank_count();
    const u8 *init_ptr = cb_init_data();
    static u8 hdr[512];
    static u8 vpage_tbl[256];
    static u8 nex_kind[112];
    static u16 nex_idx_map[112];
    size_t next_order_idx = 1;
    size_t v_cur = 4;
    size_t init_nex_banks = (init_sz + 16383U) / 16384U;
    size_t req_vpages = 4 + (total_data_sz + 8191U) / 8192U + 1;
    size_t total_nex_banks = 1;
    u8 max_req_phys = 11;
    size_t b, k, idx;

    if (base != ZXN24_BASE)
        ir4_die("zxnext24 requires base address 0x6000");
    if (ZXN24_BASE + b0.len + 512U > ZXN24_STACK_TOP) {
        char err[128];
        sprintf(err, "ZX Spectrum Next pinned Bank 0 code (%lu bytes) leaves < 512 bytes for SP",
                (unsigned long)b0.len);
        ir4_die(err);
    }
    if (num_banks > ZXN24_MAX_CODE_BANKS)
        ir4_die("ZX Spectrum Next banked code exceeds 16 KB code bank limit");

    memset(nex_kind, 0, sizeof(nex_kind));
    memset(nex_idx_map, 0, sizeof(nex_idx_map));
    memset(vpage_tbl, 0xFF, sizeof(vpage_tbl));
    vpage_tbl[2] = 10;
    vpage_tbl[3] = 11;

    for (b = 1; b < num_banks; b++) {
        u8 nex_b;
        for (;;) {
            if (next_order_idx >= 112)
                ir4_die("ZX Spectrum Next .nex bank limit exceeded by code");
            nex_b = nex24_bank_at_order(next_order_idx++);
            if (!nex24_is_reserved_bank(nex_b))
                break;
        }
        nex_kind[nex_b] = 1;
        nex_idx_map[nex_b] = (u16)b;
        total_nex_banks++;
        if ((u8)(nex_b * 2 + 1) > max_req_phys)
            max_req_phys = (u8)(nex_b * 2 + 1);
        cb_patch_globally8((size_t)(zxn_code_tbl_pc + b), (u8)(nex_b * 2));
    }

    for (k = 0; next_order_idx < 112 && v_cur + 1 < 255;) {
        u8 nex_b = nex24_bank_at_order(next_order_idx++);
        if (nex24_is_reserved_bank(nex_b))
            continue;
        vpage_tbl[v_cur++] = (u8)(nex_b * 2);
        vpage_tbl[v_cur++] = (u8)(nex_b * 2 + 1);
        if (k < init_nex_banks) {
            nex_kind[nex_b] = 2;
            nex_idx_map[nex_b] = (u16)k;
            total_nex_banks++;
        }
        k++;
    }

    if (req_vpages > v_cur)
        ir4_die("ZX Spectrum Next 24-bit code + data + BSS exceeds 1,792 KB RAM");
    for (k = 4; k < req_vpages; k++) {
        if (vpage_tbl[k] > max_req_phys)
            max_req_phys = vpage_tbl[k];
    }

    {
        u8 start_vp = (u8)(4U + (init_sz >> 13));
        size_t off_in_vp = init_sz & 0x1FFFU;
        size_t room_vp = 8192U - off_in_vp;
        size_t len1 = (bss_sz < room_vp) ? bss_sz : room_vp;
        size_t rem = bss_sz - len1;
        u8 full_pages = (u8)(rem >> 13);
        u16 len2 = (u16)(rem & 0x1FFFU);

        cb_patch_globally8(zxn_bss_vpage_pc, start_vp);
        cb_patch_globally16(zxn_bss_off_pc, (u16)(0x8000U + off_in_vp));
        cb_patch_globally16(zxn_bss_len1_pc, (u16)len1);
        cb_patch_globally8(zxn_bss_pages_pc, full_pages);
        cb_patch_globally16(zxn_bss_len2_pc, len2);
    }

    memset(hdr, 0, sizeof(hdr));
    memcpy(hdr, "NextV1.2", 8);
    hdr[8] = (max_req_phys >= 96) ? 1 : 0;
    hdr[9] = (u8)total_nex_banks;
    cb_put_le16(&hdr[12], ZXN24_STACK_TOP);
    cb_put_le16(&hdr[14], (u16)base);
    hdr[18 + 5] = 1;
    for (idx = 0; idx < 112; idx++) {
        if (nex_kind[idx] != 0)
            hdr[18 + idx] = 1;
    }
    hdr[139] = 0;

    if (fwrite(hdr, 1, sizeof(hdr), fp) != sizeof(hdr))
        return 0;

    memset(bank_buf, 0, sizeof(bank_buf));
    if (b0.len > 0)
        cb_read_code(bank_buf + 0x2000, b0.start_pc, b0.len);
    memcpy(bank_buf + 0x2000 + (ZXN24_VPAGE_TBL - ZXN24_BASE), vpage_tbl, sizeof(vpage_tbl));
    if (fwrite(bank_buf, 1, sizeof(bank_buf), fp) != sizeof(bank_buf))
        return 0;

    for (idx = 1; idx < 112; idx++) {
        u8 nex_b = nex24_bank_at_order(idx);
        if (nex_kind[nex_b] == 1) {
            BankDesc bd = cb_get_bank(nex_idx_map[nex_b]);
            memset(bank_buf, 0, sizeof(bank_buf));
            if (bd.len > 0)
                cb_read_code(bank_buf, bd.start_pc, bd.len);
            if (fwrite(bank_buf, 1, sizeof(bank_buf), fp) != sizeof(bank_buf))
                return 0;
        } else if (nex_kind[nex_b] == 2) {
            size_t chunk_off = (size_t)nex_idx_map[nex_b] * 16384U;
            size_t chunk_len = init_sz - chunk_off;
            if (chunk_len > 16384U)
                chunk_len = 16384U;
            memset(bank_buf, 0, sizeof(bank_buf));
            if (chunk_len > 0 && init_ptr)
                memcpy(bank_buf, init_ptr + chunk_off, chunk_len);
            if (fwrite(bank_buf, 1, sizeof(bank_buf), fp) != sizeof(bank_buf))
                return 0;
        }
    }
    return 1;
}

const Platform plat_z80_24_zxnext24 = {"--zxnext24",   &be_z80_24,   ZXN24_BASE,     "zxnext24", 1,
                                       zxnext24_begin, zxnext24_end, zxnext24_write, NULL,       "nex"};
