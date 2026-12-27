/* 65816.c - W65C816 Native-Mode Register-Stack Backend for IR4th
 *
 * Processor state invariant between IR ops:
 *   - Native mode (E=0), 16-bit A (M=0), 16-bit X/Y (X=0), Decimal off
 *   - Direct Page D and Data Bank DBR preserved across IR ops (platform-chosen)
 *   - Expression stack & call args in Direct Page ($84..$A0), callee-saved locals in ($A4..$C8)
 *   - Return stack: hardware S (JSL/RTL, 3-byte return address; small leaf/non-recursive frames)
 *   - Software frame stack: 24-bit RSP ($80) / LFP ($10) in BSS rstack
 */
#include "backend/65816.h"
#include "backend/reg_lower.h"
#include "codebuf.h"
#include <math.h>

static size_t m816_rstack_off = 0;
static int m816_rt_inited = 0;
static size_t m816_mul16_addr = 0;
static size_t m816_udivmod16_addr = 0;
static size_t m816_sdivmod16_addr = 0;
static size_t m816_shl16_addr = 0;
static size_t m816_shr16_addr = 0;
static size_t m816_ashr16_addr = 0;
static size_t m816_bcopy_addr = 0;
static size_t m816_fp_fadd_addr = 0;
static size_t m816_fp_fsub_addr = 0;
static size_t m816_fp_fmul_addr = 0;
static size_t m816_fp_fdiv_addr = 0;
static size_t m816_fp_w2f_addr = 0;
static size_t m816_fp_f2w_addr = 0;
static size_t m816_fp_i322f_addr = 0;
static size_t m816_fp_f2i32_addr = 0;
static size_t m816_fp_fcmp_addr = 0;

typedef struct {
    size_t patch_pc;
    int br_idx;
} M816FwdPatch;

typedef struct {
    size_t key_pc;
    size_t val_off;
} M816PatchPair;

VEC_OF(M816ByteVec, u8);
VEC_OF(M816FwdPatchVec, M816FwdPatch);
VEC_OF(M816PatchPairVec, M816PatchPair);

static M816ByteVec m816_br_long;
static M816FwdPatchVec m816_fwd_list;
static M816PatchPairVec m816_jtab_list;
static M816PatchPairVec m816_fn_push_list;
static int m816_fn_push_mark = 0;
static int m816_br_idx = 0;
static int m816_br_need_relax = 0;

void be_65816_relax_reset(void) {
    m816_br_long.len = 0;
    m816_fwd_list.len = 0;
    m816_jtab_list.len = 0;
    m816_fn_push_mark = m816_fn_push_list.len;
    m816_br_idx = 0;
    m816_br_need_relax = 0;
}

int be_65816_need_relax(void) { return m816_br_need_relax; }

#define M816_RSTACK_BYTES 65536UL

static void ensure_rt_data(void) {
    if (!m816_rt_inited) {
        m816_rstack_off = cb_alloc_rt_bss(M816_RSTACK_BYTES + 2, 1) + M816_RSTACK_BYTES;
        m816_rt_inited = 1;
    }
}

void be_65816_reset(void) {
    m816_jtab_list.len = 0;
    m816_fn_push_list.len = 0;
    m816_fn_push_mark = 0;
    m816_rstack_off = 0;
    m816_rt_inited = 0;
    m816_mul16_addr = 0;
    m816_udivmod16_addr = 0;
    m816_sdivmod16_addr = 0;
    m816_shl16_addr = 0;
    m816_shr16_addr = 0;
    m816_ashr16_addr = 0;
    m816_bcopy_addr = 0;
    m816_fp_fadd_addr = 0;
    m816_fp_fsub_addr = 0;
    m816_fp_fmul_addr = 0;
    m816_fp_fdiv_addr = 0;
    m816_fp_w2f_addr = 0;
    m816_fp_f2w_addr = 0;
    m816_fp_i322f_addr = 0;
    m816_fp_f2i32_addr = 0;
    m816_fp_fcmp_addr = 0;
    be_65816_relax_reset();
}

void be_65816_invalidate_from(size_t addr) {
    if (m816_mul16_addr >= addr)
        m816_mul16_addr = 0;
    if (m816_udivmod16_addr >= addr)
        m816_udivmod16_addr = 0;
    if (m816_sdivmod16_addr >= addr)
        m816_sdivmod16_addr = 0;
    if (m816_shl16_addr >= addr)
        m816_shl16_addr = 0;
    if (m816_shr16_addr >= addr)
        m816_shr16_addr = 0;
    if (m816_ashr16_addr >= addr)
        m816_ashr16_addr = 0;
    if (m816_bcopy_addr >= addr)
        m816_bcopy_addr = 0;
    if (m816_fp_w2f_addr >= addr || m816_fp_fadd_addr >= addr) {
        m816_fp_fadd_addr = 0;
        m816_fp_fsub_addr = 0;
        m816_fp_fmul_addr = 0;
        m816_fp_fdiv_addr = 0;
        m816_fp_w2f_addr = 0;
        m816_fp_f2w_addr = 0;
        m816_fp_i322f_addr = 0;
        m816_fp_f2i32_addr = 0;
        m816_fp_fcmp_addr = 0;
    }
}

size_t be_65816_rstack_off(void) {
    ensure_rt_data();
    return cb_rt_bss_off(m816_rstack_off);
}

static size_t m816_cur_addr(void) { return cb_cur_addr(); }

static void emit8_16(u8 op, u16 val) {
    cb_emit8(op);
    cb_emit16(val);
}

static void emit8_24(u8 op, u32 val) {
    cb_emit8(op);
    cb_emit24(val);
}

static void emit_sep_m(void) { cb_emit8_8(M816_SEP, 0x20); }
static void emit_rep_m(void) { cb_emit8_8(M816_REP, 0x20); }

/* Emit a 24-bit long instruction referencing data_off */
static void emit_long(u8 op, size_t data_off) {
    cb_emit8(op);
    cb_add_data_reloc24(cb_pc(), data_off);
    cb_emit24(0);
}

/* Load 24-bit data address into DP slot (dp..dp+2) */
static void emit_dp_data_addr(u8 dp, size_t data_off) {
    cb_emit8(M816_LDA_IMM);
    cb_add_data_reloc(cb_pc(), data_off);
    cb_emit16(0);
    cb_emit8_8(M816_STA_DP, dp);
    emit_sep_m();
    cb_emit8(M816_LDA_IMM);
    cb_add_data_reloc_bank(cb_pc(), data_off);
    cb_emit8(0);
    cb_emit8_8(M816_STA_DP, (u8)(dp + 2));
    emit_rep_m();
}

void be_65816_emit_zero_bss(void) {
    /* Zero [__bss_start .. __bss_end) in 16-bit fn_irs via [DP_PTR0],Y */
    size_t init_sz = cb_init_data_size();
    size_t total_sz = cb_data_size();
    size_t bss_sz = (total_sz > init_sz) ? (total_sz - init_sz) : 0;
    u16 full_banks = (u16)(bss_sz >> 16);
    u16 even_rem = (u16)(bss_sz & 0xFFFEU);

    if (bss_sz == 0)
        return;

    emit_dp_data_addr(M816_DP_PTR0, init_sz);
    emit8_16(M816_LDA_IMM, 0);
    emit8_16(M816_LDY_IMM, 0);

    if (full_banks > 0) {
        size_t bank_loop;
        emit8_16(M816_LDX_IMM, full_banks);
        bank_loop = cb_cur_addr();
        cb_emit8_8(M816_STA_IDLY, M816_DP_PTR0);
        cb_emit8(M816_INY);
        cb_emit8(M816_INY);
        cb_emit8_8(M816_BNE, (u8)((i8)-6));
        cb_emit8_8(M816_INC_DP, M816_DP_PTR0 + 2);
        cb_emit8(M816_DEX);
        cb_emit8_8(M816_BNE, (u8)((i8)((i32)bank_loop - (i32)(cb_cur_addr() + 2))));
    }

    if (even_rem > 0) {
        size_t rem_loop = cb_cur_addr();
        cb_emit8_8(M816_STA_IDLY, M816_DP_PTR0);
        cb_emit8(M816_INY);
        cb_emit8(M816_INY);
        emit8_16(M816_CPY_IMM, even_rem);
        cb_emit8_8(M816_BNE, (u8)((i8)((i32)rem_loop - (i32)(cb_cur_addr() + 2))));
    }

    if (bss_sz & 1U) {
        emit_sep_m();
        cb_emit8_8(M816_STA_IDLY, M816_DP_PTR0);
        emit_rep_m();
    }
}

/* ---- Runtime math & memory helpers (emitted on demand, skipped by JML) ---- */

enum {
    H816_MUL16 = 0,
    H816_UDIVMOD16,
    H816_SDIVMOD16,
    H816_SHL16,
    H816_SHR16,
    H816_ASHR16,
    H816_BCOPY,
    H816_FP_FADD,
    H816_FP_FSUB,
    H816_FP_FMUL,
    H816_FP_FDIV,
    H816_FP_W2F,
    H816_FP_F2W,
    H816_FP_I322F,
    H816_FP_F2I32,
    H816_FP_FCMP
};

static void m816_call_helper(u16 hid) {
    cb_add_helper_reloc(hid, 0, cb_pc(), cb_cur_addr());
    emit8_24(M816_JSL, 0);
}

static void emit_mul16_helper(void) {
    size_t done_br, loop_pc, skip_add;
    cb_begin_sec(cb_cur_addr());
    m816_mul16_addr = cb_cur_addr();
    cb_set_helper_addr(H816_MUL16, m816_mul16_addr);
    /* DP_TMP0 * DP_TMP1 -> A (16-bit). Early-exits as soon as DP_TMP1 reaches 0. */
    cb_emit8_8(M816_STZ_DP, M816_DP_TMP2);
    cb_emit8_8(M816_LDA_DP, M816_DP_TMP1);
    done_br = cb_pc();
    cb_emit8_8(M816_BEQ, 0);
    loop_pc = cb_cur_addr();
    cb_emit8_8(M816_LSR_DP, M816_DP_TMP1);
    skip_add = cb_pc();
    cb_emit8_8(M816_BCC, 0);
    cb_emit8(M816_CLC);
    cb_emit8_8(M816_LDA_DP, M816_DP_TMP2);
    cb_emit8_8(M816_ADC_DP, M816_DP_TMP0);
    cb_emit8_8(M816_STA_DP, M816_DP_TMP2);
    cb_patch_locally8(skip_add + 1, (u8)(cb_pc() - (skip_add + 2)));
    cb_emit8_8(M816_ASL_DP, M816_DP_TMP0);
    cb_emit8_8(M816_LDA_DP, M816_DP_TMP1);
    cb_emit8_8(M816_BNE, (u8)((i8)((i32)loop_pc - (i32)(cb_cur_addr() + 2))));
    cb_patch_locally8(done_br + 1, (u8)(cb_pc() - (done_br + 2)));
    cb_emit8_8(M816_LDA_DP, M816_DP_TMP2);
    cb_emit8(M816_RTL);
    cb_end_sec();
}

static void emit_udivmod16_helper(void) {
    size_t loop_pc, skip_sub, full16_patch;
    cb_begin_sec(cb_cur_addr());
    m816_udivmod16_addr = cb_cur_addr();
    cb_set_helper_addr(H816_UDIVMOD16, m816_udivmod16_addr);
    /* DP_TMP0 (dividend) / DP_TMP1 (divisor) -> quotient in DP_TMP0 (and A), rem in DP_TMP2 */
    cb_emit8_8(M816_STZ_DP, M816_DP_TMP2);
    emit8_16(M816_LDY_IMM, 16);
    /* Fast-path: if dividend < 256, swap low byte into high byte and run 8 iterations */
    cb_emit8_8(M816_LDA_DP, M816_DP_TMP0);
    emit8_16(M816_CMP_IMM, 0x0100);
    full16_patch = cb_pc();
    cb_emit8_8(M816_BCS, 0);
    cb_emit8(M816_XBA);
    cb_emit8_8(M816_STA_DP, M816_DP_TMP0);
    emit8_16(M816_LDY_IMM, 8);
    loop_pc = cb_cur_addr();
    cb_patch_locally8(full16_patch + 1, (u8)(cb_pc() - (full16_patch + 2)));
    cb_emit8_8(M816_ASL_DP, M816_DP_TMP0);
    cb_emit8_8(M816_ROL_DP, M816_DP_TMP2);
    cb_emit8_8(M816_LDA_DP, M816_DP_TMP2);
    cb_emit8(M816_SEC);
    cb_emit8_8(M816_SBC_DP, M816_DP_TMP1);
    skip_sub = cb_pc();
    cb_emit8_8(M816_BCC, 0);
    cb_emit8_8(M816_STA_DP, M816_DP_TMP2);
    cb_emit8_8(M816_INC_DP, M816_DP_TMP0);
    cb_patch_locally8(skip_sub + 1, (u8)(cb_pc() - (skip_sub + 2)));
    cb_emit8(M816_DEY);
    cb_emit8_8(M816_BNE, (u8)((i8)((i32)loop_pc - (i32)(cb_cur_addr() + 2))));
    cb_emit8_8(M816_LDA_DP, M816_DP_TMP0);
    cb_emit8(M816_RTL);
    cb_end_sec();
}

static void emit_sdivmod16_helper(void) {
    size_t b1, b2, b3, b4;
    cb_begin_sec(cb_cur_addr());
    m816_sdivmod16_addr = cb_cur_addr();
    cb_set_helper_addr(H816_SDIVMOD16, m816_sdivmod16_addr);
    /* DP_TMP0 = dividend, DP_TMP1 = divisor.
       DP_PTR0[0] = quot sign (bit 15), DP_PTR0[2] = rem sign (bit 15). */
    cb_emit8_8(M816_LDA_DP, M816_DP_TMP0);
    cb_emit8_8(M816_STA_DP, M816_DP_PTR0 + 2);
    cb_emit8_8(M816_EOR_DP, M816_DP_TMP1);
    cb_emit8_8(M816_STA_DP, M816_DP_PTR0);
    /* Abs DP_TMP0 */
    cb_emit8_8(M816_LDA_DP, M816_DP_TMP0);
    b1 = cb_pc();
    cb_emit8_8(M816_BPL, 0);
    emit8_16(M816_EOR_IMM, 0xFFFF);
    cb_emit8(M816_INC_A);
    cb_emit8_8(M816_STA_DP, M816_DP_TMP0);
    cb_patch_locally8(b1 + 1, (u8)(cb_pc() - (b1 + 2)));
    /* Abs DP_TMP1 */
    cb_emit8_8(M816_LDA_DP, M816_DP_TMP1);
    b2 = cb_pc();
    cb_emit8_8(M816_BPL, 0);
    emit8_16(M816_EOR_IMM, 0xFFFF);
    cb_emit8(M816_INC_A);
    cb_emit8_8(M816_STA_DP, M816_DP_TMP1);
    cb_patch_locally8(b2 + 1, (u8)(cb_pc() - (b2 + 2)));
    emit8_24(M816_JSL, (u32)m816_udivmod16_addr);
    /* Negate quotient if DP_PTR0[0] < 0 */
    cb_emit8_8(M816_LDA_DP, M816_DP_PTR0);
    b3 = cb_pc();
    cb_emit8_8(M816_BPL, 0);
    cb_emit8_8(M816_LDA_DP, M816_DP_TMP0);
    emit8_16(M816_EOR_IMM, 0xFFFF);
    cb_emit8(M816_INC_A);
    cb_emit8_8(M816_STA_DP, M816_DP_TMP0);
    cb_patch_locally8(b3 + 1, (u8)(cb_pc() - (b3 + 2)));
    /* Negate remainder if DP_PTR0[2] < 0 */
    cb_emit8_8(M816_LDA_DP, M816_DP_PTR0 + 2);
    b4 = cb_pc();
    cb_emit8_8(M816_BPL, 0);
    cb_emit8_8(M816_LDA_DP, M816_DP_TMP2);
    emit8_16(M816_EOR_IMM, 0xFFFF);
    cb_emit8(M816_INC_A);
    cb_emit8_8(M816_STA_DP, M816_DP_TMP2);
    cb_patch_locally8(b4 + 1, (u8)(cb_pc() - (b4 + 2)));
    cb_emit8_8(M816_LDA_DP, M816_DP_TMP0);
    cb_emit8(M816_RTL);
    cb_end_sec();
}

static void emit_shift16_helper(IrOp op, u16 hid) {
    size_t *addr = (op == OP_LSHIFT) ? &m816_shl16_addr
                   : (op == OP_RSHIFT) ? &m816_shr16_addr
                                       : &m816_ashr16_addr;
    size_t done_br, loop_pc;
    cb_begin_sec(cb_cur_addr());
    *addr = cb_cur_addr();
    cb_set_helper_addr(hid, *addr);
    /* A = value, Y = count (masked & 15) */
    cb_emit8(M816_CPY_IMM);
    cb_emit16(0);
    done_br = cb_pc();
    cb_emit8_8(M816_BEQ, 0);
    loop_pc = cb_cur_addr();
    if (op == OP_LSHIFT) {
        cb_emit8(M816_ASL_A);
    } else if (op == OP_RSHIFT) {
        cb_emit8(M816_LSR_A);
    } else {
        emit8_16(M816_CMP_IMM, 0x8000);
        cb_emit8(M816_ROR_A);
    }
    cb_emit8(M816_DEY);
    cb_emit8_8(M816_BNE, (u8)((i8)((i32)loop_pc - (i32)(cb_cur_addr() + 2))));
    cb_patch_locally8(done_br + 1, (u8)(cb_pc() - (done_br + 2)));
    cb_emit8(M816_RTL);
    cb_end_sec();
}

