/* x16.c - Commander X16 (.prg with 8 KB High RAM code banking at $A000..$BFFF) */
#include "codebuf.h"
#include "frontend.h"
#include "backend/6502.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define X16_RAM_TOP 0x9F00U
#define X16_BANK_BASE 0xA000U
#define X16_BANK_SIZE 8192U
#define X16_GOLDEN_LOADER 0x0600U
#define X16_GOLDEN_LENBUF 0x07FEU
#define X16_EXIT_VEC      0x04FCU /* u16: resident Low RAM sysexit trampoline */
#define X16_SAVED_SP      0x04FEU /* u8: saved BASIC hardware SP for sysexit */

#define X16_MACPTR 0xFF44U
#define X16_SETLFS 0xFFBAU
#define X16_SETNAM 0xFFBDU
#define X16_OPEN 0xFFC0U
#define X16_CLOSE 0xFFC3U
#define X16_CHKIN 0xFFC6U
#define X16_CLRCHN 0xFFCCU
#define X16_CHROUT 0xFFD2U

static const char *x16_out_path = NULL;
static u16 x16_entry_jmp_pc = 0;
static u16 x16_entry_addr = 0;
static u16 x16_bss_lo_pc = 0;
static u16 x16_bss_hi_pc = 0;
static u16 x16_bss_pages_pc = 0;
static u16 x16_bss_rem_pc = 0;
static u16 x16_init_x_pc = 0;
static u16 x16_main_bank_pc = 0;
static u16 x16_main_call_pc = 0;
static u16 x16_after_main_pc = 0;
static u16 x16_print_exit_addr = 0;
static u16 x16_no_out_exit_addr = 0;
static u16 x16_stk_lo_pc = 0;
static u16 x16_stk_hi_pc = 0;

void x16_set_out_path(const char *path) { x16_out_path = path; }

/* Small self-contained 6502 byte emitter for inline unpacker and Golden RAM streaming loader */
typedef struct {
    u8 data[512];
    u16 base;
    size_t len;
} X16Buf;

static void xb_init(X16Buf *b, u16 base) {
    b->base = base;
    b->len = 0;
}

static u16 xb_addr(const X16Buf *b) { return (u16)(b->base + b->len); }

static void xb_u8(X16Buf *b, u8 v) {
    if (b->len >= sizeof(b->data))
        ir4_die("X16 loader buffer overflow");
    b->data[b->len++] = v;
}

static void xb_u16(X16Buf *b, u16 v) {
    xb_u8(b, (u8)(v & 0xFFU));
    xb_u8(b, (u8)((v >> 8) & 0xFFU));
}

static void xb_op8(X16Buf *b, u8 op, u8 arg) {
    xb_u8(b, op);
    xb_u8(b, arg);
}

static void xb_op16(X16Buf *b, u8 op, u16 arg) {
    xb_u8(b, op);
    xb_u16(b, arg);
}

static size_t xb_br_fwd(X16Buf *b, u8 op) {
    size_t pos = b->len;
    xb_op8(b, op, 0);
    return pos;
}

static void xb_patch_br(X16Buf *b, size_t br_pos) {
    int rel = (int)b->len - (int)(br_pos + 2);
    if (rel < -128 || rel > 127)
        ir4_die("X16 loader branch out of range");
    b->data[br_pos + 1] = (u8)(i8)rel;
}

static void xb_br_back(X16Buf *b, u8 op, size_t target_pos) {
    int rel = (int)target_pos - (int)(b->len + 2);
    if (rel < -128 || rel > 127)
        ir4_die("X16 loader back-branch out of range");
    xb_op8(b, op, (u8)(i8)rel);
}

static size_t x16_format_basic_stub(u8 *out, size_t base) {
    char digits[8];
    int len = 0;
    int i;
    u16 next_line;
    size_t pos = 0;

    sprintf(digits, "%u", (unsigned)(base + 12));
    while (digits[len])
        len++;
    if (len != 4) {
        sprintf(digits, "%u", (unsigned)(base + 8 + len));
        len = 0;
        while (digits[len])
            len++;
    }
    next_line = (u16)(base + 6 + len);

    cb_put_le16(&out[pos], next_line);
    pos += 2;
    cb_put_le16(&out[pos], 10);
    pos += 2;
    out[pos++] = 0x9E; /* BASIC SYS token */
    for (i = 0; i < len; i++)
        out[pos++] = (u8)digits[i];
    out[pos++] = 0x00;
    out[pos++] = 0x00;
    out[pos++] = 0x00;
    return pos;
}

