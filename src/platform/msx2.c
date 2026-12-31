/* msx2.c - MSX2 / MSX-DOS 2 (.com / .com+.bin) 16-bit banked & 24-bit virtual platform writers */
#include "codebuf.h"
#include "frontend.h"
#include "backend/z80.h"
#if IR4_TARGET_MSX2_24
#include "backend/z80_24.h"
#endif
#include <ctype.h>

#define MSX_BDOS          0x0005U
#define MSX_RDSLT         0x000CU
#define MSX_CALSLT        0x001CU
#define MSX_EXTBIO        0xFFCAU
#define MSX_EXPTBL        0xFCC1U
#define MSX_CHGCPU        0x0180U
#define MSX_GETCPU        0x0183U

#if IR4_TARGET_MSX2 || IR4_TARGET_MSX2_24
static const char *msx2_out_path = NULL;

void msx2_set_out_path(const char *path) { msx2_out_path = path; }

static void msx_ld_mnn_sp(u16 addr) {
    cb_emit8_8(Z80_PFX_ED, 0x73);
    cb_emit16(addr);
}

static void msx_ld_ix_nn(u16 val) {
    cb_emit8_8(0xDD, 0x21);
    cb_emit16(val);
}

static void msx_ld_iy_mnn(u16 addr) {
    cb_emit8_8(0xFD, 0x2A);
    cb_emit16(addr);
}

static void msx2_build_bin_paths(const char *com_path, char *full_buf, size_t full_cap,
                                 char *base_buf, size_t base_cap) {
    const char *slash = NULL;
    const char *stem;
    const char *dot = NULL;
    const char *p;
    size_t dir_len = 0;
    size_t stem_len;
    size_t i;

    if (!com_path || !*com_path) {
        strcpy(full_buf, "OUT.BIN");
        strcpy(base_buf, "OUT.BIN");
        return;
    }
    for (p = com_path; *p; p++) {
        if (*p == '/' || *p == '\\')
            slash = p;
    }
    stem = slash ? (slash + 1) : com_path;
    dir_len = (size_t)(stem - com_path);
    for (p = stem; *p; p++) {
        if (*p == '.')
            dot = p;
    }
    stem_len = dot ? (size_t)(dot - stem) : strlen(stem);
    if (stem_len == 0)
        stem_len = strlen(stem);
    if (stem_len > 8)
        stem_len = 8;
    if (stem_len + 5 > base_cap)
        stem_len = base_cap - 5;

    for (i = 0; i < stem_len; i++)
        base_buf[i] = (char)toupper((unsigned char)stem[i]);
    memcpy(base_buf + stem_len, ".BIN", 5);

    if (dir_len + strlen(base_buf) + 1 > full_cap)
        ir4_die("msx2 sidecar path too long");
    memcpy(full_buf, com_path, dir_len);
    strcpy(full_buf + dir_len, base_buf);
}
#endif

#if IR4_TARGET_MSX2_24

/* Pinned Bank 0 layout packed upward from $C000 in Page 3 (SP grows downward from ($0006)) */
#define MSX_BASE          0xC000U
#define MSX_RET_TMP       0xC003U /* u16: bank_ret return address scratch */
#define MSX_TARGET_TMP    0xC005U /* u16: far_enter target address scratch */
#define MSX_RSP           0xC007U /* u16: return-bank stack pointer */
#define MSX_CUR_VPAGE     0xC009U /* u8: active vpage in Pages 1+2 ($4000..$BFFF), 0xFF = none */
#define MSX_CUR_BANK      0xC00AU /* u8: active IR4 code bank in Page 0 ($0000..$3FFF), 0 = orig_p0 */
#define MSX_ORIG_P0       0xC00BU /* u8: MSX-DOS 2 original Page 0 segment */
#define MSX_ORIG_P1       0xC00CU /* u8: MSX-DOS 2 original Page 1 segment */
#define MSX_ORIG_P2       0xC00DU /* u8: MSX-DOS 2 original Page 2 segment */
#define MSX_MAP_SLOT      0xC00EU /* u8: primary mapper slot ID (from $FFCA B) */
#define MSX_NUM_CBANKS    0xC00FU /* u8: number of ALL_SEG-allocated code bank segments */
#define MSX_NUM_ALLOC_VP  0xC010U /* u8: number of ALL_SEG-allocated data segments */
#define MSX_HEAP_END      0xC011U /* u32: 24-bit dynamic __heap_end */
#define MSX_RET_SCRATCH   0xC015U /* 10B: scratch for >8-byte multi-value fn returns ($C015..$C01E) */
#define MSX_SAVED_SP      0xC01FU /* u16: MSX-DOS 2 entry SP */
#define MSX_EXIT_VEC      0xC021U /* 3B: JP msx_exit (used by sysexit) */
#define MSX_ISR_VEC       0xC024U /* 3B: IM 1 $0038 stub target (JP orig_0038 or fallback) */
#define MSX_PUT_P0        0xC027U /* 3B: JP PUT_P0 (mapper jump table +0x18) */
#define MSX_PUT_P1        0xC02AU /* 3B: JP PUT_P1 (mapper jump table +0x1E) */
#define MSX_PUT_P2        0xC02DU /* 3B: JP PUT_P2 (mapper jump table +0x24) */
#define MSX_ALL_SEG       0xC030U /* 3B: JP ALL_SEG (mapper jump table +0x00) */
#define MSX_FRE_SEG       0xC033U /* 3B: JP FRE_SEG (mapper jump table +0x03) */
#define MSX_OLD_CPU       0xC036U /* u8: saved turboR CPU mode (0xFF = unchanged / not turboR) */
#define MSX_VDP_IS_PAL    0xC037U /* u8: bit 7 of Main ROM $002B (0x80 = 50 Hz PAL, 0 = 60 Hz) */
#define MSX_MAIN_SP       0xC038U /* u16: ($0006) TPA top SP */
#define MSX_LOADER_MODE   0xC03AU /* u8: 0 = inline TPA, 1 = streaming .BIN handle */
#define MSX_LOADER_FH     0xC03BU /* u8: streaming .BIN MSX-DOS 2 file handle */
#define MSX_TPA_PTR       0xC03CU /* u16: current linear TPA read cursor (inline mode) */
#define MSX_TMP16         0xC03EU /* u16: loader/boot scratch */
#define MSX_OOM_STR       0xC040U /* "$"-terminated "Out of memory\r\n$" */
#define MSX_RERR_STR      0xC054U /* "$"-terminated "Read error\r\n$" */
#define MSX_CODE_TBL      0xC080U /* 128B: code bank (1..127) -> mapper segment ($C080..$C0FF) */
#define MSX_VPAGE_PAGE    0xC1U   /* Page-aligned vpage_to_seg[256] ($C100..$C1FF) */
#define MSX_VPAGE_TBL     0xC100U
#define MSX_RSTACK        0xC200U /* 96 * 3-byte return-bank stack ($C200..$C31F) */

#define MSX_WIN_CODE      0x0040U /* Page 0 16 KB code bank window ($0040..$3FFF) */
#define MSX_WIN_SIZE      0x3FC0U /* 16,320 bytes (reserving $0000..$003F for IM 1 $0038 stub) */
#define MSX_MAX_WIN_OFF   16380U  /* 32 KB Pages 1+2 sliding data window ($4000..$BFFF) */
#define MSX_DATA_VBASE    0x010000UL /* Virtual 24-bit data/BSS/heap base (vpage 4+) */

#define MSX_MAX_CODE_BANKS 128
#define MSX_RSTACK_DEPTH   96
#define MSX_INLINE_MAX     42000UL /* Max payload bytes embedded directly in .COM */

static u16 msx_jp_off = 0;
static u16 msx_map_bank_call_pc = 0;
static u16 msx_isr_map_call_pc = 0;

static u16 msx_num_cbanks_pc = 0;
static u16 msx_init_pages_pc = 0;
static u16 msx_req_vpages_pc = 0;

static u16 msx_bss_vpage_pc = 0;
static u16 msx_bss_off_pc = 0;
static u16 msx_bss_len1_pc = 0;
static u16 msx_bss_pages_pc = 0;
static u16 msx_bss_len2_pc = 0;

static u16 msx_main_bank_pc = 0;
static u16 msx_main_call_pc = 0;
static u16 msx_after_main_jp_pc = 0;
static u16 msx_no_out_exit_addr = 0;
static u16 msx_pop_exit_addr = 0;