static void emit_bcopy_helper(void) {
    size_t done_br, tail_br, odd_done, loop_pc;
    cb_begin_sec(cb_cur_addr());
    m816_bcopy_addr = cb_cur_addr();
    cb_set_helper_addr(H816_BCOPY, m816_bcopy_addr);
    /* DP_PTR0 = src (24-bit), DP_PTR1 = dst (24-bit), DP_TMP0 = count (16-bit) */
    cb_emit8_8(M816_LDA_DP, M816_DP_TMP0);
    done_br = cb_pc();
    cb_emit8_8(M816_BEQ, 0);
    emit8_16(M816_LDY_IMM, 0);
    emit8_16(M816_AND_IMM, 0xFFFE);
    tail_br = cb_pc();
    cb_emit8_8(M816_BEQ, 0);
    cb_emit8_8(M816_STA_DP, M816_DP_TMP1);
    loop_pc = cb_cur_addr();
    cb_emit8_8(M816_LDA_IDLY, M816_DP_PTR0);
    cb_emit8_8(M816_STA_IDLY, M816_DP_PTR1);
    cb_emit8(M816_INY);
    cb_emit8(M816_INY);
    cb_emit8_8(M816_CPY_DP, M816_DP_TMP1);
    cb_emit8_8(M816_BNE, (u8)((i8)((i32)loop_pc - (i32)(cb_cur_addr() + 2))));
    cb_patch_locally8(tail_br + 1, (u8)(cb_pc() - (tail_br + 2)));
    cb_emit8_8(M816_LDA_DP, M816_DP_TMP0);
    cb_emit8(M816_LSR_A);
    odd_done = cb_pc();
    cb_emit8_8(M816_BCC, 0);
    emit_sep_m();
    cb_emit8_8(M816_LDA_IDLY, M816_DP_PTR0);
    cb_emit8_8(M816_STA_IDLY, M816_DP_PTR1);
    emit_rep_m();
    cb_patch_locally8(odd_done + 1, (u8)(cb_pc() - (odd_done + 2)));
    cb_patch_locally8(done_br + 1, (u8)(cb_pc() - (done_br + 2)));
    cb_emit8(M816_RTL);
    cb_end_sec();
}

/* ---- Software IEEE-754 single-precision float runtime (32-bit in DP_TMP0/1) ----
 * Layout: DP_TMP0 (4B) = a, DP_TMP1 (4B) = b; result returned in DP_TMP0 (4B).
 * Uses DP_PTR0 (4B: ma lo/hi), DP_PTR1 (4B: mb lo/hi), DP_TMP2 (4B: prod/rem),
 * DP_RET (exp/sign scratch).
 */
static void m816_emit_fp_shr32(u8 dp_lo) {
    /* Shift 32-bit [dp_lo .. dp_lo+3] right by 1 unsigned */
    cb_emit8_8(M816_LSR_DP, (u8)(dp_lo + 2));
    cb_emit8_8(M816_ROR_DP, dp_lo);
}

static void m816_emit_fp_shl32(u8 dp_lo) {
    /* Shift 32-bit [dp_lo .. dp_lo+3] left by 1 */
    cb_emit8_8(M816_ASL_DP, dp_lo);
    cb_emit8_8(M816_ROL_DP, (u8)(dp_lo + 2));
}

static void emit_fp_conv_cmp(void) {
    /* ---- w2f: DP_TMP0[0..1] (signed 16-bit) -> DP_TMP0 (32-bit f32) ---- */
    {
        size_t nz, pos, loop_pc;
        m816_fp_w2f_addr = cb_cur_addr();
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0);
        nz = cb_pc();
        cb_emit8_8(M816_BNE, 0);
        cb_emit8_8(M816_STZ_DP, M816_DP_TMP0 + 2);
        cb_emit8(M816_RTL);
        cb_patch_locally8(nz + 1, (u8)(cb_pc() - (nz + 2)));
        cb_emit8_8(M816_STZ_DP, M816_DP_RET); /* sign = 0 */
        pos = cb_pc();
        cb_emit8_8(M816_BPL, 0);
        emit8_16(M816_EOR_IMM, 0xFFFF);
        cb_emit8(M816_INC_A);
        emit8_16(M816_LDY_IMM, 0x8000);
        cb_emit8_8(M816_STY_DP, M816_DP_RET);
        cb_patch_locally8(pos + 1, (u8)(cb_pc() - (pos + 2)));
        /* A = abs(w), normalize left until bit 15 is 1 */
        emit8_16(M816_LDY_IMM, 127 + 15);
        loop_pc = cb_cur_addr();
        emit8_16(M816_CMP_IMM, 0x8000);
        cb_emit8_8(M816_BCS, 4);
        cb_emit8(M816_ASL_A);
        cb_emit8(M816_DEY);
        cb_emit8_8(M816_BRA, (u8)((i8)((i32)loop_pc - (i32)(cb_cur_addr() + 2))));
        /* A[14:0] -> mantissa[22:8]; shift A << 8 into 32-bit [DP_TMP0 .. +2] */
        emit8_16(M816_AND_IMM, 0x7FFF);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP0);
        cb_emit8_8(M816_STZ_DP, M816_DP_TMP0 + 2);
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0);
        /* Low byte of A -> high byte of DP_TMP0, high byte of A -> low byte of DP_TMP0+2 */
        cb_emit8(M816_XBA);
        cb_emit8(M816_PHA);
        emit8_16(M816_AND_IMM, 0xFF00);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP0);
        cb_emit8(M816_PLA);
        emit8_16(M816_AND_IMM, 0x007F);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP0 + 2);
        /* Pack exp (Y << 7) | sign (DP_RET) into DP_TMP0+2 */
        cb_emit8(M816_TYA);
        cb_emit8(M816_ASL_A);
        cb_emit8(M816_ASL_A);
        cb_emit8(M816_ASL_A);
        cb_emit8(M816_ASL_A);
        cb_emit8(M816_ASL_A);
        cb_emit8(M816_ASL_A);
        cb_emit8(M816_ASL_A);
        cb_emit8_8(M816_ORA_DP, M816_DP_RET);
        cb_emit8_8(M816_ORA_DP, M816_DP_TMP0 + 2);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP0 + 2);
        cb_emit8(M816_RTL);
    }

    /* ---- f2w: DP_TMP0 (32-bit f32) -> A (16-bit signed, trunc toward 0) ---- */
    {
        size_t zero_br, neg_done, loop_pc, shift_done;
        m816_fp_f2w_addr = cb_cur_addr();
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0 + 2);
        cb_emit8_8(M816_STA_DP, M816_DP_RET); /* save sign */
        emit8_16(M816_AND_IMM, 0x7FFF);
        cb_emit8(M816_ASL_A);
        cb_emit8(M816_XBA);
        emit8_16(M816_AND_IMM, 0x00FF); /* A = exp */
        cb_emit8(M816_SEC);
        emit8_16(M816_SBC_IMM, 127);
        zero_br = cb_pc();
        cb_emit8_8(M816_BCC, 0); /* exp < 127 => 0 */
        /* A = unbiased exp (0..15). mant23 = ((hi & $7F) | $80) << 16 | lo */
        emit8_16(M816_CMP_IMM, 15);
        cb_emit8_8(M816_BCC, 3);
        emit8_16(M816_LDA_IMM, 15);
        /* Y = 15 - unbiased_exp (right shifts from bit 15 of (mant >> 8)) */
        cb_emit8(M816_EOR_IMM);
        cb_emit16(0xFFFF);
        cb_emit8(M816_INC_A);
        cb_emit8(M816_CLC);
        emit8_16(M816_ADC_IMM, 15);
        cb_emit8(M816_TAY);
        /* Build top 16 bits of mantissa (bits 23..8) into A: ((hi & $7F)|$80)<<8 | (lo>>8) */
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0 + 2);
        emit8_16(M816_AND_IMM, 0x007F);
        emit8_16(M816_ORA_IMM, 0x0080);
        cb_emit8(M816_XBA);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP1);
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0);
        cb_emit8(M816_XBA);
        emit8_16(M816_AND_IMM, 0x00FF);
        cb_emit8_8(M816_ORA_DP, M816_DP_TMP1);
        /* Shift right Y times */
        cb_emit8(M816_CPY_IMM);
        cb_emit16(0);
        shift_done = cb_pc();
        cb_emit8_8(M816_BEQ, 0);
        loop_pc = cb_cur_addr();
        cb_emit8(M816_LSR_A);
        cb_emit8(M816_DEY);
        cb_emit8_8(M816_BNE, (u8)((i8)((i32)loop_pc - (i32)(cb_cur_addr() + 2))));
        cb_patch_locally8(shift_done + 1, (u8)(cb_pc() - (shift_done + 2)));
        cb_emit8_8(M816_LDY_DP, M816_DP_RET);
        neg_done = cb_pc();
        cb_emit8_8(M816_BPL, 0);
        emit8_16(M816_EOR_IMM, 0xFFFF);
        cb_emit8(M816_INC_A);
        cb_patch_locally8(neg_done + 1, (u8)(cb_pc() - (neg_done + 2)));
        cb_emit8(M816_RTL);
        cb_patch_locally8(zero_br + 1, (u8)(cb_pc() - (zero_br + 2)));
        emit8_16(M816_LDA_IMM, 0);
        cb_emit8(M816_RTL);
    }

    /* ---- i322f: DP_TMP0..+2 (32-bit signed) -> DP_TMP0..+2 (32-bit f32) ---- */
    {
        size_t nz, pos, skip_16, loop_pc;
        m816_fp_i322f_addr = cb_cur_addr();
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0);
        cb_emit8_8(M816_ORA_DP, M816_DP_TMP0 + 2);
        nz = cb_pc();
        cb_emit8_8(M816_BNE, 0);
        cb_emit8(M816_RTL);
        cb_patch_locally8(nz + 1, (u8)(cb_pc() - (nz + 2)));
        cb_emit8_8(M816_STZ_DP, M816_DP_RET);
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0 + 2);
        pos = cb_pc();
        cb_emit8_8(M816_BPL, 0);
        emit8_16(M816_LDY_IMM, 0x8000);
        cb_emit8_8(M816_STY_DP, M816_DP_RET);
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0);
        emit8_16(M816_EOR_IMM, 0xFFFF);
        cb_emit8(M816_CLC);
        emit8_16(M816_ADC_IMM, 1);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP0);
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0 + 2);
        emit8_16(M816_EOR_IMM, 0xFFFF);
        emit8_16(M816_ADC_IMM, 0);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP0 + 2);
        cb_patch_locally8(pos + 1, (u8)(cb_pc() - (pos + 2)));
        emit8_16(M816_LDY_IMM, 127 + 31);
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0 + 2);
        skip_16 = cb_pc();
        cb_emit8_8(M816_BNE, 0);
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP0 + 2);
        cb_emit8_8(M816_STZ_DP, M816_DP_TMP0);
        emit8_16(M816_LDY_IMM, 127 + 15);
        cb_patch_locally8(skip_16 + 1, (u8)(cb_pc() - (skip_16 + 2)));
        loop_pc = cb_cur_addr();
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0 + 2);
        cb_emit8_8(M816_BMI, 7);
        cb_emit8_8(M816_ASL_DP, M816_DP_TMP0);
        cb_emit8_8(M816_ROL_DP, M816_DP_TMP0 + 2);
        cb_emit8(M816_DEY);
        cb_emit8_8(M816_BRA, (u8)((i8)((i32)loop_pc - (i32)(cb_cur_addr() + 2))));
        /* Pack mantissa[22:0] and exp/sign */
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0);
        cb_emit8(M816_XBA);
        emit8_16(M816_AND_IMM, 0x00FF);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP1);
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0 + 2);
        cb_emit8(M816_XBA);
        emit8_16(M816_AND_IMM, 0xFF00);
        cb_emit8_8(M816_ORA_DP, M816_DP_TMP1);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP0);
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0 + 2);
        cb_emit8(M816_XBA);
        emit8_16(M816_AND_IMM, 0x007F);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP1);
        cb_emit8(M816_TYA);
        cb_emit8(M816_ASL_A);
        cb_emit8(M816_ASL_A);
        cb_emit8(M816_ASL_A);
        cb_emit8(M816_ASL_A);
        cb_emit8(M816_ASL_A);
        cb_emit8(M816_ASL_A);
        cb_emit8(M816_ASL_A);
        cb_emit8_8(M816_ORA_DP, M816_DP_RET);
        cb_emit8_8(M816_ORA_DP, M816_DP_TMP1);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP0 + 2);
        cb_emit8(M816_RTL);
    }

    /* ---- f2i32: DP_TMP0..+2 (32-bit f32) -> DP_TMP0..+2 (32-bit signed, trunc toward 0) ---- */
    {
        size_t zero_br, no_16, shift_done, loop_pc, neg_done;
        m816_fp_f2i32_addr = cb_cur_addr();
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0 + 2);
        cb_emit8_8(M816_STA_DP, M816_DP_RET);
        emit8_16(M816_AND_IMM, 0x7FFF);
        cb_emit8(M816_ASL_A);
        cb_emit8(M816_XBA);
        emit8_16(M816_AND_IMM, 0x00FF);
        cb_emit8(M816_SEC);
        emit8_16(M816_SBC_IMM, 127);
        zero_br = cb_pc();
        cb_emit8_8(M816_BCC, 0);
        emit8_16(M816_CMP_IMM, 31);
        cb_emit8_8(M816_BCC, 3);
        emit8_16(M816_LDA_IMM, 31);
        emit8_16(M816_EOR_IMM, 0xFFFF);
        cb_emit8(M816_INC_A);
        cb_emit8(M816_CLC);
        emit8_16(M816_ADC_IMM, 31);
        cb_emit8(M816_TAY);
        /* Build 32-bit mant23 << 8 into DP_TMP0..+2 */
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0);
        cb_emit8(M816_XBA);
        emit8_16(M816_AND_IMM, 0xFF00);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP1);
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0);
        cb_emit8(M816_XBA);
        emit8_16(M816_AND_IMM, 0x00FF);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP0);
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0 + 2);
        emit8_16(M816_AND_IMM, 0x007F);
        emit8_16(M816_ORA_IMM, 0x0080);
        cb_emit8(M816_XBA);
        cb_emit8_8(M816_ORA_DP, M816_DP_TMP0);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP0 + 2);
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP1);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP0);
        /* Shift right Y bits */
        emit8_16(M816_CPY_IMM, 16);
        no_16 = cb_pc();
        cb_emit8_8(M816_BCC, 0);
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0 + 2);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP0);
        cb_emit8_8(M816_STZ_DP, M816_DP_TMP0 + 2);
        cb_emit8(M816_TYA);
        cb_emit8(M816_SEC);
        emit8_16(M816_SBC_IMM, 16);
        cb_emit8(M816_TAY);
        cb_patch_locally8(no_16 + 1, (u8)(cb_pc() - (no_16 + 2)));
        emit8_16(M816_CPY_IMM, 0);
        shift_done = cb_pc();
        cb_emit8_8(M816_BEQ, 0);
        loop_pc = cb_cur_addr();
        cb_emit8_8(M816_LSR_DP, M816_DP_TMP0 + 2);
        cb_emit8_8(M816_ROR_DP, M816_DP_TMP0);
        cb_emit8(M816_DEY);
        cb_emit8_8(M816_BNE, (u8)((i8)((i32)loop_pc - (i32)(cb_cur_addr() + 2))));
        cb_patch_locally8(shift_done + 1, (u8)(cb_pc() - (shift_done + 2)));
        cb_emit8_8(M816_LDY_DP, M816_DP_RET);
        neg_done = cb_pc();
        cb_emit8_8(M816_BPL, 0);
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0);
        emit8_16(M816_EOR_IMM, 0xFFFF);
        cb_emit8(M816_CLC);
        emit8_16(M816_ADC_IMM, 1);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP0);
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0 + 2);
        emit8_16(M816_EOR_IMM, 0xFFFF);
        emit8_16(M816_ADC_IMM, 0);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP0 + 2);
        cb_patch_locally8(neg_done + 1, (u8)(cb_pc() - (neg_done + 2)));
        cb_emit8(M816_RTL);
        cb_patch_locally8(zero_br + 1, (u8)(cb_pc() - (zero_br + 2)));
        cb_emit8_8(M816_STZ_DP, M816_DP_TMP0);
        cb_emit8_8(M816_STZ_DP, M816_DP_TMP0 + 2);
        cb_emit8(M816_RTL);
    }

    /* ---- fcmp: compare DP_TMP0 vs DP_TMP1 -> A = 0 (eq), 1 (a>b), $FFFF (a<b) ---- */
    {
        size_t not_both_z, same_sign, pos_cmp, a_lt, a_gt, eq_hi, eq_done;
        m816_fp_fcmp_addr = cb_cur_addr();
        /* Check both +/- 0.0 */
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0 + 2);
        emit8_16(M816_AND_IMM, 0x7FFF);
        cb_emit8_8(M816_ORA_DP, M816_DP_TMP0);
        cb_emit8_8(M816_ORA_DP, M816_DP_TMP1);
        cb_emit8_8(M816_STA_DP, M816_DP_RET);
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP1 + 2);
        emit8_16(M816_AND_IMM, 0x7FFF);
        cb_emit8_8(M816_ORA_DP, M816_DP_RET);
        not_both_z = cb_pc();
        cb_emit8_8(M816_BNE, 0);
        emit8_16(M816_LDA_IMM, 0);
        cb_emit8(M816_RTL);
        cb_patch_locally8(not_both_z + 1, (u8)(cb_pc() - (not_both_z + 2)));

        /* Check if signs differ */
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0 + 2);
        cb_emit8_8(M816_EOR_DP, M816_DP_TMP1 + 2);
        same_sign = cb_pc();
        cb_emit8_8(M816_BPL, 0);
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0 + 2);
        cb_emit8_8(M816_BMI, 4); /* a < 0 => a < b */
        emit8_16(M816_LDA_IMM, 1);
        cb_emit8(M816_RTL);
        emit8_16(M816_LDA_IMM, 0xFFFF);
        cb_emit8(M816_RTL);
        cb_patch_locally8(same_sign + 1, (u8)(cb_pc() - (same_sign + 2)));

        /* Same sign: compare magnitude (hi then lo) */
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0 + 2);
        cb_emit8_8(M816_CMP_DP, M816_DP_TMP1 + 2);
        eq_hi = cb_pc();
        cb_emit8_8(M816_BEQ, 0);
        pos_cmp = cb_pc();
        cb_emit8_8(M816_BCC, 0);
        /* |a| > |b| */
        a_gt = cb_cur_addr();
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0 + 2);
        cb_emit8_8(M816_BMI, 4);
        emit8_16(M816_LDA_IMM, 1);
        cb_emit8(M816_RTL);
        emit8_16(M816_LDA_IMM, 0xFFFF);
        cb_emit8(M816_RTL);

        cb_patch_locally8(eq_hi + 1, (u8)(cb_pc() - (eq_hi + 2)));
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0);
        cb_emit8_8(M816_CMP_DP, M816_DP_TMP1);
        eq_done = cb_pc();
        cb_emit8_8(M816_BNE, 0);
        emit8_16(M816_LDA_IMM, 0);
        cb_emit8(M816_RTL);
        cb_patch_locally8(eq_done + 1, (u8)(cb_pc() - (eq_done + 2)));
        cb_emit8_8(M816_BCS, (u8)((i8)((i32)a_gt - (i32)(cb_cur_addr() + 2))));

        cb_patch_locally8(pos_cmp + 1, (u8)(cb_pc() - (pos_cmp + 2)));
        /* |a| < |b| */
        a_lt = cb_cur_addr();
        (void)a_lt;
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0 + 2);
        cb_emit8_8(M816_BMI, 4);
        emit8_16(M816_LDA_IMM, 0xFFFF);
        cb_emit8(M816_RTL);
        emit8_16(M816_LDA_IMM, 1);
        cb_emit8(M816_RTL);
    }
}

