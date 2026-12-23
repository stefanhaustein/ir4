/* cpm.c - CP/M .COM startup & BDOS exit/print stub for Z80 */
#include "codebuf.h"
#include "frontend.h"
#include "backend/z80.h"

#define CPM_BDOS 0x0005
#define CPM_OVL_BASE 0xA400
#define CPM_OVL_SIZE 0x3400
#define CPM_OVL_MAX_BANKS 128

#define Z80_INC_A 0x3C
#define Z80_LD_C_A 0x4F
#define Z80_LD_MDE_A 0x12
#define Z80_INC_DE 0x13
#define Z80_DEC_BC 0x0B
#define Z80_CP_MHL 0xBE
#define Z80_RET_Z 0xC8

static void cpm_emit_ed(u8 op) {
    cb_emit8(0xED);
    cb_emit8(op);
}

static void cpm_emit_print_i16(u16 exit_addr) {
    u16 pos_patch;
    u16 print_u16_addr;
    u16 div10_addr;

    cb_emit8(Z80_POP_HL);

    /* If HL < 0, print '-' and negate HL */
    cb_emit8(Z80_LD_A_H);
    cb_emit8(Z80_OR_A);
    cb_emit8(Z80_JP_P);
    pos_patch = cb_pc();
    cb_emit16(0x0000);

    cb_emit8(Z80_PUSH_HL);
    cb_emit8_8(Z80_LD_C_N, 2);
    cb_emit8_8(Z80_LD_E_N, '-');
    cb_emit8_16(Z80_CALL, CPM_BDOS);
    cb_emit8(Z80_POP_HL);
    cb_emit8(Z80_XOR_A);
    cb_emit8(Z80_SUB_L);
    cb_emit8(Z80_LD_L_A);
    cb_emit8(Z80_SBC_A_A);
    cb_emit8(Z80_SUB_H);
    cb_emit8(Z80_LD_H_A);

    cb_patch_globally16(pos_patch, cb_cur_addr());

    cb_emit8(Z80_CALL);
    pos_patch = cb_pc();
    cb_emit16(0x0000);

    cb_emit8_8(Z80_LD_C_N, 2);
    cb_emit8_8(Z80_LD_E_N, '\r');
    cb_emit8_16(Z80_CALL, CPM_BDOS);
    cb_emit8_8(Z80_LD_C_N, 2);
    cb_emit8_8(Z80_LD_E_N, '\n');
    cb_emit8_16(Z80_CALL, CPM_BDOS);

    if (exit_addr != 0) {
        cb_emit8_16(Z80_JP, exit_addr);
    } else {
        cb_emit8_8(Z80_LD_C_N, 0);
        cb_emit8_16(Z80_JP, CPM_BDOS);
    }

    print_u16_addr = cb_cur_addr();
    cb_patch_globally16(pos_patch, print_u16_addr);

    /* div10 is placed right after print_u16 */
    cb_emit8(Z80_CALL);
    pos_patch = cb_pc();
    cb_emit16(0x0000);
    cb_emit8(Z80_PUSH_AF);
    cb_emit8(Z80_LD_A_H);
    cb_emit8(Z80_OR_L);
    cb_emit8_8(Z80_JR_Z, 3);
    cb_emit8_16(Z80_CALL, print_u16_addr);
    cb_emit8(Z80_POP_AF);
    cb_emit8_8(Z80_ADD_A_N, '0');
    cb_emit8(Z80_LD_E_A);
    cb_emit8_8(Z80_LD_C_N, 2);
    cb_emit8_16(Z80_JP, CPM_BDOS);

    div10_addr = cb_cur_addr();
    cb_patch_globally16(pos_patch, div10_addr);

    /* div10: HL = HL / 10, A = HL % 10 */
    cb_emit8_8(Z80_LD_B_N, 16);
    cb_emit8(Z80_XOR_A);
    cb_emit8(Z80_ADD_HL_HL);
    cb_emit8(Z80_RLA);
    cb_emit8_8(Z80_CP_N, 10);
    cb_emit8_8(Z80_JR_C, 3);
    cb_emit8_8(Z80_SUB_N, 10);
    cb_emit8(Z80_INC_L);
    cb_emit8_8(Z80_DJNZ, (u8)-11);
    cb_emit8(Z80_RET);
}