static void x16_begin(size_t base) {
    u8 stub[16];
    size_t stub_len;
    size_t i;
    u16 bank_call_addr;
    u16 bc_patch_lo, bc_patch_hi, bc_jsr_addr;
    u16 p_skip_pg, p_skip_rem, loop_pc;
    u16 p_print1, p_print2, print_u16_addr, p_pos_br;
    u16 sysexit_lo_pc, sysexit_hi_pc, sysexit_addr;
    u8 zp_stk;

    cb_set_bank_config(X16_BANK_BASE, X16_BANK_SIZE);
    be_6502_set_ram_top(X16_RAM_TOP);
    be_6502_set_default_zp(0x7C);
    be_6502_set_default_stack_zp(0x22, 0x5A);

    x16_stk_lo_pc = 0;
    x16_stk_hi_pc = 0;

    /* 10 SYS <base + stub_len> followed by JMP x16_entry_addr */
    stub_len = x16_format_basic_stub(stub, base);
    for (i = 0; i < stub_len; i++)
        cb_emit8(stub[i]);
    cb_emit8(M6502_JMP);
    x16_entry_jmp_pc = (u16)cb_pc();
    cb_emit16(0x0000);

    /* Low-RAM __bank_call trampoline: entered via 6-byte veneer
     * (JSR __bank_call; .byte bank; .word addr) with caller return PC on S.
     * Switches $00 (High RAM bank at $A000..$BFFF), preserving X (data stack ptr). */
    bank_call_addr = (u16)cb_cur_addr();
    cb_emit8(M6502_PLA);
    cb_emit8_8(M6502_STA_ZP, 0x02);
    cb_emit8(M6502_PLA);
    cb_emit8_8(M6502_STA_ZP, 0x03);
    cb_emit8_8(M6502_LDA_ZP, 0x00);
    cb_emit8(M6502_PHA);
    cb_emit8_8(M6502_LDY_IMM, 0x03);
    cb_emit8_8(M6502_LDA_INDY, 0x02);
    cb_emit8(M6502_STA_ABS);
    bc_patch_hi = (u16)cb_pc();
    cb_emit16(0x0000);
    cb_emit8(M6502_DEY);
    cb_emit8_8(M6502_LDA_INDY, 0x02);
    cb_emit8(M6502_STA_ABS);
    bc_patch_lo = (u16)cb_pc();
    cb_emit16(0x0000);
    cb_emit8(M6502_DEY);
    cb_emit8_8(M6502_LDA_INDY, 0x02);
    cb_emit8_8(M6502_STA_ZP, 0x00);
    bc_jsr_addr = (u16)cb_cur_addr();
    cb_emit8_16(M6502_JSR, 0x0000);
    cb_emit8(M6502_PLA);
    cb_emit8_8(M6502_STA_ZP, 0x00);
    cb_emit8(M6502_RTS);
    cb_patch_globally16(bc_patch_lo, (u16)(bc_jsr_addr + 1));
    cb_patch_globally16(bc_patch_hi, (u16)(bc_jsr_addr + 2));
    be_6502_set_trampoline(bank_call_addr);

    /* Resident entry stub in Bank 0 */
    x16_entry_addr = (u16)cb_cur_addr();
    cb_patch_globally16(x16_entry_jmp_pc, x16_entry_addr);
    cb_emit8(M6502_CLD);
    cb_emit8(M6502_TSX);
    cb_emit8_16(M6502_STX_ABS, X16_SAVED_SP);
    cb_emit8(M6502_LDA_IMM);
    sysexit_lo_pc = (u16)cb_pc();
    cb_emit8(0x00);
    cb_emit8_16(M6502_STA_ABS, X16_EXIT_VEC);
    cb_emit8(M6502_LDA_IMM);
    sysexit_hi_pc = (u16)cb_pc();
    cb_emit8(0x00);
    cb_emit8_16(M6502_STA_ABS, (u16)(X16_EXIT_VEC + 1));

    /* Zero BSS (address and length patched in x16_write) */
    cb_emit8(M6502_LDA_IMM);
    x16_bss_lo_pc = (u16)cb_pc();
    cb_emit8(0x00);
    cb_emit8_8(M6502_STA_ZP, 0x02);
    cb_emit8(M6502_LDA_IMM);
    x16_bss_hi_pc = (u16)cb_pc();
    cb_emit8(0x00);
    cb_emit8_8(M6502_STA_ZP, 0x03);
    cb_emit8_8(M6502_LDA_IMM, 0x00);

    cb_emit8(M6502_LDX_IMM);
    x16_bss_pages_pc = (u16)cb_pc();
    cb_emit8(0x00);
    p_skip_pg = (u16)cb_pc();
    cb_emit8_8(M6502_BEQ, 0x00);
    cb_emit8_8(M6502_LDY_IMM, 0x00);
    loop_pc = (u16)cb_pc();
    cb_emit8_8(M6502_STA_INDY, 0x02);
    cb_emit8(M6502_INY);
    cb_emit8_8(M6502_BNE, (u8)(loop_pc - (cb_pc() + 2)));
    cb_emit8_8(M6502_INC_ZP, 0x03);
    cb_emit8(M6502_DEX);
    cb_emit8_8(M6502_BNE, (u8)(loop_pc - (cb_pc() + 2)));
    cb_patch_globally8(p_skip_pg + 1, (u8)(cb_pc() - (p_skip_pg + 2)));

    cb_emit8(M6502_LDX_IMM);
    x16_bss_rem_pc = (u16)cb_pc();
    cb_emit8(0x00);
    p_skip_rem = (u16)cb_pc();
    cb_emit8_8(M6502_BEQ, 0x00);
    cb_emit8_8(M6502_LDY_IMM, 0x00);
    loop_pc = (u16)cb_pc();
    cb_emit8_8(M6502_STA_INDY, 0x02);
    cb_emit8(M6502_INY);
    cb_emit8(M6502_DEX);
    cb_emit8_8(M6502_BNE, (u8)(loop_pc - (cb_pc() + 2)));
    cb_patch_globally8(p_skip_rem + 1, (u8)(cb_pc() - (p_skip_rem + 2)));

    /* Initialize data stack X, switch to main's bank, JSR main, restore $00 = 0 */
    cb_emit8(M6502_LDX_IMM);
    x16_init_x_pc = (u16)cb_pc();
    cb_emit8(be_6502_stack_zp_init_x());
    cb_emit8(M6502_LDA_IMM);
    x16_main_bank_pc = (u16)cb_pc();
    cb_emit8(0x00);
    cb_emit8_8(M6502_STA_ZP, 0x00);
    cb_emit8(M6502_JSR);
    x16_main_call_pc = (u16)cb_pc();
    cb_emit16(0x0000);
    cb_emit8_8(M6502_LDA_IMM, 0x00);
    cb_emit8_8(M6502_STA_ZP, 0x00);
    cb_emit8(M6502_JMP);
    x16_after_main_pc = (u16)cb_pc();
    cb_emit16(0x0000);

    /* Print signed 16-bit return value from data stack, then restore PETSCII */
    x16_print_exit_addr = (u16)cb_cur_addr();
    zp_stk = be_6502_stack_zp_base();
    if (zp_stk != 0) {
        cb_emit8_8(0xB5, zp_stk); /* LDA zp,X */
        cb_emit8_8(M6502_STA_ZP, 0x02);
        cb_emit8_8(0xB5, (u8)(zp_stk + 1)); /* LDA zp+1,X */
        cb_emit8_8(M6502_STA_ZP, 0x03);
    } else {
        cb_emit8(M6502_LDA_ABSX);
        x16_stk_lo_pc = (u16)cb_pc();
        cb_emit16(0x0000);
        cb_emit8_8(M6502_STA_ZP, 0x02);
        cb_emit8(M6502_LDA_ABSX);
        x16_stk_hi_pc = (u16)cb_pc();
        cb_emit16(0x0000);
        cb_emit8_8(M6502_STA_ZP, 0x03);
    }
    cb_emit8(M6502_INX);
    cb_emit8(M6502_INX);

    cb_emit8_8(M6502_LDA_ZP, 0x03);
    p_pos_br = (u16)cb_pc();
    cb_emit8_8(M6502_BPL, 0x00);
    cb_emit8_8(M6502_LDA_IMM, '-');
    cb_emit8_16(M6502_JSR, X16_CHROUT);
    cb_emit8(M6502_SEC);
    cb_emit8_8(M6502_LDA_IMM, 0x00);
    cb_emit8_8(M6502_SBC_ZP, 0x02);
    cb_emit8_8(M6502_STA_ZP, 0x02);
    cb_emit8_8(M6502_LDA_IMM, 0x00);
    cb_emit8_8(M6502_SBC_ZP, 0x03);
    cb_emit8_8(M6502_STA_ZP, 0x03);
    cb_patch_globally8(p_pos_br + 1, (u8)(cb_pc() - (p_pos_br + 2)));

    cb_emit8(M6502_JSR);
    p_print1 = (u16)cb_pc();
    cb_emit16(0x0000);
    cb_emit8_8(M6502_LDA_IMM, 13);
    cb_emit8_16(M6502_JSR, X16_CHROUT);

    /* Restore native PETSCII charset ($8F ISO off, $8E upper/gfx) and return to BASIC */
    x16_no_out_exit_addr = (u16)cb_cur_addr();
    cb_emit8_8(M6502_LDA_IMM, 0x8F);
    cb_emit8_16(M6502_JSR, X16_CHROUT);
    cb_emit8_8(M6502_LDA_IMM, 0x8E);
    cb_emit8_16(M6502_JMP, X16_CHROUT);

    /* Resident sysexit trampoline (called via JMP ($04FC) from any RAM bank) */
    sysexit_addr = (u16)cb_cur_addr();
    cb_patch_globally8(sysexit_lo_pc, (u8)(sysexit_addr & 0xFFU));
    cb_patch_globally8(sysexit_hi_pc, (u8)((sysexit_addr >> 8) & 0xFFU));
    cb_emit8_8(M6502_LDA_IMM, 0x00);
    cb_emit8_8(M6502_STA_ZP, 0x00);
    cb_emit8_16(M6502_LDX_ABS, X16_SAVED_SP);
    cb_emit8(M6502_TXS);
    cb_emit8_16(M6502_JMP, x16_no_out_exit_addr);

    /* print_u16: unsigned 16-bit ($02/$03) -> decimal via CHROUT */
    print_u16_addr = (u16)cb_cur_addr();
    cb_patch_globally16(p_print1, print_u16_addr);
    cb_emit8_8(M6502_LDA_IMM, 0x00);
    cb_emit8_8(M6502_LDY_IMM, 16);
    loop_pc = (u16)cb_pc();
    cb_emit8_8(M6502_ASL_ZP, 0x02);
    cb_emit8_8(M6502_ROL_ZP, 0x03);
    cb_emit8(M6502_ROL_A);
    cb_emit8_8(M6502_CMP_IMM, 10);
    cb_emit8_8(M6502_BCC, 4);
    cb_emit8_8(M6502_SBC_IMM, 10);
    cb_emit8_8(M6502_INC_ZP, 0x02);
    cb_emit8(M6502_DEY);
    cb_emit8_8(M6502_BNE, (u8)(loop_pc - (cb_pc() + 2)));
    cb_emit8(M6502_PHA);
    cb_emit8_8(M6502_LDA_ZP, 0x02);
    cb_emit8_8(M6502_ORA_ZP, 0x03);
    cb_emit8_8(M6502_BEQ, 3);
    cb_emit8(M6502_JSR);
    p_print2 = (u16)cb_pc();
    cb_emit16(0x0000);
    cb_patch_globally16(p_print2, print_u16_addr);
    cb_emit8(M6502_PLA);
    cb_emit8(M6502_CLC);
    cb_emit8_8(M6502_ADC_IMM, '0');
    cb_emit8_16(M6502_JMP, X16_CHROUT);
}