static void emit_fp_fadd_fsub(void) {
    /* ---- fsub: negate b sign and fall through to fadd ---- */
    m816_fp_fsub_addr = cb_cur_addr();
    cb_emit8_8(M816_LDA_DP, M816_DP_TMP1 + 2);
    emit8_16(M816_EOR_IMM, 0x8000);
    cb_emit8_8(M816_STA_DP, M816_DP_TMP1 + 2);

    /* ---- fadd: DP_TMP0 + DP_TMP1 -> DP_TMP0 ----
     * Unpack to: DP_PTR0 = ma (32-bit, bit 23 implicit 1), DP_PTR1 = mb (32-bit),
     * DP_RET+0 = ea (16-bit), DP_RET+2 = sa (bit 15), DP_TMP2+0 = eb, DP_TMP2+2 = sb */
    {
        size_t a_nz, b_nz, no_swap, align_done, align_lp, same_s, do_sub, sub_ok;
        size_t norm_chk, norm_lp, ret_zero, pack_done, ov_chk;
        m816_fp_fadd_addr = cb_cur_addr();
        /* If b == 0 return a */
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP1 + 2);
        emit8_16(M816_AND_IMM, 0x7FFF);
        cb_emit8_8(M816_ORA_DP, M816_DP_TMP1);
        b_nz = cb_pc();
        cb_emit8_8(M816_BNE, 0);
        cb_emit8(M816_RTL);
        cb_patch_locally8(b_nz + 1, (u8)(cb_pc() - (b_nz + 2)));
        /* If a == 0 return b */
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0 + 2);
        emit8_16(M816_AND_IMM, 0x7FFF);
        cb_emit8_8(M816_ORA_DP, M816_DP_TMP0);
        a_nz = cb_pc();
        cb_emit8_8(M816_BNE, 0);
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP1);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP0);
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP1 + 2);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP0 + 2);
        cb_emit8(M816_RTL);
        cb_patch_locally8(a_nz + 1, (u8)(cb_pc() - (a_nz + 2)));

        /* Unpack a -> DP_PTR0 (ma), DP_RET (ea), stack (sa); b -> DP_PTR1 (mb), DP_TMP2 (eb) */
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0);
        cb_emit8_8(M816_STA_DP, M816_DP_PTR0);
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0 + 2);
        emit8_16(M816_AND_IMM, 0x007F);
        emit8_16(M816_ORA_IMM, 0x0080);
        cb_emit8_8(M816_STA_DP, M816_DP_PTR0 + 2);
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0 + 2);
        emit8_16(M816_AND_IMM, 0x7FFF);
        cb_emit8(M816_ASL_A);
        cb_emit8(M816_XBA);
        emit8_16(M816_AND_IMM, 0x00FF);
        cb_emit8_8(M816_STA_DP, M816_DP_RET); /* ea */

        cb_emit8_8(M816_LDA_DP, M816_DP_TMP1);
        cb_emit8_8(M816_STA_DP, M816_DP_PTR1);
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP1 + 2);
        emit8_16(M816_AND_IMM, 0x007F);
        emit8_16(M816_ORA_IMM, 0x0080);
        cb_emit8_8(M816_STA_DP, M816_DP_PTR1 + 2);
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP1 + 2);
        emit8_16(M816_AND_IMM, 0x7FFF);
        cb_emit8(M816_ASL_A);
        cb_emit8(M816_XBA);
        emit8_16(M816_AND_IMM, 0x00FF);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP2); /* eb */

        /* Save signs: sa in DP_TMP0+2 bit 15, sb in DP_TMP1+2 bit 15.
           If ea < eb, swap a and b (PTR0 <-> PTR1, ea <-> eb, sa <-> sb). */
        cb_emit8_8(M816_LDA_DP, M816_DP_RET);
        cb_emit8_8(M816_CMP_DP, M816_DP_TMP2);
        no_swap = cb_pc();
        cb_emit8_8(M816_BCS, 0);
        /* Swap PTR0 <-> PTR1 */
        cb_emit8_8(M816_LDA_DP, M816_DP_PTR0);
        cb_emit8_8(M816_LDY_DP, M816_DP_PTR1);
        cb_emit8_8(M816_STA_DP, M816_DP_PTR1);
        cb_emit8_8(M816_STY_DP, M816_DP_PTR0);
        cb_emit8_8(M816_LDA_DP, M816_DP_PTR0 + 2);
        cb_emit8_8(M816_LDY_DP, M816_DP_PTR1 + 2);
        cb_emit8_8(M816_STA_DP, M816_DP_PTR1 + 2);
        cb_emit8_8(M816_STY_DP, M816_DP_PTR0 + 2);
        /* Swap ea <-> eb */
        cb_emit8_8(M816_LDA_DP, M816_DP_RET);
        cb_emit8_8(M816_LDY_DP, M816_DP_TMP2);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP2);
        cb_emit8_8(M816_STY_DP, M816_DP_RET);
        /* Swap DP_TMP0+2 <-> DP_TMP1+2 (signs) */
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0 + 2);
        cb_emit8_8(M816_LDY_DP, M816_DP_TMP1 + 2);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP1 + 2);
        cb_emit8_8(M816_STY_DP, M816_DP_TMP0 + 2);
        cb_patch_locally8(no_swap + 1, (u8)(cb_pc() - (no_swap + 2)));

        /* Align mb right by (ea - eb), clamped to 25 */
        cb_emit8_8(M816_LDA_DP, M816_DP_RET);
        cb_emit8(M816_SEC);
        cb_emit8_8(M816_SBC_DP, M816_DP_TMP2);
        align_done = cb_pc();
        cb_emit8_8(M816_BEQ, 0);
        emit8_16(M816_CMP_IMM, 25);
        cb_emit8_8(M816_BCC, 3);
        emit8_16(M816_LDA_IMM, 25);
        cb_emit8(M816_TAY);
        align_lp = cb_cur_addr();
        m816_emit_fp_shr32(M816_DP_PTR1);
        cb_emit8(M816_DEY);
        cb_emit8_8(M816_BNE, (u8)((i8)((i32)align_lp - (i32)(cb_cur_addr() + 2))));
        cb_patch_locally8(align_done + 1, (u8)(cb_pc() - (align_done + 2)));

        /* Check if sa == sb */
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0 + 2);
        cb_emit8_8(M816_EOR_DP, M816_DP_TMP1 + 2);
        do_sub = cb_pc();
        cb_emit8_8(M816_BMI, 0);
        /* Same sign: ma += mb */
        cb_emit8(M816_CLC);
        cb_emit8_8(M816_LDA_DP, M816_DP_PTR0);
        cb_emit8_8(M816_ADC_DP, M816_DP_PTR1);
        cb_emit8_8(M816_STA_DP, M816_DP_PTR0);
        cb_emit8_8(M816_LDA_DP, M816_DP_PTR0 + 2);
        cb_emit8_8(M816_ADC_DP, M816_DP_PTR1 + 2);
        cb_emit8_8(M816_STA_DP, M816_DP_PTR0 + 2);
        /* Check bit 24 ($0100 in high word) overflow */
        emit8_16(M816_CMP_IMM, 0x0100);
        ov_chk = cb_pc();
        cb_emit8_8(M816_BCC, 0);
        m816_emit_fp_shr32(M816_DP_PTR0);
        cb_emit8_8(M816_INC_DP, M816_DP_RET);
        cb_patch_locally8(ov_chk + 1, (u8)(cb_pc() - (ov_chk + 2)));
        same_s = cb_pc();
        cb_emit8_8(M816_BRA, 0);

        /* Different sign: ma -= mb; if < 0 negate ma and flip sa */
        cb_patch_locally8(do_sub + 1, (u8)(cb_pc() - (do_sub + 2)));
        cb_emit8(M816_SEC);
        cb_emit8_8(M816_LDA_DP, M816_DP_PTR0);
        cb_emit8_8(M816_SBC_DP, M816_DP_PTR1);
        cb_emit8_8(M816_STA_DP, M816_DP_PTR0);
        cb_emit8_8(M816_LDA_DP, M816_DP_PTR0 + 2);
        cb_emit8_8(M816_SBC_DP, M816_DP_PTR1 + 2);
        cb_emit8_8(M816_STA_DP, M816_DP_PTR0 + 2);
        sub_ok = cb_pc();
        cb_emit8_8(M816_BPL, 0);
        /* Negate 32-bit DP_PTR0 */
        cb_emit8(M816_SEC);
        emit8_16(M816_LDA_IMM, 0);
        cb_emit8_8(M816_SBC_DP, M816_DP_PTR0);
        cb_emit8_8(M816_STA_DP, M816_DP_PTR0);
        emit8_16(M816_LDA_IMM, 0);
        cb_emit8_8(M816_SBC_DP, M816_DP_PTR0 + 2);
        cb_emit8_8(M816_STA_DP, M816_DP_PTR0 + 2);
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0 + 2);
        emit8_16(M816_EOR_IMM, 0x8000);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP0 + 2);
        cb_patch_locally8(sub_ok + 1, (u8)(cb_pc() - (sub_ok + 2)));

        /* Normalize DP_PTR0 left until bit 23 ($0080 in high word) is set */
        cb_emit8_8(M816_LDA_DP, M816_DP_PTR0);
        cb_emit8_8(M816_ORA_DP, M816_DP_PTR0 + 2);
        ret_zero = cb_pc();
        cb_emit8_8(M816_BEQ, 0);
        norm_lp = cb_cur_addr();
        cb_emit8_8(M816_LDA_DP, M816_DP_PTR0 + 2);
        emit8_16(M816_AND_IMM, 0x0080);
        norm_chk = cb_pc();
        cb_emit8_8(M816_BNE, 0);
        m816_emit_fp_shl32(M816_DP_PTR0);
        cb_emit8_8(M816_DEC_DP, M816_DP_RET);
        cb_emit8_8(M816_BEQ, 2);
        cb_emit8_8(M816_BRA, (u8)((i8)((i32)norm_lp - (i32)(cb_cur_addr() + 2))));
        /* underflow -> 0 */
        cb_patch_locally8(ret_zero + 1, (u8)(cb_pc() - (ret_zero + 2)));
        cb_emit8_8(M816_STZ_DP, M816_DP_TMP0);
        cb_emit8_8(M816_STZ_DP, M816_DP_TMP0 + 2);
        cb_emit8(M816_RTL);

        cb_patch_locally8(norm_chk + 1, (u8)(cb_pc() - (norm_chk + 2)));
        cb_patch_locally8(same_s + 1, (u8)(cb_pc() - (same_s + 2)));
        /* Pack: sa (DP_TMP0+2 & $8000) | (ea << 7) | (PTR0+2 & $7F) */
        cb_emit8_8(M816_LDA_DP, M816_DP_PTR0);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP0);
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0 + 2);
        emit8_16(M816_AND_IMM, 0x8000);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP1);
        cb_emit8_8(M816_LDA_DP, M816_DP_RET);
        cb_emit8(M816_ASL_A);
        cb_emit8(M816_ASL_A);
        cb_emit8(M816_ASL_A);
        cb_emit8(M816_ASL_A);
        cb_emit8(M816_ASL_A);
        cb_emit8(M816_ASL_A);
        cb_emit8(M816_ASL_A);
        cb_emit8_8(M816_ORA_DP, M816_DP_TMP1);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP1);
        cb_emit8_8(M816_LDA_DP, M816_DP_PTR0 + 2);
        emit8_16(M816_AND_IMM, 0x007F);
        cb_emit8_8(M816_ORA_DP, M816_DP_TMP1);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP0 + 2);
        pack_done = cb_pc();
        (void)pack_done;
        cb_emit8(M816_RTL);
    }
}