static void cpm_begin(size_t base) {
    (void)base;
    /* Reserve initial JP 0x0000 at 0x0100; patched by cpm_end() */
    cb_emit8_16(Z80_JP, 0x0000);
}

static void cpm_end(int main_idx) {
    const FnSig *sig = ir4_fn_sig(main_idx);
    u16 entry_addr = cb_cur_addr();

    if (sig->in_cnt != 0 || sig->out_cnt > 1) {
        fprintf(stderr, "--cpm requires 'main' with 0 inputs and at most 1 output\n");
        exit(1);
    }

    cb_patch_globally16(1, entry_addr);
    be_z80_emit_zero_bss();
    cb_emit8_16(Z80_CALL, sig->addr);

    if (sig->out_cnt == 1) {
        cpm_emit_print_i16(0);
    } else {
        /* BDOS function 0: system reset / exit */
        cb_emit8_8(Z80_LD_C_N, 0);
        cb_emit8_16(Z80_JP, CPM_BDOS);
    }
}

static const char *ovl_out_path = NULL;
static u16 ovl_fcb_pc = 0;
static u16 ovl_dir_pc = 0;
static u16 ovl_bss_sz_pc = 0;
static u16 ovl_bss_addr_pc = 0;
static u16 ovl_has_ovl_pc = 0;
static u16 ovl_main_call_pc = 0;
static u16 ovl_after_main_jp_pc = 0;
static u16 ovl_exit_addr = 0;
static u16 ovl_print_exit_addr = 0;

void cpm_ovl_set_out_path(const char *path) { ovl_out_path = path; }