static void msx2_begin(size_t base) {
    static const char oom_str[] = "Out of memory\r\n$";
    static const char rerr_str[] = "Read error\r\n$";
    BeZ80_24Config cfg;
    size_t i;
    u16 jp_hl_addr, zero_hl_bc_addr, read_stream_addr;
    u16 msx_exit_addr, msx_isr_fb_addr, boot_oom_addr, boot_rerr_addr, entry_addr;
    size_t p_rs_file, p_rs_use_bc, p_rs_do_copy, p_rs_tpa_loop;
    size_t p_cb_done, p_cb_loop, p_ip_done, p_ip_loop, p_no_close;
    size_t p_alloc_loop, p_alloc_done, p_skip_p1, p_skip_p2;
    size_t p_bss_skip1, p_bss_no_full, p_bss_page_loop, p_bss_skip2;
    size_t p_not_tr, p_skip_chgcpu;
    size_t p_skip_main_bank;
    size_t p_ex_cb_done, p_ex_cb_loop, p_ex_vp_done, p_ex_vp_loop;
    size_t p_ex_cpu1, p_ex_cpu2, p_ex_zero, p_ex_have_b, p_ex_term;
    size_t p_err_noclose, p_fb_done;
    (void)base;

    cb_set_bank_config(MSX_WIN_CODE, MSX_WIN_SIZE);
    cb_set_data_base(MSX_DATA_VBASE);

    /* $C000: JP boot_entry */
    msx_jp_off = (u16)(cb_pc() + 1);
    cb_emit8_16(Z80_JP, 0x0000);

    /* $C003..$C03F: Fixed pinned Bank 0 state shared with lib/msx2/rt.ir4 */
    cb_emit16(0);          /* $C003: MSX_RET_TMP */
    cb_emit16(0);          /* $C005: MSX_TARGET_TMP */
    cb_emit16(MSX_RSTACK); /* $C007: MSX_RSP */
    cb_emit8(0xFF);        /* $C009: MSX_CUR_VPAGE */
    cb_emit8(0x00);        /* $C00A: MSX_CUR_BANK */
    for (i = 0xC00BU; i < MSX_OOM_STR; i++)
        cb_emit8((i == MSX_OLD_CPU) ? 0xFF : 0x00);

    /* $C040..$C07F: Error strings + pad to $C080 */
    if (cb_cur_addr() != MSX_OOM_STR)
        ir4_die("msx2 resident layout mismatch (OOM)");
    for (i = 0; i < sizeof(oom_str) - 1; i++)
        cb_emit8((u8)oom_str[i]);
    while (cb_cur_addr() < MSX_RERR_STR)
        cb_emit8(0);
    for (i = 0; i < sizeof(rerr_str) - 1; i++)
        cb_emit8((u8)rerr_str[i]);
    while (cb_cur_addr() < MSX_CODE_TBL)
        cb_emit8(0);

    /* $C080..$C0FF: 128-byte code bank -> mapper segment table */
    if (cb_cur_addr() != MSX_CODE_TBL)
        ir4_die("msx2 resident layout mismatch (CODE_TBL)");
    for (i = 0; i < MSX_MAX_CODE_BANKS; i++)
        cb_emit8(0);

    /* $C100..$C1FF: 256-byte page-aligned vpage_to_seg table */
    if (cb_cur_addr() != MSX_VPAGE_TBL)
        ir4_die("msx2 resident layout mismatch (VPAGE_TBL)");
    for (i = 0; i < 256; i++)
        cb_emit8(0);

    /* $C200..$C31F: 96 x 3-byte return-bank stack */
    if (cb_cur_addr() != MSX_RSTACK)
        ir4_die("msx2 resident layout mismatch (RSTACK)");
    for (i = 0; i < (size_t)(MSX_RSTACK_DEPTH * 3); i++)
        cb_emit8(0);

    /* Helper jp_hl: JP (HL) */
    jp_hl_addr = (u16)cb_cur_addr();
    cb_emit8(Z80_JP_HL);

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

    /* Helper read_stream: read BC bytes to DE (from TPA cursor or .BIN handle).
     * Returns CF = 0 on success, CF = 1 on read error. Clobbers AF, BC, DE, HL. */
    read_stream_addr = (u16)cb_cur_addr();
    cb_emit8(Z80_LD_A_B);
    cb_emit8(Z80_OR_C);
    cb_emit8(Z80_RET_Z);
    cb_emit8_16(Z80_LD_A_MNN, MSX_LOADER_MODE);
    cb_emit8(Z80_OR_A);
    cb_emit8(Z80_JR_NZ);
    p_rs_file = cb_pc();
    cb_emit8(0);

    /* Inline TPA stream loop */
    p_rs_tpa_loop = cb_pc();
    cb_emit8_16(Z80_LD_HL_MNN, MSX_TPA_PTR);
    cb_emit8(Z80_LD_A_H);
    cb_emit8(Z80_RLCA);
    cb_emit8(Z80_RLCA);
    cb_emit8_8(Z80_AND_N, 0x03);
    cb_emit8_8(Z80_ADD_A_N, (u8)(MSX_ORIG_P0 & 0xFFU));
    cb_emit8(Z80_PUSH_HL);
    cb_emit8(Z80_LD_L_A);
    cb_emit8_8(Z80_LD_H_N, (u8)(MSX_ORIG_P0 >> 8));
    cb_emit8(Z80_LD_A_MHL);
    cb_emit8(Z80_POP_HL);
    cb_emit8_16(Z80_CALL, MSX_PUT_P1);
    cb_emit8(Z80_LD_A_H);
    cb_emit8_8(Z80_AND_N, 0x3F);
    cb_emit8_8(Z80_OR_N, 0x40);
    cb_emit8(Z80_LD_H_A);
    cb_emit8(Z80_PUSH_HL);
    cb_emit8(Z80_PUSH_DE);
    cb_emit8(Z80_EX_DE_HL);
    cb_emit8_16(Z80_LD_HL_NN, 0x8000);
    cb_emit8(Z80_OR_A);
    cb_emit8_8(Z80_PFX_ED, Z80_ED_SBC_HL_DE);
    cb_emit8(Z80_PUSH_HL);
    cb_emit8(Z80_OR_A);
    cb_emit8_8(Z80_PFX_ED, Z80_ED_SBC_HL_BC);
    cb_emit8(Z80_POP_HL);
    cb_emit8(Z80_JR_NC);
    p_rs_use_bc = cb_pc();
    cb_emit8(0);
    cb_emit8(Z80_PUSH_HL);
    cb_emit8(Z80_LD_H_B);
    cb_emit8(Z80_LD_L_C);
    cb_emit8(Z80_POP_BC);
    cb_emit8(Z80_OR_A);
    cb_emit8_8(Z80_PFX_ED, Z80_ED_SBC_HL_BC);
    cb_emit8(Z80_JR);
    p_rs_do_copy = cb_pc();
    cb_emit8(0);
    cb_patch_locally8(p_rs_use_bc, (u8)(cb_pc() - (p_rs_use_bc + 1)));
    cb_emit8_16(Z80_LD_HL_NN, 0x0000);
    cb_patch_locally8(p_rs_do_copy, (u8)(cb_pc() - (p_rs_do_copy + 1)));
    cb_emit8(Z80_POP_DE);
    cb_emit8(Z80_EX_SP_HL);
    cb_emit8(Z80_PUSH_BC);
    cb_emit8_8(Z80_PFX_ED, Z80_ED_LDIR);
    cb_emit8(Z80_POP_BC);
    cb_emit8_16(Z80_LD_HL_MNN, MSX_TPA_PTR);
    cb_emit8(Z80_ADD_HL_BC);
    cb_emit8_16(Z80_LD_NN_HL, MSX_TPA_PTR);
    cb_emit8(Z80_POP_BC);
    cb_emit8(Z80_LD_A_B);
    cb_emit8(Z80_OR_C);
    cb_emit8_8(Z80_JR_NZ, (u8)(p_rs_tpa_loop - (cb_pc() + 2)));
    cb_emit8(Z80_RET);

    /* Streaming .BIN BDOS _READ */
    cb_patch_locally8(p_rs_file, (u8)(cb_pc() - (p_rs_file + 1)));
    cb_emit8(Z80_LD_H_B);
    cb_emit8(Z80_LD_L_C);
    cb_emit8_16(Z80_LD_A_MNN, MSX_LOADER_FH);
    cb_emit8(Z80_LD_B_A);
    cb_emit8_8(Z80_LD_C_N, 0x48); /* _READ */
    cb_emit8_16(Z80_CALL, MSX_BDOS);
    cb_emit8(Z80_OR_A);
    cb_emit8(Z80_RET_Z);
    cb_emit8(0x37); /* SCF */
    cb_emit8(Z80_RET);

    /* IM 1 ISR: map orig_p0 into Page 0 so MSX-DOS 2 / BIOS stubs ($000C/$001C/$0030/$0038)
     * are always visible to the OS interrupt handler, then restore cur_bank on return. */
    msx_isr_fb_addr = (u16)cb_cur_addr();
    cb_patch_globally8(MSX_ISR_VEC - MSX_BASE, Z80_JP);
    cb_patch_globally16(MSX_ISR_VEC - MSX_BASE + 1, msx_isr_fb_addr);
    cb_emit8(Z80_PUSH_AF);
    cb_emit8_16(Z80_LD_A_MNN, MSX_ORIG_P0);
    cb_emit8_16(Z80_CALL, MSX_PUT_P0);
    cb_emit8(Z80_POP_AF);
    cb_emit8_16(Z80_CALL, 0x0038);
    cb_emit8(Z80_DI);
    cb_emit8(Z80_PUSH_AF);
    cb_emit8(Z80_PUSH_HL);
    cb_emit8_16(Z80_LD_A_MNN, MSX_CUR_BANK);
    cb_emit8(Z80_OR_A);
    cb_emit8(Z80_JR_Z);
    p_fb_done = cb_pc();
    cb_emit8(0);
    cb_emit8(Z80_CALL);
    msx_isr_map_call_pc = (u16)cb_pc();
    cb_emit16(0x0000);
    cb_patch_locally8(p_fb_done, (u8)(cb_pc() - (p_fb_done + 1)));
    cb_emit8(Z80_POP_HL);
    cb_emit8(Z80_POP_AF);
    cb_emit8(Z80_EI);
    cb_emit8(Z80_RET);

    /* Clean exit handler (BC = 16-bit exit status) */
    msx_exit_addr = (u16)cb_cur_addr();
    cb_patch_globally8(MSX_EXIT_VEC - MSX_BASE, Z80_JP);
    cb_patch_globally16(MSX_EXIT_VEC - MSX_BASE + 1, msx_exit_addr);
    cb_emit8_16(Z80_LD_HL_MNN, MSX_MAIN_SP);
    cb_emit8(Z80_LD_SP_HL);
    cb_emit8(Z80_PUSH_BC);
    cb_emit8_16(Z80_LD_A_MNN, MSX_ORIG_P0);
    cb_emit8_16(Z80_CALL, MSX_PUT_P0);
    cb_emit8_16(Z80_LD_A_MNN, MSX_ORIG_P1);
    cb_emit8_16(Z80_CALL, MSX_PUT_P1);
    cb_emit8_16(Z80_LD_A_MNN, MSX_ORIG_P2);
    cb_emit8_16(Z80_CALL, MSX_PUT_P2);
    cb_emit8(Z80_XOR_A);
    cb_emit8_16(Z80_LD_NN_A, MSX_CUR_BANK);
    cb_emit8(Z80_DEC_A);
    cb_emit8_16(Z80_LD_NN_A, MSX_CUR_VPAGE);

    /* Free allocated code bank segments */
    cb_emit8_16(Z80_LD_A_MNN, MSX_NUM_CBANKS);
    cb_emit8(Z80_OR_A);
    cb_emit8(Z80_JR_Z);
    p_ex_cb_done = cb_pc();
    cb_emit8(0);
    cb_emit8(Z80_LD_C_A);
    cb_emit8_16(Z80_LD_HL_NN, MSX_CODE_TBL + 1);
    p_ex_cb_loop = cb_pc();
    cb_emit8_16(Z80_LD_A_MNN, MSX_MAP_SLOT);
    cb_emit8(Z80_LD_B_A);
    cb_emit8(Z80_LD_A_MHL);
    cb_emit8(Z80_INC_HL);
    cb_emit8(Z80_PUSH_HL);
    cb_emit8(Z80_PUSH_BC);
    cb_emit8_16(Z80_CALL, MSX_FRE_SEG);
    cb_emit8(Z80_POP_BC);
    cb_emit8(Z80_POP_HL);
    cb_emit8(Z80_DEC_C);
    cb_emit8_8(Z80_JR_NZ, (u8)(p_ex_cb_loop - (cb_pc() + 2)));
    cb_patch_locally8(p_ex_cb_done, (u8)(cb_pc() - (p_ex_cb_done + 1)));

    /* Free allocated data segments */
    cb_emit8_16(Z80_LD_A_MNN, MSX_NUM_ALLOC_VP);
    cb_emit8(Z80_OR_A);
    cb_emit8(Z80_JR_Z);
    p_ex_vp_done = cb_pc();
    cb_emit8(0);
    cb_emit8(Z80_LD_C_A);
    cb_emit8_16(Z80_LD_HL_NN, MSX_VPAGE_TBL + 4);
    p_ex_vp_loop = cb_pc();
    cb_emit8_16(Z80_LD_A_MNN, MSX_MAP_SLOT);
    cb_emit8(Z80_LD_B_A);
    cb_emit8(Z80_LD_A_MHL);
    cb_emit8(Z80_INC_HL);
    cb_emit8(Z80_PUSH_HL);
    cb_emit8(Z80_PUSH_BC);
    cb_emit8_16(Z80_CALL, MSX_FRE_SEG);
    cb_emit8(Z80_POP_BC);
    cb_emit8(Z80_POP_HL);
    cb_emit8(Z80_DEC_C);
    cb_emit8_8(Z80_JR_NZ, (u8)(p_ex_vp_loop - (cb_pc() + 2)));
    cb_patch_locally8(p_ex_vp_done, (u8)(cb_pc() - (p_ex_vp_done + 1)));

    /* Restore turboR CPU mode if we switched it */
    cb_emit8_16(Z80_LD_A_MNN, MSX_OLD_CPU);
    cb_emit8_8(Z80_CP_N, 0xFF);
    cb_emit8(Z80_JR_Z);
    p_ex_cpu1 = cb_pc();
    cb_emit8(0);
    cb_emit8_8(Z80_CP_N, 0x02);
    cb_emit8(Z80_JR_Z);
    p_ex_cpu2 = cb_pc();
    cb_emit8(0);
    cb_emit8_8(Z80_OR_N, 0x80);
    msx_ld_iy_mnn(MSX_EXPTBL - 1);
    msx_ld_ix_nn(MSX_CHGCPU);
    cb_emit8_16(Z80_CALL, MSX_CALSLT);
    cb_emit8(Z80_EI);
    cb_patch_locally8(p_ex_cpu1, (u8)(cb_pc() - (p_ex_cpu1 + 1)));
    cb_patch_locally8(p_ex_cpu2, (u8)(cb_pc() - (p_ex_cpu2 + 1)));

    /* Terminate to MSX-DOS 2 via _TERM ($62) with B = 8-bit exit status */
    cb_emit8(Z80_POP_BC);
    cb_emit8(Z80_LD_A_B);
    cb_emit8(Z80_OR_C);
    cb_emit8(Z80_JR_Z);
    p_ex_zero = cb_pc();
    cb_emit8(0);
    cb_emit8(Z80_LD_A_C);
    cb_emit8(Z80_OR_A);
    cb_emit8(Z80_JR_NZ);
    p_ex_have_b = cb_pc();
    cb_emit8(0);
    cb_emit8_8(Z80_LD_A_N, 1);
    cb_patch_locally8(p_ex_have_b, (u8)(cb_pc() - (p_ex_have_b + 1)));
    cb_emit8(Z80_LD_B_A);
    cb_emit8(Z80_JR);
    p_ex_term = cb_pc();
    cb_emit8(0);
    cb_patch_locally8(p_ex_zero, (u8)(cb_pc() - (p_ex_zero + 1)));
    cb_emit8_8(Z80_LD_B_N, 0);
    cb_patch_locally8(p_ex_term, (u8)(cb_pc() - (p_ex_term + 1)));
    cb_emit8_8(Z80_LD_C_N, 0x62); /* _TERM */
    cb_emit8_16(Z80_JP, MSX_BDOS);

    /* Boot error paths */
    boot_oom_addr = (u16)cb_cur_addr();
    cb_emit8_16(Z80_LD_DE_NN, MSX_OOM_STR);
    cb_emit8_8(Z80_JR, 3);
    boot_rerr_addr = (u16)cb_cur_addr();
    cb_emit8_16(Z80_LD_DE_NN, MSX_RERR_STR);
    cb_emit8(Z80_PUSH_DE);
    cb_emit8_16(Z80_LD_A_MNN, MSX_LOADER_MODE);
    cb_emit8(Z80_OR_A);
    cb_emit8(Z80_JR_Z);
    p_err_noclose = cb_pc();
    cb_emit8(0);
    cb_emit8_16(Z80_LD_A_MNN, MSX_LOADER_FH);
    cb_emit8(Z80_LD_B_A);
    cb_emit8_8(Z80_LD_C_N, 0x45); /* _CLOSE */
    cb_emit8_16(Z80_CALL, MSX_BDOS);
    cb_patch_locally8(p_err_noclose, (u8)(cb_pc() - (p_err_noclose + 1)));
    cb_emit8(Z80_POP_DE);
    cb_emit8_8(Z80_LD_C_N, 9);
    cb_emit8_16(Z80_CALL, MSX_BDOS);
    cb_emit8_16(Z80_LD_BC_NN, 1);
    cb_emit8_16(Z80_JP, msx_exit_addr);

    /* Boot entry: entered from Stage-1 with HL=mapper_tbl, B=slot, A=mode, C=fh, DE=tpa_ptr */
    entry_addr = (u16)cb_cur_addr();
    cb_patch_globally16(msx_jp_off, entry_addr);

    cb_emit8_16(Z80_LD_NN_A, MSX_LOADER_MODE);
    cb_emit8(Z80_LD_A_C);
    cb_emit8_16(Z80_LD_NN_A, MSX_LOADER_FH);
    cb_emit8(Z80_LD_A_B);
    cb_emit8_16(Z80_LD_NN_A, MSX_MAP_SLOT);
    cb_emit8(Z80_EX_DE_HL);
    cb_emit8_16(Z80_LD_NN_HL, MSX_TPA_PTR);
    cb_emit8(Z80_EX_DE_HL); /* HL = mapper_tbl */

    /* Save MSX-DOS 2 entry SP and switch hardware SP to (($0006) & $FF00),
     * staying strictly below the 6-byte BDOS header at xx00..xx05. */
    msx_ld_mnn_sp(MSX_SAVED_SP);
    cb_emit8(Z80_EX_DE_HL); /* DE = mapper_tbl */
    cb_emit8_16(Z80_LD_HL_MNN, 0x0006);
    cb_emit8_8(Z80_LD_L_N, 0x00);
    cb_emit8_16(Z80_LD_NN_HL, MSX_MAIN_SP);
    cb_emit8(Z80_LD_SP_HL);
    cb_emit8(Z80_EX_DE_HL); /* HL = mapper_tbl */

    /* Copy mapper jump table entries into Bank 0 */
    cb_emit8(Z80_PUSH_HL);
    cb_emit8_16(Z80_LD_DE_NN, MSX_ALL_SEG);
    cb_emit8_16(Z80_LD_BC_NN, 6); /* ALL_SEG + FRE_SEG */
    cb_emit8_8(Z80_PFX_ED, Z80_ED_LDIR);
    cb_emit8(Z80_POP_HL);

    cb_emit8(Z80_PUSH_HL);
    cb_emit8_16(Z80_LD_DE_NN, 0x0018);
    cb_emit8(Z80_ADD_HL_DE); /* HL = PUT_P0 */
    cb_emit8_16(Z80_LD_DE_NN, MSX_PUT_P0);
    cb_emit8_16(Z80_LD_BC_NN, 3);
    cb_emit8_8(Z80_PFX_ED, Z80_ED_LDIR); /* HL now at GET_P0 (+0x1B) */
    cb_emit8_16(Z80_CALL, jp_hl_addr);
    cb_emit8_16(Z80_LD_NN_A, MSX_ORIG_P0);
    cb_emit8_16(Z80_LD_NN_A, MSX_VPAGE_TBL + 0);

    cb_emit8_16(Z80_LD_DE_NN, 3);
    cb_emit8(Z80_ADD_HL_DE); /* HL = PUT_P1 (+0x1E) */
    cb_emit8_16(Z80_LD_DE_NN, MSX_PUT_P1);
    cb_emit8_16(Z80_LD_BC_NN, 3);
    cb_emit8_8(Z80_PFX_ED, Z80_ED_LDIR); /* HL now at GET_P1 (+0x21) */
    cb_emit8_16(Z80_CALL, jp_hl_addr);
    cb_emit8_16(Z80_LD_NN_A, MSX_ORIG_P1);

    cb_emit8_16(Z80_LD_DE_NN, 3);
    cb_emit8(Z80_ADD_HL_DE); /* HL = PUT_P2 (+0x24) */
    cb_emit8_16(Z80_LD_DE_NN, MSX_PUT_P2);
    cb_emit8_16(Z80_LD_BC_NN, 3);
    cb_emit8_8(Z80_PFX_ED, Z80_ED_LDIR); /* HL now at GET_P2 (+0x27) */
    cb_emit8_16(Z80_CALL, jp_hl_addr);
    cb_emit8_16(Z80_LD_NN_A, MSX_ORIG_P2);

    cb_emit8_16(Z80_LD_DE_NN, 6);
    cb_emit8(Z80_ADD_HL_DE); /* HL = GET_P3 (+0x2D) */
    cb_emit8_16(Z80_CALL, jp_hl_addr);
    cb_emit8_16(Z80_LD_NN_A, MSX_VPAGE_TBL + 3);
    cb_emit8(Z80_POP_HL);

    /* Allocate and load 16 KB code banks 1..num_cbanks (with IM 1 $0038 stub) */
    cb_emit8(Z80_LD_A_N);
    msx_num_cbanks_pc = (u16)cb_pc();
    cb_emit8(0);
    cb_emit8(Z80_OR_A);
    cb_emit8(Z80_JR_Z);
    p_cb_done = cb_pc();
    cb_emit8(0);
    cb_emit8_16(Z80_LD_HL_NN, MSX_CODE_TBL + 1);
    p_cb_loop = cb_pc();
    cb_emit8(Z80_PUSH_AF);
    cb_emit8(Z80_PUSH_HL);
    cb_emit8(Z80_XOR_A);
    cb_emit8(Z80_LD_B_A);
    cb_emit8_16(Z80_CALL, MSX_ALL_SEG);
    cb_emit8_16(Z80_JP_C, boot_oom_addr);
    cb_emit8(Z80_POP_HL);
    cb_emit8(Z80_LD_MHL_A);
    cb_emit8(Z80_INC_HL);
    cb_emit8(Z80_PUSH_HL);
    cb_emit8_16(Z80_LD_HL_NN, MSX_NUM_CBANKS);
    cb_emit8(Z80_INC_MHL);
    cb_emit8_16(Z80_CALL, MSX_PUT_P2);
    /* Write IM 1 stub at $0038 (in Page 2 at $8038): JP MSX_ISR_VEC */
    cb_emit8_8(Z80_LD_A_N, Z80_JP);
    cb_emit8_16(Z80_LD_NN_A, 0x8038);
    cb_emit8_16(Z80_LD_HL_NN, MSX_ISR_VEC);
    cb_emit8_16(Z80_LD_NN_HL, 0x8039);
    /* Read 2-byte bank_len, then bank_len bytes into $8040 */
    cb_emit8_16(Z80_LD_DE_NN, MSX_TMP16);
    cb_emit8_16(Z80_LD_BC_NN, 2);
    cb_emit8_16(Z80_CALL, read_stream_addr);
    cb_emit8_16(Z80_JP_C, boot_rerr_addr);
    cb_emit8_16(Z80_LD_HL_MNN, MSX_TMP16);
    cb_emit8(Z80_LD_B_H);
    cb_emit8(Z80_LD_C_L);
    cb_emit8_16(Z80_LD_DE_NN, 0x8040);
    cb_emit8_16(Z80_CALL, read_stream_addr);
    cb_emit8_16(Z80_JP_C, boot_rerr_addr);
    cb_emit8(Z80_POP_HL);
    cb_emit8(Z80_POP_AF);
    cb_emit8(Z80_DEC_A);
    cb_emit8_8(Z80_JR_NZ, (u8)(p_cb_loop - (cb_pc() + 2)));
    cb_patch_locally8(p_cb_done, (u8)(cb_pc() - (p_cb_done + 1)));

    /* Allocate and load initialized data pages into vpage 4+ */
    cb_emit8_16(Z80_LD_HL_NN, MSX_VPAGE_TBL + 4);
    cb_emit8(Z80_LD_A_N);
    msx_init_pages_pc = (u16)cb_pc();
    cb_emit8(0);
    cb_emit8(Z80_OR_A);
    cb_emit8(Z80_JR_Z);
    p_ip_done = cb_pc();
    cb_emit8(0);
    p_ip_loop = cb_pc();
    cb_emit8(Z80_PUSH_AF);
    cb_emit8(Z80_PUSH_HL);
    cb_emit8(Z80_XOR_A);
    cb_emit8(Z80_LD_B_A);
    cb_emit8_16(Z80_CALL, MSX_ALL_SEG);
    cb_emit8_16(Z80_JP_C, boot_oom_addr);
    cb_emit8(Z80_POP_HL);
    cb_emit8(Z80_LD_MHL_A);
    cb_emit8(Z80_INC_L);
    cb_emit8(Z80_PUSH_HL);
    cb_emit8_16(Z80_LD_HL_NN, MSX_NUM_ALLOC_VP);
    cb_emit8(Z80_INC_MHL);
    cb_emit8_16(Z80_CALL, MSX_PUT_P2);
    cb_emit8_16(Z80_LD_DE_NN, MSX_TMP16);
    cb_emit8_16(Z80_LD_BC_NN, 2);
    cb_emit8_16(Z80_CALL, read_stream_addr);
    cb_emit8_16(Z80_JP_C, boot_rerr_addr);
    cb_emit8_16(Z80_LD_HL_MNN, MSX_TMP16);
    cb_emit8(Z80_LD_B_H);
    cb_emit8(Z80_LD_C_L);
    cb_emit8_16(Z80_LD_DE_NN, 0x8000);
    cb_emit8_16(Z80_CALL, read_stream_addr);
    cb_emit8_16(Z80_JP_C, boot_rerr_addr);
    cb_emit8(Z80_POP_HL);
    cb_emit8(Z80_POP_AF);
    cb_emit8(Z80_DEC_A);
    cb_emit8_8(Z80_JR_NZ, (u8)(p_ip_loop - (cb_pc() + 2)));
    cb_patch_locally8(p_ip_done, (u8)(cb_pc() - (p_ip_done + 1)));

    /* Close .BIN file handle if in streaming mode */
    cb_emit8(Z80_PUSH_HL);
    cb_emit8_16(Z80_LD_A_MNN, MSX_LOADER_MODE);
    cb_emit8(Z80_OR_A);
    cb_emit8(Z80_JR_Z);
    p_no_close = cb_pc();
    cb_emit8(0);
    cb_emit8_16(Z80_LD_A_MNN, MSX_LOADER_FH);
    cb_emit8(Z80_LD_B_A);
    cb_emit8_8(Z80_LD_C_N, 0x45); /* _CLOSE */
    cb_emit8_16(Z80_CALL, MSX_BDOS);
    cb_emit8(Z80_XOR_A);
    cb_emit8_16(Z80_LD_NN_A, MSX_LOADER_MODE);
    cb_patch_locally8(p_no_close, (u8)(cb_pc() - (p_no_close + 1)));
    cb_emit8(Z80_POP_HL);

    /* Allocate all remaining free primary mapper segments for BSS + heap (up to vpage 252) */
    p_alloc_loop = cb_pc();
    cb_emit8(Z80_LD_A_L);
    cb_emit8_8(Z80_CP_N, 252);
    cb_emit8(Z80_JR_NC);
    p_alloc_done = cb_pc();
    cb_emit8(0);
    cb_emit8(Z80_PUSH_HL);
    cb_emit8(Z80_XOR_A);
    cb_emit8(Z80_LD_B_A);
    cb_emit8_16(Z80_CALL, MSX_ALL_SEG);
    cb_emit8(Z80_POP_HL);
    cb_emit8(Z80_JR_C);
    {
        size_t p_alloc_oom = cb_pc();
        cb_emit8(0);
        cb_emit8(Z80_LD_MHL_A);
        cb_emit8(Z80_INC_L);
        cb_emit8(Z80_PUSH_HL);
        cb_emit8_16(Z80_LD_HL_NN, MSX_NUM_ALLOC_VP);
        cb_emit8(Z80_INC_MHL);
        cb_emit8(Z80_POP_HL);
        cb_emit8_8(Z80_JR, (u8)(p_alloc_loop - (cb_pc() + 2)));
        cb_patch_locally8(p_alloc_oom, (u8)(cb_pc() - (p_alloc_oom + 1)));
    }
    cb_patch_locally8(p_alloc_done, (u8)(cb_pc() - (p_alloc_done + 1)));

    /* Also append TPA orig_p1 and orig_p2 as extra BSS/heap pages (not freed via FRE_SEG) */
    cb_emit8(Z80_LD_A_L);
    cb_emit8_8(Z80_CP_N, 254);
    cb_emit8(Z80_JR_NC);
    p_skip_p1 = cb_pc();
    cb_emit8(0);
    cb_emit8_16(Z80_LD_A_MNN, MSX_ORIG_P1);
    cb_emit8(Z80_LD_MHL_A);
    cb_emit8(Z80_INC_L);
    cb_patch_locally8(p_skip_p1, (u8)(cb_pc() - (p_skip_p1 + 1)));

    cb_emit8(Z80_LD_A_L);
    cb_emit8_8(Z80_CP_N, 254);
    cb_emit8(Z80_JR_NC);
    p_skip_p2 = cb_pc();
    cb_emit8(0);
    cb_emit8_16(Z80_LD_A_MNN, MSX_ORIG_P2);
    cb_emit8(Z80_LD_MHL_A);
    cb_emit8(Z80_INC_L);
    cb_patch_locally8(p_skip_p2, (u8)(cb_pc() - (p_skip_p2 + 1)));

    /* Verify v_cur >= req_vpages */
    cb_emit8(Z80_LD_A_L);
    cb_emit8(Z80_CP_N);
    msx_req_vpages_pc = (u16)cb_pc();
    cb_emit8(5);
    cb_emit8_16(Z80_JP_C, boot_oom_addr);

    /* Guard sentinel at vpage_tbl[v_cur] = vpage_tbl[v_cur - 1] */
    cb_emit8(Z80_DEC_HL);
    cb_emit8(Z80_LD_A_MHL);
    cb_emit8(Z80_INC_HL);
    cb_emit8(Z80_LD_MHL_A);

    /* Compute 24-bit MSX_HEAP_END = (u32)v_cur << 14 */
    cb_emit8(Z80_LD_A_L);
    cb_emit8(Z80_RRCA);
    cb_emit8(Z80_RRCA);
    cb_emit8(Z80_LD_E_A);
    cb_emit8_8(Z80_AND_N, 0xC0);
    cb_emit8(Z80_LD_H_A);
    cb_emit8_8(Z80_LD_L_N, 0x00);
    cb_emit8_16(Z80_LD_NN_HL, MSX_HEAP_END);
    cb_emit8(Z80_LD_A_E);
    cb_emit8_8(Z80_AND_N, 0x3F);
    cb_emit8(Z80_LD_L_A);
    cb_emit8_8(Z80_LD_H_N, 0x00);
    cb_emit8_16(Z80_LD_NN_HL, MSX_HEAP_END + 2);

    /* Zero multi-page 24-bit BSS across vpage_tbl[] via Page 1 ($4000..$7FFF) */
    cb_emit8(Z80_LD_L_N);
    msx_bss_vpage_pc = (u16)cb_pc();
    cb_emit8(4);
    cb_emit8_8(Z80_LD_H_N, MSX_VPAGE_PAGE);
    cb_emit8(Z80_LD_BC_NN);
    msx_bss_len1_pc = (u16)cb_pc();
    cb_emit16(0x0000);
    cb_emit8(Z80_LD_A_B);
    cb_emit8(Z80_OR_C);
    cb_emit8(Z80_JR_Z);
    p_bss_skip1 = cb_pc();
    cb_emit8(0);
    cb_emit8(Z80_LD_A_MHL);
    cb_emit8_16(Z80_CALL, MSX_PUT_P1);
    cb_emit8(Z80_PUSH_HL);
    cb_emit8(Z80_LD_HL_NN);
    msx_bss_off_pc = (u16)cb_pc();
    cb_emit16(0x4000);
    cb_emit8_16(Z80_CALL, zero_hl_bc_addr);
    cb_emit8(Z80_POP_HL);
    cb_emit8(Z80_INC_L);
    cb_patch_locally8(p_bss_skip1, (u8)(cb_pc() - (p_bss_skip1 + 1)));

    cb_emit8(Z80_LD_A_N);
    msx_bss_pages_pc = (u16)cb_pc();
    cb_emit8(0x00);
    cb_emit8(Z80_OR_A);
    cb_emit8(Z80_JR_Z);
    p_bss_no_full = cb_pc();
    cb_emit8(0);
    p_bss_page_loop = cb_pc();
    cb_emit8(Z80_PUSH_AF);
    cb_emit8(Z80_LD_A_MHL);
    cb_emit8_16(Z80_CALL, MSX_PUT_P1);
    cb_emit8(Z80_PUSH_HL);
    cb_emit8_16(Z80_LD_HL_NN, 0x4000);
    cb_emit8_16(Z80_LD_BC_NN, 0x4000);
    cb_emit8_16(Z80_CALL, zero_hl_bc_addr);
    cb_emit8(Z80_POP_HL);
    cb_emit8(Z80_INC_L);
    cb_emit8(Z80_POP_AF);
    cb_emit8(Z80_DEC_A);
    cb_emit8_8(Z80_JR_NZ, (u8)(p_bss_page_loop - (cb_pc() + 2)));
    cb_patch_locally8(p_bss_no_full, (u8)(cb_pc() - (p_bss_no_full + 1)));

    cb_emit8(Z80_LD_BC_NN);
    msx_bss_len2_pc = (u16)cb_pc();
    cb_emit16(0x0000);
    cb_emit8(Z80_LD_A_B);
    cb_emit8(Z80_OR_C);
    cb_emit8(Z80_JR_Z);
    p_bss_skip2 = cb_pc();
    cb_emit8(0);
    cb_emit8(Z80_LD_A_MHL);
    cb_emit8_16(Z80_CALL, MSX_PUT_P1);
    cb_emit8_16(Z80_LD_HL_NN, 0x4000);
    cb_emit8_16(Z80_CALL, zero_hl_bc_addr);
    cb_patch_locally8(p_bss_skip2, (u8)(cb_pc() - (p_bss_skip2 + 1)));

    cb_emit8_8(Z80_LD_A_N, 0xFF);
    cb_emit8_16(Z80_LD_NN_A, MSX_CUR_VPAGE);
    cb_emit8(Z80_XOR_A);
    cb_emit8_16(Z80_LD_NN_A, MSX_CUR_BANK);

    /* Read Main ROM $002B (bit 7 = PAL 50 Hz) and $002D (MSX version; >= 3 -> turboR R800 DRAM) */
    cb_emit8_16(Z80_LD_A_MNN, MSX_EXPTBL);
    cb_emit8_16(Z80_LD_HL_NN, 0x002B);
    cb_emit8_16(Z80_CALL, MSX_RDSLT);
    cb_emit8(Z80_EI);
    cb_emit8_8(Z80_AND_N, 0x80);
    cb_emit8_16(Z80_LD_NN_A, MSX_VDP_IS_PAL);

    cb_emit8_16(Z80_LD_A_MNN, MSX_EXPTBL);
    cb_emit8_16(Z80_LD_HL_NN, 0x002D);
    cb_emit8_16(Z80_CALL, MSX_RDSLT);
    cb_emit8(Z80_EI);
    cb_emit8_8(Z80_CP_N, 3);
    cb_emit8(Z80_JR_C);
    p_not_tr = cb_pc();
    cb_emit8(0);
    msx_ld_iy_mnn(MSX_EXPTBL - 1);
    msx_ld_ix_nn(MSX_GETCPU);
    cb_emit8_16(Z80_CALL, MSX_CALSLT);
    cb_emit8(Z80_EI);
    cb_emit8_16(Z80_LD_NN_A, MSX_OLD_CPU);
    cb_emit8_8(Z80_CP_N, 2);
    cb_emit8(Z80_JR_Z);
    p_skip_chgcpu = cb_pc();
    cb_emit8(0);
    cb_emit8_8(Z80_LD_A_N, 0x82); /* R800 DRAM mode + turbo LED */
    msx_ld_iy_mnn(MSX_EXPTBL - 1);
    msx_ld_ix_nn(MSX_CHGCPU);
    cb_emit8_16(Z80_CALL, MSX_CALSLT);
    cb_emit8(Z80_EI);
    cb_patch_locally8(p_not_tr, (u8)(cb_pc() - (p_not_tr + 1)));
    cb_patch_locally8(p_skip_chgcpu, (u8)(cb_pc() - (p_skip_chgcpu + 1)));

    /* Map main's code bank if banked, then CALL main */
    cb_emit8(Z80_LD_A_N);
    msx_main_bank_pc = (u16)cb_pc();
    cb_emit8(0x00);
    cb_emit8(Z80_OR_A);
    cb_emit8(Z80_JR_Z);
    p_skip_main_bank = cb_pc();
    cb_emit8(0);
    cb_emit8(Z80_CALL);
    msx_map_bank_call_pc = (u16)cb_pc();
    cb_emit16(0x0000);
    cb_patch_locally8(p_skip_main_bank, (u8)(cb_pc() - (p_skip_main_bank + 1)));

    cb_emit8(Z80_CALL);
    msx_main_call_pc = (u16)cb_pc();
    cb_emit16(0x0000);
    cb_emit8(Z80_JP);
    msx_after_main_jp_pc = (u16)cb_pc();
    cb_emit16(0x0000);

    msx_no_out_exit_addr = (u16)cb_cur_addr();
    cb_emit8_16(Z80_LD_BC_NN, 0x0000);
    cb_emit8_16(Z80_JP, MSX_EXIT_VEC);

    msx_pop_exit_addr = (u16)cb_cur_addr();
    cb_emit8(Z80_POP_BC);
    cb_emit8_16(Z80_JP, MSX_EXIT_VEC);

    /* Configure be_z80_24: 16 KB pages, 32 KB window at $4000..$BFFF, standard Z80 mul */
    cfg.bank_call_addr = 0;
    cfg.icall_addr = 0;
    cfg.materialize_addr = 0;
    cfg.bcopy_addr = 0;
    cfg.ret_scratch_addr = MSX_RET_SCRATCH;
    cfg.max_win_off = MSX_MAX_WIN_OFF;
    cfg.has_z80n_mul = 0;
    cfg.page_shift = 14;
    cfg.win_base_hi = 0x40;
    be_z80_24_configure(&cfg);
}