static void emit_fp_fmul_fdiv(void) {
    /* ---- fmul: DP_TMP0 * DP_TMP1 -> DP_TMP0 ----
     * 24x24 -> top 24 bits via 24-iteration shift-and-add on 32-bit accumulator */
    {
        size_t a_nz, b_nz, zero_out, loop_pc, skip_add, norm_done;
        m816_fp_fmul_addr = cb_cur_addr();
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0 + 2);
        emit8_16(M816_AND_IMM, 0x7FFF);
        cb_emit8_8(M816_ORA_DP, M816_DP_TMP0);
        a_nz = cb_pc();
        cb_emit8_8(M816_BNE, 0);
        zero_out = cb_cur_addr();
        cb_emit8_8(M816_STZ_DP, M816_DP_TMP0);
        cb_emit8_8(M816_STZ_DP, M816_DP_TMP0 + 2);
        cb_emit8(M816_RTL);
        cb_patch_locally8(a_nz + 1, (u8)(cb_pc() - (a_nz + 2)));
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP1 + 2);
        emit8_16(M816_AND_IMM, 0x7FFF);
        cb_emit8_8(M816_ORA_DP, M816_DP_TMP1);
        b_nz = cb_pc();
        cb_emit8_8(M816_BNE, 0);
        cb_emit8_8(M816_BRA, (u8)((i8)((i32)zero_out - (i32)(cb_cur_addr() + 2))));
        cb_patch_locally8(b_nz + 1, (u8)(cb_pc() - (b_nz + 2)));

        /* Sign = (sa ^ sb) & $8000 -> DP_RET+2 */
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0 + 2);
        cb_emit8_8(M816_EOR_DP, M816_DP_TMP1 + 2);
        emit8_16(M816_AND_IMM, 0x8000);
        cb_emit8_8(M816_STA_DP, M816_DP_RET + 2);

        /* Exp = ea + eb - 127 -> DP_RET */
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0 + 2);
        emit8_16(M816_AND_IMM, 0x7FFF);
        cb_emit8(M816_ASL_A);
        cb_emit8(M816_XBA);
        emit8_16(M816_AND_IMM, 0x00FF);
        cb_emit8_8(M816_STA_DP, M816_DP_RET);
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP1 + 2);
        emit8_16(M816_AND_IMM, 0x7FFF);
        cb_emit8(M816_ASL_A);
        cb_emit8(M816_XBA);
        emit8_16(M816_AND_IMM, 0x00FF);
        cb_emit8(M816_CLC);
        cb_emit8_8(M816_ADC_DP, M816_DP_RET);
        cb_emit8(M816_SEC);
        emit8_16(M816_SBC_IMM, 127);
        cb_emit8_8(M816_STA_DP, M816_DP_RET);

        /* DP_PTR0 = ma (24-bit), DP_PTR1 = mb (24-bit), DP_TMP2 = 0 (32-bit prod) */
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0);
        cb_emit8_8(M816_STA_DP, M816_DP_PTR0);
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0 + 2);
        emit8_16(M816_AND_IMM, 0x007F);
        emit8_16(M816_ORA_IMM, 0x0080);
        cb_emit8_8(M816_STA_DP, M816_DP_PTR0 + 2);

        cb_emit8_8(M816_LDA_DP, M816_DP_TMP1);
        cb_emit8_8(M816_STA_DP, M816_DP_PTR1);
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP1 + 2);
        emit8_16(M816_AND_IMM, 0x007F);
        emit8_16(M816_ORA_IMM, 0x0080);
        cb_emit8_8(M816_STA_DP, M816_DP_PTR1 + 2);

        cb_emit8_8(M816_STZ_DP, M816_DP_TMP2);
        cb_emit8_8(M816_STZ_DP, M816_DP_TMP2 + 2);
        emit8_16(M816_LDY_IMM, 24);
        loop_pc = cb_cur_addr();
        m816_emit_fp_shr32(M816_DP_PTR1);
        skip_add = cb_pc();
        cb_emit8_8(M816_BCC, 0);
        cb_emit8(M816_CLC);
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP2);
        cb_emit8_8(M816_ADC_DP, M816_DP_PTR0);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP2);
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP2 + 2);
        cb_emit8_8(M816_ADC_DP, M816_DP_PTR0 + 2);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP2 + 2);
        cb_patch_locally8(skip_add + 1, (u8)(cb_pc() - (skip_add + 2)));
        m816_emit_fp_shr32(M816_DP_TMP2);
        cb_emit8(M816_DEY);
        cb_emit8_8(M816_BNE, (u8)((i8)((i32)loop_pc - (i32)(cb_cur_addr() + 2))));

        /* Product bit 23 or bit 24 is set; normalize:
           After 24 shr1s, product sits at bit 22..23 (aligned so bit 23 = $0080 in hi if >= 2.0,
           or bit 22 = $0040 if < 2.0!). Wait: 1.0 * 1.0 = (2^23)*(2^23) >> 24 = 2^22 ($0040)! */
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP2 + 2);
        emit8_16(M816_AND_IMM, 0x0080);
        norm_done = cb_pc();
        cb_emit8_8(M816_BEQ, 0);
        cb_emit8_8(M816_INC_DP, M816_DP_RET);
        cb_emit8_8(M816_BRA, 4);
        cb_patch_locally8(norm_done + 1, (u8)(cb_pc() - (norm_done + 2)));
        m816_emit_fp_shl32(M816_DP_TMP2);

        /* Pack DP_TMP2 into DP_TMP0 */
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP2);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP0);
        cb_emit8_8(M816_LDA_DP, M816_DP_RET);
        cb_emit8(M816_ASL_A);
        cb_emit8(M816_ASL_A);
        cb_emit8(M816_ASL_A);
        cb_emit8(M816_ASL_A);
        cb_emit8(M816_ASL_A);
        cb_emit8(M816_ASL_A);
        cb_emit8(M816_ASL_A);
        cb_emit8_8(M816_ORA_DP, M816_DP_RET + 2);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP1);
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP2 + 2);
        emit8_16(M816_AND_IMM, 0x007F);
        cb_emit8_8(M816_ORA_DP, M816_DP_TMP1);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP0 + 2);
        cb_emit8(M816_RTL);
    }

    /* ---- fdiv: DP_TMP0 / DP_TMP1 -> DP_TMP0 ----
     * 24-iteration restoring division of ma / mb -> 24-bit quotient in DP_TMP2 */
    {
        size_t a_nz, loop_pc, skip_sub, norm_ok;
        m816_fp_fdiv_addr = cb_cur_addr();
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0 + 2);
        emit8_16(M816_AND_IMM, 0x7FFF);
        cb_emit8_8(M816_ORA_DP, M816_DP_TMP0);
        a_nz = cb_pc();
        cb_emit8_8(M816_BNE, 0);
        cb_emit8_8(M816_STZ_DP, M816_DP_TMP0);
        cb_emit8_8(M816_STZ_DP, M816_DP_TMP0 + 2);
        cb_emit8(M816_RTL);
        cb_patch_locally8(a_nz + 1, (u8)(cb_pc() - (a_nz + 2)));

        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0 + 2);
        cb_emit8_8(M816_EOR_DP, M816_DP_TMP1 + 2);
        emit8_16(M816_AND_IMM, 0x8000);
        cb_emit8_8(M816_STA_DP, M816_DP_RET + 2);

        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0 + 2);
        emit8_16(M816_AND_IMM, 0x7FFF);
        cb_emit8(M816_ASL_A);
        cb_emit8(M816_XBA);
        emit8_16(M816_AND_IMM, 0x00FF);
        cb_emit8_8(M816_STA_DP, M816_DP_RET);
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP1 + 2);
        emit8_16(M816_AND_IMM, 0x7FFF);
        cb_emit8(M816_ASL_A);
        cb_emit8(M816_XBA);
        emit8_16(M816_AND_IMM, 0x00FF);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP2);
        cb_emit8_8(M816_LDA_DP, M816_DP_RET);
        cb_emit8(M816_SEC);
        cb_emit8_8(M816_SBC_DP, M816_DP_TMP2);
        cb_emit8(M816_CLC);
        emit8_16(M816_ADC_IMM, 127);
        cb_emit8_8(M816_STA_DP, M816_DP_RET);

        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0);
        cb_emit8_8(M816_STA_DP, M816_DP_PTR0);
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0 + 2);
        emit8_16(M816_AND_IMM, 0x007F);
        emit8_16(M816_ORA_IMM, 0x0080);
        cb_emit8_8(M816_STA_DP, M816_DP_PTR0 + 2);

        cb_emit8_8(M816_LDA_DP, M816_DP_TMP1);
        cb_emit8_8(M816_STA_DP, M816_DP_PTR1);
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP1 + 2);
        emit8_16(M816_AND_IMM, 0x007F);
        emit8_16(M816_ORA_IMM, 0x0080);
        cb_emit8_8(M816_STA_DP, M816_DP_PTR1 + 2);

        cb_emit8_8(M816_STZ_DP, M816_DP_TMP2);
        cb_emit8_8(M816_STZ_DP, M816_DP_TMP2 + 2);
        emit8_16(M816_LDY_IMM, 24);
        loop_pc = cb_cur_addr();
        m816_emit_fp_shl32(M816_DP_TMP2);
        /* If PTR0 >= PTR1: PTR0 -= PTR1, TMP2 |= 1 */
        cb_emit8(M816_SEC);
        cb_emit8_8(M816_LDA_DP, M816_DP_PTR0);
        cb_emit8_8(M816_SBC_DP, M816_DP_PTR1);
        cb_emit8_8(M816_LDA_DP, M816_DP_PTR0 + 2);
        cb_emit8_8(M816_SBC_DP, M816_DP_PTR1 + 2);
        skip_sub = cb_pc();
        cb_emit8_8(M816_BCC, 0);
        cb_emit8_8(M816_STA_DP, M816_DP_PTR0 + 2);
        cb_emit8(M816_SEC);
        cb_emit8_8(M816_LDA_DP, M816_DP_PTR0);
        cb_emit8_8(M816_SBC_DP, M816_DP_PTR1);
        cb_emit8_8(M816_STA_DP, M816_DP_PTR0);
        cb_emit8_8(M816_INC_DP, M816_DP_TMP2);
        cb_patch_locally8(skip_sub + 1, (u8)(cb_pc() - (skip_sub + 2)));
        m816_emit_fp_shl32(M816_DP_PTR0);
        cb_emit8(M816_DEY);
        cb_emit8_8(M816_BNE, (u8)((i8)((i32)loop_pc - (i32)(cb_cur_addr() + 2))));

        /* Normalize left if bit 23 = 0 */
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP2 + 2);
        emit8_16(M816_AND_IMM, 0x0080);
        norm_ok = cb_pc();
        cb_emit8_8(M816_BNE, 0);
        m816_emit_fp_shl32(M816_DP_TMP2);
        cb_emit8_8(M816_DEC_DP, M816_DP_RET);
        cb_patch_locally8(norm_ok + 1, (u8)(cb_pc() - (norm_ok + 2)));

        cb_emit8_8(M816_LDA_DP, M816_DP_TMP2);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP0);
        cb_emit8_8(M816_LDA_DP, M816_DP_RET);
        cb_emit8(M816_ASL_A);
        cb_emit8(M816_ASL_A);
        cb_emit8(M816_ASL_A);
        cb_emit8(M816_ASL_A);
        cb_emit8(M816_ASL_A);
        cb_emit8(M816_ASL_A);
        cb_emit8(M816_ASL_A);
        cb_emit8_8(M816_ORA_DP, M816_DP_RET + 2);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP1);
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP2 + 2);
        emit8_16(M816_AND_IMM, 0x007F);
        cb_emit8_8(M816_ORA_DP, M816_DP_TMP1);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP0 + 2);
        cb_emit8(M816_RTL);
    }
}

static void emit_fp_helpers(void) {
    cb_begin_sec(cb_cur_addr());
    emit_fp_conv_cmp();
    emit_fp_fadd_fsub();
    emit_fp_fmul_fdiv();
    cb_set_helper_addr(H816_FP_FADD, m816_fp_fadd_addr);
    cb_set_helper_addr(H816_FP_FSUB, m816_fp_fsub_addr);
    cb_set_helper_addr(H816_FP_FMUL, m816_fp_fmul_addr);
    cb_set_helper_addr(H816_FP_FDIV, m816_fp_fdiv_addr);
    cb_set_helper_addr(H816_FP_W2F, m816_fp_w2f_addr);
    cb_set_helper_addr(H816_FP_F2W, m816_fp_f2w_addr);
    cb_set_helper_addr(H816_FP_I322F, m816_fp_i322f_addr);
    cb_set_helper_addr(H816_FP_F2I32, m816_fp_f2i32_addr);
    cb_set_helper_addr(H816_FP_FCMP, m816_fp_fcmp_addr);
    cb_end_sec();
}

static void m816_emit_helpers(void) {
    if (cb_helper_needed(H816_MUL16) && cb_helper_addr(H816_MUL16) == 0)
        emit_mul16_helper();
    if ((cb_helper_needed(H816_UDIVMOD16) || cb_helper_needed(H816_SDIVMOD16)) &&
        cb_helper_addr(H816_UDIVMOD16) == 0)
        emit_udivmod16_helper();
    if (cb_helper_needed(H816_SDIVMOD16) && cb_helper_addr(H816_SDIVMOD16) == 0)
        emit_sdivmod16_helper();
    if (cb_helper_needed(H816_SHL16) && cb_helper_addr(H816_SHL16) == 0)
        emit_shift16_helper(OP_LSHIFT, H816_SHL16);
    if (cb_helper_needed(H816_SHR16) && cb_helper_addr(H816_SHR16) == 0)
        emit_shift16_helper(OP_RSHIFT, H816_SHR16);
    if (cb_helper_needed(H816_ASHR16) && cb_helper_addr(H816_ASHR16) == 0)
        emit_shift16_helper(OP_ARSHIFT, H816_ASHR16);
    if (cb_helper_needed(H816_BCOPY) && cb_helper_addr(H816_BCOPY) == 0)
        emit_bcopy_helper();
    if ((cb_helper_needed(H816_FP_FADD) || cb_helper_needed(H816_FP_FSUB) ||
         cb_helper_needed(H816_FP_FMUL) || cb_helper_needed(H816_FP_FDIV) ||
         cb_helper_needed(H816_FP_W2F) || cb_helper_needed(H816_FP_F2W) ||
         cb_helper_needed(H816_FP_I322F) || cb_helper_needed(H816_FP_F2I32) ||
         cb_helper_needed(H816_FP_FCMP)) &&
        cb_helper_addr(H816_FP_FADD) == 0)
        emit_fp_helpers();
}


/* ---- Shared branch, call, and relocation helpers ---- */

static void m816_call(size_t target_addr) { emit8_24(M816_JSL, (u32)target_addr); }

static int m816_take_short_fwd(int *out_bidx) {
    int idx = m816_br_idx++;
    if (idx >= m816_br_long.len)
        VEC_PUSH(m816_br_long, 0);
    *out_bidx = idx;
    return ir4_has_opt(IR4_OPT_SHORT_BR) && !m816_br_long.data[idx];
}

static size_t m816_emit_fwd_short(u8 op, int bidx) {
    size_t pc = cb_pc();
    M816FwdPatch *fp = VEC_ADD(m816_fwd_list);
    fp->patch_pc = pc;
    fp->br_idx = bidx;
    cb_emit8_8(op, 0);
    return pc;
}

static void m816_patch_fwd(size_t patch_offset) {
    if (cb_read_u8(patch_offset) != M816_BRL) {
        i32 rel = (i32)cb_pc() - (i32)(patch_offset + 2);
        if (rel >= -128 && rel <= 127) {
            cb_patch_locally8(patch_offset + 1, (u8)(i8)rel);
        } else {
            int k;
            for (k = 0; k < m816_fwd_list.len; k++) {
                if (m816_fwd_list.data[k].patch_pc == patch_offset) {
                    m816_br_long.data[m816_fwd_list.data[k].br_idx] = 1;
                    break;
                }
            }
            m816_br_need_relax = 1;
        }
        return;
    }
    {
        i32 rel = (i32)cb_pc() - (i32)(patch_offset + 3);
        cb_patch_locally16(patch_offset + 1, (u16)(rel & 0xFFFF));
    }
}

static void m816_patch_call(size_t call_pc, size_t call_addr, size_t target_addr) {
    (void)call_addr;
    cb_patch_globally24(call_pc + 1, (u32)target_addr);
}

static void m816_patch_fn(size_t patch_pc, size_t patch_addr, size_t target_addr) {
    size_t delta = (size_t)cb_read_u8(patch_pc) | ((size_t)cb_read_u8(patch_pc + 1) << 8);
    (void)patch_addr;
    cb_patch_globally16(patch_pc, (u16)(target_addr & 0xFFFF));
    cb_patch_globally8(patch_pc + delta, (u8)((target_addr >> 16) & 0xFF));
}

/* ---- Register-Stack Backend (reg_be_65816, word_bytes = 4) ---- */

static int m816_cur_recursive = 0;
void be_65816_set_cur_recursive(int is_rec) { m816_cur_recursive = is_rec ? 1 : 0; }

#define REG816_NUM_LOC 10
#define REG816_SCR0    0xCCU

static const u8 reg816_gp_stk[8] = {0x84, 0x88, 0x8C, 0x90, 0x94, 0x98, 0x9C, 0xA0};
static const u8 reg816_gp_loc[REG816_NUM_LOC] = {0xA4, 0xA8, 0xAC, 0xB0, 0xB4,
                                                 0xB8, 0xBC, 0xC0, 0xC4, 0xC8};

static u32 reg816_frame_bytes = 0;
static int reg816_in_main = 0;
static int reg816_use_hw_stack = 0;
static u8 reg816_loc_bytes[REG816_NUM_LOC];

static void reg816_mov_reg(u8 dst, u8 src, StackType type) {
    if (dst == src)
        return;
    cb_emit8_8(M816_LDA_DP, src);
    cb_emit8_8(M816_STA_DP, dst);
    if (type == TY_A) {
        emit_sep_m();
        cb_emit8_8(M816_LDA_DP, (u8)(src + 2));
        cb_emit8_8(M816_STA_DP, (u8)(dst + 2));
        emit_rep_m();
    } else if (type == TY_I32 || type == TY_F) {
        cb_emit8_8(M816_LDA_DP, (u8)(src + 2));
        cb_emit8_8(M816_STA_DP, (u8)(dst + 2));
    }
}

static void reg816_dp_add24_imm(u8 dp_dst, u8 dp_src, i32 delta) {
    u16 lo = (u16)(delta & 0xFFFF);
    i32 hi_s = (delta >> 16);
    u8 hi8 = (u8)(hi_s & 0xFF);
    if (delta == 0) {
        reg816_mov_reg(dp_dst, dp_src, TY_A);
        return;
    }
    cb_emit8(M816_CLC);
    cb_emit8_8(M816_LDA_DP, dp_src);
    emit8_16(M816_ADC_IMM, lo);
    cb_emit8_8(M816_STA_DP, dp_dst);
    emit_sep_m();
    cb_emit8_8(M816_LDA_DP, (u8)(dp_src + 2));
    cb_emit8_8(M816_ADC_IMM, hi8);
    cb_emit8_8(M816_STA_DP, (u8)(dp_dst + 2));
    emit_rep_m();
}

static void reg816_store_ind_y(u8 reg, StackType type, u8 base_dp, u16 y_off) {
    emit8_16(M816_LDY_IMM, y_off);
    cb_emit8_8(M816_LDA_DP, reg);
    cb_emit8_8(M816_STA_IDLY, base_dp);
    if (type == TY_A) {
        cb_emit8(M816_INY);
        cb_emit8(M816_INY);
        emit_sep_m();
        cb_emit8_8(M816_LDA_DP, (u8)(reg + 2));
        cb_emit8_8(M816_STA_IDLY, base_dp);
        emit_rep_m();
    } else if (type == TY_I32 || type == TY_F) {
        cb_emit8(M816_INY);
        cb_emit8(M816_INY);
        cb_emit8_8(M816_LDA_DP, (u8)(reg + 2));
        cb_emit8_8(M816_STA_IDLY, base_dp);
    }
}

static void reg816_load_ind_y(u8 reg, StackType type, u8 base_dp, u16 y_off) {
    emit8_16(M816_LDY_IMM, y_off);
    cb_emit8_8(M816_LDA_IDLY, base_dp);
    cb_emit8_8(M816_STA_DP, reg);
    if (type == TY_A) {
        cb_emit8(M816_INY);
        cb_emit8(M816_INY);
        emit_sep_m();
        cb_emit8_8(M816_LDA_IDLY, base_dp);
        cb_emit8_8(M816_STA_DP, (u8)(reg + 2));
        emit_rep_m();
    } else if (type == TY_I32 || type == TY_F) {
        cb_emit8(M816_INY);
        cb_emit8(M816_INY);
        cb_emit8_8(M816_LDA_IDLY, base_dp);
        cb_emit8_8(M816_STA_DP, (u8)(reg + 2));
    }
}

static void reg816_spill_store(u8 reg, StackType type, i32 frame_off) {
    u32 off = reg816_frame_bytes - (u32)frame_off;
    if (frame_off <= 0 || (u32)frame_off > reg816_frame_bytes)
        ir4_die("reg816_spill_store: frame_off out of bounds");
    if (reg816_use_hw_stack) {
        u8 sr = (u8)(1U + off);
        cb_emit8_8(M816_LDA_DP, reg);
        cb_emit8_8(M816_STA_SR, sr);
        if (type == TY_A) {
            emit_sep_m();
            cb_emit8_8(M816_LDA_DP, (u8)(reg + 2));
            cb_emit8_8(M816_STA_SR, (u8)(sr + 2));
            emit_rep_m();
        } else if (type == TY_I32 || type == TY_F) {
            cb_emit8_8(M816_LDA_DP, (u8)(reg + 2));
            cb_emit8_8(M816_STA_SR, (u8)(sr + 2));
        }
        return;
    }
    reg816_store_ind_y(reg, type, M816_DP_LFP, (u16)off);
}