static void cpm_ovl_begin(size_t base) {
    u16 ovl_cur_bank_addr;
    u16 ovl_ret_tmp_addr;
    u16 ovl_target_addr;
    u16 ovl_rsp_addr;
    u16 ovl_rstack_addr;
    u16 ovl_fcb_addr;
    u16 ovl_dir_addr;
    u16 ovl_err_msg_addr;
    u16 ovl_stk_msg_addr;
    u16 ovl_load_addr;
    u16 ovl_call_addr;
    u16 ovl_ret_addr;
    u16 ovl_entry_addr;
    u16 loop_pc;
    u16 p_jr_loaded;
    u16 p_jr_ret1;
    u16 p_jr_ret2;
    u16 p_jr_stk_ok1;
    u16 p_jr_stk_ovf1;
    u16 p_jr_stk_ovf2;
    u16 p_jr_skip_bss1;
    u16 p_jr_skip_bss2;
    u16 p_jr_skip_open;
    u16 p_jr_open_ok;
    size_t i;
    const char *err_msg = "Missing .OVL\r\n$";
    const char *stk_msg = "OVL stack overflow\r\n$";

    (void)base;
    cb_set_bank_config(CPM_OVL_BASE, CPM_OVL_SIZE);

    /* 0x0100: JP ovl_entry_addr (patched below) */
    cb_emit8_16(Z80_JP, 0x0000);

    /* Resident state & buffers in bank 0 */
    ovl_cur_bank_addr = (u16)cb_cur_addr();
    cb_emit8(0);
    ovl_ret_tmp_addr = (u16)cb_cur_addr();
    cb_emit16(0);
    ovl_target_addr = (u16)cb_cur_addr();
    cb_emit16(0);
    ovl_rsp_addr = (u16)cb_cur_addr();
    cb_emit16(0); /* patched to ovl_rstack_addr */
    ovl_rstack_addr = (u16)cb_cur_addr();
    cb_patch_globally16(ovl_rsp_addr - 0x0100, ovl_rstack_addr);
    for (i = 0; i < 64 * 3; i++)
        cb_emit8(0);

    ovl_fcb_pc = (u16)cb_pc();
    ovl_fcb_addr = (u16)cb_cur_addr();
    for (i = 0; i < 36; i++)
        cb_emit8(0);

    ovl_dir_pc = (u16)cb_pc();
    ovl_dir_addr = (u16)cb_cur_addr();
    for (i = 0; i < CPM_OVL_MAX_BANKS * 4; i++)
        cb_emit8(0);

    ovl_err_msg_addr = (u16)cb_cur_addr();
    for (i = 0; err_msg[i] != '\0'; i++)
        cb_emit8((u8)err_msg[i]);

    ovl_stk_msg_addr = (u16)cb_cur_addr();
    for (i = 0; stk_msg[i] != '\0'; i++)
        cb_emit8((u8)stk_msg[i]);

    /* ovl_load(A = bank): loads overlay bank into CPM_OVL_BASE */
    ovl_load_addr = (u16)cb_cur_addr();
    cb_emit8(Z80_OR_A);
    cb_emit8(Z80_RET_Z);
    cb_emit8(Z80_DEC_A);
    cb_emit8(Z80_LD_L_A);
    cb_emit8_8(Z80_LD_H_N, 0);
    cb_emit8(Z80_ADD_HL_HL);
    cb_emit8(Z80_ADD_HL_HL);
    cb_emit8_16(Z80_LD_DE_NN, ovl_dir_addr);
    cb_emit8(Z80_ADD_HL_DE);
    cb_emit8(Z80_LD_E_MHL);
    cb_emit8(Z80_INC_HL);
    cb_emit8(Z80_LD_D_MHL);
    cb_emit8(Z80_INC_HL);
    cb_emit8(Z80_LD_C_MHL);
    cb_emit8(Z80_INC_HL);
    cb_emit8(Z80_LD_B_MHL);
    cb_emit8(Z80_LD_A_B);
    cb_emit8(Z80_OR_C);
    cb_emit8(Z80_RET_Z);
    cb_emit8(Z80_EX_DE_HL);
    cb_emit8_16(Z80_LD_NN_HL, (u16)(ovl_fcb_addr + 33));
    cb_emit8(Z80_XOR_A);
    cb_emit8_16(Z80_LD_NN_A, (u16)(ovl_fcb_addr + 35));
    cb_emit8_16(Z80_LD_HL_NN, CPM_OVL_BASE);

    loop_pc = (u16)cb_pc();
    cb_emit8(Z80_PUSH_BC);
    cb_emit8(Z80_PUSH_HL);
    cb_emit8(Z80_EX_DE_HL);
    cb_emit8_8(Z80_LD_C_N, 26);
    cb_emit8_16(Z80_CALL, CPM_BDOS);
    cb_emit8_16(Z80_LD_DE_NN, ovl_fcb_addr);
    cb_emit8_8(Z80_LD_C_N, 33);
    cb_emit8_16(Z80_CALL, CPM_BDOS);
    cb_emit8_16(Z80_LD_HL_MNN, (u16)(ovl_fcb_addr + 33));
    cb_emit8(Z80_INC_HL);
    cb_emit8_16(Z80_LD_NN_HL, (u16)(ovl_fcb_addr + 33));
    cb_emit8(Z80_POP_HL);
    cb_emit8_16(Z80_LD_DE_NN, 128);
    cb_emit8(Z80_ADD_HL_DE);
    cb_emit8(Z80_POP_BC);
    cb_emit8(Z80_DEC_BC);
    cb_emit8(Z80_LD_A_B);
    cb_emit8(Z80_OR_C);
    cb_emit8_8(Z80_JR_NZ, (u8)(loop_pc - (cb_pc() + 2)));
    /* Restore CP/M default DMA (0x0080) */
    cb_emit8_16(Z80_LD_DE_NN, 0x0080);
    cb_emit8_8(Z80_LD_C_N, 26);
    cb_emit8_16(Z80_CALL, CPM_BDOS);
    cb_emit8(Z80_RET);

    /* __ovl_ret: restore caller bank if needed and return to caller_ret_addr */
    ovl_ret_addr = (u16)cb_cur_addr();
    cb_emit8_16(Z80_LD_HL_MNN, ovl_rsp_addr);
    cb_emit8(Z80_DEC_HL);
    cb_emit8(Z80_LD_D_MHL);
    cb_emit8(Z80_DEC_HL);
    cb_emit8(Z80_LD_E_MHL);
    cb_emit8(Z80_DEC_HL);
    cb_emit8(Z80_LD_A_MHL);
    cb_emit8_16(Z80_LD_NN_HL, ovl_rsp_addr);
    cpm_emit_ed(0x53); /* LD (ovl_ret_tmp), DE */
    cb_emit16(ovl_ret_tmp_addr);
    cb_emit8(Z80_OR_A);
    cb_emit8(Z80_JR_Z);
    p_jr_ret1 = (u16)cb_pc();
    cb_emit8(0);
    cb_emit8_16(Z80_LD_HL_NN, ovl_cur_bank_addr);
    cb_emit8(Z80_CP_MHL);
    cb_emit8(Z80_JR_Z);
    p_jr_ret2 = (u16)cb_pc();
    cb_emit8(0);
    cb_emit8(Z80_LD_MHL_A);
    cb_emit8_16(Z80_CALL, ovl_load_addr);
    cb_patch_locally8(p_jr_ret1, (u8)(cb_pc() - (p_jr_ret1 + 1)));
    cb_patch_locally8(p_jr_ret2, (u8)(cb_pc() - (p_jr_ret2 + 1)));
    cb_emit8_16(Z80_LD_HL_MNN, ovl_ret_tmp_addr);
    cb_emit8(Z80_JP_HL);

    /* __ovl_call: entered via 6-byte veneer (CALL __ovl_call; .db target_bank; .dw target_addr) */
    ovl_call_addr = (u16)cb_cur_addr();
    cb_emit8(Z80_POP_HL);
    cb_emit8(Z80_LD_A_MHL);
    cb_emit8(Z80_INC_HL);
    cb_emit8(Z80_LD_E_MHL);
    cb_emit8(Z80_INC_HL);
    cb_emit8(Z80_LD_D_MHL);
    cb_emit8(Z80_POP_HL);
    cpm_emit_ed(0x53); /* LD (ovl_target), DE */
    cb_emit16(ovl_target_addr);
    cpm_emit_ed(0x5B); /* LD DE, (ovl_rsp) */
    cb_emit16(ovl_rsp_addr);
    cb_emit8(Z80_LD_C_A);
    {
        u16 ovl_rstack_end = (u16)(ovl_rstack_addr + 64 * 3);
        cb_emit8(Z80_LD_A_D);
        cb_emit8_8(Z80_CP_N, (u8)(ovl_rstack_end >> 8));
        cb_emit8(Z80_JR_C);
        p_jr_stk_ok1 = (u16)cb_pc();
        cb_emit8(0);
        cb_emit8(Z80_JR_NZ);
        p_jr_stk_ovf1 = (u16)cb_pc();
        cb_emit8(0);
        cb_emit8(Z80_LD_A_E);
        cb_emit8_8(Z80_CP_N, (u8)(ovl_rstack_end & 0xFF));
        cb_emit8(Z80_JR_NC);
        p_jr_stk_ovf2 = (u16)cb_pc();
        cb_emit8(0);
        cb_patch_locally8(p_jr_stk_ok1, (u8)(cb_pc() - (p_jr_stk_ok1 + 1)));
    }
    cb_emit8_16(Z80_LD_A_MNN, ovl_cur_bank_addr);
    cb_emit8(Z80_LD_MDE_A);
    cb_emit8(Z80_INC_DE);
    cb_emit8(Z80_LD_A_L);
    cb_emit8(Z80_LD_MDE_A);
    cb_emit8(Z80_INC_DE);
    cb_emit8(Z80_LD_A_H);
    cb_emit8(Z80_LD_MDE_A);
    cb_emit8(Z80_INC_DE);
    cpm_emit_ed(0x53); /* LD (ovl_rsp), DE */
    cb_emit16(ovl_rsp_addr);
    cb_emit8(Z80_LD_A_C);
    cb_emit8_16(Z80_LD_HL_NN, ovl_cur_bank_addr);
    cb_emit8(Z80_CP_MHL);
    cb_emit8(Z80_JR_Z);
    p_jr_loaded = (u16)cb_pc();
    cb_emit8(0);
    cb_emit8(Z80_LD_MHL_A);
    cb_emit8_16(Z80_CALL, ovl_load_addr);
    cb_patch_locally8(p_jr_loaded, (u8)(cb_pc() - (p_jr_loaded + 1)));
    cb_emit8_16(Z80_LD_HL_NN, ovl_ret_addr);
    cb_emit8(Z80_PUSH_HL);
    cb_emit8_16(Z80_LD_HL_MNN, ovl_target_addr);
    cb_emit8(Z80_JP_HL);

    cb_patch_locally8(p_jr_stk_ovf1, (u8)(cb_pc() - (p_jr_stk_ovf1 + 1)));
    cb_patch_locally8(p_jr_stk_ovf2, (u8)(cb_pc() - (p_jr_stk_ovf2 + 1)));
    cb_emit8_16(Z80_LD_DE_NN, ovl_stk_msg_addr);
    cb_emit8_8(Z80_LD_C_N, 9);
    cb_emit8_16(Z80_CALL, CPM_BDOS);
    cb_emit8_8(Z80_LD_C_N, 0);
    cb_emit8_16(Z80_JP, CPM_BDOS);

    /* Startup entry stub in bank 0 */
    ovl_entry_addr = (u16)cb_cur_addr();
    cb_patch_globally16(1, ovl_entry_addr);

    /* Zero BSS (patched by cpm_ovl_write) */
    cb_emit8(Z80_LD_BC_NN);
    ovl_bss_sz_pc = (u16)cb_pc();
    cb_emit16(0x0000);
    cb_emit8(Z80_LD_A_B);
    cb_emit8(Z80_OR_C);
    cb_emit8(Z80_JR_Z);
    p_jr_skip_bss1 = (u16)cb_pc();
    cb_emit8(0);
    cb_emit8(Z80_LD_HL_NN);
    ovl_bss_addr_pc = (u16)cb_pc();
    cb_emit16(0x0000);
    cb_emit8_8(Z80_LD_MHL_N, 0x00);
    cb_emit8(Z80_DEC_BC);
    cb_emit8(Z80_LD_A_B);
    cb_emit8(Z80_OR_C);
    cb_emit8(Z80_JR_Z);
    p_jr_skip_bss2 = (u16)cb_pc();
    cb_emit8(0);
    cb_emit8(Z80_LD_D_H);
    cb_emit8(Z80_LD_E_L);
    cb_emit8(Z80_INC_DE);
    cpm_emit_ed(0xB0); /* LDIR */
    cb_patch_locally8(p_jr_skip_bss1, (u8)(cb_pc() - (p_jr_skip_bss1 + 1)));
    cb_patch_locally8(p_jr_skip_bss2, (u8)(cb_pc() - (p_jr_skip_bss2 + 1)));

    /* Open .OVL file if overlays are present */
    cb_emit8(Z80_LD_A_N);
    ovl_has_ovl_pc = (u16)cb_pc();
    cb_emit8(0);
    cb_emit8(Z80_OR_A);
    cb_emit8(Z80_JR_Z);
    p_jr_skip_open = (u16)cb_pc();
    cb_emit8(0);
    cb_emit8_16(Z80_LD_DE_NN, ovl_fcb_addr);
    cb_emit8_8(Z80_LD_C_N, 15);
    cb_emit8_16(Z80_CALL, CPM_BDOS);
    cb_emit8(Z80_INC_A);
    cb_emit8(Z80_JR_NZ);
    p_jr_open_ok = (u16)cb_pc();
    cb_emit8(0);
    cb_emit8_16(Z80_LD_DE_NN, ovl_err_msg_addr);
    cb_emit8_8(Z80_LD_C_N, 9);
    cb_emit8_16(Z80_CALL, CPM_BDOS);
    cb_emit8_8(Z80_LD_C_N, 0);
    cb_emit8_16(Z80_JP, CPM_BDOS);
    cb_patch_locally8(p_jr_skip_open, (u8)(cb_pc() - (p_jr_skip_open + 1)));
    cb_patch_locally8(p_jr_open_ok, (u8)(cb_pc() - (p_jr_open_ok + 1)));

    cb_emit8(Z80_CALL);
    ovl_main_call_pc = (u16)cb_pc();
    cb_emit16(0x0000);
    cb_emit8(Z80_JP);
    ovl_after_main_jp_pc = (u16)cb_pc();
    cb_emit16(0x0000);

    ovl_exit_addr = (u16)cb_cur_addr();
    cb_emit8_8(Z80_LD_C_N, 0);
    cb_emit8_16(Z80_JP, CPM_BDOS);

    ovl_print_exit_addr = (u16)cb_cur_addr();
    cpm_emit_print_i16(ovl_exit_addr);

    be_z80_set_trampoline(ovl_call_addr);
}