static void msx2_end(int main_idx) {
    const FnSig *sig = ir4_fn_sig(main_idx);
    int map_idx;
    if (sig->in_cnt != 0 || sig->out_cnt > 1 ||
        (sig->out_cnt == 1 && FN_OUT_TYPE(sig, 0) != TY_W)) {
        fprintf(stderr, "-t msx2_24 requires 'main' with 0 inputs and at most 1 ':i' output\n");
        exit(1);
    }
    map_idx = ir4_find_fn("__rt_map_code_bank");
    if (map_idx < 0 || ir4_fn_addr(map_idx) == 0)
        ir4_die("-t msx2_24 requires lib/msx2_24/rt.ir4 (__rt_map_code_bank)");
    cb_patch_globally16(msx_map_bank_call_pc, (u16)ir4_fn_addr(map_idx));
    cb_patch_globally16(msx_isr_map_call_pc, (u16)ir4_fn_addr(map_idx));
    cb_patch_globally8(msx_main_bank_pc, (u8)sig->bank);
    cb_patch_globally16(msx_main_call_pc, (u16)sig->addr);
    cb_patch_globally16(msx_after_main_jp_pc,
                        (sig->out_cnt == 1) ? msx_pop_exit_addr : msx_no_out_exit_addr);
}

/* Tiny local byte emitter for Stage-1 .COM loader at $0100 */
typedef struct {
    u8 buf[512];
    size_t len;
} Stg1;