static void reg816_spill_load(u8 reg, StackType type, i32 frame_off) {
    u32 off = reg816_frame_bytes - (u32)frame_off;
    if (frame_off <= 0 || (u32)frame_off > reg816_frame_bytes)
        ir4_die("reg816_spill_load: frame_off out of bounds");
    if (reg816_use_hw_stack) {
        u8 sr = (u8)(1U + off);
        cb_emit8_8(M816_LDA_SR, sr);
        cb_emit8_8(M816_STA_DP, reg);
        if (type == TY_A) {
            emit_sep_m();
            cb_emit8_8(M816_LDA_SR, (u8)(sr + 2));
            cb_emit8_8(M816_STA_DP, (u8)(reg + 2));
            emit_rep_m();
        } else if (type == TY_I32 || type == TY_F) {
            cb_emit8_8(M816_LDA_SR, (u8)(sr + 2));
            cb_emit8_8(M816_STA_DP, (u8)(reg + 2));
        }
        return;
    }
    reg816_load_ind_y(reg, type, M816_DP_LFP, (u16)off);
}

static void reg816_local_addr(u8 dst_reg, i32 frame_off) {
    u32 off = reg816_frame_bytes - (u32)frame_off;
    if (frame_off <= 0 || (u32)frame_off > reg816_frame_bytes)
        ir4_die("reg816_local_addr: frame_off out of bounds");
    if (reg816_use_hw_stack) {
        cb_emit8(M816_TSC);
        cb_emit8(M816_CLC);
        emit8_16(M816_ADC_IMM, (u16)(1U + off));
        cb_emit8_8(M816_STA_DP, dst_reg);
        cb_emit8_8(M816_STZ_DP, (u8)(dst_reg + 2));
        return;
    }
    reg816_dp_add24_imm(dst_reg, M816_DP_LFP, (i32)off);
}

static void reg816_sp_adj(i32 delta) {
    reg816_dp_add24_imm(M816_DP_RSP, M816_DP_RSP, delta);
}

static void reg816_store_out_arg(u8 src_reg, StackType type, u32 sp_off) {
    reg816_store_ind_y(src_reg, type, M816_DP_RSP, (u16)sp_off);
}

static void reg816_mov_imm_w(u8 dst, i32 val) {
    u16 lo = (u16)(val & 0xFFFF);
    if (lo == 0) {
        cb_emit8_8(M816_STZ_DP, dst);
    } else {
        emit8_16(M816_LDA_IMM, lo);
        cb_emit8_8(M816_STA_DP, dst);
    }
}

static void reg816_mov_imm(u8 dst, i32 val) {
    u16 lo = (u16)(val & 0xFFFF);
    u16 hi = (u16)(((u32)val >> 16) & 0xFFFF);
    if (lo == 0) {
        cb_emit8_8(M816_STZ_DP, dst);
    } else {
        emit8_16(M816_LDA_IMM, lo);
        cb_emit8_8(M816_STA_DP, dst);
    }
    if (hi == 0) {
        cb_emit8_8(M816_STZ_DP, (u8)(dst + 2));
    } else {
        emit8_16(M816_LDA_IMM, hi);
        cb_emit8_8(M816_STA_DP, (u8)(dst + 2));
    }
}

static void reg816_mov_uimm32(u8 dst, u32 val) {
    reg816_mov_imm(dst, (i32)val);
}

static void reg816_mov_fconst(u8 dst, double val) {
    float f = (float)val;
    u32 bits;
    memcpy(&bits, &f, 4);
    reg816_mov_uimm32(dst, bits);
}

static void reg816_load_data_addr(u8 dst, size_t offset) {
    emit_dp_data_addr(dst, offset);
}

static size_t reg816_load_fn_addr(u8 dst, size_t target_addr) {
    size_t pc, bank_pc;
    cb_emit8(M816_LDA_IMM);
    pc = cb_pc();
    cb_emit16((u16)(target_addr & 0xFFFF));
    cb_emit8_8(M816_STA_DP, dst);
    emit_sep_m();
    cb_emit8(M816_LDA_IMM);
    bank_pc = cb_pc();
    cb_emit8((u8)((target_addr >> 16) & 0xFF));
    cb_emit8_8(M816_STA_DP, (u8)(dst + 2));
    emit_rep_m();
    if (target_addr == 0)
        cb_patch_locally16(pc, (u16)(bank_pc - pc));
    return pc;
}

static void reg816_fn_begin(const char *name, const u8 used_loc_regs[RB_COUNT], u32 frame_bytes,
                            int param_cnt, const LocalVar *locals, const u8 *loc_is_reg,
                            const u8 *loc_reg, const i32 *loc_off, int total_locals) {
    u8 gp_used = used_loc_regs[RB_GP];
    int i, out_slot = 0;

    ensure_rt_data();
    m816_br_idx = 0;
    m816_br_need_relax = 0;
    m816_fwd_list.len = 0;
    m816_jtab_list.len = 0;
    m816_fn_push_list.len = m816_fn_push_mark;
    reg816_frame_bytes = frame_bytes;
    reg816_in_main = (strcmp(name, "main") == 0);
    reg816_use_hw_stack = (ir4_has_opt(IR4_OPT_FAST_FRM) && !m816_cur_recursive &&
                           frame_bytes > 0 && frame_bytes <= 64U && param_cnt <= 8);
    for (i = 0; i < REG816_NUM_LOC; i++)
        reg816_loc_bytes[i] = 2;
    for (i = 0; i < total_locals; i++) {
        if (loc_is_reg[i] && locals[i].type != TY_W) {
            int j;
            for (j = 0; j < REG816_NUM_LOC; j++) {
                if (reg816_gp_loc[j] == loc_reg[i]) {
                    reg816_loc_bytes[j] = 4;
                    break;
                }
            }
        }
    }

    if (reg816_in_main) {
        cb_emit8_8(M816_LDA_DP, M816_DP_LFP);
        cb_emit8_8(M816_STA_DP, M816_DP_RSP);
        cb_emit8_8(M816_LDA_DP, M816_DP_LFP + 2);
        cb_emit8_8(M816_STA_DP, M816_DP_RSP + 2);
    }

    if (frame_bytes > 0 && !reg816_use_hw_stack) {
        /* Save caller's DP_LFP on hardware stack */
        cb_emit8_8(M816_LDA_DP, M816_DP_LFP);
        cb_emit8(M816_PHA);
        cb_emit8_8(M816_LDA_DP, M816_DP_LFP + 2);
        cb_emit8(M816_PHA);
    }

    /* Save callee-saved DP loc_regs on hardware stack */
    for (i = 0; i < gp_used; i++) {
        u8 r = reg816_gp_loc[i];
        cb_emit8_8(M816_LDA_DP, r);
        cb_emit8(M816_PHA);
        if (reg816_loc_bytes[i] > 2) {
            cb_emit8_8(M816_LDA_DP, (u8)(r + 2));
            cb_emit8(M816_PHA);
        }
    }

    if (reg816_use_hw_stack) {
        cb_emit8(M816_TSC);
        cb_emit8(M816_SEC);
        emit8_16(M816_SBC_IMM, (u16)frame_bytes);
        cb_emit8(M816_TCS);
    } else if (frame_bytes > 0) {
        reg816_dp_add24_imm(M816_DP_RSP, M816_DP_RSP, -(i32)frame_bytes);
        cb_emit8_8(M816_LDA_DP, M816_DP_RSP);
        cb_emit8_8(M816_STA_DP, M816_DP_LFP);
        cb_emit8_8(M816_LDA_DP, M816_DP_RSP + 2);
        cb_emit8_8(M816_STA_DP, M816_DP_LFP + 2);
    }

    /* Incoming parameters */
    for (i = 0; i < param_cnt; i++) {
        StackType ty = locals[i].type;
        if (i < 8) {
            u8 src = reg816_gp_stk[i];
            if (loc_is_reg[i])
                reg816_mov_reg(loc_reg[i], src, ty);
            else
                reg816_spill_store(src, ty, loc_off[i]);
        } else {
            u32 caller_off = frame_bytes + (u32)out_slot * 4U;
            u8 base_dp = (frame_bytes > 0) ? M816_DP_LFP : M816_DP_RSP;
            u8 dst = loc_is_reg[i] ? loc_reg[i] : REG816_SCR0;
            out_slot++;
            reg816_load_ind_y(dst, ty, base_dp, (u16)caller_off);
            if (!loc_is_reg[i])
                reg816_spill_store(dst, ty, loc_off[i]);
        }
    }

    /* Zero-initialize non-array local variables */
    for (i = param_cnt; i < total_locals; i++) {
        if (locals[i].size > 0)
            continue;
        if (loc_is_reg[i]) {
            cb_emit8_8(M816_STZ_DP, loc_reg[i]);
            if (locals[i].type != TY_W)
                cb_emit8_8(M816_STZ_DP, (u8)(loc_reg[i] + 2));
        } else {
            cb_emit8_8(M816_STZ_DP, REG816_SCR0);
            if (locals[i].type != TY_W)
                cb_emit8_8(M816_STZ_DP, (u8)(REG816_SCR0 + 2));
            reg816_spill_store(REG816_SCR0, locals[i].type, loc_off[i]);
        }
    }
}

static void reg816_emit_epilogue(const u8 used_loc_regs[RB_COUNT], u32 frame_bytes) {
    u8 gp_used = used_loc_regs[RB_GP];
    u8 i;

    if (reg816_use_hw_stack) {
        cb_emit8(M816_TSC);
        cb_emit8(M816_CLC);
        emit8_16(M816_ADC_IMM, (u16)frame_bytes);
        cb_emit8(M816_TCS);
    } else if (frame_bytes > 0) {
        reg816_dp_add24_imm(M816_DP_RSP, M816_DP_LFP, (i32)frame_bytes);
    }

    for (i = gp_used; i > 0; i--) {
        u8 r = reg816_gp_loc[i - 1];
        if (reg816_loc_bytes[i - 1] > 2) {
            cb_emit8(M816_PLA);
            cb_emit8_8(M816_STA_DP, (u8)(r + 2));
        }
        cb_emit8(M816_PLA);
        cb_emit8_8(M816_STA_DP, r);
    }

    if (frame_bytes > 0 && !reg816_use_hw_stack) {
        cb_emit8(M816_PLA);
        cb_emit8_8(M816_STA_DP, M816_DP_LFP + 2);
        cb_emit8(M816_PLA);
        cb_emit8_8(M816_STA_DP, M816_DP_LFP);
    }
}

static void reg816_fn_end(const u8 used_loc_regs[RB_COUNT], u32 frame_bytes) {
    if (reg816_in_main) {
        /* sim65816 / x16gs read main's 16-bit :i return value from $0200,X */
        cb_emit8(M816_DEX);
        cb_emit8(M816_DEX);
        cb_emit8_8(M816_LDA_DP, reg816_gp_stk[0]);
        emit8_16(M816_STA_ABSX, M816_STACK_BASE);
    }
    reg816_emit_epilogue(used_loc_regs, frame_bytes);
    cb_emit8(M816_RTL);
}

static size_t reg816_tail_call(size_t target_addr, const u8 used_loc_regs[RB_COUNT],
                               u32 frame_bytes) {
    size_t call_pc;
    reg816_emit_epilogue(used_loc_regs, frame_bytes);
    call_pc = cb_pc();
    emit8_24(M816_JML, (u32)target_addr);
    return call_pc;
}

static void reg816_emit_bool_from_branch(u8 dst, size_t true_br) {
    size_t done_br;
    cb_emit8_8(M816_STZ_DP, dst);
    done_br = cb_pc();
    cb_emit8_8(M816_BRA, 0);
    cb_patch_locally8(true_br + 1, (u8)(cb_pc() - (true_br + 2)));
    emit8_16(M816_LDA_IMM, 1);
    cb_emit8_8(M816_STA_DP, dst);
    cb_patch_locally8(done_br + 1, (u8)(cb_pc() - (done_br + 2)));
}

static void reg816_cmp16_to_reg(IrOp op, u8 dst, u8 lhs, u8 rhs) {
    size_t t_br;
    u8 a = lhs, b = rhs, br_op;
    if (op == OP_GT || op == OP_LE || op == OP_UGT || op == OP_ULE) {
        a = rhs;
        b = lhs;
    }
    if (op == OP_LT || op == OP_GE || op == OP_GT || op == OP_LE) {
        size_t no_ovf;
        cb_emit8_8(M816_LDA_DP, a);
        cb_emit8(M816_SEC);
        cb_emit8_8(M816_SBC_DP, b);
        no_ovf = cb_pc();
        cb_emit8_8(M816_BVC, 0);
        emit8_16(M816_EOR_IMM, 0x8000);
        cb_patch_locally8(no_ovf + 1, (u8)(cb_pc() - (no_ovf + 2)));
        br_op = (op == OP_LT || op == OP_GT) ? M816_BMI : M816_BPL;
    } else {
        cb_emit8_8(M816_LDA_DP, a);
        cb_emit8_8(M816_CMP_DP, b);
        br_op = (op == OP_EQ)                   ? M816_BEQ
                : (op == OP_NE)                 ? M816_BNE
                : (op == OP_ULT || op == OP_UGT) ? M816_BCC
                                                 : M816_BCS;
    }
    t_br = cb_pc();
    cb_emit8_8(br_op, 0);
    reg816_emit_bool_from_branch(dst, t_br);
}

static void reg816_cmp24_to_reg(IrOp op, u8 dst, u8 lhs, u8 rhs) {
    size_t f1 = 0, f2 = 0, t_br = 0, done_br;
    u8 a = lhs, b = rhs;
    int invert = (op == OP_ALE || op == OP_AGE);
    if (op == OP_AGT || op == OP_ALE) {
        a = rhs;
        b = lhs;
    }
    if (op == OP_AEQ || op == OP_ANE) {
        cb_emit8_8(M816_LDA_DP, a);
        cb_emit8_8(M816_CMP_DP, b);
        if (op == OP_AEQ) {
            f1 = cb_pc();
            cb_emit8_8(M816_BNE, 0);
            emit_sep_m();
            cb_emit8_8(M816_LDA_DP, (u8)(a + 2));
            cb_emit8_8(M816_CMP_DP, (u8)(b + 2));
            emit_rep_m();
            f2 = cb_pc();
            cb_emit8_8(M816_BNE, 0);
            emit8_16(M816_LDA_IMM, 1);
            cb_emit8_8(M816_STA_DP, dst);
            done_br = cb_pc();
            cb_emit8_8(M816_BRA, 0);
            cb_patch_locally8(f1 + 1, (u8)(cb_pc() - (f1 + 2)));
            cb_patch_locally8(f2 + 1, (u8)(cb_pc() - (f2 + 2)));
            cb_emit8_8(M816_STZ_DP, dst);
            cb_patch_locally8(done_br + 1, (u8)(cb_pc() - (done_br + 2)));
        } else {
            t_br = cb_pc();
            cb_emit8_8(M816_BNE, 0);
            emit_sep_m();
            cb_emit8_8(M816_LDA_DP, (u8)(a + 2));
            cb_emit8_8(M816_CMP_DP, (u8)(b + 2));
            emit_rep_m();
            f1 = cb_pc();
            cb_emit8_8(M816_BNE, 0);
            cb_emit8_8(M816_STZ_DP, dst);
            done_br = cb_pc();
            cb_emit8_8(M816_BRA, 0);
            cb_patch_locally8(t_br + 1, (u8)(cb_pc() - (t_br + 2)));
            cb_patch_locally8(f1 + 1, (u8)(cb_pc() - (f1 + 2)));
            emit8_16(M816_LDA_IMM, 1);
            cb_emit8_8(M816_STA_DP, dst);
            cb_patch_locally8(done_br + 1, (u8)(cb_pc() - (done_br + 2)));
        }
        return;
    }
    /* OP_ALT/OP_AGT/OP_ALE/OP_AGE (normalized to a < b, inverted for ALE/AGE) */
    emit_sep_m();
    cb_emit8_8(M816_LDA_DP, (u8)(a + 2));
    cb_emit8_8(M816_CMP_DP, (u8)(b + 2));
    emit_rep_m();
    t_br = cb_pc();
    cb_emit8_8(M816_BCC, 0);
    f1 = cb_pc();
    cb_emit8_8(M816_BNE, 0);
    cb_emit8_8(M816_LDA_DP, a);
    cb_emit8_8(M816_CMP_DP, b);
    f2 = cb_pc();
    cb_emit8_8(M816_BCC, 0);
    cb_patch_locally8(f1 + 1, (u8)(cb_pc() - (f1 + 2)));
    if (invert) {
        emit8_16(M816_LDA_IMM, 1);
        cb_emit8_8(M816_STA_DP, dst);
    } else {
        cb_emit8_8(M816_STZ_DP, dst);
    }
    done_br = cb_pc();
    cb_emit8_8(M816_BRA, 0);
    cb_patch_locally8(t_br + 1, (u8)(cb_pc() - (t_br + 2)));
    cb_patch_locally8(f2 + 1, (u8)(cb_pc() - (f2 + 2)));
    if (invert) {
        cb_emit8_8(M816_STZ_DP, dst);
    } else {
        emit8_16(M816_LDA_IMM, 1);
        cb_emit8_8(M816_STA_DP, dst);
    }
    cb_patch_locally8(done_br + 1, (u8)(cb_pc() - (done_br + 2)));
}