static void cpm_ovl_end(int main_idx) {
    const FnSig *sig = ir4_fn_sig(main_idx);
    if (sig->in_cnt != 0 || sig->out_cnt > 1) {
        fprintf(stderr, "--cpm-ovl requires 'main' with 0 inputs and at most 1 output\n");
        exit(1);
    }
    cb_patch_globally16(ovl_main_call_pc, sig->addr);
    cb_patch_globally16(ovl_after_main_jp_pc,
                        (sig->out_cnt == 1) ? ovl_print_exit_addr : ovl_exit_addr);
}

static const char *cpm_last_sep(const char *path) {
    const char *last = NULL;
    const char *p;
    for (p = path; *p; p++) {
        if (*p == '/' || *p == '\\')
            last = p;
    }
    return last;
}

static void cpm_ovl_format_fcb_name(const char *path, u8 *fcb_name) {
    const char *src = path ? path : "OUT";
    const char *sep = cpm_last_sep(src);
    const char *base = sep ? sep + 1 : src;
    const char *dot;
    size_t len, i;

    dot = strrchr(base, '.');
    len = dot ? (size_t)(dot - base) : strlen(base);
    if (len > 8)
        len = 8;
    for (i = 0; i < 8; i++) {
        if (i < len) {
            u8 ch = (u8)base[i];
            if (ch >= 'a' && ch <= 'z')
                ch = (u8)(ch - 'a' + 'A');
            fcb_name[i] = ch;
        } else {
            fcb_name[i] = ' ';
        }
    }
    fcb_name[8] = 'O';
    fcb_name[9] = 'V';
    fcb_name[10] = 'L';
}