static void s1_u8(Stg1 *s, u8 v) {
    if (s->len >= sizeof(s->buf))
        ir4_die("msx2 stage1 loader overflow");
    s->buf[s->len++] = v;
}

static void s1_u16(Stg1 *s, u16 v) {
    s1_u8(s, (u8)(v & 0xFFU));
    s1_u8(s, (u8)(v >> 8));
}

static void s1_op16(Stg1 *s, u8 op, u16 v) {
    s1_u8(s, op);
    s1_u16(s, v);
}

static void s1_op8(Stg1 *s, u8 op, u8 v) {
    s1_u8(s, op);
    s1_u8(s, v);
}

static void s1_patch16(Stg1 *s, size_t off, u16 v) {
    s->buf[off] = (u8)(v & 0xFFU);
    s->buf[off + 1] = (u8)(v >> 8);
}

static void s1_patch8(Stg1 *s, size_t off, u8 v) { s->buf[off] = v; }

static u16 s1_addr(const Stg1 *s) { return (u16)(0x0100U + s->len); }

static void s1_str(Stg1 *s, const char *str) {
    while (*str)
        s1_u8(s, (u8)*str++);
}

/* Common Stage-1 preamble: verify MSX-DOS 2 (>= 2.0), TPA >= $C000+b0_len+512, mapper present.
 * Leaves B = mapper slot, HL = mapper jump table on exit. */
static void s1_emit_checks(Stg1 *s, u16 b0_len, size_t *p_err_dos, size_t *p_err_tpa,
                           size_t *p_err_map) {
    /* BDOS _DOSVER ($6F): A == 0 && B >= 2 */
    s1_op8(s, Z80_LD_C_N, 0x6F);
    s1_op16(s, Z80_CALL, MSX_BDOS);
    s1_u8(s, Z80_OR_A);
    s1_u8(s, Z80_JP_NZ);
    *p_err_dos = s->len;
    s1_u16(s, 0);
    s1_u8(s, Z80_LD_A_B);
    s1_op8(s, Z80_CP_N, 2);
    s1_u8(s, Z80_JP_C);
    /* Second branch to same error handler patched right after */
    s1_u16(s, 0);

    /* Check ($0006) >= $C000 + b0_len + 512 */
    s1_op16(s, Z80_LD_HL_MNN, 0x0006);
    s1_op16(s, Z80_LD_DE_NN, (u16)(MSX_BASE + b0_len + 512U));
    s1_u8(s, Z80_OR_A);
    s1_op8(s, Z80_PFX_ED, Z80_ED_SBC_HL_DE);
    s1_u8(s, Z80_JP_C);
    *p_err_tpa = s->len;
    s1_u16(s, 0);

    /* Extended BIOS $FFCA: DE = $0402, A = 0 -> HL = jump table, B = slot, A = total segs */
    s1_op16(s, Z80_LD_DE_NN, 0x0402);
    s1_u8(s, Z80_XOR_A);
    s1_op16(s, Z80_CALL, MSX_EXTBIO);
    s1_u8(s, Z80_OR_A);
    s1_u8(s, Z80_JP_Z);
    *p_err_map = s->len;
    s1_u16(s, 0);
}

static int msx2_write_payload(FILE *fp, const BankDesc *b0, size_t num_banks, const u8 *init_ptr,
                              size_t init_sz) {
    static u8 chunk_buf[16384];
    size_t b, off;
    u8 len_b[2];

    if (b0->len > 0) {
        cb_read_code(chunk_buf, b0->start_pc, b0->len);
        if (fwrite(chunk_buf, 1, b0->len, fp) != b0->len)
            return 0;
    }
    for (b = 1; b < num_banks; b++) {
        BankDesc bd = cb_get_bank((u16)b);
        if (bd.len > MSX_WIN_SIZE)
            ir4_die("MSX2 code bank exceeds $3FC0 byte Page 0 window");
        cb_put_le16(len_b, (u16)bd.len);
        if (fwrite(len_b, 1, 2, fp) != 2)
            return 0;
        if (bd.len > 0) {
            cb_read_code(chunk_buf, bd.start_pc, bd.len);
            if (fwrite(chunk_buf, 1, bd.len, fp) != bd.len)
                return 0;
        }
    }
    for (off = 0; off < init_sz; off += 16384U) {
        size_t chunk = init_sz - off;
        if (chunk > 16384U)
            chunk = 16384U;
        cb_put_le16(len_b, (u16)chunk);
        if (fwrite(len_b, 1, 2, fp) != 2)
            return 0;
        if (chunk > 0 && init_ptr && fwrite(init_ptr + off, 1, chunk, fp) != chunk)
            return 0;
    }
    return 1;
}