static void reg816_cmp32_to_reg(IrOp op, u8 dst, u8 lhs, u8 rhs) {
    size_t hi_t = 0, hi_f = 0, lo_t = 0, done_br;
    u8 a = lhs, b = rhs;
    int is_signed = (op == OP_LT32 || op == OP_GT32 || op == OP_LE32 || op == OP_GE32);
    if (op == OP_GT32 || op == OP_LE32 || op == OP_UGT32 || op == OP_ULE32) {
        a = rhs;
        b = lhs;
    }
    if (op == OP_EQ32 || op == OP_NE32) {
        cb_emit8_8(M816_LDA_DP, a);
        cb_emit8_8(M816_CMP_DP, b);
        if (op == OP_EQ32) {
            hi_f = cb_pc();
            cb_emit8_8(M816_BNE, 0);
            cb_emit8_8(M816_LDA_DP, (u8)(a + 2));
            cb_emit8_8(M816_CMP_DP, (u8)(b + 2));
            lo_t = cb_pc();
            cb_emit8_8(M816_BNE, 0);
            emit8_16(M816_LDA_IMM, 1);
            cb_emit8_8(M816_STA_DP, dst);
            done_br = cb_pc();
            cb_emit8_8(M816_BRA, 0);
            cb_patch_locally8(hi_f + 1, (u8)(cb_pc() - (hi_f + 2)));
            cb_patch_locally8(lo_t + 1, (u8)(cb_pc() - (lo_t + 2)));
            cb_emit8_8(M816_STZ_DP, dst);
            cb_patch_locally8(done_br + 1, (u8)(cb_pc() - (done_br + 2)));
        } else {
            hi_t = cb_pc();
            cb_emit8_8(M816_BNE, 0);
            cb_emit8_8(M816_LDA_DP, (u8)(a + 2));
            cb_emit8_8(M816_CMP_DP, (u8)(b + 2));
            lo_t = cb_pc();
            cb_emit8_8(M816_BNE, 0);
            cb_emit8_8(M816_STZ_DP, dst);
            done_br = cb_pc();
            cb_emit8_8(M816_BRA, 0);
            cb_patch_locally8(hi_t + 1, (u8)(cb_pc() - (hi_t + 2)));
            cb_patch_locally8(lo_t + 1, (u8)(cb_pc() - (lo_t + 2)));
            emit8_16(M816_LDA_IMM, 1);
            cb_emit8_8(M816_STA_DP, dst);
            cb_patch_locally8(done_br + 1, (u8)(cb_pc() - (done_br + 2)));
        }
        return;
    }

    /* Ordering: compare high 16 bits; if equal, compare low 16 bits unsigned */
    if (is_signed) {
        size_t no_ovf;
        int want_lt = (op == OP_LT32 || op == OP_GT32);
        cb_emit8_8(M816_LDA_DP, (u8)(a + 2));
        cb_emit8(M816_SEC);
        cb_emit8_8(M816_SBC_DP, (u8)(b + 2));
        hi_f = cb_pc();
        cb_emit8_8(M816_BEQ, 0); /* high words equal -> test low */
        no_ovf = cb_pc();
        cb_emit8_8(M816_BVC, 0);
        emit8_16(M816_EOR_IMM, 0x8000);
        cb_patch_locally8(no_ovf + 1, (u8)(cb_pc() - (no_ovf + 2)));
        hi_t = cb_pc();
        cb_emit8_8(want_lt ? M816_BMI : M816_BPL, 0);
        done_br = cb_pc();
        cb_emit8_8(M816_BRA, 0); /* false */
        cb_patch_locally8(hi_f + 1, (u8)(cb_pc() - (hi_f + 2)));
        cb_emit8_8(M816_LDA_DP, a);
        cb_emit8_8(M816_CMP_DP, b);
        lo_t = cb_pc();
        cb_emit8_8(want_lt ? M816_BCC : M816_BCS, 0);
        cb_patch_locally8(done_br + 1, (u8)(cb_pc() - (done_br + 2)));
        cb_emit8_8(M816_STZ_DP, dst);
        done_br = cb_pc();
        cb_emit8_8(M816_BRA, 0);
        cb_patch_locally8(hi_t + 1, (u8)(cb_pc() - (hi_t + 2)));
        cb_patch_locally8(lo_t + 1, (u8)(cb_pc() - (lo_t + 2)));
        emit8_16(M816_LDA_IMM, 1);
        cb_emit8_8(M816_STA_DP, dst);
        cb_patch_locally8(done_br + 1, (u8)(cb_pc() - (done_br + 2)));
    } else {
        int want_lt = (op == OP_ULT32 || op == OP_UGT32);
        cb_emit8_8(M816_LDA_DP, (u8)(a + 2));
        cb_emit8_8(M816_CMP_DP, (u8)(b + 2));
        hi_f = cb_pc();
        cb_emit8_8(M816_BEQ, 0);
        hi_t = cb_pc();
        cb_emit8_8(want_lt ? M816_BCC : M816_BCS, 0);
        done_br = cb_pc();
        cb_emit8_8(M816_BRA, 0);
        cb_patch_locally8(hi_f + 1, (u8)(cb_pc() - (hi_f + 2)));
        cb_emit8_8(M816_LDA_DP, a);
        cb_emit8_8(M816_CMP_DP, b);
        lo_t = cb_pc();
        cb_emit8_8(want_lt ? M816_BCC : M816_BCS, 0);
        cb_patch_locally8(done_br + 1, (u8)(cb_pc() - (done_br + 2)));
        cb_emit8_8(M816_STZ_DP, dst);
        done_br = cb_pc();
        cb_emit8_8(M816_BRA, 0);
        cb_patch_locally8(hi_t + 1, (u8)(cb_pc() - (hi_t + 2)));
        cb_patch_locally8(lo_t + 1, (u8)(cb_pc() - (lo_t + 2)));
        emit8_16(M816_LDA_IMM, 1);
        cb_emit8_8(M816_STA_DP, dst);
        cb_patch_locally8(done_br + 1, (u8)(cb_pc() - (done_br + 2)));
    }
}

static void reg816_alu_reg(IrOp op, u8 dst, u8 lhs, u8 rhs) {
    switch (op) {
    case OP_ADD:
        cb_emit8(M816_CLC);
        cb_emit8_8(M816_LDA_DP, lhs);
        cb_emit8_8(M816_ADC_DP, rhs);
        cb_emit8_8(M816_STA_DP, dst);
        break;
    case OP_SUB:
        cb_emit8(M816_SEC);
        cb_emit8_8(M816_LDA_DP, lhs);
        cb_emit8_8(M816_SBC_DP, rhs);
        cb_emit8_8(M816_STA_DP, dst);
        break;
    case OP_AND:
        cb_emit8_8(M816_LDA_DP, lhs);
        cb_emit8_8(M816_AND_DP, rhs);
        cb_emit8_8(M816_STA_DP, dst);
        break;
    case OP_OR:
        cb_emit8_8(M816_LDA_DP, lhs);
        cb_emit8_8(M816_ORA_DP, rhs);
        cb_emit8_8(M816_STA_DP, dst);
        break;
    case OP_XOR:
        cb_emit8_8(M816_LDA_DP, lhs);
        cb_emit8_8(M816_EOR_DP, rhs);
        cb_emit8_8(M816_STA_DP, dst);
        break;
    case OP_INVERT:
        cb_emit8_8(M816_LDA_DP, lhs);
        emit8_16(M816_EOR_IMM, 0xFFFF);
        cb_emit8_8(M816_STA_DP, dst);
        break;
    case OP_SEXT: {
        size_t pos_br;
        cb_emit8_8(M816_LDA_DP, lhs);
        emit8_16(M816_AND_IMM, 0x00FF);
        emit8_16(M816_CMP_IMM, 0x0080);
        pos_br = cb_pc();
        cb_emit8_8(M816_BCC, 0);
        emit8_16(M816_ORA_IMM, 0xFF00);
        cb_patch_locally8(pos_br + 1, (u8)(cb_pc() - (pos_br + 2)));
        cb_emit8_8(M816_STA_DP, dst);
        break;
    }
    case OP_MUL:
        cb_emit8_8(M816_LDA_DP, lhs);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP0);
        cb_emit8_8(M816_LDA_DP, rhs);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP1);
        m816_call_helper(H816_MUL16);
        cb_emit8_8(M816_STA_DP, dst);
        break;
    case OP_DIV:
    case OP_MOD:
    case OP_UDIV:
    case OP_UMOD:
        cb_emit8_8(M816_LDA_DP, lhs);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP0);
        cb_emit8_8(M816_LDA_DP, rhs);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP1);
        m816_call_helper((op == OP_DIV || op == OP_MOD) ? H816_SDIVMOD16 : H816_UDIVMOD16);
        cb_emit8_8(M816_LDA_DP, (op == OP_MOD || op == OP_UMOD) ? M816_DP_TMP2 : M816_DP_TMP0);
        cb_emit8_8(M816_STA_DP, dst);
        break;
    case OP_LSHIFT:
    case OP_RSHIFT:
    case OP_ARSHIFT:
        cb_emit8_8(M816_LDA_DP, rhs);
        emit8_16(M816_AND_IMM, 31);
        cb_emit8(M816_TAY);
        cb_emit8_8(M816_LDA_DP, lhs);
        m816_call_helper((u16)((op == OP_LSHIFT)   ? H816_SHL16
                               : (op == OP_RSHIFT) ? H816_SHR16
                                                   : H816_ASHR16));
        cb_emit8_8(M816_STA_DP, dst);
        break;
    case OP_EQ:
    case OP_NE:
    case OP_LT:
    case OP_GT:
    case OP_LE:
    case OP_GE:
    case OP_ULT:
    case OP_UGT:
    case OP_ULE:
    case OP_UGE:
        reg816_cmp16_to_reg(op, dst, lhs, rhs);
        break;
    case OP_AADD: {
        size_t pos_br;
        emit8_16(M816_LDY_IMM, 0);
        cb_emit8_8(M816_LDA_DP, rhs);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP0);
        pos_br = cb_pc();
        cb_emit8_8(M816_BPL, 0);
        emit8_16(M816_LDY_IMM, 0xFFFF);
        cb_patch_locally8(pos_br + 1, (u8)(cb_pc() - (pos_br + 2)));
        cb_emit8(M816_CLC);
        cb_emit8_8(M816_LDA_DP, lhs);
        cb_emit8_8(M816_ADC_DP, M816_DP_TMP0);
        cb_emit8_8(M816_STA_DP, dst);
        cb_emit8(M816_TYA);
        emit_sep_m();
        cb_emit8_8(M816_ADC_DP, (u8)(lhs + 2));
        cb_emit8_8(M816_STA_DP, (u8)(dst + 2));
        emit_rep_m();
        break;
    }
    case OP_ASUB: {
        size_t pos_br;
        emit8_16(M816_LDY_IMM, 0);
        cb_emit8_8(M816_LDA_DP, rhs);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP0);
        pos_br = cb_pc();
        cb_emit8_8(M816_BPL, 0);
        emit8_16(M816_LDY_IMM, 0xFFFF);
        cb_patch_locally8(pos_br + 1, (u8)(cb_pc() - (pos_br + 2)));
        cb_emit8(M816_SEC);
        cb_emit8_8(M816_LDA_DP, lhs);
        cb_emit8_8(M816_SBC_DP, M816_DP_TMP0);
        cb_emit8_8(M816_STA_DP, dst);
        cb_emit8_8(M816_STY_DP, M816_DP_TMP0);
        emit_sep_m();
        cb_emit8_8(M816_LDA_DP, (u8)(lhs + 2));
        cb_emit8_8(M816_SBC_DP, M816_DP_TMP0);
        cb_emit8_8(M816_STA_DP, (u8)(dst + 2));
        emit_rep_m();
        break;
    }
    case OP_AADD32:
        cb_emit8(M816_CLC);
        cb_emit8_8(M816_LDA_DP, lhs);
        cb_emit8_8(M816_ADC_DP, rhs);
        cb_emit8_8(M816_STA_DP, dst);
        emit_sep_m();
        cb_emit8_8(M816_LDA_DP, (u8)(lhs + 2));
        cb_emit8_8(M816_ADC_DP, (u8)(rhs + 2));
        cb_emit8_8(M816_STA_DP, (u8)(dst + 2));
        emit_rep_m();
        break;
    case OP_ADIFF:
        cb_emit8(M816_SEC);
        cb_emit8_8(M816_LDA_DP, lhs);
        cb_emit8_8(M816_SBC_DP, rhs);
        cb_emit8_8(M816_STA_DP, dst);
        break;
    case OP_AEQ:
    case OP_ANE:
    case OP_ALT:
    case OP_AGT:
    case OP_ALE:
    case OP_AGE:
        reg816_cmp24_to_reg(op, dst, lhs, rhs);
        break;
    case OP_W2A:
    case OP_U2I32:
        cb_emit8_8(M816_LDA_DP, lhs);
        cb_emit8_8(M816_STA_DP, dst);
        cb_emit8_8(M816_STZ_DP, (u8)(dst + 2));
        break;
    case OP_A2W:
    case OP_I322W:
        cb_emit8_8(M816_LDA_DP, lhs);
        cb_emit8_8(M816_STA_DP, dst);
        break;
    case OP_W2I32: {
        size_t pos_br;
        cb_emit8_8(M816_STZ_DP, (u8)(dst + 2));
        cb_emit8_8(M816_LDA_DP, lhs);
        cb_emit8_8(M816_STA_DP, dst);
        pos_br = cb_pc();
        cb_emit8_8(M816_BPL, 0);
        cb_emit8_8(M816_DEC_DP, (u8)(dst + 2));
        cb_patch_locally8(pos_br + 1, (u8)(cb_pc() - (pos_br + 2)));
        break;
    }
    case OP_ADD32:
        cb_emit8(M816_CLC);
        cb_emit8_8(M816_LDA_DP, lhs);
        cb_emit8_8(M816_ADC_DP, rhs);
        cb_emit8_8(M816_STA_DP, dst);
        cb_emit8_8(M816_LDA_DP, (u8)(lhs + 2));
        cb_emit8_8(M816_ADC_DP, (u8)(rhs + 2));
        cb_emit8_8(M816_STA_DP, (u8)(dst + 2));
        break;
    case OP_SUB32:
        cb_emit8(M816_SEC);
        cb_emit8_8(M816_LDA_DP, lhs);
        cb_emit8_8(M816_SBC_DP, rhs);
        cb_emit8_8(M816_STA_DP, dst);
        cb_emit8_8(M816_LDA_DP, (u8)(lhs + 2));
        cb_emit8_8(M816_SBC_DP, (u8)(rhs + 2));
        cb_emit8_8(M816_STA_DP, (u8)(dst + 2));
        break;
    case OP_AND32:
        cb_emit8_8(M816_LDA_DP, lhs);
        cb_emit8_8(M816_AND_DP, rhs);
        cb_emit8_8(M816_STA_DP, dst);
        cb_emit8_8(M816_LDA_DP, (u8)(lhs + 2));
        cb_emit8_8(M816_AND_DP, (u8)(rhs + 2));
        cb_emit8_8(M816_STA_DP, (u8)(dst + 2));
        break;
    case OP_OR32:
        cb_emit8_8(M816_LDA_DP, lhs);
        cb_emit8_8(M816_ORA_DP, rhs);
        cb_emit8_8(M816_STA_DP, dst);
        cb_emit8_8(M816_LDA_DP, (u8)(lhs + 2));
        cb_emit8_8(M816_ORA_DP, (u8)(rhs + 2));
        cb_emit8_8(M816_STA_DP, (u8)(dst + 2));
        break;
    case OP_XOR32:
        cb_emit8_8(M816_LDA_DP, lhs);
        cb_emit8_8(M816_EOR_DP, rhs);
        cb_emit8_8(M816_STA_DP, dst);
        cb_emit8_8(M816_LDA_DP, (u8)(lhs + 2));
        cb_emit8_8(M816_EOR_DP, (u8)(rhs + 2));
        cb_emit8_8(M816_STA_DP, (u8)(dst + 2));
        break;
    case OP_INV32:
        cb_emit8_8(M816_LDA_DP, lhs);
        emit8_16(M816_EOR_IMM, 0xFFFF);
        cb_emit8_8(M816_STA_DP, dst);
        cb_emit8_8(M816_LDA_DP, (u8)(lhs + 2));
        emit8_16(M816_EOR_IMM, 0xFFFF);
        cb_emit8_8(M816_STA_DP, (u8)(dst + 2));
        break;
    case OP_EQ32:
    case OP_NE32:
    case OP_LT32:
    case OP_GT32:
    case OP_LE32:
    case OP_GE32:
    case OP_ULT32:
    case OP_UGT32:
    case OP_ULE32:
    case OP_UGE32:
        reg816_cmp32_to_reg(op, dst, lhs, rhs);
        break;
    case OP_SHL32:
    case OP_RSHR32:
    case OP_ASHR32: {
        size_t done_br, loop_pc;
        cb_emit8_8(M816_LDA_DP, rhs);
        emit8_16(M816_AND_IMM, 31);
        cb_emit8_8(M816_STA_DP, M816_DP_TMP0);
        reg816_mov_reg(dst, lhs, TY_I32);
        cb_emit8_8(M816_LDA_DP, M816_DP_TMP0);
        done_br = cb_pc();
        cb_emit8_8(M816_BEQ, 0);
        cb_emit8(M816_TAY);
        loop_pc = cb_cur_addr();
        if (op == OP_SHL32) {
            cb_emit8_8(M816_ASL_DP, dst);
            cb_emit8_8(M816_ROL_DP, (u8)(dst + 2));
        } else if (op == OP_RSHR32) {
            cb_emit8_8(M816_LSR_DP, (u8)(dst + 2));
            cb_emit8_8(M816_ROR_DP, dst);
        } else {
            cb_emit8_8(M816_LDA_DP, (u8)(dst + 2));
            emit8_16(M816_CMP_IMM, 0x8000);
            cb_emit8_8(M816_ROR_DP, (u8)(dst + 2));
            cb_emit8_8(M816_ROR_DP, dst);
        }
        cb_emit8(M816_DEY);
        cb_emit8_8(M816_BNE, (u8)((i8)((i32)loop_pc - (i32)(cb_cur_addr() + 2))));
        cb_patch_locally8(done_br + 1, (u8)(cb_pc() - (done_br + 2)));
        break;
    }
    default:
        ir4_die("unsupported alu_reg op in reg_be_65816");
    }
}