static int cpm_ovl_write(FILE *fp, size_t base) {
    BankDesc b0 = cb_get_bank(0);
    size_t data_addr = b0.base + b0.len;
    size_t init_sz = cb_init_data_size();
    size_t bss_sz = cb_data_size() - init_sz;
    size_t bss_addr = data_addr + init_sz;
    size_t num_banks = cb_bank_count();
    const u8 *init_data = cb_init_data();
    u8 fcb_name[11];
    size_t i;

    (void)base;
    if (data_addr + cb_data_size() > CPM_OVL_BASE) {
        char err[128];
        sprintf(err, "CP/M overlay resident code + data exceeds 0x%04X (at 0x%04lX)", CPM_OVL_BASE,
                (unsigned long)(data_addr + cb_data_size()));
        ir4_die(err);
    }
    if (num_banks > 1 && num_banks - 1 > CPM_OVL_MAX_BANKS) {
        char err[128];
        sprintf(err, "CP/M overlay count (%lu) exceeds %d", (unsigned long)(num_banks - 1),
                CPM_OVL_MAX_BANKS);
        ir4_die(err);
    }

    cb_patch_globally16(ovl_bss_sz_pc, (u16)bss_sz);
    cb_patch_globally16(ovl_bss_addr_pc, (u16)bss_addr);

    cpm_ovl_format_fcb_name(ovl_out_path, fcb_name);
    for (i = 0; i < 11; i++) {
        cb_patch_globally8(ovl_fcb_pc + 1 + i, fcb_name[i]);
    }

    if (num_banks > 1) {
        char ovl_path[1024];
        const char *src = ovl_out_path ? ovl_out_path : "out.com";
        const char *slash = cpm_last_sep(src);
        const char *dot = strrchr(src, '.');
        size_t stem_len = (dot && (!slash || dot > slash)) ? (size_t)(dot - src) : strlen(src);
        FILE *ovl_fp;
        u16 start_rec = 0;
        size_t b;

        if (stem_len + 5 > sizeof(ovl_path)) {
            ir4_die("CP/M overlay path too long");
        }
        memcpy(ovl_path, src, stem_len);
        memcpy(ovl_path + stem_len, ".ovl", 5);

        ovl_fp = fopen(ovl_path, "wb");
        if (!ovl_fp) {
            return 0;
        }
        cb_patch_globally8(ovl_has_ovl_pc, 1);

        for (b = 1; b < num_banks; b++) {
            BankDesc bd = cb_get_bank((u16)b);
            u16 rec_cnt;
            size_t pad;
            size_t dir_off;
            if (bd.len > CPM_OVL_SIZE) {
                char err[128];
                fclose(ovl_fp);
                sprintf(err, "CP/M overlay bank %lu (%lu bytes) exceeds 0x%04X byte window",
                        (unsigned long)b, (unsigned long)bd.len, CPM_OVL_SIZE);
                ir4_die(err);
            }
            rec_cnt = (u16)((bd.len + 127) / 128);
            pad = (size_t)rec_cnt * 128 - bd.len;
            dir_off = ovl_dir_pc + (b - 1) * 4;

            cb_patch_globally16(dir_off, start_rec);
            cb_patch_globally16(dir_off + 2, rec_cnt);
            for (i = 0; i < bd.len; i++) {
                if (fputc(cb_read_u8(bd.start_pc + i), ovl_fp) == EOF) {
                    fclose(ovl_fp);
                    return 0;
                }
            }
            for (i = 0; i < pad; i++) {
                if (fputc(0, ovl_fp) == EOF) {
                    fclose(ovl_fp);
                    return 0;
                }
            }
            start_rec = (u16)(start_rec + rec_cnt);
        }
        if (fclose(ovl_fp) != 0) {
            return 0;
        }
    }

    for (i = 0; i < b0.len; i++) {
        if (fputc(cb_read_u8(b0.start_pc + i), fp) == EOF) {
            return 0;
        }
    }
    if (init_sz > 0 && fwrite(init_data, 1, init_sz, fp) != init_sz) {
        return 0;
    }
    return 1;
}

const Platform plat_z80_cpm = {"--cpm", &be_z80, 0x0100, "cpm", 1, cpm_begin, cpm_end, NULL, NULL, "com"};
const Platform plat_z80_cpm_ovl = {"--cpm-ovl", &be_z80,       0x0100,        "cpm", 1,
                                   cpm_ovl_begin, cpm_ovl_end, cpm_ovl_write, NULL,  "com"};