static int msx2_write_inline(FILE *fp, const BankDesc *b0, size_t num_banks, const u8 *init_ptr,
                             size_t init_sz) {
    Stg1 s;
    size_t p_err_dos, p_err_tpa, p_err_map, p_src, p_tpa_after;
    size_t p_dos_str, p_tpa_str, p_map_str, p_print_exit;
    u16 payload_addr, err_dos_a, err_tpa_a, err_map_a, print_exit_a;

    s.len = 0;
    s1_emit_checks(&s, (u16)b0->len, &p_err_dos, &p_err_tpa, &p_err_map);

    /* Save mapper slot (B) & jump table (HL); copy Bank 0 to $C000 */
    s1_u8(&s, Z80_PUSH_BC);
    s1_u8(&s, Z80_PUSH_HL);
    s1_u8(&s, Z80_LD_HL_NN);
    p_src = s.len;
    s1_u16(&s, 0);
    s1_op16(&s, Z80_LD_DE_NN, MSX_BASE);
    s1_op16(&s, Z80_LD_BC_NN, (u16)b0->len);
    s1_op8(&s, Z80_PFX_ED, Z80_ED_LDIR);
    s1_u8(&s, Z80_POP_HL);
    s1_u8(&s, Z80_POP_BC);
    s1_u8(&s, Z80_LD_DE_NN);
    p_tpa_after = s.len;
    s1_u16(&s, 0);
    s1_u8(&s, Z80_XOR_A); /* mode = 0 (inline) */
    s1_op16(&s, Z80_JP, MSX_BASE);

    /* Error handlers */
    err_dos_a = s1_addr(&s);
    s1_u8(&s, Z80_LD_DE_NN);
    p_dos_str = s.len;
    s1_u16(&s, 0);
    s1_u8(&s, Z80_JR);
    p_print_exit = s.len;
    s1_u8(&s, 0);

    err_tpa_a = s1_addr(&s);
    s1_u8(&s, Z80_LD_DE_NN);
    p_tpa_str = s.len;
    s1_u16(&s, 0);
    s1_op8(&s, Z80_JR, 3);

    err_map_a = s1_addr(&s);
    s1_u8(&s, Z80_LD_DE_NN);
    p_map_str = s.len;
    s1_u16(&s, 0);

    print_exit_a = s1_addr(&s);
    s1_patch8(&s, p_print_exit, (u8)(print_exit_a - (0x0100U + p_print_exit + 1)));
    s1_op8(&s, Z80_LD_C_N, 9);
    s1_op16(&s, Z80_CALL, MSX_BDOS);
    s1_op8(&s, Z80_LD_C_N, 0);
    s1_op16(&s, Z80_JP, MSX_BDOS);

    s1_patch16(&s, p_err_dos, err_dos_a);
    s1_patch16(&s, p_err_dos + 6, err_dos_a);
    s1_patch16(&s, p_err_tpa, err_tpa_a);
    s1_patch16(&s, p_err_map, err_map_a);

    s1_patch16(&s, p_dos_str, s1_addr(&s));
    s1_str(&s, "MSX-DOS 2 required\r\n$");
    s1_patch16(&s, p_tpa_str, s1_addr(&s));
    s1_str(&s, "Not enough TPA\r\n$");
    s1_patch16(&s, p_map_str, s1_addr(&s));
    s1_str(&s, "No memory mapper\r\n$");

    payload_addr = s1_addr(&s);
    s1_patch16(&s, p_src, payload_addr);
    s1_patch16(&s, p_tpa_after, (u16)(payload_addr + b0->len));

    if (fwrite(s.buf, 1, s.len, fp) != s.len)
        return 0;
    return msx2_write_payload(fp, b0, num_banks, init_ptr, init_sz);
}

static int msx2_write_streaming(FILE *fp, const BankDesc *b0, size_t num_banks, const u8 *init_ptr,
                                size_t init_sz) {
    char bin_path[512];
    char bin_name[32];
    FILE *bin_fp;
    Stg1 s;
    size_t p_err_dos, p_err_tpa, p_err_map, p_err_bin, p_err_rd;
    size_t p_prog_str, p_path_buf1, p_path_buf2, p_path_buf3, p_fallback_str;
    size_t p_dos_str, p_tpa_str, p_map_str, p_bin_str;
    size_t p_try_fb, p_scan_lp, p_scan_dot, p_open_ok, p_print_exit1, p_print_exit2, p_print_exit3;
    u16 err_dos_a, err_tpa_a, err_map_a, err_bin_a, print_exit_a, path_buf_a;

    msx2_build_bin_paths(msx2_out_path, bin_path, sizeof(bin_path), bin_name, sizeof(bin_name));
    bin_fp = fopen(bin_path, "wb");
    if (!bin_fp)
        return 0;
    if (!msx2_write_payload(bin_fp, b0, num_banks, init_ptr, init_sz) || fclose(bin_fp) != 0) {
        return 0;
    }

    s.len = 0;
    s1_emit_checks(&s, (u16)b0->len, &p_err_dos, &p_err_tpa, &p_err_map);

    /* Save mapper slot (B) & jump table (HL) */
    s1_u8(&s, Z80_PUSH_BC);
    s1_u8(&s, Z80_PUSH_HL);

    /* Query PROGRAM env var via _GENV ($6B) to locate <dir>\<stem>.BIN */
    s1_u8(&s, Z80_LD_HL_NN);
    p_prog_str = s.len;
    s1_u16(&s, 0);
    s1_u8(&s, Z80_LD_DE_NN);
    p_path_buf1 = s.len;
    s1_u16(&s, 0);
    s1_op8(&s, Z80_LD_B_N, 124);
    s1_op8(&s, Z80_LD_C_N, 0x6B); /* _GENV */
    s1_op16(&s, Z80_CALL, MSX_BDOS);

    s1_u8(&s, Z80_LD_HL_NN);
    p_path_buf2 = s.len;
    s1_u16(&s, 0);
    s1_u8(&s, Z80_LD_A_MHL);
    s1_u8(&s, Z80_OR_A);
    s1_u8(&s, Z80_JR_Z);
    p_try_fb = s.len;
    s1_u8(&s, 0);

    /* Find NUL at end of PROGRAM path and replace .COM with .BIN */
    p_scan_lp = s.len;
    s1_u8(&s, Z80_LD_A_MHL);
    s1_u8(&s, Z80_OR_A);
    s1_op8(&s, Z80_JR_Z, 3);
    s1_u8(&s, Z80_INC_HL);
    s1_op8(&s, Z80_JR, (u8)(p_scan_lp - (s.len + 2)));
    /* Check if HL[-4] == '.' */
    s1_u8(&s, Z80_DEC_HL);
    s1_u8(&s, Z80_DEC_HL);
    s1_u8(&s, Z80_DEC_HL);
    s1_u8(&s, Z80_DEC_HL);
    s1_u8(&s, Z80_LD_A_MHL);
    s1_op8(&s, Z80_CP_N, '.');
    s1_u8(&s, Z80_JR_NZ);
    p_scan_dot = s.len;
    s1_u8(&s, 0);
    s1_u8(&s, Z80_INC_HL);
    s1_op8(&s, Z80_LD_MHL_N, 'B');
    s1_u8(&s, Z80_INC_HL);
    s1_op8(&s, Z80_LD_MHL_N, 'I');
    s1_u8(&s, Z80_INC_HL);
    s1_op8(&s, Z80_LD_MHL_N, 'N');

    /* Try _OPEN ($43) with constructed path */
    s1_u8(&s, Z80_LD_DE_NN);
    p_path_buf3 = s.len;
    s1_u16(&s, 0);
    s1_op8(&s, Z80_LD_A_N, 1); /* read-only */
    s1_op8(&s, Z80_LD_C_N, 0x43);
    s1_op16(&s, Z80_CALL, MSX_BDOS);
    s1_u8(&s, Z80_OR_A);
    s1_u8(&s, Z80_JR_Z);
    p_open_ok = s.len;
    s1_u8(&s, 0);

    /* Fallback: open bare <STEM>.BIN in current directory */
    s1_patch8(&s, p_try_fb, (u8)(s.len - (p_try_fb + 1)));
    s1_patch8(&s, p_scan_dot, (u8)(s.len - (p_scan_dot + 1)));
    s1_u8(&s, Z80_LD_DE_NN);
    p_fallback_str = s.len;
    s1_u16(&s, 0);
    s1_op8(&s, Z80_LD_A_N, 1);
    s1_op8(&s, Z80_LD_C_N, 0x43);
    s1_op16(&s, Z80_CALL, MSX_BDOS);
    s1_u8(&s, Z80_OR_A);
    s1_u8(&s, Z80_JP_NZ);
    p_err_bin = s.len;
    s1_u16(&s, 0);

    /* Opened ok: B = fh; read b0_len bytes into $C000 */
    s1_patch8(&s, p_open_ok, (u8)(s.len - (p_open_ok + 1)));
    s1_u8(&s, Z80_PUSH_BC);
    s1_op16(&s, Z80_LD_DE_NN, MSX_BASE);
    s1_op16(&s, Z80_LD_HL_NN, (u16)b0->len);
    s1_op8(&s, Z80_LD_C_N, 0x48); /* _READ */
    s1_op16(&s, Z80_CALL, MSX_BDOS);
    s1_u8(&s, Z80_POP_DE); /* D = fh */
    s1_u8(&s, Z80_OR_A);
    s1_u8(&s, Z80_JP_NZ);
    p_err_rd = s.len;
    s1_u16(&s, 0);

    /* Enter Bank 0: HL = mapper_tbl, B = slot, C = fh, A = 1 (stream mode) */
    s1_u8(&s, Z80_POP_HL);
    s1_u8(&s, Z80_POP_BC);
    s1_u8(&s, 0x4A); /* LD C, D */
    s1_op8(&s, Z80_LD_A_N, 1);
    s1_op16(&s, Z80_JP, MSX_BASE);

    /* Error handlers */
    err_dos_a = s1_addr(&s);
    s1_u8(&s, Z80_LD_DE_NN);
    p_dos_str = s.len;
    s1_u16(&s, 0);
    s1_u8(&s, Z80_JR);
    p_print_exit1 = s.len;
    s1_u8(&s, 0);

    err_tpa_a = s1_addr(&s);
    s1_u8(&s, Z80_LD_DE_NN);
    p_tpa_str = s.len;
    s1_u16(&s, 0);
    s1_u8(&s, Z80_JR);
    p_print_exit2 = s.len;
    s1_u8(&s, 0);

    err_map_a = s1_addr(&s);
    s1_u8(&s, Z80_LD_DE_NN);
    p_map_str = s.len;
    s1_u16(&s, 0);
    s1_u8(&s, Z80_JR);
    p_print_exit3 = s.len;
    s1_u8(&s, 0);

    err_bin_a = s1_addr(&s);
    s1_u8(&s, Z80_LD_DE_NN);
    p_bin_str = s.len;
    s1_u16(&s, 0);

    print_exit_a = s1_addr(&s);
    s1_patch8(&s, p_print_exit1, (u8)(print_exit_a - (0x0100U + p_print_exit1 + 1)));
    s1_patch8(&s, p_print_exit2, (u8)(print_exit_a - (0x0100U + p_print_exit2 + 1)));
    s1_patch8(&s, p_print_exit3, (u8)(print_exit_a - (0x0100U + p_print_exit3 + 1)));
    s1_op8(&s, Z80_LD_C_N, 9);
    s1_op16(&s, Z80_CALL, MSX_BDOS);
    s1_op8(&s, Z80_LD_B_N, 1);
    s1_op8(&s, Z80_LD_C_N, 0x62); /* _TERM */
    s1_op16(&s, Z80_JP, MSX_BDOS);

    s1_patch16(&s, p_err_dos, err_dos_a);
    s1_patch16(&s, p_err_dos + 6, err_dos_a);
    s1_patch16(&s, p_err_tpa, err_tpa_a);
    s1_patch16(&s, p_err_map, err_map_a);
    s1_patch16(&s, p_err_bin, err_bin_a);
    s1_patch16(&s, p_err_rd, err_bin_a);

    s1_patch16(&s, p_prog_str, s1_addr(&s));
    s1_str(&s, "PROGRAM");
    s1_u8(&s, 0);
    s1_patch16(&s, p_fallback_str, s1_addr(&s));
    s1_str(&s, bin_name);
    s1_u8(&s, 0);
    s1_patch16(&s, p_dos_str, s1_addr(&s));
    s1_str(&s, "MSX-DOS 2 required\r\n$");
    s1_patch16(&s, p_tpa_str, s1_addr(&s));
    s1_str(&s, "Not enough TPA\r\n$");
    s1_patch16(&s, p_map_str, s1_addr(&s));
    s1_str(&s, "No memory mapper\r\n$");
    s1_patch16(&s, p_bin_str, s1_addr(&s));
    s1_str(&s, "Missing .BIN\r\n$");

    path_buf_a = s1_addr(&s);
    s1_patch16(&s, p_path_buf1, path_buf_a);
    s1_patch16(&s, p_path_buf2, path_buf_a);
    s1_patch16(&s, p_path_buf3, path_buf_a);

    return fwrite(s.buf, 1, s.len, fp) == s.len;
}

static int msx2_write(FILE *fp, size_t base) {
    BankDesc b0 = cb_get_bank(0);
    size_t init_sz = cb_init_data_size();
    size_t total_data_sz = cb_data_size();
    size_t bss_sz = (total_data_sz > init_sz) ? (total_data_sz - init_sz) : 0;
    size_t num_banks = cb_bank_count();
    const u8 *init_ptr = cb_init_data();
    size_t init_pages = (init_sz + 16383U) / 16384U;
    size_t req_vpages = 4 + (total_data_sz + 16383U) / 16384U;
    size_t payload_sz = b0.len;
    size_t b;

    if (base != MSX_BASE)
        ir4_die("msx2 requires base address 0xC000");
    if (b0.len > 0x1600U) {
        char err[128];
        sprintf(err, "MSX2 pinned Bank 0 code (%lu bytes) exceeds 5.5 KB Page 3 budget",
                (unsigned long)b0.len);
        ir4_die(err);
    }
    if (num_banks > MSX_MAX_CODE_BANKS)
        ir4_die("MSX2 banked code exceeds 127 x 16 KB code bank limit");
    if (req_vpages > 254)
        ir4_die("MSX2 24-bit data + BSS exceeds 4 MB mapper limit");
    if (req_vpages < 5)
        req_vpages = 5;

    for (b = 1; b < num_banks; b++)
        payload_sz += 2 + cb_get_bank((u16)b).len;
    payload_sz += init_pages * 2 + init_sz;

    cb_patch_globally8(msx_num_cbanks_pc, (u8)(num_banks > 0 ? num_banks - 1 : 0));
    cb_patch_globally8(msx_init_pages_pc, (u8)init_pages);
    cb_patch_globally8(msx_req_vpages_pc, (u8)req_vpages);

    {
        u8 start_vp = (u8)(4U + (init_sz >> 14));
        size_t off_in_vp = init_sz & 0x3FFFU;
        size_t room_vp = 16384U - off_in_vp;
        size_t len1 = (bss_sz < room_vp) ? bss_sz : room_vp;
        size_t rem = bss_sz - len1;
        u8 full_pages = (u8)(rem >> 14);
        u16 len2 = (u16)(rem & 0x3FFFU);

        cb_patch_globally8(msx_bss_vpage_pc, start_vp);
        cb_patch_globally16(msx_bss_off_pc, (u16)(0x4000U + off_in_vp));
        cb_patch_globally16(msx_bss_len1_pc, (u16)len1);
        cb_patch_globally8(msx_bss_pages_pc, full_pages);
        cb_patch_globally16(msx_bss_len2_pc, len2);
    }

    if (payload_sz <= MSX_INLINE_MAX)
        return msx2_write_inline(fp, &b0, num_banks, init_ptr, init_sz);
    return msx2_write_streaming(fp, &b0, num_banks, init_ptr, init_sz);
}