static void x16_end(int main_idx) {
    const FnSig *sig = ir4_fn_sig(main_idx);
    if (sig->in_cnt != 0 || sig->out_cnt > 1) {
        fprintf(stderr, "--x16 requires 'main' with 0 inputs and at most 1 output\n");
        exit(1);
    }
    cb_patch_globally8(x16_init_x_pc, be_6502_stack_zp_init_x());
    cb_patch_globally8(x16_main_bank_pc, (u8)sig->bank);
    cb_patch_globally16(x16_main_call_pc, (u16)sig->addr);
    cb_patch_globally16(x16_after_main_pc,
                        (sig->out_cnt == 1) ? x16_print_exit_addr : x16_no_out_exit_addr);
}

static void x16_build_bin_paths(const char *prg_path, char *full_buf, size_t full_cap,
                                char *base_buf, size_t base_cap) {
    const char *slash = NULL;
    const char *stem;
    const char *dot = NULL;
    const char *p;
    size_t dir_len = 0;
    size_t stem_len;
    size_t i;

    if (!prg_path || !*prg_path) {
        if (full_cap >= 8)
            strcpy(full_buf, "X16.BIN");
        if (base_cap >= 8)
            strcpy(base_buf, "X16.BIN");
        return;
    }
    for (p = prg_path; *p; p++) {
        if (*p == '/' || *p == '\\')
            slash = p;
    }
    stem = slash ? (slash + 1) : prg_path;
    dir_len = (size_t)(stem - prg_path);
    for (p = stem; *p; p++) {
        if (*p == '.')
            dot = p;
    }
    stem_len = dot ? (size_t)(dot - stem) : strlen(stem);
    if (stem_len == 0)
        stem_len = strlen(stem);
    if (stem_len + 4 >= base_cap)
        stem_len = base_cap - 5;

    for (i = 0; i < stem_len; i++)
        base_buf[i] = (char)toupper((unsigned char)stem[i]);
    memcpy(base_buf + stem_len, ".BIN", 5);

    if (dir_len + strlen(base_buf) + 1 > full_cap)
        ir4_die("x16 sidecar path too long");
    memcpy(full_buf, prg_path, dir_len);
    strcpy(full_buf + dir_len, base_buf);
}