static int reg816_alu_imm(IrOp op, u8 dst, u8 lhs, i32 imm) {
    switch (op) {
    case OP_ADD:
        if (imm == 0) {
            reg816_mov_reg(dst, lhs, TY_W);
            return 1;
        }
        if (dst == lhs && imm == 1) {
            cb_emit8_8(M816_INC_DP, dst);
            return 1;
        }
        if (dst == lhs && imm == -1) {
            cb_emit8_8(M816_DEC_DP, dst);
            return 1;
        }
        cb_emit8(M816_CLC);
        cb_emit8_8(M816_LDA_DP, lhs);
        emit8_16(M816_ADC_IMM, (u16)(imm & 0xFFFF));
        cb_emit8_8(M816_STA_DP, dst);
        return 1;
    case OP_SUB:
        if (imm == 0) {
            reg816_mov_reg(dst, lhs, TY_W);
            return 1;
        }
        cb_emit8(M816_SEC);
        cb_emit8_8(M816_LDA_DP, lhs);
        emit8_16(M816_SBC_IMM, (u16)(imm & 0xFFFF));
        cb_emit8_8(M816_STA_DP, dst);
        return 1;
    case OP_AND:
        cb_emit8_8(M816_LDA_DP, lhs);
        emit8_16(M816_AND_IMM, (u16)(imm & 0xFFFF));
        cb_emit8_8(M816_STA_DP, dst);
        return 1;
    case OP_OR:
        cb_emit8_8(M816_LDA_DP, lhs);
        emit8_16(M816_ORA_IMM, (u16)(imm & 0xFFFF));
        cb_emit8_8(M816_STA_DP, dst);
        return 1;
    case OP_XOR:
        cb_emit8_8(M816_LDA_DP, lhs);
        emit8_16(M816_EOR_IMM, (u16)(imm & 0xFFFF));
        cb_emit8_8(M816_STA_DP, dst);
        return 1;
    case OP_AADD:
    case OP_AADD32:
        reg816_dp_add24_imm(dst, lhs, imm);
        return 1;
    case OP_ASUB:
        reg816_dp_add24_imm(dst, lhs, -imm);
        return 1;
    case OP_LSHIFT:
    case OP_RSHIFT:
    case OP_ARSHIFT: {
        int c = (int)(imm & 31);
        if (c == 0) {
            reg816_mov_reg(dst, lhs, TY_W);
            return 1;
        }
        if (c >= 16 && (op == OP_LSHIFT || op == OP_RSHIFT)) {
            cb_emit8_8(M816_STZ_DP, dst);
            return 1;
        }
        if (c <= 4) {
            int k;
            cb_emit8_8(M816_LDA_DP, lhs);
            for (k = 0; k < c; k++) {
                if (op == OP_LSHIFT) {
                    cb_emit8(M816_ASL_A);
                } else if (op == OP_RSHIFT) {
                    cb_emit8(M816_LSR_A);
                } else {
                    emit8_16(M816_CMP_IMM, 0x8000);
                    cb_emit8(M816_ROR_A);
                }
            }
            cb_emit8_8(M816_STA_DP, dst);
            return 1;
        }
        return 0;
    }
    case OP_SHL32:
    case OP_RSHR32:
    case OP_ASHR32: {
        int c = (int)(imm & 31);
        if (c == 0) {
            reg816_mov_reg(dst, lhs, TY_I32);
            return 1;
        }
        if (c == 16 && op == OP_SHL32) {
            cb_emit8_8(M816_LDA_DP, lhs);
            cb_emit8_8(M816_STA_DP, (u8)(dst + 2));
            cb_emit8_8(M816_STZ_DP, dst);
            return 1;
        }
        if (c == 16 && op == OP_RSHR32) {
            cb_emit8_8(M816_LDA_DP, (u8)(lhs + 2));
            cb_emit8_8(M816_STA_DP, dst);
            cb_emit8_8(M816_STZ_DP, (u8)(dst + 2));
            return 1;
        }
        if (op == OP_ASHR32 ? (c == 1) : (c <= 2)) {
            int k;
            reg816_mov_reg(dst, lhs, TY_I32);
            for (k = 0; k < c; k++) {
                if (op == OP_SHL32) {
                    cb_emit8_8(M816_ASL_DP, dst);
                    cb_emit8_8(M816_ROL_DP, (u8)(dst + 2));
                } else if (op == OP_RSHR32) {
                    cb_emit8_8(M816_LSR_DP, (u8)(dst + 2));
                    cb_emit8_8(M816_ROR_DP, dst);
                } else {
                    cb_emit8_8(M816_LDA_DP, (u8)(dst + 2));
                    emit8_16(M816_CMP_IMM, 0x8000);
                    cb_emit8_8(M816_ROR_DP, (u8)(dst + 2));
                    cb_emit8_8(M816_ROR_DP, dst);
                }
            }
            return 1;
        }
        return 0;
    }
    default:
        return 0;
    }
}

static void reg816_fp_op(IrOp op, u8 dst, u8 lhs, u8 rhs) {
    if (op == OP_FNEG) {
        cb_emit8_8(M816_LDA_DP, lhs);
        cb_emit8_8(M816_STA_DP, dst);
        cb_emit8_8(M816_LDA_DP, (u8)(lhs + 2));
        emit8_16(M816_EOR_IMM, 0x8000);
        cb_emit8_8(M816_STA_DP, (u8)(dst + 2));
        return;
    }
    reg816_mov_reg(M816_DP_TMP0, lhs, TY_F);
    if (op != OP_W2F && op != OP_F2W && op != OP_I322F && op != OP_F2I32)
        reg816_mov_reg(M816_DP_TMP1, rhs, TY_F);

    if (op == OP_W2F) {
        m816_call_helper(H816_FP_W2F);
        reg816_mov_reg(dst, M816_DP_TMP0, TY_F);
    } else if (op == OP_F2W) {
        m816_call_helper(H816_FP_F2W);
        cb_emit8_8(M816_STA_DP, dst);
    } else if (op == OP_I322F) {
        m816_call_helper(H816_FP_I322F);
        reg816_mov_reg(dst, M816_DP_TMP0, TY_F);
    } else if (op == OP_F2I32) {
        m816_call_helper(H816_FP_F2I32);
        reg816_mov_reg(dst, M816_DP_TMP0, TY_F);
    } else if (op == OP_FEQ || op == OP_FNE || op == OP_FLT || op == OP_FGT ||
               op == OP_FLE || op == OP_FGE) {
        size_t t_br;
        u8 br_op;
        m816_call_helper(H816_FP_FCMP);
        if (op == OP_FEQ) {
            cb_emit8(M816_CMP_IMM);
            cb_emit16(0);
            br_op = M816_BEQ;
        } else if (op == OP_FNE) {
            cb_emit8(M816_CMP_IMM);
            cb_emit16(0);
            br_op = M816_BNE;
        } else if (op == OP_FLT) {
            cb_emit8(M816_CMP_IMM);
            cb_emit16(0);
            br_op = M816_BMI;
        } else if (op == OP_FGT) {
            cb_emit8(M816_CMP_IMM);
            cb_emit16(1);
            br_op = M816_BEQ;
        } else if (op == OP_FLE) {
            cb_emit8(M816_CMP_IMM);
            cb_emit16(1);
            br_op = M816_BNE;
        } else {
            cb_emit8(M816_CMP_IMM);
            cb_emit16(0);
            br_op = M816_BPL;
        }
        t_br = cb_pc();
        cb_emit8_8(br_op, 0);
        reg816_emit_bool_from_branch(dst, t_br);
    } else {
        u16 hid = (op == OP_FADD)   ? H816_FP_FADD
                  : (op == OP_FSUB) ? H816_FP_FSUB
                  : (op == OP_FMUL) ? H816_FP_FMUL
                                    : H816_FP_FDIV;
        m816_call_helper(hid);
        reg816_mov_reg(dst, M816_DP_TMP0, TY_F);
    }
}

static void reg816_load_mem(IrOp op, u8 dst, u8 base, i32 off) {
    u8 b = base;
    u16 y = (u16)off;
    if (off < 0 || off > 65533) {
        reg816_dp_add24_imm(M816_DP_PTR0, base, off);
        b = M816_DP_PTR0;
        y = 0;
    }
    if (y != 0)
        emit8_16(M816_LDY_IMM, y);
    switch (op) {
    case OP_I8FETCH: {
        size_t pos_br;
        emit_sep_m();
        cb_emit8_8(y == 0 ? M816_LDA_IDL : M816_LDA_IDLY, b);
        emit_rep_m();
        emit8_16(M816_AND_IMM, 0x00FF);
        emit8_16(M816_CMP_IMM, 0x0080);
        pos_br = cb_pc();
        cb_emit8_8(M816_BCC, 0);
        emit8_16(M816_ORA_IMM, 0xFF00);
        cb_patch_locally8(pos_br + 1, (u8)(cb_pc() - (pos_br + 2)));
        cb_emit8_8(M816_STA_DP, dst);
        break;
    }
    case OP_U8FETCH:
        emit_sep_m();
        cb_emit8_8(y == 0 ? M816_LDA_IDL : M816_LDA_IDLY, b);
        emit_rep_m();
        emit8_16(M816_AND_IMM, 0x00FF);
        cb_emit8_8(M816_STA_DP, dst);
        break;
    case OP_I16FETCH:
    case OP_U16FETCH:
    case OP_FETCH:
        cb_emit8_8(y == 0 ? M816_LDA_IDL : M816_LDA_IDLY, b);
        cb_emit8_8(M816_STA_DP, dst);
        break;
    case OP_AFETCH:
        if (dst == b) {
            cb_emit8_8(y == 0 ? M816_LDA_IDL : M816_LDA_IDLY, b);
            cb_emit8_8(M816_STA_DP, M816_DP_TMP0);
            if (y == 0) {
                emit8_16(M816_LDY_IMM, 2);
            } else {
                cb_emit8(M816_INY);
                cb_emit8(M816_INY);
            }
            emit_sep_m();
            cb_emit8_8(M816_LDA_IDLY, b);
            cb_emit8_8(M816_STA_DP, (u8)(dst + 2));
            emit_rep_m();
            cb_emit8_8(M816_LDA_DP, M816_DP_TMP0);
            cb_emit8_8(M816_STA_DP, dst);
        } else {
            cb_emit8_8(y == 0 ? M816_LDA_IDL : M816_LDA_IDLY, b);
            cb_emit8_8(M816_STA_DP, dst);
            if (y == 0) {
                emit8_16(M816_LDY_IMM, 2);
            } else {
                cb_emit8(M816_INY);
                cb_emit8(M816_INY);
            }
            emit_sep_m();
            cb_emit8_8(M816_LDA_IDLY, b);
            cb_emit8_8(M816_STA_DP, (u8)(dst + 2));
            emit_rep_m();
        }
        break;
    case OP_FFETCH:
    case OP_I32FETCH:
        if (dst == b) {
            cb_emit8_8(y == 0 ? M816_LDA_IDL : M816_LDA_IDLY, b);
            cb_emit8_8(M816_STA_DP, M816_DP_TMP0);
            if (y == 0) {
                emit8_16(M816_LDY_IMM, 2);
            } else {
                cb_emit8(M816_INY);
                cb_emit8(M816_INY);
            }
            cb_emit8_8(M816_LDA_IDLY, b);
            cb_emit8_8(M816_STA_DP, (u8)(dst + 2));
            cb_emit8_8(M816_LDA_DP, M816_DP_TMP0);
            cb_emit8_8(M816_STA_DP, dst);
        } else {
            cb_emit8_8(y == 0 ? M816_LDA_IDL : M816_LDA_IDLY, b);
            cb_emit8_8(M816_STA_DP, dst);
            if (y == 0) {
                emit8_16(M816_LDY_IMM, 2);
            } else {
                cb_emit8(M816_INY);
                cb_emit8(M816_INY);
            }
            cb_emit8_8(M816_LDA_IDLY, b);
            cb_emit8_8(M816_STA_DP, (u8)(dst + 2));
        }
        break;
    default:
        ir4_die("unsupported load_mem op in reg_be_65816");
    }
}

static void reg816_store_mem(IrOp op, u8 src, u8 base, i32 off) {
    u8 b = base;
    u16 y = (u16)off;
    if (off < 0 || off > 65533) {
        reg816_dp_add24_imm(M816_DP_PTR0, base, off);
        b = M816_DP_PTR0;
        y = 0;
    }
    if (y != 0)
        emit8_16(M816_LDY_IMM, y);
    switch (op) {
    case OP_I8STORE:
    case OP_SI8STORE:
        emit_sep_m();
        cb_emit8_8(M816_LDA_DP, src);
        cb_emit8_8(y == 0 ? M816_STA_IDL : M816_STA_IDLY, b);
        emit_rep_m();
        break;
    case OP_I16STORE:
    case OP_SI16STORE:
    case OP_STORE:
    case OP_SSTORE:
        cb_emit8_8(M816_LDA_DP, src);
        cb_emit8_8(y == 0 ? M816_STA_IDL : M816_STA_IDLY, b);
        break;
    case OP_ASTORE:
    case OP_SASTORE:
        cb_emit8_8(M816_LDA_DP, src);
        cb_emit8_8(y == 0 ? M816_STA_IDL : M816_STA_IDLY, b);
        if (y == 0) {
            emit8_16(M816_LDY_IMM, 2);
        } else {
            cb_emit8(M816_INY);
            cb_emit8(M816_INY);
        }
        emit_sep_m();
        cb_emit8_8(M816_LDA_DP, (u8)(src + 2));
        cb_emit8_8(M816_STA_IDLY, b);
        emit_rep_m();
        break;
    case OP_FSTORE:
    case OP_SFSTORE:
    case OP_I32STORE:
        cb_emit8_8(M816_LDA_DP, src);
        cb_emit8_8(y == 0 ? M816_STA_IDL : M816_STA_IDLY, b);
        if (y == 0) {
            emit8_16(M816_LDY_IMM, 2);
        } else {
            cb_emit8(M816_INY);
            cb_emit8(M816_INY);
        }
        cb_emit8_8(M816_LDA_DP, (u8)(src + 2));
        cb_emit8_8(M816_STA_IDLY, b);
        break;
    default:
        ir4_die("unsupported store_mem op in reg_be_65816");
    }
}

static int reg816_load_local_mem(IrOp op, u8 dst, i32 frame_off) {
    u32 off = reg816_frame_bytes - (u32)frame_off;
    if (frame_off <= 0 || (u32)frame_off > reg816_frame_bytes)
        ir4_die("reg816_load_local_mem: frame_off out of bounds");
    if (!reg816_use_hw_stack) {
        reg816_load_mem(op, dst, M816_DP_LFP, (i32)off);
        return 1;
    }
    {
        u8 sr = (u8)(1U + off);
        switch (op) {
        case OP_I8FETCH: {
            size_t pos_br;
            emit_sep_m();
            cb_emit8_8(M816_LDA_SR, sr);
            emit_rep_m();
            emit8_16(M816_AND_IMM, 0x00FF);
            emit8_16(M816_CMP_IMM, 0x0080);
            pos_br = cb_pc();
            cb_emit8_8(M816_BCC, 0);
            emit8_16(M816_ORA_IMM, 0xFF00);
            cb_patch_locally8(pos_br + 1, (u8)(cb_pc() - (pos_br + 2)));
            cb_emit8_8(M816_STA_DP, dst);
            return 1;
        }
        case OP_U8FETCH:
            emit_sep_m();
            cb_emit8_8(M816_LDA_SR, sr);
            emit_rep_m();
            emit8_16(M816_AND_IMM, 0x00FF);
            cb_emit8_8(M816_STA_DP, dst);
            return 1;
        case OP_I16FETCH:
        case OP_U16FETCH:
        case OP_FETCH:
            cb_emit8_8(M816_LDA_SR, sr);
            cb_emit8_8(M816_STA_DP, dst);
            return 1;
        case OP_AFETCH:
            cb_emit8_8(M816_LDA_SR, sr);
            cb_emit8_8(M816_STA_DP, dst);
            emit_sep_m();
            cb_emit8_8(M816_LDA_SR, (u8)(sr + 2));
            cb_emit8_8(M816_STA_DP, (u8)(dst + 2));
            emit_rep_m();
            return 1;
        case OP_FFETCH:
        case OP_I32FETCH:
            cb_emit8_8(M816_LDA_SR, sr);
            cb_emit8_8(M816_STA_DP, dst);
            cb_emit8_8(M816_LDA_SR, (u8)(sr + 2));
            cb_emit8_8(M816_STA_DP, (u8)(dst + 2));
            return 1;
        default:
            return 0;
        }
    }
}

static int reg816_store_local_mem(IrOp op, u8 src, i32 frame_off) {
    u32 off = reg816_frame_bytes - (u32)frame_off;
    if (frame_off <= 0 || (u32)frame_off > reg816_frame_bytes)
        ir4_die("reg816_store_local_mem: frame_off out of bounds");
    if (!reg816_use_hw_stack) {
        reg816_store_mem(op, src, M816_DP_LFP, (i32)off);
        return 1;
    }
    {
        u8 sr = (u8)(1U + off);
        switch (op) {
        case OP_I8STORE:
        case OP_SI8STORE:
            emit_sep_m();
            cb_emit8_8(M816_LDA_DP, src);
            cb_emit8_8(M816_STA_SR, sr);
            emit_rep_m();
            return 1;
        case OP_I16STORE:
        case OP_SI16STORE:
        case OP_STORE:
        case OP_SSTORE:
            cb_emit8_8(M816_LDA_DP, src);
            cb_emit8_8(M816_STA_SR, sr);
            return 1;
        case OP_ASTORE:
        case OP_SASTORE:
            cb_emit8_8(M816_LDA_DP, src);
            cb_emit8_8(M816_STA_SR, sr);
            emit_sep_m();
            cb_emit8_8(M816_LDA_DP, (u8)(src + 2));
            cb_emit8_8(M816_STA_SR, (u8)(sr + 2));
            emit_rep_m();
            return 1;
        case OP_FSTORE:
        case OP_SFSTORE:
        case OP_I32STORE:
            cb_emit8_8(M816_LDA_DP, src);
            cb_emit8_8(M816_STA_SR, sr);
            cb_emit8_8(M816_LDA_DP, (u8)(src + 2));
            cb_emit8_8(M816_STA_SR, (u8)(sr + 2));
            return 1;
        default:
            return 0;
        }
    }
}