const Platform plat_z80_24_msx2 = {"--msx2_24", &be_z80_24, MSX_BASE,   "msx2_24,msx2", 1,
                                   msx2_begin,  msx2_end,   msx2_write, "com"};
#endif /* IR4_TARGET_MSX2_24 */

#if IR4_TARGET_MSX2

/* 16-bit banked-code MSX2 / MSX-DOS 2 layout:
 * - Page 0 ($0000..$3FFF): permanently mapped (MSX-DOS 2 $0005/$000C/$001C/$0038/$0080 + Bank 0)
 * - Pages 0+1 ($0100..$7FFF): ~31.75 KB flat RAM (Bank 0, pinned code, veneers, data, BSS, heap)
 * - Page 2 ($8000..$BFFF): 16 KB code bank window (switched via PUT_P2)
 * - Page 3 ($C000..($0006)): ~4-8 KB dedicated hardware SP stack */
#define MSX16_BASE          0x0100U
#define MSX16_WIN_CODE      0x8000U
#define MSX16_WIN_SIZE      16384U
#define MSX16_FLAT_TOP      0x8000U
#define MSX16_MAX_CBANKS    128

#define MSX16_EXIT_VEC      0x0103U /* 3B: JP msx16_exit (used by lib/msx2/system.ir4) */
#define MSX16_VDP_IS_PAL    0x0106U /* u8: bit 7 of Main ROM $002B (0x80 = 50 Hz PAL) */
#define MSX16_MAIN_SP       0x0107U /* u16: (($0006) & $FF00) stack top */
#define MSX16_OLD_CPU       0x0109U /* u8: saved turboR CPU mode (0xFF = unchanged) */
#define MSX16_ORIG_P2       0x010AU /* u8: MSX-DOS 2 original Page 2 segment */
#define MSX16_MAP_SLOT      0x010BU /* u8: primary mapper slot ID */
#define MSX16_CUR_BANK      0x010CU /* u8: active IR4 code bank in Page 2 (0 = orig_p2) */
#define MSX16_NUM_ALLOC     0x010DU /* u8: number of ALL_SEG-allocated code segments */
#define MSX16_RSP           0x010EU /* u16: return-bank stack pointer */
#define MSX16_RET_TMP       0x0110U /* u16: bank_ret return PC scratch */
#define MSX16_TARGET_TMP    0x0112U /* u16: bank_call target PC scratch */
#define MSX16_PUT_P2        0x0114U /* 3B: JP PUT_P2 */
#define MSX16_ALL_SEG       0x0117U /* 3B: JP ALL_SEG */
#define MSX16_FRE_SEG       0x011AU /* 3B: JP FRE_SEG */
#define MSX16_LOADER_MODE   0x011DU /* u8: 0 = inline TPA, 1 = streaming .BIN */
#define MSX16_LOADER_FH     0x011EU /* u8: streaming .BIN MSX-DOS 2 handle */
#define MSX16_TPA_PTR       0x011FU /* u16: inline packed code-bank cursor */
#define MSX16_TMP16         0x0121U /* u16: loader scratch */
#define MSX16_PROG_STR      0x0123U /* 8B: "PROGRAM\0" */
#define MSX16_BIN_NAME      0x012BU /* 16B: "<STEM>.BIN\0" fallback name */
#define MSX16_ERR_DOS       0x013BU /* 21B: "MSX-DOS 2 required\r\n$" */
#define MSX16_ERR_MAP       0x0150U /* 19B: "No memory mapper\r\n$" */
#define MSX16_ERR_OOM       0x0163U /* 16B: "Out of memory\r\n$" */
#define MSX16_ERR_BIN       0x0173U /* 15B: "Missing .BIN\r\n$" */
#define MSX16_CODE_TBL      0x0182U /* 128B: code bank (1..127) -> mapper segment */
#define MSX16_RSTACK        0x0202U /* 96 * 3-byte return-bank stack ($0202..$0321) */

static u16 msx16_num_cbanks_pc = 0;
static u16 msx16_mode_pc = 0;
static u16 msx16_tpa_start_pc = 0;
static u16 msx16_bss_addr_pc = 0;
static u16 msx16_bss_sz_pc = 0;
static u16 msx16_main_bank_pc = 0;
static u16 msx16_main_call_pc = 0;
static u16 msx16_after_main_jp_pc = 0;
static u16 msx16_no_out_exit_addr = 0;
static u16 msx16_pop_exit_addr = 0;

static void msx16_ed(u8 op) {
    cb_emit8_8(Z80_PFX_ED, op);
}

static void msx16_emit_str_pad(const char *s, size_t total) {
    size_t i = 0;
    while (s[i] != '\0' && i < total) {
        cb_emit8((u8)s[i]);
        i++;
    }
    while (i < total) {
        cb_emit8(0);
        i++;
    }
}