/* Build inline High RAM bank unpacker at pack_addr (runs before BSS zeroing) */
static void x16_build_inline_unpacker(X16Buf *b, u16 pack_addr, u16 jmp_target_addr) {
    size_t p_src_lo, p_src_hi;
    size_t bank_lp_pos, p_done, p_no_inc, p_rem_chk, pg_lp, p_next_bank, rem_lp, p_no_inc2;
    u16 data_addr;

    xb_init(b, pack_addr);

    /* Restore Bank 0 entry JMP target so re-running from BASIC skips unpacker */
    xb_op8(b, M6502_LDA_IMM, (u8)(x16_entry_addr & 0xFFU));
    xb_op16(b, M6502_STA_ABS, jmp_target_addr);
    xb_op8(b, M6502_LDA_IMM, (u8)((x16_entry_addr >> 8) & 0xFFU));
    xb_op16(b, M6502_STA_ABS, (u16)(jmp_target_addr + 1));

    /* $02/$03 = packed bank stream address (patched below), $06 = bank 1 */
    xb_u8(b, M6502_LDA_IMM);
    p_src_lo = b->len;
    xb_u8(b, 0x00);
    xb_op8(b, M6502_STA_ZP, 0x02);
    xb_u8(b, M6502_LDA_IMM);
    p_src_hi = b->len;
    xb_u8(b, 0x00);
    xb_op8(b, M6502_STA_ZP, 0x03);
    xb_op8(b, M6502_LDA_IMM, 0x01);
    xb_op8(b, M6502_STA_ZP, 0x06);

    /* bank_lp: read u16 len -> $04/$05; stop on 0 */
    bank_lp_pos = b->len;
    xb_op8(b, M6502_LDY_IMM, 0x00);
    xb_op8(b, M6502_LDA_INDY, 0x02);
    xb_op8(b, M6502_STA_ZP, 0x04);
    xb_u8(b, M6502_INY);
    xb_op8(b, M6502_LDA_INDY, 0x02);
    xb_op8(b, M6502_STA_ZP, 0x05);
    xb_op8(b, M6502_ORA_ZP, 0x04);
    p_done = xb_br_fwd(b, M6502_BEQ);

    /* src += 2 */
    xb_u8(b, M6502_CLC);
    xb_op8(b, M6502_LDA_ZP, 0x02);
    xb_op8(b, M6502_ADC_IMM, 0x02);
    xb_op8(b, M6502_STA_ZP, 0x02);
    p_no_inc = xb_br_fwd(b, M6502_BCC);
    xb_op8(b, M6502_INC_ZP, 0x03);
    xb_patch_br(b, p_no_inc);

    /* dst ($07/$08) = $A000, $00 = bank ($06) */
    xb_op8(b, M6502_LDA_IMM, 0x00);
    xb_op8(b, M6502_STA_ZP, 0x07);
    xb_op8(b, M6502_LDA_IMM, (u8)(X16_BANK_BASE >> 8));
    xb_op8(b, M6502_STA_ZP, 0x08);
    xb_op8(b, M6502_LDA_ZP, 0x06);
    xb_op8(b, M6502_STA_ZP, 0x00);

    /* Copy $05 full 256-byte pages */
    xb_op8(b, M6502_LDX_ZP, 0x05);
    p_rem_chk = xb_br_fwd(b, M6502_BEQ);
    xb_op8(b, M6502_LDY_IMM, 0x00);
    pg_lp = b->len;
    xb_op8(b, M6502_LDA_INDY, 0x02);
    xb_op8(b, M6502_STA_INDY, 0x07);
    xb_u8(b, M6502_INY);
    xb_br_back(b, M6502_BNE, pg_lp);
    xb_op8(b, M6502_INC_ZP, 0x03);
    xb_op8(b, M6502_INC_ZP, 0x08);
    xb_u8(b, M6502_DEX);
    xb_br_back(b, M6502_BNE, pg_lp);

    /* Copy $04 remaining bytes and advance src by $04 */
    xb_patch_br(b, p_rem_chk);
    xb_op8(b, M6502_LDX_ZP, 0x04);
    p_next_bank = xb_br_fwd(b, M6502_BEQ);
    xb_op8(b, M6502_LDY_IMM, 0x00);
    rem_lp = b->len;
    xb_op8(b, M6502_LDA_INDY, 0x02);
    xb_op8(b, M6502_STA_INDY, 0x07);
    xb_u8(b, M6502_INY);
    xb_u8(b, M6502_DEX);
    xb_br_back(b, M6502_BNE, rem_lp);
    xb_u8(b, M6502_CLC);
    xb_op8(b, M6502_LDA_ZP, 0x02);
    xb_op8(b, M6502_ADC_ZP, 0x04);
    xb_op8(b, M6502_STA_ZP, 0x02);
    p_no_inc2 = xb_br_fwd(b, M6502_BCC);
    xb_op8(b, M6502_INC_ZP, 0x03);
    xb_patch_br(b, p_no_inc2);

    xb_patch_br(b, p_next_bank);
    xb_op8(b, M6502_INC_ZP, 0x06);
    xb_op16(b, M6502_JMP, (u16)(pack_addr + bank_lp_pos));

    /* unpack_done: restore $00 = 0 and jump to resident entry */
    xb_patch_br(b, p_done);
    xb_op8(b, M6502_LDA_IMM, 0x00);
    xb_op8(b, M6502_STA_ZP, 0x00);
    xb_op16(b, M6502_JMP, x16_entry_addr);

    data_addr = xb_addr(b);
    b->data[p_src_lo] = (u8)(data_addr & 0xFFU);
    b->data[p_src_hi] = (u8)((data_addr >> 8) & 0xFFU);
}