static void reg816_emit_bcopy(u8 dst, u8 src, u8 len) {
    reg816_mov_reg(M816_DP_PTR1, dst, TY_A);
    reg816_mov_reg(M816_DP_PTR0, src, TY_A);
    cb_emit8_8(M816_LDA_DP, len);
    cb_emit8_8(M816_STA_DP, M816_DP_TMP0);
    m816_call_helper(H816_BCOPY);
}

static size_t reg816_br_fwd(BranchCond cond, u8 reg) {
    size_t patch_off;
    int bidx;
    int is_short = m816_take_short_fwd(&bidx);
    if (cond == BR_JZ) {
        cb_emit8_8(M816_LDA_DP, reg);
        if (is_short)
            return m816_emit_fwd_short(M816_BEQ, bidx);
        cb_emit8_8(M816_BNE, 3); /* skip 3-byte BRL */
    } else if (is_short) {
        return m816_emit_fwd_short(M816_BRA, bidx);
    }
    patch_off = cb_pc();
    cb_emit8_16(M816_BRL, 0);
    return patch_off;
}

static void reg816_br_back(BranchCond cond, u8 reg, size_t target_addr) {
    i32 rel;
    if (cond == BR_JZ)
        cb_emit8_8(M816_LDA_DP, reg);
    rel = (i32)target_addr - (i32)(cb_cur_addr() + 2);
    if (ir4_has_opt(IR4_OPT_SHORT_BR) && rel >= -128 && rel <= 127) {
        cb_emit8_8((cond == BR_JZ) ? M816_BEQ : M816_BRA, (u8)(i8)rel);
        return;
    }
    if (cond == BR_JZ)
        cb_emit8_8(M816_BNE, 3); /* skip 3-byte BRL */
    cb_emit8(M816_BRL);
    rel = (i32)target_addr - (i32)(cb_cur_addr() + 2);
    cb_emit16((u16)(i16)rel);
}

static u8 reg816_emit_cmp16_false_br(IrOp op, int has_imm, i32 imm, u8 lhs, u8 rhs) {
    int swapped = (op == OP_GT || op == OP_LE || op == OP_UGT || op == OP_ULE);
    int is_signed = (op == OP_LT || op == OP_GE || op == OP_GT || op == OP_LE);
    u16 uimm = (u16)(imm & 0xFFFF);

    if (is_signed) {
        size_t no_ovf;
        if (has_imm) {
            if (swapped) {
                emit8_16(M816_LDA_IMM, uimm);
                cb_emit8(M816_SEC);
                cb_emit8_8(M816_SBC_DP, lhs);
            } else {
                cb_emit8_8(M816_LDA_DP, lhs);
                cb_emit8(M816_SEC);
                emit8_16(M816_SBC_IMM, uimm);
            }
        } else {
            u8 a = swapped ? rhs : lhs;
            u8 b = swapped ? lhs : rhs;
            cb_emit8_8(M816_LDA_DP, a);
            cb_emit8(M816_SEC);
            cb_emit8_8(M816_SBC_DP, b);
        }
        no_ovf = cb_pc();
        cb_emit8_8(M816_BVC, 0);
        emit8_16(M816_EOR_IMM, 0x8000);
        cb_patch_locally8(no_ovf + 1, (u8)(cb_pc() - (no_ovf + 2)));
        return (op == OP_LT || op == OP_GT) ? M816_BPL : M816_BMI;
    }

    if (has_imm) {
        if (swapped) {
            emit8_16(M816_LDA_IMM, uimm);
            cb_emit8_8(M816_CMP_DP, lhs);
        } else {
            cb_emit8_8(M816_LDA_DP, lhs);
            emit8_16(M816_CMP_IMM, uimm);
        }
    } else {
        u8 a = swapped ? rhs : lhs;
        u8 b = swapped ? lhs : rhs;
        cb_emit8_8(M816_LDA_DP, a);
        cb_emit8_8(M816_CMP_DP, b);
    }
    if (op == OP_EQ)
        return M816_BNE;
    if (op == OP_NE)
        return M816_BEQ;
    return (op == OP_ULT || op == OP_UGT) ? M816_BCS : M816_BCC;
}

static int reg816_emit_cmp_false_br(IrOp op, int has_imm, i32 imm, u8 lhs, u8 rhs, u8 *out_br) {
    if (op >= OP_EQ && op <= OP_UGE) {
        *out_br = reg816_emit_cmp16_false_br(op, has_imm, imm, lhs, rhs);
        return 1;
    }
    if (op == OP_AEQ || op == OP_ANE) {
        if (has_imm && imm == 0) {
            emit_sep_m();
            cb_emit8_8(M816_LDA_DP, (u8)(lhs + 2));
            emit_rep_m();
            cb_emit8_8(M816_BNE, 2); /* Z=0 preserved; skip 2-byte LDA lhs */
            cb_emit8_8(M816_LDA_DP, lhs);
        } else if (has_imm) {
            emit_sep_m();
            cb_emit8_8(M816_LDA_DP, (u8)(lhs + 2));
            cb_emit8_8(M816_CMP_IMM, (u8)((imm >> 16) & 0xFF));
            emit_rep_m();
            cb_emit8_8(M816_BNE, 5); /* Z=0 preserved; skip LDA lhs + CMP #imm16 */
            cb_emit8_8(M816_LDA_DP, lhs);
            emit8_16(M816_CMP_IMM, (u16)(imm & 0xFFFF));
        } else {
            emit_sep_m();
            cb_emit8_8(M816_LDA_DP, (u8)(lhs + 2));
            cb_emit8_8(M816_CMP_DP, (u8)(rhs + 2));
            emit_rep_m();
            cb_emit8_8(M816_BNE, 4); /* Z=0 preserved; skip LDA lhs + CMP rhs */
            cb_emit8_8(M816_LDA_DP, lhs);
            cb_emit8_8(M816_CMP_DP, rhs);
        }
        *out_br = (op == OP_AEQ) ? M816_BNE : M816_BEQ;
        return 1;
    }
    return 0;
}

static int reg816_cmp_br_fwd(IrOp op, int has_imm, i32 imm, u8 lhs, u8 rhs, size_t *patch_off) {
    u8 false_br;
    int bidx;
    int is_short;
    if (op < OP_EQ || (op > OP_UGE && op != OP_AEQ && op != OP_ANE))
        return 0;
    is_short = m816_take_short_fwd(&bidx);
    (void)reg816_emit_cmp_false_br(op, has_imm, imm, lhs, rhs, &false_br);
    if (is_short) {
        *patch_off = m816_emit_fwd_short(false_br, bidx);
        return 1;
    }
    cb_emit8_8((u8)(false_br ^ 0x20), 3); /* if true, skip 3-byte BRL */
    *patch_off = cb_pc();
    cb_emit8_16(M816_BRL, 0);
    return 1;
}

static int reg816_cmp_br_back(IrOp op, int has_imm, i32 imm, u8 lhs, u8 rhs, size_t target_addr) {
    u8 false_br;
    i32 rel;
    if (!reg816_emit_cmp_false_br(op, has_imm, imm, lhs, rhs, &false_br))
        return 0;
    rel = (i32)target_addr - (i32)(cb_cur_addr() + 2);
    if (ir4_has_opt(IR4_OPT_SHORT_BR) && rel >= -128 && rel <= 127) {
        cb_emit8_8(false_br, (u8)(i8)rel);
        return 1;
    }
    cb_emit8_8((u8)(false_br ^ 0x20), 3);
    cb_emit8(M816_BRL);
    rel = (i32)target_addr - (i32)(cb_cur_addr() + 2);
    cb_emit16((u16)(i16)rel);
    return 1;
}

static size_t reg816_emit_jtab(u8 reg, int count) {
    size_t def_patch, lda_lo, lda_bk, tbl_addr, tbl_off;
    int i;
    M816PatchPair jp;

    cb_emit8_8(M816_LDA_DP, reg);
    emit8_16(M816_CMP_IMM, (u16)count);
    cb_emit8_8(M816_BCC, 3);
    def_patch = cb_pc();
    cb_emit8_16(M816_BRL, 0);

    cb_emit8_8(M816_STA_DP, M816_DP_TMP0);
    cb_emit8(M816_ASL_A);
    cb_emit8(M816_CLC);
    cb_emit8_8(M816_ADC_DP, M816_DP_TMP0);
    cb_emit8(M816_TAY);
    cb_emit8(M816_PHB);
    cb_emit8(M816_PHK);
    cb_emit8(M816_PLB);
    cb_emit8(M816_LDA_ABSY);
    lda_lo = cb_pc();
    cb_emit16(0);
    cb_emit8(M816_DEC_A);
    cb_emit8_8(M816_STA_DP, M816_DP_RET);
    emit_sep_m();
    cb_emit8(M816_LDA_ABSY);
    lda_bk = cb_pc();
    cb_emit16(0);
    cb_emit8(M816_PLB);
    cb_emit8(M816_PHA);
    emit_rep_m();
    cb_emit8_8(M816_LDA_DP, M816_DP_RET);
    cb_emit8(M816_PHA);
    cb_emit8(M816_RTL);
    tbl_addr = cb_cur_addr();
    tbl_off = cb_pc();
    cb_patch_locally16(lda_lo, (u16)(tbl_addr & 0xFFFF));
    cb_add_sec_reloc(2, lda_lo, tbl_addr);
    cb_patch_locally16(lda_bk, (u16)((tbl_addr + 2) & 0xFFFF));
    cb_add_sec_reloc(2, lda_bk, tbl_addr + 2);
    for (i = 0; i < count; i++)
        cb_emit24(0);
    jp.key_pc = def_patch;
    jp.val_off = tbl_off;
    VEC_PUSH(m816_jtab_list, jp);
    return def_patch;
}

static void reg816_patch_jtab(size_t patch_offset, int idx, int count, size_t target_addr) {
    (void)count;
    if (idx < 0) {
        m816_patch_fwd(patch_offset);
    } else {
        int k;
        for (k = 0; k < m816_jtab_list.len; k++) {
            if (m816_jtab_list.data[k].key_pc == patch_offset) {
                cb_patch_locally24(m816_jtab_list.data[k].val_off + (size_t)idx * 3, (u32)target_addr);
                cb_add_sec_reloc(3, m816_jtab_list.data[k].val_off + (size_t)idx * 3, target_addr);
                return;
            }
        }
        ir4_die("reg816_patch_jtab: unknown jump table offset");
    }
}

static void reg816_icall(u8 reg) {
    size_t ret_pc;
    cb_emit8(M816_PHK);
    cb_emit8(M816_PEA);
    ret_pc = cb_pc();
    cb_emit16(0);
    emit_sep_m();
    cb_emit8_8(M816_LDA_DP, (u8)(reg + 2));
    cb_emit8(M816_PHA);
    emit_rep_m();
    cb_emit8_8(M816_LDA_DP, reg);
    cb_emit8(M816_DEC_A);
    cb_emit8(M816_PHA);
    cb_emit8(M816_RTL);
    cb_patch_locally16(ret_pc, (u16)((cb_cur_addr() - 1) & 0xFFFF));
    cb_add_sec_reloc(2, ret_pc, cb_cur_addr() - 1);
}

static void reg816_call_extern(const FnSig *sig, const u8 *arg_regs) {
    (void)sig;
    (void)arg_regs;
    ir4_die("extern functions are not supported on 65816");
}

static void reg816_call_code(const FnSig *sig, const u8 *arg_regs) {
    (void)arg_regs;
    if (sig->in_cnt > 8 || sig->out_cnt > 8)
        ir4_die("reg816_call_code: arg/return count exceeds register limit");
    emit8_24(M816_JSL, 0);
}

static int reg816_load_data_mem(IrOp op, u8 dst, size_t data_offset) {
    switch (op) {
    case OP_I8FETCH:
    case OP_U8FETCH:
        emit_sep_m();
        emit_long(M816_LDA_LONG, data_offset);
        emit_rep_m();
        emit8_16(M816_AND_IMM, 0x00FF);
        if (op == OP_I8FETCH) {
            size_t pos_br;
            emit8_16(M816_CMP_IMM, 0x0080);
            pos_br = cb_pc();
            cb_emit8_8(M816_BCC, 0);
            emit8_16(M816_ORA_IMM, 0xFF00);
            cb_patch_locally8(pos_br + 1, (u8)(cb_pc() - (pos_br + 2)));
        }
        cb_emit8_8(M816_STA_DP, dst);
        return 1;
    case OP_I16FETCH:
    case OP_U16FETCH:
    case OP_FETCH:
        emit_long(M816_LDA_LONG, data_offset);
        cb_emit8_8(M816_STA_DP, dst);
        return 1;
    case OP_AFETCH:
        emit_long(M816_LDA_LONG, data_offset);
        cb_emit8_8(M816_STA_DP, dst);
        emit_sep_m();
        emit_long(M816_LDA_LONG, data_offset + 2);
        cb_emit8_8(M816_STA_DP, (u8)(dst + 2));
        emit_rep_m();
        return 1;
    case OP_FFETCH:
    case OP_I32FETCH:
        emit_long(M816_LDA_LONG, data_offset);
        cb_emit8_8(M816_STA_DP, dst);
        emit_long(M816_LDA_LONG, data_offset + 2);
        cb_emit8_8(M816_STA_DP, (u8)(dst + 2));
        return 1;
    default:
        return 0;
    }
}

static int reg816_store_data_mem(IrOp op, u8 src, size_t data_offset) {
    switch (op) {
    case OP_I8STORE:
    case OP_SI8STORE:
        emit_sep_m();
        cb_emit8_8(M816_LDA_DP, src);
        emit_long(M816_STA_LONG, data_offset);
        emit_rep_m();
        return 1;
    case OP_I16STORE:
    case OP_SI16STORE:
    case OP_STORE:
    case OP_SSTORE:
        cb_emit8_8(M816_LDA_DP, src);
        emit_long(M816_STA_LONG, data_offset);
        return 1;
    case OP_ASTORE:
    case OP_SASTORE:
        cb_emit8_8(M816_LDA_DP, src);
        emit_long(M816_STA_LONG, data_offset);
        emit_sep_m();
        cb_emit8_8(M816_LDA_DP, (u8)(src + 2));
        emit_long(M816_STA_LONG, data_offset + 2);
        emit_rep_m();
        return 1;
    case OP_FSTORE:
    case OP_SFSTORE:
    case OP_I32STORE:
        cb_emit8_8(M816_LDA_DP, src);
        emit_long(M816_STA_LONG, data_offset);
        cb_emit8_8(M816_LDA_DP, (u8)(src + 2));
        emit_long(M816_STA_LONG, data_offset + 2);
        return 1;
    default:
        return 0;
    }
}

static void m816_emit_raw_ret(void) { cb_emit8(0x6B); }
static void m816_alloc_rt_bss(void) { (void)be_65816_rstack_off(); }

const Backend be_65816 = {"65816",
                         2,
                         3,
                         4,
                         m816_cur_addr,
                         0,
                         0,
                         m816_call,
                         0,
                         0,
                         0,
                         0,
                         0,
                         0,
                         0,
                         0,
                         0,
                         0,
                         0,
                         0,
                         0,
                         0,
                         0,
                         0,
                         0,
                         0,
                         0,
                         0,
                         0,
                         0,
                         0,
                         m816_patch_fwd,
                         0,
                         reg816_patch_jtab,
                         m816_patch_call,
                         0,
                         m816_patch_fn,
                         0,
                         0,
                         0,
                         false,
                         1,
                         m816_emit_helpers,
                         BE_FL_AADD32 | BE_FL_BANK_64K | BE_FL_RELAX_65816,
                         &reg_be_65816,
                         m816_emit_raw_ret,
                         m816_alloc_rt_bss,
                         NULL,
                         NULL,
                         NULL};

const RegBackend reg_be_65816 = {
    4,
    {{1, 8, reg816_gp_stk, REG816_NUM_LOC, reg816_gp_loc, {0xCC, 0xD0, 0xD4}},
     {0, 0, NULL, 0, NULL, {0, 0, 0}},
     {0, 0, NULL, 0, NULL, {0, 0, 0}}},
    m816_cur_addr,
    reg816_fn_begin,
    reg816_fn_end,
    reg816_spill_store,
    reg816_spill_load,
    reg816_local_addr,
    reg816_sp_adj,
    reg816_store_out_arg,
    reg816_mov_reg,
    reg816_mov_imm,
    reg816_mov_uimm32,
    reg816_mov_fconst,
    reg816_load_data_addr,
    reg816_load_fn_addr,
    reg816_alu_reg,
    reg816_alu_imm,
    reg816_fp_op,
    reg816_load_mem,
    reg816_store_mem,
    reg816_emit_bcopy,
    reg816_br_fwd,
    reg816_br_back,
    reg816_cmp_br_fwd,
    reg816_cmp_br_back,
    m816_patch_fwd,
    reg816_emit_jtab,
    reg816_patch_jtab,
    m816_call,
    reg816_icall,
    reg816_call_extern,
    reg816_call_code,
    reg816_mov_imm_w,
    reg816_tail_call,
    reg816_load_data_mem,
    reg816_store_data_mem,
    reg816_load_local_mem,
    reg816_store_local_mem,
    NULL,
    NULL};