static void msx16_begin(size_t base) {
    u16 jp_entry_off, jp_hl_addr, zero_hl_bc_addr, read_stream_addr;
    u16 map_bank_addr, bank_ret_addr, bank_call_addr;
    u16 exit_addr, err_dos_addr, err_map_addr, err_oom_addr, err_bin_addr, err_print_addr, entry_addr;
    size_t p_rs_file, p_ret1, p_ret2, p_call_same;
    size_t p_ex_skip_p2, p_ex_cb_done, p_ex_cb_loop, p_ex_cpu1, p_ex_cpu2;
    size_t p_ex_zero, p_ex_have_b, p_ex_term, p_err_noclose;
    size_t p_no_cbanks, p_inline_mode, p_try_fb, p_scan_lp, p_scan_dot, p_open_ok;
    size_t p_cb_loop, p_no_close, p_not_tr, p_skip_chgcpu, p_skip_main, i;
    (void)base;

    cb_set_bank_config(MSX16_WIN_CODE, MSX16_WIN_SIZE);

    /* $0100: JP entry */
    jp_entry_off = (u16)(cb_pc() + 1);
    cb_emit8_16(Z80_JP, 0x0000);
    /* $0103: JP msx16_exit */
    cb_emit8_16(Z80_JP, 0x0000);
    /* $0106..$0122: fixed resident state */
    cb_emit8(0);              /* $0106: MSX16_VDP_IS_PAL */
    cb_emit16(0);             /* $0107: MSX16_MAIN_SP */
    cb_emit8(0xFF);           /* $0109: MSX16_OLD_CPU */
    cb_emit8(0);              /* $010A: MSX16_ORIG_P2 */
    cb_emit8(0);              /* $010B: MSX16_MAP_SLOT */
    cb_emit8(0);              /* $010C: MSX16_CUR_BANK */
    cb_emit8(0);              /* $010D: MSX16_NUM_ALLOC */
    cb_emit16(MSX16_RSTACK);  /* $010E: MSX16_RSP */
    cb_emit16(0);             /* $0110: MSX16_RET_TMP */
    cb_emit16(0);             /* $0112: MSX16_TARGET_TMP */
    for (i = 0; i < 9; i++)
        cb_emit8(0);          /* $0114..$011C: PUT_P2, ALL_SEG, FRE_SEG */
    cb_emit8(0);              /* $011D: MSX16_LOADER_MODE */
    cb_emit8(0);              /* $011E: MSX16_LOADER_FH */
    cb_emit16(0);             /* $011F: MSX16_TPA_PTR */
    cb_emit16(0);             /* $0121: MSX16_TMP16 */
    if (cb_cur_addr() != MSX16_PROG_STR)
        ir4_die("msx16 resident layout mismatch (PROG_STR)");
    msx16_emit_str_pad("PROGRAM", 8);
    msx16_emit_str_pad("", 16);
    msx16_emit_str_pad("MSX-DOS 2 required\r\n$", 21);
    msx16_emit_str_pad("No memory mapper\r\n$", 19);
    msx16_emit_str_pad("Out of memory\r\n$", 16);
    msx16_emit_str_pad("Missing .BIN\r\n$", 15);
    if (cb_cur_addr() != MSX16_CODE_TBL)
        ir4_die("msx16 resident layout mismatch (CODE_TBL)");
    for (i = 0; i < MSX16_MAX_CBANKS; i++)
        cb_emit8(0);
    if (cb_cur_addr() != MSX16_RSTACK)
        ir4_die("msx16 resident layout mismatch (RSTACK)");
    for (i = 0; i < 96 * 3; i++)
        cb_emit8(0);

    jp_hl_addr = (u16)cb_cur_addr();
    cb_emit8(Z80_JP_HL);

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

    /* read_stream(DE = dst, BC = len): inline LDIR from MSX16_TPA_PTR or BDOS _READ; CF=1 on err */
    read_stream_addr = (u16)cb_cur_addr();
    cb_emit8(Z80_LD_A_B);
    cb_emit8(Z80_OR_C);
    cb_emit8(Z80_RET_Z);
    cb_emit8_16(Z80_LD_A_MNN, MSX16_LOADER_MODE);
    cb_emit8(Z80_OR_A);
    cb_emit8(Z80_JR_NZ);
    p_rs_file = cb_pc();
    cb_emit8(0);
    cb_emit8_16(Z80_LD_HL_MNN, MSX16_TPA_PTR);
    cb_emit8_8(Z80_PFX_ED, Z80_ED_LDIR);
    cb_emit8_16(Z80_LD_NN_HL, MSX16_TPA_PTR);
    cb_emit8(Z80_OR_A); /* clear CF */
    cb_emit8(Z80_RET);
    cb_patch_locally8(p_rs_file, (u8)(cb_pc() - (p_rs_file + 1)));
    cb_emit8(Z80_LD_H_B);
    cb_emit8(Z80_LD_L_C);
    cb_emit8_16(Z80_LD_A_MNN, MSX16_LOADER_FH);
    cb_emit8(Z80_LD_B_A);
    cb_emit8_8(Z80_LD_C_N, 0x48); /* _READ */
    cb_emit8_16(Z80_CALL, MSX_BDOS);
    cb_emit8(Z80_OR_A);
    cb_emit8(Z80_RET_Z);
    cb_emit8(0x37); /* SCF */
    cb_emit8(Z80_RET);

    /* map_bank(A = bank 1..127): maps 16 KB code segment into Page 2 ($8000..$BFFF) */
    map_bank_addr = (u16)cb_cur_addr();
    cb_emit8_16(Z80_LD_NN_A, MSX16_CUR_BANK);
    cb_emit8(Z80_LD_E_A);
    cb_emit8_8(Z80_LD_D_N, 0);
    cb_emit8_16(Z80_LD_HL_NN, MSX16_CODE_TBL);
    cb_emit8(Z80_ADD_HL_DE);
    cb_emit8(Z80_LD_A_MHL);
    cb_emit8_16(Z80_JP, MSX16_PUT_P2);

    /* bank_ret: pop (prev_bank, caller_ret) from MSX16_RSTACK, restore Page 2 if needed */
    bank_ret_addr = (u16)cb_cur_addr();
    cb_emit8_16(Z80_LD_HL_MNN, MSX16_RSP);
    cb_emit8(Z80_DEC_HL);
    cb_emit8(Z80_LD_D_MHL);
    cb_emit8(Z80_DEC_HL);
    cb_emit8(Z80_LD_E_MHL);
    cb_emit8(Z80_DEC_HL);
    cb_emit8(Z80_LD_A_MHL);
    cb_emit8_16(Z80_LD_NN_HL, MSX16_RSP);
    msx16_ed(0x53); /* LD (MSX16_RET_TMP), DE */
    cb_emit16(MSX16_RET_TMP);
    cb_emit8(Z80_OR_A);
    cb_emit8(Z80_JR_Z);
    p_ret1 = cb_pc();
    cb_emit8(0);
    cb_emit8_16(Z80_LD_HL_NN, MSX16_CUR_BANK);
    cb_emit8(Z80_CP_MHL);
    cb_emit8(Z80_JR_Z);
    p_ret2 = cb_pc();
    cb_emit8(0);
    cb_emit8_16(Z80_CALL, map_bank_addr);
    cb_patch_locally8(p_ret1, (u8)(cb_pc() - (p_ret1 + 1)));
    cb_patch_locally8(p_ret2, (u8)(cb_pc() - (p_ret2 + 1)));
    cb_emit8_16(Z80_LD_HL_MNN, MSX16_RET_TMP);
    cb_emit8(Z80_JP_HL);

    /* bank_call: entered via 6-byte veneer (CALL bank_call; .db target_bank; .dw target_addr) */
    bank_call_addr = (u16)cb_cur_addr();
    cb_emit8(Z80_POP_HL);
    cb_emit8(Z80_LD_A_MHL);
    cb_emit8(Z80_INC_HL);
    cb_emit8(Z80_LD_E_MHL);
    cb_emit8(Z80_INC_HL);
    cb_emit8(Z80_LD_D_MHL);
    msx16_ed(0x53); /* LD (MSX16_TARGET_TMP), DE */
    cb_emit16(MSX16_TARGET_TMP);
    cb_emit8(Z80_POP_HL); /* caller_ret */
    msx16_ed(0x5B); /* LD DE, (MSX16_RSP) */
    cb_emit16(MSX16_RSP);
    cb_emit8(Z80_LD_C_A);
    cb_emit8_16(Z80_LD_A_MNN, MSX16_CUR_BANK);
    cb_emit8(Z80_LD_MDE_A);
    cb_emit8(Z80_INC_DE);
    cb_emit8(Z80_LD_A_L);
    cb_emit8(Z80_LD_MDE_A);
    cb_emit8(Z80_INC_DE);
    cb_emit8(Z80_LD_A_H);
    cb_emit8(Z80_LD_MDE_A);
    cb_emit8(Z80_INC_DE);
    msx16_ed(0x53); /* LD (MSX16_RSP), DE */
    cb_emit16(MSX16_RSP);
    cb_emit8(Z80_LD_A_C);
    cb_emit8_16(Z80_LD_HL_NN, MSX16_CUR_BANK);
    cb_emit8(Z80_CP_MHL);
    cb_emit8(Z80_JR_Z);
    p_call_same = cb_pc();
    cb_emit8(0);
    cb_emit8_16(Z80_CALL, map_bank_addr);
    cb_patch_locally8(p_call_same, (u8)(cb_pc() - (p_call_same + 1)));
    cb_emit8_16(Z80_LD_HL_NN, bank_ret_addr);
    cb_emit8(Z80_PUSH_HL);
    cb_emit8_16(Z80_LD_HL_MNN, MSX16_TARGET_TMP);
    cb_emit8(Z80_JP_HL);

    /* Clean exit handler (BC = 16-bit exit status) */
    exit_addr = (u16)cb_cur_addr();
    cb_patch_globally16(MSX16_EXIT_VEC - MSX16_BASE + 1, exit_addr);
    cb_emit8_16(Z80_LD_HL_MNN, MSX16_MAIN_SP);
    cb_emit8(Z80_LD_SP_HL);
    cb_emit8(Z80_PUSH_BC);

    /* Restore original Page 2 and free code bank segments if any were allocated */
    cb_emit8_16(Z80_LD_A_MNN, MSX16_NUM_ALLOC);
    cb_emit8(Z80_OR_A);
    cb_emit8(Z80_JR_Z);
    p_ex_skip_p2 = cb_pc();
    cb_emit8(0);
    cb_emit8_16(Z80_LD_A_MNN, MSX16_ORIG_P2);
    cb_emit8_16(Z80_CALL, MSX16_PUT_P2);
    cb_emit8(Z80_XOR_A);
    cb_emit8_16(Z80_LD_NN_A, MSX16_CUR_BANK);
    cb_emit8_16(Z80_LD_A_MNN, MSX16_NUM_ALLOC);
    cb_emit8(Z80_LD_C_A);
    cb_emit8_16(Z80_LD_HL_NN, MSX16_CODE_TBL + 1);
    p_ex_cb_loop = cb_pc();
    cb_emit8_16(Z80_LD_A_MNN, MSX16_MAP_SLOT);
    cb_emit8(Z80_LD_B_A);
    cb_emit8(Z80_LD_A_MHL);
    cb_emit8(Z80_INC_HL);
    cb_emit8(Z80_PUSH_HL);
    cb_emit8(Z80_PUSH_BC);
    cb_emit8_16(Z80_CALL, MSX16_FRE_SEG);
    cb_emit8(Z80_POP_BC);
    cb_emit8(Z80_POP_HL);
    cb_emit8(Z80_DEC_C);
    cb_emit8_8(Z80_JR_NZ, (u8)(p_ex_cb_loop - (cb_pc() + 2)));
    cb_patch_locally8(p_ex_skip_p2, (u8)(cb_pc() - (p_ex_skip_p2 + 1)));
    (void)p_ex_cb_done;

    /* Restore turboR CPU mode if we switched it */
    cb_emit8_16(Z80_LD_A_MNN, MSX16_OLD_CPU);
    cb_emit8_8(Z80_CP_N, 0xFF);
    cb_emit8(Z80_JR_Z);
    p_ex_cpu1 = cb_pc();
    cb_emit8(0);
    cb_emit8_8(Z80_CP_N, 0x02);
    cb_emit8(Z80_JR_Z);
    p_ex_cpu2 = cb_pc();
    cb_emit8(0);
    cb_emit8_8(Z80_OR_N, 0x80);
    msx_ld_iy_mnn(MSX_EXPTBL - 1);
    msx_ld_ix_nn(MSX_CHGCPU);
    cb_emit8_16(Z80_CALL, MSX_CALSLT);
    cb_emit8(Z80_EI);
    cb_patch_locally8(p_ex_cpu1, (u8)(cb_pc() - (p_ex_cpu1 + 1)));
    cb_patch_locally8(p_ex_cpu2, (u8)(cb_pc() - (p_ex_cpu2 + 1)));

    /* Terminate via MSX-DOS 2 _TERM ($62) with B = 8-bit exit status */
    cb_emit8(Z80_POP_BC);
    cb_emit8(Z80_LD_A_B);
    cb_emit8(Z80_OR_C);
    cb_emit8(Z80_JR_Z);
    p_ex_zero = cb_pc();
    cb_emit8(0);
    cb_emit8(Z80_LD_A_C);
    cb_emit8(Z80_OR_A);
    cb_emit8(Z80_JR_NZ);
    p_ex_have_b = cb_pc();
    cb_emit8(0);
    cb_emit8_8(Z80_LD_A_N, 1);
    cb_patch_locally8(p_ex_have_b, (u8)(cb_pc() - (p_ex_have_b + 1)));
    cb_emit8(Z80_LD_B_A);
    cb_emit8(Z80_JR);
    p_ex_term = cb_pc();
    cb_emit8(0);
    cb_patch_locally8(p_ex_zero, (u8)(cb_pc() - (p_ex_zero + 1)));
    cb_emit8_8(Z80_LD_B_N, 0);
    cb_patch_locally8(p_ex_term, (u8)(cb_pc() - (p_ex_term + 1)));
    cb_emit8_8(Z80_LD_C_N, 0x62);
    cb_emit8_16(Z80_JP, MSX_BDOS);

    /* Boot error paths */
    err_dos_addr = (u16)cb_cur_addr();
    cb_emit8_16(Z80_LD_DE_NN, MSX16_ERR_DOS);
    cb_emit8_16(Z80_JP, 0x0000);
    err_map_addr = (u16)cb_cur_addr();
    cb_emit8_16(Z80_LD_DE_NN, MSX16_ERR_MAP);
    cb_emit8_16(Z80_JP, 0x0000);
    err_oom_addr = (u16)cb_cur_addr();
    cb_emit8_16(Z80_LD_DE_NN, MSX16_ERR_OOM);
    cb_emit8_16(Z80_JP, 0x0000);
    err_bin_addr = (u16)cb_cur_addr();
    cb_emit8_16(Z80_LD_DE_NN, MSX16_ERR_BIN);

    err_print_addr = (u16)cb_cur_addr();
    cb_patch_globally16((size_t)(err_dos_addr - MSX16_BASE + 4), err_print_addr);
    cb_patch_globally16((size_t)(err_map_addr - MSX16_BASE + 4), err_print_addr);
    cb_patch_globally16((size_t)(err_oom_addr - MSX16_BASE + 4), err_print_addr);
    cb_emit8(Z80_PUSH_DE);
    cb_emit8_16(Z80_LD_A_MNN, MSX16_LOADER_MODE);
    cb_emit8(Z80_OR_A);
    cb_emit8(Z80_JR_Z);
    p_err_noclose = cb_pc();
    cb_emit8(0);
    cb_emit8_16(Z80_LD_A_MNN, MSX16_LOADER_FH);
    cb_emit8(Z80_LD_B_A);
    cb_emit8_8(Z80_LD_C_N, 0x45);
    cb_emit8_16(Z80_CALL, MSX_BDOS);
    cb_patch_locally8(p_err_noclose, (u8)(cb_pc() - (p_err_noclose + 1)));
    cb_emit8(Z80_POP_DE);
    cb_emit8_8(Z80_LD_C_N, 9);
    cb_emit8_16(Z80_CALL, MSX_BDOS);
    cb_emit8_16(Z80_LD_BC_NN, 1);
    cb_emit8_16(Z80_JP, MSX16_EXIT_VEC);

    /* Boot entry */
    entry_addr = (u16)cb_cur_addr();
    cb_patch_globally16(jp_entry_off, entry_addr);

    /* Set SP = (($0006) & $FF00) in Page 3 */
    cb_emit8_16(Z80_LD_HL_MNN, 0x0006);
    cb_emit8_8(Z80_LD_L_N, 0x00);
    cb_emit8_16(Z80_LD_NN_HL, MSX16_MAIN_SP);
    cb_emit8(Z80_LD_SP_HL);

    /* Verify MSX-DOS 2 (>= 2.0) */
    cb_emit8_8(Z80_LD_C_N, 0x6F);
    cb_emit8_16(Z80_CALL, MSX_BDOS);
    cb_emit8(Z80_OR_A);
    cb_emit8_16(Z80_JP_NZ, err_dos_addr);
    cb_emit8(Z80_LD_A_B);
    cb_emit8_8(Z80_CP_N, 2);
    cb_emit8_16(Z80_JP_C, err_dos_addr);

    /* Load Page 2 code banks if num_cbanks > 0 */
    cb_emit8(Z80_LD_A_N);
    msx16_num_cbanks_pc = (u16)cb_pc();
    cb_emit8(0);
    cb_emit8(Z80_OR_A);
    cb_emit8_16(Z80_JP_Z, 0x0000);
    p_no_cbanks = cb_pc() - 2;

    cb_emit8(Z80_PUSH_AF); /* save num_cbanks */
    /* Query Extended BIOS mapper ($FFCA, DE = $0402) */
    cb_emit8_16(Z80_LD_DE_NN, 0x0402);
    cb_emit8(Z80_XOR_A);
    cb_emit8_16(Z80_CALL, MSX_EXTBIO);
    cb_emit8(Z80_OR_A);
    cb_emit8_16(Z80_JP_Z, err_map_addr);
    cb_emit8(Z80_LD_A_B);
    cb_emit8_16(Z80_LD_NN_A, MSX16_MAP_SLOT);

    /* Copy ALL_SEG (+0), FRE_SEG (+3), PUT_P2 (+0x24) and call GET_P2 (+0x27) */
    cb_emit8(Z80_PUSH_HL);
    cb_emit8_16(Z80_LD_DE_NN, MSX16_ALL_SEG);
    cb_emit8_16(Z80_LD_BC_NN, 6);
    cb_emit8_8(Z80_PFX_ED, Z80_ED_LDIR);
    cb_emit8(Z80_POP_HL);
    cb_emit8_16(Z80_LD_DE_NN, 0x0024);
    cb_emit8(Z80_ADD_HL_DE);
    cb_emit8_16(Z80_LD_DE_NN, MSX16_PUT_P2);
    cb_emit8_16(Z80_LD_BC_NN, 3);
    cb_emit8_8(Z80_PFX_ED, Z80_ED_LDIR); /* HL now at GET_P2 (+0x27) */
    cb_emit8_16(Z80_CALL, jp_hl_addr);
    cb_emit8_16(Z80_LD_NN_A, MSX16_ORIG_P2);

    /* Inline vs. streaming .BIN mode (patched by msx16_write) */
    cb_emit8(Z80_LD_A_N);
    msx16_mode_pc = (u16)cb_pc();
    cb_emit8(0);
    cb_emit8_16(Z80_LD_NN_A, MSX16_LOADER_MODE);
    cb_emit8(Z80_OR_A);
    cb_emit8_16(Z80_JP_Z, 0x0000);
    p_inline_mode = cb_pc() - 2;

    /* Streaming mode: locate <dir>\<stem>.BIN via PROGRAM env var using 128B stack buffer */
    cb_emit8_16(Z80_LD_HL_NN, (u16)-128);
    cb_emit8(Z80_ADD_HL_SP);
    cb_emit8(Z80_LD_SP_HL);
    cb_emit8(Z80_EX_DE_HL); /* DE = path_buf */
    cb_emit8(Z80_PUSH_DE);
    cb_emit8_16(Z80_LD_HL_NN, MSX16_PROG_STR);
    cb_emit8_8(Z80_LD_B_N, 124);
    cb_emit8_8(Z80_LD_C_N, 0x6B); /* _GENV */
    cb_emit8_16(Z80_CALL, MSX_BDOS);
    cb_emit8(Z80_POP_HL); /* HL = path_buf */
    cb_emit8(Z80_PUSH_HL);
    cb_emit8(Z80_LD_A_MHL);
    cb_emit8(Z80_OR_A);
    cb_emit8(Z80_JR_Z);
    p_try_fb = cb_pc();
    cb_emit8(0);
    p_scan_lp = cb_pc();
    cb_emit8(Z80_LD_A_MHL);
    cb_emit8(Z80_OR_A);
    cb_emit8_8(Z80_JR_Z, 3);
    cb_emit8(Z80_INC_HL);
    cb_emit8_8(Z80_JR, (u8)(p_scan_lp - (cb_pc() + 2)));
    cb_emit8(Z80_DEC_HL);
    cb_emit8(Z80_DEC_HL);
    cb_emit8(Z80_DEC_HL);
    cb_emit8(Z80_DEC_HL);
    cb_emit8(Z80_LD_A_MHL);
    cb_emit8_8(Z80_CP_N, '.');
    cb_emit8(Z80_JR_NZ);
    p_scan_dot = cb_pc();
    cb_emit8(0);
    cb_emit8(Z80_INC_HL);
    cb_emit8_8(Z80_LD_MHL_N, 'B');
    cb_emit8(Z80_INC_HL);
    cb_emit8_8(Z80_LD_MHL_N, 'I');
    cb_emit8(Z80_INC_HL);
    cb_emit8_8(Z80_LD_MHL_N, 'N');
    cb_emit8(Z80_POP_DE); /* DE = path_buf */
    cb_emit8_8(Z80_LD_A_N, 1); /* read-only */
    cb_emit8_8(Z80_LD_C_N, 0x43); /* _OPEN */
    cb_emit8_16(Z80_CALL, MSX_BDOS);
    cb_emit8(Z80_OR_A);
    cb_emit8(Z80_JR_Z);
    p_open_ok = cb_pc();
    cb_emit8(0);
    cb_emit8(Z80_PUSH_DE); /* balance stack for fallback path */
    cb_patch_locally8(p_try_fb, (u8)(cb_pc() - (p_try_fb + 1)));
    cb_patch_locally8(p_scan_dot, (u8)(cb_pc() - (p_scan_dot + 1)));
    cb_emit8(Z80_POP_DE);
    cb_emit8_16(Z80_LD_DE_NN, MSX16_BIN_NAME);
    cb_emit8_8(Z80_LD_A_N, 1);
    cb_emit8_8(Z80_LD_C_N, 0x43);
    cb_emit8_16(Z80_CALL, MSX_BDOS);
    cb_emit8(Z80_OR_A);
    cb_emit8_16(Z80_JP_NZ, err_bin_addr);
    cb_patch_locally8(p_open_ok, (u8)(cb_pc() - (p_open_ok + 1)));
    cb_emit8(Z80_LD_A_B);
    cb_emit8_16(Z80_LD_NN_A, MSX16_LOADER_FH);
    cb_emit8_16(Z80_LD_HL_NN, 128);
    cb_emit8(Z80_ADD_HL_SP);
    cb_emit8(Z80_LD_SP_HL);
    cb_emit8(Z80_JR);
    {
        size_t p_after_inline = cb_pc();
        cb_emit8(0);
        cb_patch_globally16(p_inline_mode, (u16)cb_cur_addr());
        cb_emit8(Z80_LD_HL_NN);
        msx16_tpa_start_pc = (u16)cb_pc();
        cb_emit16(0x0000);
        cb_emit8_16(Z80_LD_NN_HL, MSX16_TPA_PTR);
        cb_patch_locally8(p_after_inline, (u8)(cb_pc() - (p_after_inline + 1)));
    }

    /* Allocate and load each 16 KB code bank into Page 2 ($8000..$BFFF) */
    cb_emit8(Z80_POP_AF); /* num_cbanks */
    cb_emit8_16(Z80_LD_HL_NN, MSX16_CODE_TBL + 1);
    p_cb_loop = cb_pc();
    cb_emit8(Z80_PUSH_AF);
    cb_emit8(Z80_PUSH_HL);
    cb_emit8(Z80_XOR_A);
    cb_emit8(Z80_LD_B_A);
    cb_emit8_16(Z80_CALL, MSX16_ALL_SEG);
    cb_emit8_16(Z80_JP_C, err_oom_addr);
    cb_emit8(Z80_POP_HL);
    cb_emit8(Z80_LD_MHL_A);
    cb_emit8(Z80_INC_HL);
    cb_emit8(Z80_PUSH_HL);
    cb_emit8_16(Z80_LD_HL_NN, MSX16_NUM_ALLOC);
    cb_emit8(Z80_INC_MHL);
    cb_emit8_16(Z80_CALL, MSX16_PUT_P2);
    cb_emit8_16(Z80_LD_DE_NN, MSX16_TMP16);
    cb_emit8_16(Z80_LD_BC_NN, 2);
    cb_emit8_16(Z80_CALL, read_stream_addr);
    cb_emit8_16(Z80_JP_C, err_bin_addr);
    cb_emit8_16(Z80_LD_HL_MNN, MSX16_TMP16);
    cb_emit8(Z80_LD_B_H);
    cb_emit8(Z80_LD_C_L);
    cb_emit8_16(Z80_LD_DE_NN, MSX16_WIN_CODE);
    cb_emit8_16(Z80_CALL, read_stream_addr);
    cb_emit8_16(Z80_JP_C, err_bin_addr);
    cb_emit8(Z80_POP_HL);
    cb_emit8(Z80_POP_AF);
    cb_emit8(Z80_DEC_A);
    cb_emit8_8(Z80_JR_NZ, (u8)(p_cb_loop - (cb_pc() + 2)));

    /* Close .BIN handle if streaming */
    cb_emit8_16(Z80_LD_A_MNN, MSX16_LOADER_MODE);
    cb_emit8(Z80_OR_A);
    cb_emit8(Z80_JR_Z);
    p_no_close = cb_pc();
    cb_emit8(0);
    cb_emit8_16(Z80_LD_A_MNN, MSX16_LOADER_FH);
    cb_emit8(Z80_LD_B_A);
    cb_emit8_8(Z80_LD_C_N, 0x45);
    cb_emit8_16(Z80_CALL, MSX_BDOS);
    cb_emit8(Z80_XOR_A);
    cb_emit8_16(Z80_LD_NN_A, MSX16_LOADER_MODE);
    cb_patch_locally8(p_no_close, (u8)(cb_pc() - (p_no_close + 1)));

    cb_patch_globally16(p_no_cbanks, (u16)cb_cur_addr());

    /* Zero BSS (reclaims inline packed code banks if any) */
    cb_emit8(Z80_LD_HL_NN);
    msx16_bss_addr_pc = (u16)cb_pc();
    cb_emit16(0x0000);
    cb_emit8(Z80_LD_BC_NN);
    msx16_bss_sz_pc = (u16)cb_pc();
    cb_emit16(0x0000);
    cb_emit8_16(Z80_CALL, zero_hl_bc_addr);

    /* Read Main ROM $002B (PAL 50 Hz) and $002D (turboR R800 DRAM) */
    cb_emit8_16(Z80_LD_A_MNN, MSX_EXPTBL);
    cb_emit8_16(Z80_LD_HL_NN, 0x002B);
    cb_emit8_16(Z80_CALL, MSX_RDSLT);
    cb_emit8(Z80_EI);
    cb_emit8_8(Z80_AND_N, 0x80);
    cb_emit8_16(Z80_LD_NN_A, MSX16_VDP_IS_PAL);

    cb_emit8_16(Z80_LD_A_MNN, MSX_EXPTBL);
    cb_emit8_16(Z80_LD_HL_NN, 0x002D);
    cb_emit8_16(Z80_CALL, MSX_RDSLT);
    cb_emit8(Z80_EI);
    cb_emit8_8(Z80_CP_N, 3);
    cb_emit8(Z80_JR_C);
    p_not_tr = cb_pc();
    cb_emit8(0);
    msx_ld_iy_mnn(MSX_EXPTBL - 1);
    msx_ld_ix_nn(MSX_GETCPU);
    cb_emit8_16(Z80_CALL, MSX_CALSLT);
    cb_emit8(Z80_EI);
    cb_emit8_16(Z80_LD_NN_A, MSX16_OLD_CPU);
    cb_emit8_8(Z80_CP_N, 2);
    cb_emit8(Z80_JR_Z);
    p_skip_chgcpu = cb_pc();
    cb_emit8(0);
    cb_emit8_8(Z80_LD_A_N, 0x82); /* R800 DRAM mode */
    msx_ld_iy_mnn(MSX_EXPTBL - 1);
    msx_ld_ix_nn(MSX_CHGCPU);
    cb_emit8_16(Z80_CALL, MSX_CALSLT);
    cb_emit8(Z80_EI);
    cb_patch_locally8(p_not_tr, (u8)(cb_pc() - (p_not_tr + 1)));
    cb_patch_locally8(p_skip_chgcpu, (u8)(cb_pc() - (p_skip_chgcpu + 1)));

    /* Map main's code bank if banked, then CALL main */
    cb_emit8(Z80_LD_A_N);
    msx16_main_bank_pc = (u16)cb_pc();
    cb_emit8(0x00);
    cb_emit8(Z80_OR_A);
    cb_emit8(Z80_JR_Z);
    p_skip_main = cb_pc();
    cb_emit8(0);
    cb_emit8_16(Z80_CALL, map_bank_addr);
    cb_patch_locally8(p_skip_main, (u8)(cb_pc() - (p_skip_main + 1)));

    cb_emit8(Z80_CALL);
    msx16_main_call_pc = (u16)cb_pc();
    cb_emit16(0x0000);
    cb_emit8(Z80_JP);
    msx16_after_main_jp_pc = (u16)cb_pc();
    cb_emit16(0x0000);

    msx16_no_out_exit_addr = (u16)cb_cur_addr();
    cb_emit8_16(Z80_LD_BC_NN, 0x0000);
    cb_emit8_16(Z80_JP, MSX16_EXIT_VEC);

    msx16_pop_exit_addr = (u16)cb_cur_addr();
    cb_emit8(Z80_POP_BC);
    cb_emit8_16(Z80_JP, MSX16_EXIT_VEC);

    be_z80_set_trampoline(bank_call_addr);
}