/* Build Golden RAM ($0600..$07FD) streaming loader for <STEM>.BIN sidecar */
static void x16_build_golden_loader(X16Buf *b, u16 base, u16 entry_jmp_addr,
                                    const char *bin_name, u8 fname_len) {
    size_t p_name_lo, p_name_hi;
    size_t p_err1, p_err2, p_err3, p_err4, p_err5, p_err6;
    size_t p_r2_call1, p_r2_call2, p_rc_call1, p_rc_call2;
    size_t bank_lp_pos, p_done;
    size_t rc_pos, p_rc_low, p_rc_512, p_rc_call_a, p_rc_call_b, p_rc_ok, p_rc_err, p_rc_eof;
    size_t p_r2_ret, p_rc_call3;
    u16 err_addr, r2_addr, rc_addr, name_addr;
    size_t i;

    xb_init(b, X16_GOLDEN_LOADER);

    /* OPEN LFN=2, DEV=8, SA=2, NAME=bin_name */
    xb_op8(b, M6502_LDA_IMM, 0x02);
    xb_op8(b, M6502_LDX_IMM, 0x08);
    xb_op8(b, M6502_LDY_IMM, 0x02);
    xb_op16(b, M6502_JSR, X16_SETLFS);

    xb_op8(b, M6502_LDA_IMM, fname_len);
    xb_u8(b, M6502_LDX_IMM);
    p_name_lo = b->len;
    xb_u8(b, 0x00);
    xb_u8(b, M6502_LDY_IMM);
    p_name_hi = b->len;
    xb_u8(b, 0x00);
    xb_op16(b, M6502_JSR, X16_SETNAM);

    xb_op16(b, M6502_JSR, X16_OPEN);
    p_err1 = xb_br_fwd(b, M6502_BCS);
    xb_op8(b, M6502_LDX_IMM, 0x02);
    xb_op16(b, M6502_JSR, X16_CHKIN);
    p_err2 = xb_br_fwd(b, M6502_BCS);

    /* Read u16 ram_payload_sz -> $04/$05, then stream into Low RAM at base */
    xb_op8(b, M6502_LDA_IMM, 0x00);
    xb_op8(b, M6502_STA_ZP, 0x00);
    xb_u8(b, M6502_JSR);
    p_r2_call1 = b->len;
    xb_u16(b, 0x0000);
    p_err3 = xb_br_fwd(b, M6502_BCS);
    xb_op8(b, M6502_LDA_IMM, (u8)(base & 0xFFU));
    xb_op8(b, M6502_STA_ZP, 0x02);
    xb_op8(b, M6502_LDA_IMM, (u8)((base >> 8) & 0xFFU));
    xb_op8(b, M6502_STA_ZP, 0x03);
    xb_u8(b, M6502_JSR);
    p_rc_call1 = b->len;
    xb_u16(b, 0x0000);
    p_err4 = xb_br_fwd(b, M6502_BCS);

    /* Stream High RAM banks 1..N into $A000..$BFFF until u16 len == 0 */
    xb_op8(b, M6502_LDA_IMM, 0x01);
    xb_op8(b, M6502_STA_ZP, 0x08);
    bank_lp_pos = b->len;
    xb_op8(b, M6502_LDA_IMM, 0x00);
    xb_op8(b, M6502_STA_ZP, 0x00);
    xb_u8(b, M6502_JSR);
    p_r2_call2 = b->len;
    xb_u16(b, 0x0000);
    p_err5 = xb_br_fwd(b, M6502_BCS);
    xb_op8(b, M6502_LDA_ZP, 0x04);
    xb_op8(b, M6502_ORA_ZP, 0x05);
    p_done = xb_br_fwd(b, M6502_BEQ);

    xb_op8(b, M6502_LDA_ZP, 0x08);
    xb_op8(b, M6502_STA_ZP, 0x00);
    xb_op8(b, M6502_LDA_IMM, 0x00);
    xb_op8(b, M6502_STA_ZP, 0x02);
    xb_op8(b, M6502_LDA_IMM, (u8)(X16_BANK_BASE >> 8));
    xb_op8(b, M6502_STA_ZP, 0x03);
    xb_u8(b, M6502_JSR);
    p_rc_call2 = b->len;
    xb_u16(b, 0x0000);
    p_err6 = xb_br_fwd(b, M6502_BCS);
    xb_op8(b, M6502_INC_ZP, 0x08);
    xb_op16(b, M6502_JMP, (u16)(X16_GOLDEN_LOADER + bank_lp_pos));

    /* load_ok: close file, restore $00 = 0, jump to loaded Bank 0 entry JMP */
    xb_patch_br(b, p_done);
    xb_op16(b, M6502_JSR, X16_CLRCHN);
    xb_op8(b, M6502_LDA_IMM, 0x02);
    xb_op16(b, M6502_JSR, X16_CLOSE);
    xb_op8(b, M6502_LDA_IMM, 0x00);
    xb_op8(b, M6502_STA_ZP, 0x00);
    xb_op16(b, M6502_JMP, entry_jmp_addr);

    /* err_exit */
    err_addr = xb_addr(b);
    (void)err_addr;
    xb_patch_br(b, p_err1);
    xb_patch_br(b, p_err2);
    xb_patch_br(b, p_err3);
    xb_patch_br(b, p_err4);
    xb_patch_br(b, p_err5);
    xb_patch_br(b, p_err6);
    xb_op16(b, M6502_JSR, X16_CLRCHN);
    xb_op8(b, M6502_LDA_IMM, 0x02);
    xb_op16(b, M6502_JSR, X16_CLOSE);
    xb_op8(b, M6502_LDA_IMM, 0x00);
    xb_op8(b, M6502_STA_ZP, 0x00);
    xb_op8(b, M6502_LDA_IMM, '?');
    xb_op16(b, M6502_JMP, X16_CHROUT);

    /* read_2: read u16 length via MACPTR into X16_GOLDEN_LENBUF, return in $04/$05 */
    r2_addr = xb_addr(b);
    xb_op8(b, M6502_LDA_IMM, (u8)(X16_GOLDEN_LENBUF & 0xFFU));
    xb_op8(b, M6502_STA_ZP, 0x02);
    xb_op8(b, M6502_LDA_IMM, (u8)((X16_GOLDEN_LENBUF >> 8) & 0xFFU));
    xb_op8(b, M6502_STA_ZP, 0x03);
    xb_op8(b, M6502_LDA_IMM, 0x02);
    xb_op8(b, M6502_STA_ZP, 0x04);
    xb_op8(b, M6502_LDA_IMM, 0x00);
    xb_op8(b, M6502_STA_ZP, 0x05);
    xb_u8(b, M6502_JSR);
    p_rc_call3 = b->len;
    xb_u16(b, 0x0000);
    p_r2_ret = xb_br_fwd(b, M6502_BCS);
    xb_op16(b, M6502_LDA_ABS, X16_GOLDEN_LENBUF);
    xb_op8(b, M6502_STA_ZP, 0x04);
    xb_op16(b, M6502_LDA_ABS, (u16)(X16_GOLDEN_LENBUF + 1));
    xb_op8(b, M6502_STA_ZP, 0x05);
    xb_u8(b, M6502_CLC);
    xb_patch_br(b, p_r2_ret);
    xb_u8(b, M6502_RTS);

    /* read_chunk: read $04/$05 bytes into ($02/$03) using MACPTR ($FF44).
     * C=0 on success, C=1 on error or premature EOF. */
    rc_pos = b->len;
    rc_addr = xb_addr(b);
    xb_op8(b, M6502_LDA_ZP, 0x05);
    p_rc_low = xb_br_fwd(b, M6502_BEQ);
    xb_op8(b, M6502_CMP_IMM, 0x02);
    p_rc_512 = xb_br_fwd(b, M6502_BCS);
    xb_op8(b, M6502_LDA_IMM, 0xFF); /* 256..511 remaining -> request 255 */
    p_rc_call_a = xb_br_fwd(b, M6502_BNE);
    xb_patch_br(b, p_rc_512);
    xb_op8(b, M6502_LDA_IMM, 0x00); /* >= 512 remaining -> request up to 512 */
    p_rc_call_b = xb_br_fwd(b, M6502_BEQ);
    xb_patch_br(b, p_rc_low);
    xb_op8(b, M6502_LDA_ZP, 0x04);
    p_rc_ok = xb_br_fwd(b, M6502_BEQ);

    xb_patch_br(b, p_rc_call_a);
    xb_patch_br(b, p_rc_call_b);
    xb_op8(b, M6502_LDX_ZP, 0x02);
    xb_op8(b, M6502_LDY_ZP, 0x03);
    xb_u8(b, M6502_CLC);
    xb_op16(b, M6502_JSR, X16_MACPTR);
    p_rc_err = xb_br_fwd(b, M6502_BCS);
    xb_op8(b, M6502_STX_ZP, 0x06);
    xb_op8(b, M6502_STY_ZP, 0x07);
    xb_u8(b, M6502_TXA);
    xb_op8(b, M6502_ORA_ZP, 0x07);
    p_rc_eof = xb_br_fwd(b, M6502_BEQ);

    xb_u8(b, M6502_CLC);
    xb_op8(b, M6502_LDA_ZP, 0x02);
    xb_op8(b, M6502_ADC_ZP, 0x06);
    xb_op8(b, M6502_STA_ZP, 0x02);
    xb_op8(b, M6502_LDA_ZP, 0x03);
    xb_op8(b, M6502_ADC_ZP, 0x07);
    xb_op8(b, M6502_STA_ZP, 0x03);

    xb_u8(b, M6502_SEC);
    xb_op8(b, M6502_LDA_ZP, 0x04);
    xb_op8(b, M6502_SBC_ZP, 0x06);
    xb_op8(b, M6502_STA_ZP, 0x04);
    xb_op8(b, M6502_LDA_ZP, 0x05);
    xb_op8(b, M6502_SBC_ZP, 0x07);
    xb_op8(b, M6502_STA_ZP, 0x05);
    xb_op16(b, M6502_JMP, (u16)(X16_GOLDEN_LOADER + rc_pos));

    xb_patch_br(b, p_rc_ok);
    xb_u8(b, M6502_CLC);
    xb_u8(b, M6502_RTS);
    xb_patch_br(b, p_rc_eof);
    xb_u8(b, M6502_SEC);
    xb_patch_br(b, p_rc_err);
    xb_u8(b, M6502_RTS);

    /* Append bin_name immediately after loader code */
    name_addr = xb_addr(b);
    for (i = 0; i < (size_t)fname_len; i++)
        xb_u8(b, (u8)bin_name[i]);
    if (b->len > (size_t)(X16_GOLDEN_LENBUF - X16_GOLDEN_LOADER))
        ir4_die("X16 streaming loader exceeds Golden RAM ($0600..$07FD)");

    b->data[p_name_lo] = (u8)(name_addr & 0xFFU);
    b->data[p_name_hi] = (u8)((name_addr >> 8) & 0xFFU);
    cb_put_le16(&b->data[p_r2_call1], r2_addr);
    cb_put_le16(&b->data[p_r2_call2], r2_addr);
    cb_put_le16(&b->data[p_rc_call1], rc_addr);
    cb_put_le16(&b->data[p_rc_call2], rc_addr);
    cb_put_le16(&b->data[p_rc_call3], rc_addr);
}