static void msx16_end(int main_idx) {
    const FnSig *sig = ir4_fn_sig(main_idx);
    if (sig->in_cnt != 0 || sig->out_cnt > 1 ||
        (sig->out_cnt == 1 && FN_OUT_TYPE(sig, 0) != TY_W)) {
        fprintf(stderr, "-t msx2 requires 'main' with 0 inputs and at most 1 ':i' output\n");
        exit(1);
    }
    cb_patch_globally8(msx16_main_bank_pc, (u8)sig->bank);
    cb_patch_globally16(msx16_main_call_pc, (u16)sig->addr);
    cb_patch_globally16(msx16_after_main_jp_pc,
                        (sig->out_cnt == 1) ? msx16_pop_exit_addr : msx16_no_out_exit_addr);
}

static int msx16_write_cbanks(FILE *fp, size_t num_banks) {
    static u8 chunk_buf[16384];
    size_t b;
    u8 len_b[2];
    for (b = 1; b < num_banks; b++) {
        BankDesc bd = cb_get_bank((u16)b);
        if (bd.len > MSX16_WIN_SIZE)
            ir4_die("MSX2 16-bit code bank exceeds 16 KB Page 2 window");
        cb_put_le16(len_b, (u16)bd.len);
        if (fwrite(len_b, 1, 2, fp) != 2)
            return 0;
        if (bd.len > 0) {
            cb_read_code(chunk_buf, bd.start_pc, bd.len);
            if (fwrite(chunk_buf, 1, bd.len, fp) != bd.len)
                return 0;
        }
    }
    return 1;
}

static int msx16_write(FILE *fp, size_t base) {
    static u8 b0_buf[32768];
    BankDesc b0 = cb_get_bank(0);
    size_t init_sz = cb_init_data_size();
    size_t total_data_sz = cb_data_size();
    size_t bss_sz = (total_data_sz > init_sz) ? (total_data_sz - init_sz) : 0;
    size_t flat_len = b0.len + init_sz;
    size_t total_flat = flat_len + bss_sz;
    size_t num_banks = cb_bank_count();
    const u8 *init_ptr = cb_init_data();
    size_t cbanks_sz = 0;
    int streaming = 0;
    size_t b;

    if (base != MSX16_BASE)
        ir4_die("msx2 requires base address 0x0100");
    if (MSX16_BASE + total_flat > MSX16_FLAT_TOP) {
        char err[160];
        sprintf(err, "MSX2 16-bit Bank 0 + data + BSS (%lu bytes) exceeds 0x%04X Pages 0+1 limit",
                (unsigned long)total_flat, (unsigned)(MSX16_FLAT_TOP - MSX16_BASE));
        ir4_die(err);
    }
    if (num_banks > MSX16_MAX_CBANKS)
        ir4_die("MSX2 16-bit banked code exceeds 127 x 16 KB code bank limit");

    for (b = 1; b < num_banks; b++)
        cbanks_sz += 2 + cb_get_bank((u16)b).len;
    if (num_banks > 1 && MSX16_BASE + flat_len + cbanks_sz > MSX16_FLAT_TOP)
        streaming = 1;

    cb_patch_globally8(msx16_num_cbanks_pc, (u8)(num_banks > 0 ? num_banks - 1 : 0));
    cb_patch_globally8(msx16_mode_pc, (u8)streaming);
    cb_patch_globally16(msx16_tpa_start_pc, (u16)(MSX16_BASE + flat_len));
    cb_patch_globally16(msx16_bss_addr_pc, (u16)(MSX16_BASE + flat_len));
    cb_patch_globally16(msx16_bss_sz_pc, (u16)bss_sz);

    if (streaming) {
        char bin_path[512];
        char bin_name[32];
        FILE *bin_fp;
        size_t i;
        msx2_build_bin_paths(msx2_out_path, bin_path, sizeof(bin_path), bin_name, sizeof(bin_name));
        for (i = 0; i < 15 && bin_name[i] != '\0'; i++)
            cb_patch_globally8((size_t)(MSX16_BIN_NAME - MSX16_BASE + i), (u8)bin_name[i]);
        cb_patch_globally8((size_t)(MSX16_BIN_NAME - MSX16_BASE + i), 0);
        bin_fp = fopen(bin_path, "wb");
        if (!bin_fp)
            return 0;
        if (!msx16_write_cbanks(bin_fp, num_banks) || fclose(bin_fp) != 0)
            return 0;
    }

    if (b0.len > 0) {
        cb_read_code(b0_buf, b0.start_pc, b0.len);
        if (fwrite(b0_buf, 1, b0.len, fp) != b0.len)
            return 0;
    }
    if (init_sz > 0 && init_ptr && fwrite(init_ptr, 1, init_sz, fp) != init_sz)
        return 0;
    if (!streaming && num_banks > 1) {
        if (!msx16_write_cbanks(fp, num_banks))
            return 0;
    }
    return 1;
}

const Platform plat_z80_msx2 = {"--msx2", &be_z80, MSX16_BASE, "msx2", 1,
                                msx16_begin, msx16_end, msx16_write, "com"};
#endif /* IR4_TARGET_MSX2 */