static int x16_write_streaming(FILE *fp, size_t base, const u8 *b0_buf, size_t b0_len,
                               const u8 *init_ptr, size_t init_sz, size_t num_banks) {
    char bin_path[512];
    char bin_name[64];
    FILE *bin_fp;
    u8 hdr[2];
    u8 stub[16];
    size_t stub_len;
    X16Buf boot;
    X16Buf loader;
    u16 boot_addr;
    u16 loader_src;
    size_t lp;
    u8 bank_buf[X16_BANK_SIZE];
    size_t i;
    u8 fname_len;

    x16_build_bin_paths(x16_out_path, bin_path, sizeof(bin_path), bin_name, sizeof(bin_name));
    fname_len = (u8)strlen(bin_name);

    /* Write sidecar <STEM>.BIN: [u16 ram_sz][b0+init] ([u16 bank_len][bank])* [u16 0] */
    bin_fp = fopen(bin_path, "wb");
    if (!bin_fp)
        return 0;
    cb_put_le16(hdr, (u16)(b0_len + init_sz));
    if (fwrite(hdr, 1, 2, bin_fp) != 2 ||
        (b0_len > 0 && fwrite(b0_buf, 1, b0_len, bin_fp) != b0_len) ||
        (init_sz > 0 && fwrite(init_ptr, 1, init_sz, bin_fp) != init_sz)) {
        fclose(bin_fp);
        return 0;
    }
    for (i = 1; i < num_banks; i++) {
        BankDesc bd = cb_get_bank((u16)i);
        cb_put_le16(hdr, (u16)bd.len);
        if (fwrite(hdr, 1, 2, bin_fp) != 2) {
            fclose(bin_fp);
            return 0;
        }
        if (bd.len > 0) {
            cb_read_code(bank_buf, bd.start_pc, bd.len);
            if (fwrite(bank_buf, 1, bd.len, bin_fp) != bd.len) {
                fclose(bin_fp);
                return 0;
            }
        }
    }
    hdr[0] = 0;
    hdr[1] = 0;
    if (fwrite(hdr, 1, 2, bin_fp) != 2 || ferror(bin_fp)) {
        fclose(bin_fp);
        return 0;
    }
    fclose(bin_fp);

    /* Build tiny .prg: BASIC stub + 20-byte Golden RAM copy loop + Golden RAM loader + bin_name */
    stub_len = x16_format_basic_stub(stub, base);
    boot_addr = (u16)(base + stub_len);
    loader_src = (u16)(boot_addr + 20);

    xb_init(&boot, boot_addr);
    xb_op8(&boot, M6502_LDY_IMM, 0x00);
    lp = boot.len;
    xb_op16(&boot, M6502_LDA_ABSY, loader_src);
    xb_op16(&boot, M6502_STA_ABSY, X16_GOLDEN_LOADER);
    xb_op16(&boot, M6502_LDA_ABSY, (u16)(loader_src + 256));
    xb_op16(&boot, M6502_STA_ABSY, (u16)(X16_GOLDEN_LOADER + 256));
    xb_u8(&boot, M6502_INY);
    xb_br_back(&boot, M6502_BNE, lp);
    xb_op16(&boot, M6502_JMP, X16_GOLDEN_LOADER);

    x16_build_golden_loader(&loader, (u16)base, boot_addr, bin_name, fname_len);

    cb_put_le16(hdr, (u16)base);
    if (fwrite(hdr, 1, 2, fp) != 2 || fwrite(stub, 1, stub_len, fp) != stub_len ||
        fwrite(boot.data, 1, boot.len, fp) != boot.len ||
        fwrite(loader.data, 1, loader.len, fp) != loader.len) {
        return 0;
    }
    return ferror(fp) ? 0 : 1;
}

static int x16_write(FILE *fp, size_t base) {
    BankDesc b0 = cb_get_bank(0);
    size_t data_addr = b0.base + b0.len;
    size_t init_sz = cb_init_data_size();
    size_t bss_sz = cb_data_size() - init_sz;
    size_t bss_addr = data_addr + init_sz;
    size_t ram_payload_sz = b0.len + init_sz;
    size_t num_banks = cb_bank_count();
    size_t banks_total = 0;
    size_t i;
    u8 *b0_buf;
    u8 hdr[2];
    u8 bank_buf[X16_BANK_SIZE];

    if (data_addr + cb_data_size() > X16_RAM_TOP) {
        char msg[128];
        sprintf(msg, "X16 Low RAM overflow (Bank 0 + data + BSS exceeds $9EFF: end 0x%04lX)",
                (unsigned long)(data_addr + cb_data_size()));
        ir4_die(msg);
    }
    if (num_banks > 256)
        ir4_die("X16 High RAM exceeds 255 code banks");

    for (i = 1; i < num_banks; i++) {
        BankDesc bd = cb_get_bank((u16)i);
        if (bd.len > X16_BANK_SIZE) {
            char msg[128];
            sprintf(msg, "X16 High RAM code bank %lu exceeded 8192 bytes (%lu bytes)",
                    (unsigned long)i, (unsigned long)bd.len);
            ir4_die(msg);
        }
        banks_total += bd.len;
    }

    /* Patch resident BSS zero loop and optional BSS data-stack address in Bank 0 */
    cb_patch_globally8(x16_bss_lo_pc, (u8)(bss_addr & 0xFFU));
    cb_patch_globally8(x16_bss_hi_pc, (u8)((bss_addr >> 8) & 0xFFU));
    cb_patch_globally8(x16_bss_pages_pc, (u8)((bss_sz >> 8) & 0xFFU));
    cb_patch_globally8(x16_bss_rem_pc, (u8)(bss_sz & 0xFFU));
    if (be_6502_stack_zp_base() == 0 && x16_stk_lo_pc != 0) {
        u16 stk_abs = (u16)(data_addr + be_6502_stack_data_off());
        cb_patch_globally16(x16_stk_lo_pc, stk_abs);
        cb_patch_globally16(x16_stk_hi_pc, (u16)(stk_abs + 1));
    }

    b0_buf = (u8 *)malloc(b0.len ? b0.len : 1);
    if (!b0_buf)
        ir4_die("out of memory in x16_write");
    if (b0.len > 0)
        cb_read_code(b0_buf, b0.start_pc, b0.len);

    /* Case 1: No High RAM code banks -> flat single .prg */
    if (num_banks <= 1) {
        int ok;
        cb_put_le16(hdr, (u16)base);
        ok = (fwrite(hdr, 1, 2, fp) == 2 &&
              (b0.len == 0 || fwrite(b0_buf, 1, b0.len, fp) == b0.len) &&
              (init_sz == 0 || fwrite(cb_init_data(), 1, init_sz, fp) == init_sz));
        free(b0_buf);
        return ok ? 1 : 0;
    }

    /* Case 2: Inline single .prg if Bank 0 + init + unpacker + packed banks fit below $9F00 */
    {
        X16Buf unpack;
        u16 pack_addr = (u16)(b0.base + ram_payload_sz);
        u16 jmp_off = (u16)(x16_entry_jmp_pc - b0.start_pc);
        size_t packed_sz = banks_total + (num_banks - 1) * 2 + 2;

        x16_build_inline_unpacker(&unpack, pack_addr, (u16)(b0.base + jmp_off));
        if (b0.base + ram_payload_sz + unpack.len + packed_sz <= X16_RAM_TOP) {
            cb_put_le16(&b0_buf[jmp_off], pack_addr);
            cb_put_le16(hdr, (u16)base);
            if (fwrite(hdr, 1, 2, fp) != 2 ||
                (b0.len > 0 && fwrite(b0_buf, 1, b0.len, fp) != b0.len) ||
                (init_sz > 0 && fwrite(cb_init_data(), 1, init_sz, fp) != init_sz) ||
                fwrite(unpack.data, 1, unpack.len, fp) != unpack.len) {
                free(b0_buf);
                return 0;
            }
            for (i = 1; i < num_banks; i++) {
                BankDesc bd = cb_get_bank((u16)i);
                cb_put_le16(hdr, (u16)bd.len);
                if (fwrite(hdr, 1, 2, fp) != 2) {
                    free(b0_buf);
                    return 0;
                }
                if (bd.len > 0) {
                    cb_read_code(bank_buf, bd.start_pc, bd.len);
                    if (fwrite(bank_buf, 1, bd.len, fp) != bd.len) {
                        free(b0_buf);
                        return 0;
                    }
                }
            }
            hdr[0] = 0;
            hdr[1] = 0;
            if (fwrite(hdr, 1, 2, fp) != 2 || ferror(fp)) {
                free(b0_buf);
                return 0;
            }
            free(b0_buf);
            return 1;
        }
    }

    /* Case 3: Streaming .prg loader + <STEM>.BIN sidecar */
    {
        int ok = x16_write_streaming(fp, base, b0_buf, b0.len, cb_init_data(), init_sz, num_banks);
        free(b0_buf);
        return ok;
    }
}

const Platform plat_6502_x16 = {"--x16",   &be_6502, 0x0801,    "x16", 1,
                                x16_begin, x16_end,  x16_write, "prg"};
