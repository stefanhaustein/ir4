/* m68k.c - Motorola 68000 Register-Stack Backend for IR4th
 * Uniform 32-bit cells (W:, A:, and F: are all 4 bytes), big-endian.
 * Strict plain 68000 ISA (no 68020+ instructions).
 *
 * Register & Frame Convention:
 *   - D0..D2 (0..2):  GP expression stack & call args/returns (caller-saved)
 *   - D4..D5 (4..5):  GP scratch
 *   - D7,D6,D3:       GP callee-saved locals
 *   - A0..A1 (8..9):  Address expression stack & call args/returns (caller-saved)
 *   - A2 (10):        Address callee-saved local
 *   - A3..A4 (11..12): Address scratch
 *   - A5 (13):        Data segment base pointer
 *   - A6 (14):        Frame pointer (LINK A6, #-frame / UNLK A6)
 *   - A7 (15):        Hardware stack pointer (SP)
 */
#include "codebuf.h"
#include "backend/reg_lower.h"
#include "backend/m68k.h"
#include "backend/m68k_fp.h"

#define IS_AREG(r) ((r) >= 8)
#define REG3(r) ((u16)((r) & 7U))

static u32 m68k_load_base = 0;
static int m68k_hunk_mode = 0;
static size_t m68k_mul32_addr = 0;
static size_t m68k_udivmod32_addr = 0;
static size_t m68k_sdivmod32_addr = 0;
static size_t m68k_fp_addr = 0;
static int m68r_has_frame = 1;

void be_m68k_set_load_base(u32 base) {
    m68k_load_base = base;
    m68k_hunk_mode = 0;
    m68k_mul32_addr = 0;
    m68k_udivmod32_addr = 0;
    m68k_sdivmod32_addr = 0;
    m68k_fp_addr = 0;
}

u32 be_m68k_get_load_base(void) { return m68k_load_base; }

void be_m68k_set_hunk(int hunk) {
    be_m68k_set_load_base(0);
    m68k_hunk_mode = hunk;
}

/* --- Basic 68000 emitters --- */

static void m68_rts(void) { cb_emit_be16(0x4E75U); }

static void m68_move_l_rr(u8 dst, u8 src) {
    /* MOVE.L src, dst (or MOVEA.L src, An): size=2 (0x2000) */
    u16 dst_mode = IS_AREG(dst) ? 1U : 0U;
    u16 src_mode = IS_AREG(src) ? 1U : 0U;
    cb_emit_be16((u16)(0x2000U | (REG3(dst) << 9) | (dst_mode << 6) | (src_mode << 3) | REG3(src)));
}

static void m68_move_imm32(u8 dst, u32 val) {
    i32 sval = (i32)val;
    if (!IS_AREG(dst) && sval >= -128 && sval <= 127) {
        cb_emit_be16((u16)(0x7000U | (REG3(dst) << 9) | ((u16)sval & 0xFFU))); /* MOVEQ */
    } else if (IS_AREG(dst) && sval >= -32768 && sval <= 32767) {
        /* MOVEA.W #imm16, An (sign-extends 16->32) */
        cb_emit_be16((u16)(0x307CU | (REG3(dst) << 9)));
        cb_emit_be16((u16)(i16)sval);
    } else {
        u16 dst_mode = IS_AREG(dst) ? 1U : 0U;
        cb_emit_be16((u16)(0x203CU | (REG3(dst) << 9) | (dst_mode << 6)));
        cb_emit_be32(val);
    }
}

static void m68_push_reg(u8 reg) {
    /* MOVE.L reg, -(A7) */
    u16 src_mode = IS_AREG(reg) ? 1U : 0U;
    cb_emit_be16((u16)(0x2F00U | (src_mode << 3) | REG3(reg)));
}

static void m68_pop_reg(u8 reg) {
    /* MOVE.L (A7)+, reg (or MOVEA.L (A7)+, An) */
    u16 dst_mode = IS_AREG(reg) ? 1U : 0U;
    cb_emit_be16((u16)(0x201FU | (REG3(reg) << 9) | (dst_mode << 6)));
}

static void m68_adda_imm32(u8 an, i32 imm) {
    if (imm == 0)
        return;
    if (imm >= 1 && imm <= 8) {
        u16 q = (u16)(imm & 7);
        cb_emit_be16((u16)(0x5088U | (q << 9) | REG3(an))); /* ADDQ.L #q, An */
    } else if (imm >= -8 && imm <= -1) {
        u16 q = (u16)((-imm) & 7);
        cb_emit_be16((u16)(0x5188U | (q << 9) | REG3(an))); /* SUBQ.L #q, An */
    } else if (imm >= -32768 && imm <= 32767) {
        cb_emit_be16((u16)(0xD0FCU | (REG3(an) << 9))); /* ADDA.W #imm16, An */
        cb_emit_be16((u16)(i16)imm);
    } else {
        cb_emit_be16((u16)(0xD1FCU | (REG3(an) << 9))); /* ADDA.L #imm32, An */
        cb_emit_be32((u32)imm);
    }
}

static void m68_load_disp(u8 dst, u8 base_an, i32 disp) {
    u16 dst_mode = IS_AREG(dst) ? 1U : 0U;
    if (disp == 0) {
        cb_emit_be16((u16)(0x2010U | (REG3(dst) << 9) | (dst_mode << 6) | REG3(base_an)));
    } else if (disp >= -32768 && disp <= 32767) {
        cb_emit_be16((u16)(0x2028U | (REG3(dst) << 9) | (dst_mode << 6) | REG3(base_an)));
        cb_emit_be16((u16)(i16)disp);
    } else {
        m68_move_l_rr(M68K_A4, base_an);
        m68_adda_imm32(M68K_A4, disp);
        cb_emit_be16((u16)(0x2010U | (REG3(dst) << 9) | (dst_mode << 6) | REG3(M68K_A4)));
    }
}

static void m68_store_disp(u8 src, u8 base_an, i32 disp) {
    u16 src_mode = IS_AREG(src) ? 1U : 0U;
    if (disp == 0) {
        cb_emit_be16((u16)(0x2080U | (REG3(base_an) << 9) | (src_mode << 3) | REG3(src)));
    } else if (disp >= -32768 && disp <= 32767) {
        cb_emit_be16((u16)(0x2140U | (REG3(base_an) << 9) | (src_mode << 3) | REG3(src)));
        cb_emit_be16((u16)(i16)disp);
    } else {
        m68_move_l_rr(M68K_A4, base_an);
        m68_adda_imm32(M68K_A4, disp);
        cb_emit_be16((u16)(0x2080U | (REG3(M68K_A4) << 9) | (src_mode << 3) | REG3(src)));
    }
}

static void m68_jsr_abs(u32 abs_addr) {
    if (m68k_hunk_mode)
        cb_add_code_reloc32(cb_pc() + 2, 0);
    cb_emit_be16(0x4EB9U); /* JSR abs.L */
    cb_emit_be32(abs_addr);
}

/* --- Runtime helpers for 32-bit mul & divmod (plain 68000 lacks MULS.L/DIVS.L) --- */

enum {
    HM68_MUL32 = 0,
    HM68_UDIVMOD32,
    HM68_SDIVMOD32,
    HM68_FP
};

static void m68_call_helper(u16 hid, u16 entry) {
    cb_add_helper_reloc(hid, entry, cb_pc(), cb_cur_addr());
    m68_jsr_abs(0);
}

static void m68_emit_mul32(void) {
    /* __m68k_mul32: D4 = a, D5 = b -> D4 = a * b */
    cb_begin_sec(cb_cur_addr());
    m68k_mul32_addr = m68k_load_base + cb_cur_addr();
    cb_set_helper_addr(HM68_MUL32, cb_cur_addr());
    cb_emit_be16(0x48E7U); cb_emit_be16(0xC000U); /* MOVEM.L D0-D1, -(SP) */
    cb_emit_be16(0x3004U);                         /* MOVE.W D4, D0 (a_lo) */
    cb_emit_be16(0xC0C5U);                         /* MULU.W D5, D0 (a_lo * b_lo) */
    cb_emit_be16(0x2204U);                         /* MOVE.L D4, D1 */
    cb_emit_be16(0x4841U);                         /* SWAP D1 (a_hi) */
    cb_emit_be16(0xC2C5U);                         /* MULU.W D5, D1 (a_hi * b_lo) */
    cb_emit_be16(0x4845U);                         /* SWAP D5 (b_hi) */
    cb_emit_be16(0xC8C5U);                         /* MULU.W D5, D4 (a_lo * b_hi) */
    cb_emit_be16(0x4845U);                         /* SWAP D5 (restore D5) */
    cb_emit_be16(0xD244U);                         /* ADD.W D4, D1 */
    cb_emit_be16(0x4841U);                         /* SWAP D1 */
    cb_emit_be16(0x4241U);                         /* CLR.W D1 */
    cb_emit_be16(0xD081U);                         /* ADD.L D1, D0 */
    cb_emit_be16(0x2800U);                         /* MOVE.L D0, D4 */
    cb_emit_be16(0x4CDFU); cb_emit_be16(0x0003U); /* MOVEM.L (SP)+, D0-D1 */
    m68_rts();
    cb_end_sec();
}

static void m68_emit_udivmod32(void) {
    size_t udiv_loop, udiv_done;
    cb_begin_sec(cb_cur_addr());
    /* __m68k_udivmod32: D4 = dividend, D5 = divisor -> D4 = quot, D5 = rem */
    m68k_udivmod32_addr = m68k_load_base + cb_cur_addr();
    cb_set_helper_addr(HM68_UDIVMOD32, cb_cur_addr());
    cb_emit_be16(0x48E7U); cb_emit_be16(0xC000U); /* MOVEM.L D0-D1, -(SP) */
    cb_emit_be16(0x7000U);                         /* MOVEQ #0, D0 (rem) */
    cb_emit_be16(0x4A85U);                         /* TST.L D5 */
    udiv_done = cb_pc();
    cb_emit_be16(0x6700U); cb_emit_be16(0);        /* BEQ.W done */
    cb_emit_be16(0x721FU);                         /* MOVEQ #31, D1 */
    udiv_loop = cb_pc();
    cb_emit_be16(0xD884U);                         /* ADD.L D4, D4 */
    cb_emit_be16(0xD180U);                         /* ADDX.L D0, D0 */
    cb_emit_be16(0xB085U);                         /* CMP.L D5, D0 */
    cb_emit_be16(0x6504U);                         /* BCS.S +4 (skip SUB.L + ADDQ.L) */
    cb_emit_be16(0x9085U);                         /* SUB.L D5, D0 */
    cb_emit_be16(0x5284U);                         /* ADDQ.L #1, D4 */
    cb_emit_be16(0x51C9U);                         /* DBRA D1, udiv_loop */
    cb_emit_be16((u16)(i16)((i32)udiv_loop - (i32)cb_pc()));
    cb_patch_locally_be16(udiv_done + 2, (u16)(i16)((i32)cb_pc() - (i32)(udiv_done + 2)));
    cb_emit_be16(0x2A00U);                         /* MOVE.L D0, D5 (rem) */
    cb_emit_be16(0x4CDFU); cb_emit_be16(0x0003U); /* MOVEM.L (SP)+, D0-D1 */
    m68_rts();
    cb_end_sec();
}

static void m68_emit_sdivmod32(void) {
    cb_begin_sec(cb_cur_addr());
    /* __m68k_sdivmod32: D4 = a, D5 = b -> D4 = quot, D5 = rem */
    m68k_sdivmod32_addr = m68k_load_base + cb_cur_addr();
    cb_set_helper_addr(HM68_SDIVMOD32, cb_cur_addr());
    cb_emit_be16(0x48E7U); cb_emit_be16(0xC000U); /* MOVEM.L D0-D1, -(SP) */
    cb_emit_be16(0x2204U);                         /* MOVE.L D4, D1 (orig_a) */
    cb_emit_be16(0x2004U);                         /* MOVE.L D4, D0 */
    cb_emit_be16(0xBB80U);                         /* EOR.L D5, D0 (orig_a ^ orig_b) */
    cb_emit_be16(0x4A84U);                         /* TST.L D4 */
    cb_emit_be16(0x6A02U);                         /* BPL.S +2 */
    cb_emit_be16(0x4484U);                         /* NEG.L D4 */
    cb_emit_be16(0x4A85U);                         /* TST.L D5 */
    cb_emit_be16(0x6A02U);                         /* BPL.S +2 */
    cb_emit_be16(0x4485U);                         /* NEG.L D5 */
    m68_jsr_abs((u32)m68k_udivmod32_addr);
    cb_emit_be16(0x4A80U);                         /* TST.L D0 */
    cb_emit_be16(0x6A02U);                         /* BPL.S +2 */
    cb_emit_be16(0x4484U);                         /* NEG.L D4 */
    cb_emit_be16(0x4A81U);                         /* TST.L D1 */
    cb_emit_be16(0x6A02U);                         /* BPL.S +2 */
    cb_emit_be16(0x4485U);                         /* NEG.L D5 */
    cb_emit_be16(0x4CDFU); cb_emit_be16(0x0003U); /* MOVEM.L (SP)+, D0-D1 */
    m68_rts();
    cb_end_sec();
}

/* --- Backend interface --- */

static size_t m68_cur_addr(void) { return cb_cur_addr(); }
static void m68_emit_helpers(void);

static void m68_call(size_t target_addr) { m68_jsr_abs((u32)(m68k_load_base + target_addr)); }

static void m68_patch_fwd(size_t patch_offset) {
    i32 diff = (i32)cb_pc() - (i32)(patch_offset + 2);
    if (diff < -32768 || diff > 32767)
        ir4_die("m68k branch offset out of 16-bit range");
    cb_patch_locally_be16(patch_offset + 2, (u16)(i16)diff);
}

static void m68_patch_jtab(size_t patch_offset, int idx, int count, size_t target_addr) {
    (void)count;
    cb_patch_locally_be32(patch_offset + (size_t)idx * 4,
                          (u32)((i32)target_addr - (i32)patch_offset));
}

static void m68_patch_call(size_t call_pc, size_t call_addr, size_t target_addr) {
    (void)call_addr;
    cb_patch_globally_be32(call_pc + 2, (u32)(m68k_load_base + target_addr));
}

static void m68_patch_fn(size_t patch_pc, size_t patch_addr, size_t target_addr) {
    (void)patch_addr;
    cb_patch_globally_be32(patch_pc + 2, (u32)(m68k_load_base + target_addr));
}

static u32 m68_config_hash(u32 h) {
    h = ir4_hash_u8(h, (u8)(m68k_hunk_mode ? 1 : 0));
    return ir4_hash_u32(h, m68k_load_base);
}

const Backend be_m68k = {"m68k",
                         4,
                         4,
                         4,
                         m68_cur_addr,
                         NULL,
                         NULL,
                         m68_call,
                         NULL,
                         NULL,
                         NULL,
                         NULL,
                         NULL,
                         NULL,
                         NULL,
                         NULL,
                         NULL,
                         NULL,
                         NULL,
                         NULL,
                         NULL,
                         NULL,
                         NULL,
                         NULL,
                         NULL,
                         NULL,
                         NULL,
                         NULL,
                         NULL,
                         NULL,
                         NULL,
                         m68_patch_fwd,
                         NULL,
                         m68_patch_jtab,
                         m68_patch_call,
                         NULL,
                         m68_patch_fn,
                         NULL,
                         NULL,
                         NULL,
                         true,
                         2,
                         m68_emit_helpers,
                         0,
                         &reg_be_m68k,
                         NULL,
                         NULL,
                         NULL,
                         NULL,
                         m68_config_hash};

/* --- Register-Stack Backend (reg_be_m68k) --- */

static const u8 m68r_gp_stk[3] = {M68K_D0, M68K_D1, M68K_D2};
static const u8 m68r_gp_loc[3] = {M68K_D7, M68K_D6, M68K_D3};
static const u8 m68r_addr_stk[2] = {M68K_A0, M68K_A1};
static const u8 m68r_addr_loc[1] = {M68K_A2};

static void m68r_spill_store(u8 reg, StackType type, i32 frame_off) {
    (void)type;
    m68_store_disp(reg, M68K_FP, -frame_off);
}

static void m68r_spill_load(u8 reg, StackType type, i32 frame_off) {
    (void)type;
    m68_load_disp(reg, M68K_FP, -frame_off);
}

static void m68r_local_addr(u8 dst_reg, i32 frame_off) {
    i32 disp = -frame_off;
    if (disp >= -32768 && disp <= 32767) {
        cb_emit_be16((u16)(0x41EEU | (REG3(dst_reg) << 9))); /* LEA disp(A6), An */
        cb_emit_be16((u16)(i16)disp);
    } else {
        m68_move_l_rr(dst_reg, M68K_FP);
        m68_adda_imm32(dst_reg, disp);
    }
}

static void m68r_sp_adj(i32 delta) { m68_adda_imm32(M68K_SP, delta); }

static void m68r_store_out_arg(u8 src_reg, StackType type, u32 sp_off) {
    (void)type;
    m68_store_disp(src_reg, M68K_SP, (i32)sp_off);
}

static void m68r_load_out_ret(u8 dst_reg, StackType type, u32 sp_off) {
    (void)type;
    m68_load_disp(dst_reg, M68K_SP, (i32)sp_off);
}

static void m68r_store_caller_ret(u8 src_reg, StackType type, u32 slot_idx) {
    (void)type;
    if (m68r_has_frame)
        m68_store_disp(src_reg, M68K_FP, (i32)(8 + slot_idx * 4));
    else
        m68_store_disp(src_reg, M68K_SP, (i32)(4 + slot_idx * 4));
}

static void m68r_mov_reg(u8 dst, u8 src, StackType type) {
    (void)type;
    if (dst != src)
        m68_move_l_rr(dst, src);
}

static void m68r_mov_imm(u8 dst, i32 val) { m68_move_imm32(dst, (u32)val); }
static void m68r_mov_uimm32(u8 dst, u32 val) { m68_move_imm32(dst, val); }

static void m68r_mov_fconst(u8 dst, double val) {
    float f = (float)val;
    u32 bits;
    memcpy(&bits, &f, 4);
    m68_move_imm32(dst, bits);
}

static void m68_emit_data_abs32(size_t offset) {
    if (m68k_hunk_mode) {
        cb_add_code_reloc32(cb_pc(), 1);
        cb_add_data_reloc_kind(CB_DREL_M68K_OFF32, cb_pc(), 0, offset);
    } else {
        cb_add_data_reloc32(cb_pc(), offset);
    }
    cb_emit_be32(0);
}

static void m68r_load_data_addr(u8 dst, size_t offset) {
    if (offset == CB_HEAP_START_OFF) {
        size_t ptr_off = cb_heap_ptr_off(4);
        cb_set_data_target(0, CB_DATA_RT_INIT);
        m68r_load_data_addr(dst, ptr_off);
        cb_emit_be16((u16)(0x2050U | (REG3(dst) << 9) | REG3(dst))); /* MOVEA.L (An), An */
        cb_reset_data_target();
        return;
    }
    cb_emit_be16((u16)(0x41F9U | (REG3(dst) << 9))); /* LEA abs32.L, An */
    m68_emit_data_abs32(offset);
}

static size_t m68r_load_fn_addr(u8 dst, size_t target_addr) {
    size_t pos = cb_pc();
    if (m68k_hunk_mode)
        cb_add_code_reloc32(pos + 2, 0);
    cb_emit_be16((u16)(0x207CU | (REG3(dst) << 9))); /* MOVEA.L #abs32, An */
    cb_emit_be32((u32)(m68k_load_base + target_addr));
    return pos;
}

static u16 m68r_save_mask(const u8 used_loc_regs[RB_COUNT]) {
    u16 mask = 0;
    u8 i;
    for (i = 0; i < used_loc_regs[RB_GP]; i++)
        mask |= (u16)(1U << m68r_gp_loc[i]);
    for (i = 0; i < used_loc_regs[RB_ADDR]; i++)
        mask |= (u16)(1U << m68r_addr_loc[i]);
    return mask;
}

static void m68r_emit_epilogue_unlk(const u8 used_loc_regs[RB_COUNT], u32 frame_bytes) {
    u8 gp_used = used_loc_regs[RB_GP];
    u8 addr_used = used_loc_regs[RB_ADDR];
    u8 cnt = (u8)(gp_used + addr_used);
    i32 disp = -(i32)(frame_bytes + (u32)cnt * 4U);
    if (!m68r_has_frame)
        return;
    if (cnt >= 2 && disp >= -32768 && disp <= 32767) {
        cb_emit_be16(0x4CEEU); /* MOVEM.L disp(A6), <regs> */
        cb_emit_be16(m68r_save_mask(used_loc_regs));
        cb_emit_be16((u16)(i16)disp);
    } else {
        u8 i;
        for (i = 0; i < gp_used; i++)
            m68_load_disp(m68r_gp_loc[i], M68K_FP, -(i32)(frame_bytes + (i + 1) * 4));
        for (i = 0; i < addr_used; i++)
            m68_load_disp(m68r_addr_loc[i], M68K_FP, -(i32)(frame_bytes + (gp_used + i + 1) * 4));
    }
    cb_emit_be16(0x4E5EU); /* UNLK A6 */
}

static void m68r_fn_begin(const char *name, const u8 used_loc_regs[RB_COUNT], u32 frame_bytes,
                          int param_cnt, const LocalVar *locals, const u8 *loc_is_reg,
                          const u8 *loc_reg, const i32 *loc_off, int total_locals) {
    u8 gp_used = used_loc_regs[RB_GP];
    u8 addr_used = used_loc_regs[RB_ADDR];
    u8 cnt = (u8)(gp_used + addr_used);
    u32 save_bytes = (u32)cnt * 4U;
    u32 total_frame = frame_bytes + save_bytes;
    i32 save_disp = -(i32)total_frame;
    int i;
    int out_slot = 0;
    int zero_loaded = 0;
    int has_stack_param = 0;
    (void)name;

    for (i = 0; i < param_cnt; i++) {
        StackType ty = locals[i].type;
        const RegBank *bk = (ty == TY_A) ? &reg_be_m68k.banks[RB_ADDR] : &reg_be_m68k.banks[RB_GP];
        if (i >= bk->num_stk_regs) {
            has_stack_param = 1;
            break;
        }
    }
    m68r_has_frame = (frame_bytes != 0 || cnt != 0 || has_stack_param);

    if (m68r_has_frame) {
        if (total_frame <= 32768U) {
            cb_emit_be16(0x4E56U); /* LINK A6, #-total_frame */
            cb_emit_be16((u16)(i16)(-(i32)total_frame));
        } else {
            cb_emit_be16(0x4E56U);
            cb_emit_be16(0);
            m68_adda_imm32(M68K_SP, -(i32)total_frame);
        }
    }

    if (cnt >= 2 && save_disp >= -32768 && save_disp <= 32767) {
        cb_emit_be16(0x48EEU); /* MOVEM.L <regs>, disp(A6) */
        cb_emit_be16(m68r_save_mask(used_loc_regs));
        cb_emit_be16((u16)(i16)save_disp);
    } else {
        for (i = 0; i < gp_used; i++)
            m68_store_disp(m68r_gp_loc[i], M68K_FP, -(i32)(frame_bytes + (i + 1) * 4));
        for (i = 0; i < addr_used; i++)
            m68_store_disp(m68r_addr_loc[i], M68K_FP, -(i32)(frame_bytes + (gp_used + i + 1) * 4));
    }

    for (i = 0; i < param_cnt; i++) {
        StackType ty = locals[i].type;
        const RegBank *bk = (ty == TY_A) ? &reg_be_m68k.banks[RB_ADDR] : &reg_be_m68k.banks[RB_GP];
        if (i < bk->num_stk_regs) {
            u8 src = bk->stk_regs[i];
            if (loc_is_reg[i])
                m68r_mov_reg(loc_reg[i], src, ty);
            else
                m68r_spill_store(src, ty, loc_off[i]);
        } else {
            i32 caller_off = (i32)(8 + out_slot * 4);
            out_slot++;
            if (loc_is_reg[i]) {
                m68_load_disp(loc_reg[i], M68K_FP, caller_off);
            } else {
                u8 tmp = (ty == TY_A) ? M68K_A3 : M68K_D4;
                m68_load_disp(tmp, M68K_FP, caller_off);
                m68r_spill_store(tmp, ty, loc_off[i]);
            }
        }
    }

    for (i = param_cnt; i < total_locals; i++) {
        if (locals[i].size > 0)
            continue;
        if (loc_is_reg[i]) {
            m68_move_imm32(loc_reg[i], 0);
        } else {
            if (!zero_loaded) {
                m68_move_imm32(M68K_D4, 0);
                zero_loaded = 1;
            }
            m68r_spill_store(M68K_D4, locals[i].type, loc_off[i]);
        }
    }
}

static void m68r_fn_end(const u8 used_loc_regs[RB_COUNT], u32 frame_bytes) {
    m68r_emit_epilogue_unlk(used_loc_regs, frame_bytes);
    m68_rts();
}

static size_t m68r_tail_call(size_t target_addr, const u8 used_loc_regs[RB_COUNT], u32 frame_bytes) {
    size_t pos;
    m68r_emit_epilogue_unlk(used_loc_regs, frame_bytes);
    pos = cb_pc();
    if (m68k_hunk_mode)
        cb_add_code_reloc32(pos + 2, 0);
    cb_emit_be16(0x4EF9U); /* JMP abs.L */
    cb_emit_be32((u32)(m68k_load_base + target_addr));
    return pos;
}

static IrOp m68_norm32(IrOp op) {
    switch (op) {
    case OP_ADD32: return OP_ADD;
    case OP_SUB32: return OP_SUB;
    case OP_MUL32: return OP_MUL;
    case OP_DIV32: return OP_DIV;
    case OP_MOD32: return OP_MOD;
    case OP_UDIV32: return OP_UDIV;
    case OP_UMOD32: return OP_UMOD;
    case OP_AND32: return OP_AND;
    case OP_OR32: return OP_OR;
    case OP_XOR32: return OP_XOR;
    case OP_SHL32: return OP_LSHIFT;
    case OP_ASHR32: return OP_ARSHIFT;
    case OP_RSHR32: return OP_RSHIFT;
    case OP_EQ32: return OP_EQ;
    case OP_NE32: return OP_NE;
    case OP_LT32: return OP_LT;
    case OP_GT32: return OP_GT;
    case OP_LE32: return OP_LE;
    case OP_GE32: return OP_GE;
    case OP_ULT32: return OP_ULT;
    case OP_UGT32: return OP_UGT;
    case OP_ULE32: return OP_ULE;
    case OP_UGE32: return OP_UGE;
    default: return op;
    }
}

static u16 m68_cond_code(IrOp op) {
    switch (op) {
    case OP_EQ:
    case OP_AEQ: return 7;  /* EQ */
    case OP_NE:
    case OP_ANE: return 6;  /* NE */
    case OP_LT:  return 13; /* LT */
    case OP_GT:  return 14; /* GT */
    case OP_LE:  return 15; /* LE */
    case OP_GE:  return 12; /* GE */
    case OP_ULT:
    case OP_ALT: return 5;  /* CS / LO */
    case OP_UGT:
    case OP_AGT: return 2;  /* HI */
    case OP_ULE:
    case OP_ALE: return 3;  /* LS */
    case OP_UGE:
    case OP_AGE: return 4;  /* CC / HS */
    default:
        ir4_die("bad m68k cmp op");
        return 0;
    }
}

static void m68_emit_cmp(u8 lhs, u8 rhs) {
    if (IS_AREG(lhs)) {
        u16 src_mode = IS_AREG(rhs) ? 1U : 0U;
        cb_emit_be16((u16)(0xB1C0U | (REG3(lhs) << 9) | (src_mode << 3) | REG3(rhs))); /* CMPA.L */
    } else {
        u16 src_mode = IS_AREG(rhs) ? 1U : 0U;
        cb_emit_be16((u16)(0xB080U | (REG3(lhs) << 9) | (src_mode << 3) | REG3(rhs))); /* CMP.L */
    }
}

static void m68_emit_cmp_imm(u8 lhs, i32 imm) {
    if (IS_AREG(lhs)) {
        if (imm >= -32768 && imm <= 32767) {
            cb_emit_be16((u16)(0xB0FCU | (REG3(lhs) << 9))); /* CMPA.W #imm16, An */
            cb_emit_be16((u16)(i16)imm);
        } else {
            cb_emit_be16((u16)(0xB1FCU | (REG3(lhs) << 9))); /* CMPA.L #imm32, An */
            cb_emit_be32((u32)imm);
        }
    } else if (imm == 0) {
        cb_emit_be16((u16)(0x4A80U | REG3(lhs))); /* TST.L Dn */
    } else if (imm >= -128 && imm <= 127) {
        cb_emit_be16((u16)(0x7A00U | ((u16)imm & 0xFFU))); /* MOVEQ #imm8, D5 */
        cb_emit_be16((u16)(0xB085U | (REG3(lhs) << 9)));   /* CMP.L D5, Dn */
    } else {
        cb_emit_be16((u16)(0x0C80U | REG3(lhs))); /* CMPI.L #imm32, Dn */
        cb_emit_be32((u32)imm);
    }
}

static void m68_emit_shift_reg(u16 dir_left, u16 arith, u8 dst, u8 lhs, u8 rhs) {
    if (dst == rhs) {
        m68_move_l_rr(M68K_D5, rhs);
        m68r_mov_reg(dst, lhs, TY_W);
    } else {
        m68r_mov_reg(dst, lhs, TY_W);
        m68_move_l_rr(M68K_D5, rhs);
    }
    cb_emit_be16(0x0285U); /* ANDI.L #31, D5 */
    cb_emit_be32(31);
    /* Register shift: 1110 rrr d 10 i/r(1) tt RRR */
    cb_emit_be16((u16)(0xE0A0U | (REG3(M68K_D5) << 9) | (dir_left << 8) | (arith << 3) | REG3(dst)));
}

static void m68_emit_shift_imm(u16 dir_left, u16 arith, u8 dst, u8 lhs, u8 count) {
    m68r_mov_reg(dst, lhs, TY_W);
    count &= 31U;
    while (count > 0) {
        u8 step = (count > 8) ? 8 : count;
        u16 q = (u16)(step & 7U);
        cb_emit_be16((u16)(0xE080U | (q << 9) | (dir_left << 8) | (arith << 3) | REG3(dst)));
        count -= step;
    }
}

static void m68_load_d4_d5(u8 lhs, u8 rhs) {
    if (lhs == M68K_D5 && rhs == M68K_D4) {
        cb_emit_be16(0xC945U); /* EXG D4, D5 */
    } else if (rhs == M68K_D4) {
        m68r_mov_reg(M68K_D5, rhs, TY_W);
        m68r_mov_reg(M68K_D4, lhs, TY_W);
    } else {
        m68r_mov_reg(M68K_D4, lhs, TY_W);
        m68r_mov_reg(M68K_D5, rhs, TY_W);
    }
}

static void m68r_alu_reg(IrOp op, u8 dst, u8 lhs, u8 rhs) {
    op = m68_norm32(op);
    if (op >= OP_EQ && op <= OP_AGE) {
        u16 cc = m68_cond_code(op);
        m68_emit_cmp(lhs, rhs);
        cb_emit_be16((u16)(0x50C0U | (cc << 8) | REG3(dst))); /* Scc dst (0xFF / 0x00) */
        cb_emit_be16((u16)(0x4880U | REG3(dst)));              /* EXT.W dst */
        cb_emit_be16((u16)(0x48C0U | REG3(dst)));              /* EXT.L dst (-1 / 0) */
        cb_emit_be16((u16)(0x4480U | REG3(dst)));              /* NEG.L dst (1 / 0) */
        return;
    }
    switch (op) {
    case OP_ADD:
    case OP_AADD:
        if (IS_AREG(dst)) {
            u16 src_mode;
            if (dst == rhs && dst != lhs) {
                /* AADD has lhs=A, rhs=D; if dst==rhs shouldn't happen since dst is A */
                m68_move_l_rr(M68K_A4, rhs);
                rhs = M68K_A4;
            }
            m68r_mov_reg(dst, lhs, TY_A);
            src_mode = IS_AREG(rhs) ? 1U : 0U;
            cb_emit_be16((u16)(0xD1C0U | (REG3(dst) << 9) | (src_mode << 3) | REG3(rhs))); /* ADDA.L */
        } else {
            if (dst == rhs && dst != lhs) {
                u8 t = lhs;
                lhs = rhs;
                rhs = t;
            }
            m68r_mov_reg(dst, lhs, TY_W);
            cb_emit_be16((u16)(0xD080U | (REG3(dst) << 9) | (IS_AREG(rhs) ? 8U : 0U) | REG3(rhs)));
        }
        break;
    case OP_SUB:
    case OP_ASUB:
    case OP_ADIFF:
        if (IS_AREG(dst)) {
            u16 src_mode;
            if (dst == rhs && dst != lhs) {
                m68_move_l_rr(M68K_A4, rhs);
                rhs = M68K_A4;
            }
            m68r_mov_reg(dst, lhs, TY_A);
            src_mode = IS_AREG(rhs) ? 1U : 0U;
            cb_emit_be16((u16)(0x91C0U | (REG3(dst) << 9) | (src_mode << 3) | REG3(rhs))); /* SUBA.L */
        } else {
            if (dst == rhs && dst != lhs) {
                /* dst = lhs - dst => NEG.L dst; ADD.L lhs, dst */
                cb_emit_be16((u16)(0x4480U | REG3(dst)));
                cb_emit_be16((u16)(0xD080U | (REG3(dst) << 9) | (IS_AREG(lhs) ? 8U : 0U) | REG3(lhs)));
            } else {
                m68r_mov_reg(dst, lhs, TY_W);
                cb_emit_be16((u16)(0x9080U | (REG3(dst) << 9) | (IS_AREG(rhs) ? 8U : 0U) | REG3(rhs)));
            }
        }
        break;
    case OP_MUL:
        if (dst == M68K_D5)
            m68_push_reg(M68K_D4);
        m68_load_d4_d5(lhs, rhs);
        m68_call_helper(HM68_MUL32, 0);
        m68r_mov_reg(dst, M68K_D4, TY_W);
        if (dst == M68K_D5)
            m68_pop_reg(M68K_D4);
        break;
    case OP_DIV:
    case OP_MOD:
        if (dst == M68K_D5)
            m68_push_reg(M68K_D4);
        m68_load_d4_d5(lhs, rhs);
        if (op == OP_DIV && rhs == M68K_D5)
            m68_push_reg(M68K_D5);
        m68_call_helper(HM68_SDIVMOD32, 0);
        if (op == OP_DIV && rhs == M68K_D5)
            m68_pop_reg(M68K_D5);
        m68r_mov_reg(dst, (op == OP_DIV) ? M68K_D4 : M68K_D5, TY_W);
        if (dst == M68K_D5)
            m68_pop_reg(M68K_D4);
        break;
    case OP_UDIV:
    case OP_UMOD:
        if (dst == M68K_D5)
            m68_push_reg(M68K_D4);
        m68_load_d4_d5(lhs, rhs);
        if (op == OP_UDIV && rhs == M68K_D5)
            m68_push_reg(M68K_D5);
        m68_call_helper(HM68_UDIVMOD32, 0);
        if (op == OP_UDIV && rhs == M68K_D5)
            m68_pop_reg(M68K_D5);
        m68r_mov_reg(dst, (op == OP_UDIV) ? M68K_D4 : M68K_D5, TY_W);
        if (dst == M68K_D5)
            m68_pop_reg(M68K_D4);
        break;
    case OP_AND:
        if (dst == rhs && dst != lhs) { u8 t = lhs; lhs = rhs; rhs = t; }
        m68r_mov_reg(dst, lhs, TY_W);
        cb_emit_be16((u16)(0xC080U | (REG3(dst) << 9) | REG3(rhs))); /* AND.L rhs, dst */
        break;
    case OP_OR:
        if (dst == rhs && dst != lhs) { u8 t = lhs; lhs = rhs; rhs = t; }
        m68r_mov_reg(dst, lhs, TY_W);
        cb_emit_be16((u16)(0x8080U | (REG3(dst) << 9) | REG3(rhs))); /* OR.L rhs, dst */
        break;
    case OP_XOR:
        if (dst == rhs && dst != lhs) { u8 t = lhs; lhs = rhs; rhs = t; }
        m68r_mov_reg(dst, lhs, TY_W);
        cb_emit_be16((u16)(0xB180U | (REG3(rhs) << 9) | REG3(dst))); /* EOR.L rhs, dst */
        break;
    case OP_LSHIFT:
        m68_emit_shift_reg(1, 1, dst, lhs, rhs); /* LSL.L (tt=1) */
        break;
    case OP_RSHIFT:
        m68_emit_shift_reg(0, 1, dst, lhs, rhs); /* LSR.L (tt=1) */
        break;
    case OP_ARSHIFT:
        m68_emit_shift_reg(0, 0, dst, lhs, rhs); /* ASR.L (tt=0) */
        break;
    case OP_INVERT:
    case OP_INV32:
        m68r_mov_reg(dst, lhs, TY_W);
        cb_emit_be16((u16)(0x4680U | REG3(dst))); /* NOT.L dst */
        break;
    case OP_SEXT:
        m68r_mov_reg(dst, lhs, TY_W);
        cb_emit_be16((u16)(0x4880U | REG3(dst))); /* EXT.W dst */
        cb_emit_be16((u16)(0x48C0U | REG3(dst))); /* EXT.L dst */
        break;
    case OP_W2A:
    case OP_A2W:
    case OP_W2I32:
    case OP_U2I32:
    case OP_I322W:
        m68r_mov_reg(dst, lhs, TY_W);
        break;
    default:
        ir4_die("unimplemented m68k reg ALU op");
    }
}

static int m68r_alu_imm(IrOp op, u8 dst, u8 lhs, i32 imm) {
    op = m68_norm32(op);
    if (op >= OP_EQ && op <= OP_AGE) {
        u16 cc = m68_cond_code(op);
        m68_emit_cmp_imm(lhs, imm);
        cb_emit_be16((u16)(0x50C0U | (cc << 8) | REG3(dst))); /* Scc dst */
        cb_emit_be16((u16)(0x4880U | REG3(dst)));              /* EXT.W dst */
        cb_emit_be16((u16)(0x48C0U | REG3(dst)));              /* EXT.L dst */
        cb_emit_be16((u16)(0x4480U | REG3(dst)));              /* NEG.L dst (1 / 0) */
        return 1;
    }
    switch (op) {
    case OP_ADD:
    case OP_AADD:
        m68r_mov_reg(dst, lhs, IS_AREG(dst) ? TY_A : TY_W);
        if (IS_AREG(dst)) {
            m68_adda_imm32(dst, imm);
        } else if (imm >= 1 && imm <= 8) {
            cb_emit_be16((u16)(0x5080U | (((u16)imm & 7U) << 9) | REG3(dst))); /* ADDQ.L */
        } else if (imm >= -8 && imm <= -1) {
            cb_emit_be16((u16)(0x5180U | (((u16)(-imm) & 7U) << 9) | REG3(dst))); /* SUBQ.L */
        } else if (imm != 0) {
            cb_emit_be16((u16)(0x0680U | REG3(dst))); /* ADDI.L #imm32, Dn */
            cb_emit_be32((u32)imm);
        }
        return 1;
    case OP_SUB:
    case OP_ASUB:
        return m68r_alu_imm(OP_ADD, dst, lhs, (i32)(0UL - (u32)imm));
    case OP_MUL:
        if (imm == 0) {
            cb_emit_be16((u16)(0x7000U | (REG3(dst) << 9))); /* MOVEQ #0, dst */
            return 1;
        }
        if (imm == 1) {
            m68r_mov_reg(dst, lhs, TY_W);
            return 1;
        }
        if (imm == -1) {
            m68r_mov_reg(dst, lhs, TY_W);
            cb_emit_be16((u16)(0x4480U | REG3(dst))); /* NEG.L dst */
            return 1;
        }
        if (imm > 1) {
            u32 u = (u32)imm;
            u8 tz = 0;
            while ((u & 1U) == 0) {
                u >>= 1;
                tz++;
            }
            if (u == 1U) {
                m68_emit_shift_imm(1, 1, dst, lhs, tz);
                return 1;
            }
            if (((u - 1U) & (u - 2U)) == 0) {
                u8 k = 0;
                u32 v = u - 1U;
                while (v > 1U) {
                    v >>= 1;
                    k++;
                }
                m68_move_l_rr(M68K_D5, lhs);
                m68_emit_shift_imm(1, 1, dst, lhs, k);
                cb_emit_be16((u16)(0xD085U | (REG3(dst) << 9))); /* ADD.L D5, dst */
                if (tz > 0)
                    m68_emit_shift_imm(1, 1, dst, dst, tz);
                return 1;
            }
            if (((u + 1U) & u) == 0) {
                u8 k = 0;
                u32 v = u + 1U;
                while (v > 1U) {
                    v >>= 1;
                    k++;
                }
                m68_move_l_rr(M68K_D5, lhs);
                m68_emit_shift_imm(1, 1, dst, lhs, k);
                cb_emit_be16((u16)(0x9085U | (REG3(dst) << 9))); /* SUB.L D5, dst */
                if (tz > 0)
                    m68_emit_shift_imm(1, 1, dst, dst, tz);
                return 1;
            }
        }
        return 0;
    case OP_UDIV:
        if (imm > 0 && (((u32)imm & ((u32)imm - 1U)) == 0)) {
            u8 sh = 0;
            u32 u = (u32)imm;
            while (u > 1U) {
                u >>= 1;
                sh++;
            }
            m68_emit_shift_imm(0, 1, dst, lhs, sh);
            return 1;
        }
        return 0;
    case OP_UMOD:
        if (imm > 0 && (((u32)imm & ((u32)imm - 1U)) == 0))
            return m68r_alu_imm(OP_AND, dst, lhs, imm - 1);
        return 0;
    case OP_AND:
        if (imm == 0) {
            cb_emit_be16((u16)(0x7000U | (REG3(dst) << 9))); /* MOVEQ #0, dst */
            return 1;
        }
        m68r_mov_reg(dst, lhs, TY_W);
        if (imm != -1) {
            cb_emit_be16((u16)(0x0280U | REG3(dst))); /* ANDI.L #imm32, Dn */
            cb_emit_be32((u32)imm);
        }
        return 1;
    case OP_OR:
        m68r_mov_reg(dst, lhs, TY_W);
        if (imm != 0) {
            cb_emit_be16((u16)(0x0080U | REG3(dst))); /* ORI.L #imm32, Dn */
            cb_emit_be32((u32)imm);
        }
        return 1;
    case OP_XOR:
        m68r_mov_reg(dst, lhs, TY_W);
        if (imm != 0) {
            cb_emit_be16((u16)(0x0A80U | REG3(dst))); /* EORI.L #imm32, Dn */
            cb_emit_be32((u32)imm);
        }
        return 1;
    case OP_LSHIFT:
        m68_emit_shift_imm(1, 1, dst, lhs, (u8)imm);
        return 1;
    case OP_RSHIFT:
        m68_emit_shift_imm(0, 1, dst, lhs, (u8)imm);
        return 1;
    case OP_ARSHIFT:
        m68_emit_shift_imm(0, 0, dst, lhs, (u8)imm);
        return 1;
    default:
        return 0;
    }
}

static void m68_emit_fp_helper(void) {
    size_t base_pc, i;
    cb_begin_sec(cb_cur_addr());
    base_pc = cb_pc();
    m68k_fp_addr = cb_cur_addr();
    cb_set_helper_addr(HM68_FP, m68k_fp_addr);
    for (i = 0; i < sizeof(be_m68k_fp); i++)
        cb_emit8(be_m68k_fp[i]);

    for (i = 0; i < (size_t)BE_M68K_FP_RELOC32_CNT; i++) {
        u16 off = be_m68k_fp_relocs32[i * 2];
        u16 tgt = be_m68k_fp_relocs32[i * 2 + 1];
        if (m68k_hunk_mode)
            cb_add_code_reloc32(base_pc + off, 0);
        cb_patch_locally_be32(base_pc + off, (u32)(m68k_load_base + m68k_fp_addr + tgt));
    }
    cb_end_sec();
}

static void m68_emit_helpers(void) {
    if (cb_helper_needed(HM68_MUL32) && cb_helper_addr(HM68_MUL32) == 0)
        m68_emit_mul32();
    if ((cb_helper_needed(HM68_UDIVMOD32) || cb_helper_needed(HM68_SDIVMOD32)) &&
        cb_helper_addr(HM68_UDIVMOD32) == 0)
        m68_emit_udivmod32();
    if (cb_helper_needed(HM68_SDIVMOD32) && cb_helper_addr(HM68_SDIVMOD32) == 0)
        m68_emit_sdivmod32();
    if (cb_helper_needed(HM68_FP) && cb_helper_addr(HM68_FP) == 0)
        m68_emit_fp_helper();
}

static void m68r_fp_op(IrOp op, u8 dst, u8 lhs, u8 rhs) {
    u16 entry;
    int ar = 2;

    if (op == OP_FNEG) {
        m68r_mov_reg(dst, lhs, TY_W);
        cb_emit_be16((u16)(0x0A80U | REG3(dst))); /* EORI.L #$80000000, dst */
        cb_emit_be32(0x80000000UL);
        return;
    }

    switch (op) {
    case OP_FADD: entry = RT_FP_ADD; break;
    case OP_FSUB: entry = RT_FP_SUB; break;
    case OP_FMUL: entry = RT_FP_MUL; break;
    case OP_FDIV: entry = RT_FP_DIV; break;
    case OP_FEQ:
    case OP_FNE:
    case OP_FLT:
    case OP_FGT:
    case OP_FLE:
    case OP_FGE:  entry = RT_FP_CMP; break;
    case OP_W2F:
    case OP_I322F: entry = RT_FP_ITOF; ar = 1; break;
    case OP_F2W:
    case OP_F2I32: entry = RT_FP_FTOI; ar = 1; break;
    default:
        ir4_die("unimplemented m68k fp op");
        return;
    }

    if (ar == 2)
        m68_push_reg(rhs);
    m68_push_reg(lhs);
    m68_call_helper(HM68_FP, entry);
    m68_adda_imm32(M68K_SP, ar * 4);

    if (op >= OP_FEQ && op <= OP_FGE) {
        u16 cc = (op == OP_FNE) ? 6U : (op == OP_FLE) ? 15U : (op == OP_FGE) ? 3U : 7U;
        if (op == OP_FLT || op == OP_FGT || op == OP_FGE) {
            cb_emit_be16(0x0C80U); /* CMPI.L #-1 or #1, D0 */
            cb_emit_be32((op == OP_FLT) ? 0xFFFFFFFFUL : 1UL);
        } else {
            cb_emit_be16(0x4A80U); /* TST.L D0 */
        }
        cb_emit_be16((u16)(0x50C0U | (cc << 8) | REG3(dst))); /* Scc dst */
        cb_emit_be16((u16)(0x4880U | REG3(dst)));             /* EXT.W dst */
        cb_emit_be16((u16)(0x48C0U | REG3(dst)));             /* EXT.L dst */
        cb_emit_be16((u16)(0x4480U | REG3(dst)));             /* NEG.L dst (1 / 0) */
    } else {
        m68r_mov_reg(dst, M68K_D0, TY_W);
    }
}

static void m68r_load_mem(IrOp op, u8 dst, u8 base, i32 off) {
    u8 an = base;
    i32 disp = off;
    if (disp < -32768 || disp > 32767) {
        m68_move_l_rr(M68K_A4, base);
        m68_adda_imm32(M68K_A4, disp);
        an = M68K_A4;
        disp = 0;
    }
    switch (op) {
    case OP_I8FETCH:
    case OP_U8FETCH:
        if (op == OP_U8FETCH)
            cb_emit_be16((u16)(0x7000U | (REG3(dst) << 9))); /* MOVEQ #0, dst */
        if (disp == 0) {
            cb_emit_be16((u16)(0x1010U | (REG3(dst) << 9) | REG3(an))); /* MOVE.B (An), Dn */
        } else {
            cb_emit_be16((u16)(0x1028U | (REG3(dst) << 9) | REG3(an))); /* MOVE.B d16(An), Dn */
            cb_emit_be16((u16)(i16)disp);
        }
        if (op == OP_I8FETCH) {
            cb_emit_be16((u16)(0x4880U | REG3(dst))); /* EXT.W */
            cb_emit_be16((u16)(0x48C0U | REG3(dst))); /* EXT.L */
        }
        break;
    case OP_I16FETCH:
    case OP_U16FETCH:
        if (op == OP_U16FETCH)
            cb_emit_be16((u16)(0x7000U | (REG3(dst) << 9))); /* MOVEQ #0, dst */
        if (disp == 0) {
            cb_emit_be16((u16)(0x3010U | (REG3(dst) << 9) | REG3(an))); /* MOVE.W (An), Dn */
        } else {
            cb_emit_be16((u16)(0x3028U | (REG3(dst) << 9) | REG3(an))); /* MOVE.W d16(An), Dn */
            cb_emit_be16((u16)(i16)disp);
        }
        if (op == OP_I16FETCH)
            cb_emit_be16((u16)(0x48C0U | REG3(dst))); /* EXT.L */
        break;
    case OP_FETCH:
    case OP_AFETCH:
    case OP_FFETCH:
    case OP_I32FETCH:
        m68_load_disp(dst, an, disp);
        break;
    default:
        ir4_die("bad m68k load_mem op");
    }
}

static void m68r_store_mem(IrOp op, u8 src, u8 base, i32 off) {
    u8 an = base;
    i32 disp = off;
    if (disp < -32768 || disp > 32767) {
        m68_move_l_rr(M68K_A4, base);
        m68_adda_imm32(M68K_A4, disp);
        an = M68K_A4;
        disp = 0;
    }
    switch (op) {
    case OP_I8STORE:
    case OP_SI8STORE:
        if (disp == 0) {
            cb_emit_be16((u16)(0x1080U | (REG3(an) << 9) | REG3(src))); /* MOVE.B Dn, (An) */
        } else {
            cb_emit_be16((u16)(0x1140U | (REG3(an) << 9) | REG3(src))); /* MOVE.B Dn, d16(An) */
            cb_emit_be16((u16)(i16)disp);
        }
        break;
    case OP_I16STORE:
    case OP_SI16STORE:
        if (disp == 0) {
            cb_emit_be16((u16)(0x3080U | (REG3(an) << 9) | REG3(src))); /* MOVE.W Dn, (An) */
        } else {
            cb_emit_be16((u16)(0x3140U | (REG3(an) << 9) | REG3(src))); /* MOVE.W Dn, d16(An) */
            cb_emit_be16((u16)(i16)disp);
        }
        break;
    case OP_STORE:
    case OP_SSTORE:
    case OP_ASTORE:
    case OP_SASTORE:
    case OP_FSTORE:
    case OP_SFSTORE:
    case OP_I32STORE:
        m68_store_disp(src, an, disp);
        break;
    default:
        ir4_die("bad m68k store_mem op");
    }
}

static int m68r_load_local_mem(IrOp op, u8 dst, i32 frame_off) {
    m68r_load_mem(op, dst, M68K_FP, -frame_off);
    return 1;
}

static int m68r_store_local_mem(IrOp op, u8 src, i32 frame_off) {
    m68r_store_mem(op, src, M68K_FP, -frame_off);
    return 1;
}

static int m68r_load_data_mem(IrOp op, u8 dst, size_t data_offset) {
    u16 dst_mode;
    switch (op) {
    case OP_I8FETCH:
    case OP_U8FETCH:
        if (op == OP_U8FETCH)
            cb_emit_be16((u16)(0x7000U | (REG3(dst) << 9))); /* MOVEQ #0, dst */
        cb_emit_be16((u16)(0x1039U | (REG3(dst) << 9)));     /* MOVE.B abs32.L, Dn */
        m68_emit_data_abs32(data_offset);
        if (op == OP_I8FETCH) {
            cb_emit_be16((u16)(0x4880U | REG3(dst))); /* EXT.W */
            cb_emit_be16((u16)(0x48C0U | REG3(dst))); /* EXT.L */
        }
        return 1;
    case OP_I16FETCH:
    case OP_U16FETCH:
        if (op == OP_U16FETCH)
            cb_emit_be16((u16)(0x7000U | (REG3(dst) << 9))); /* MOVEQ #0, dst */
        cb_emit_be16((u16)(0x3039U | (REG3(dst) << 9)));     /* MOVE.W abs32.L, Dn */
        m68_emit_data_abs32(data_offset);
        if (op == OP_I16FETCH)
            cb_emit_be16((u16)(0x48C0U | REG3(dst))); /* EXT.L */
        return 1;
    case OP_FETCH:
    case OP_AFETCH:
    case OP_FFETCH:
    case OP_I32FETCH:
        dst_mode = IS_AREG(dst) ? 1U : 0U;
        cb_emit_be16((u16)(0x2039U | (REG3(dst) << 9) | (dst_mode << 6))); /* MOVE.L abs32.L, dst */
        m68_emit_data_abs32(data_offset);
        return 1;
    default:
        return 0;
    }
}

static int m68r_store_data_mem(IrOp op, u8 src, size_t data_offset) {
    u16 src_mode;
    switch (op) {
    case OP_I8STORE:
    case OP_SI8STORE:
        cb_emit_be16((u16)(0x13C0U | REG3(src))); /* MOVE.B Dn, abs32.L */
        m68_emit_data_abs32(data_offset);
        return 1;
    case OP_I16STORE:
    case OP_SI16STORE:
        cb_emit_be16((u16)(0x33C0U | REG3(src))); /* MOVE.W Dn, abs32.L */
        m68_emit_data_abs32(data_offset);
        return 1;
    case OP_STORE:
    case OP_SSTORE:
    case OP_ASTORE:
    case OP_SASTORE:
    case OP_FSTORE:
    case OP_SFSTORE:
    case OP_I32STORE:
        src_mode = IS_AREG(src) ? 1U : 0U;
        cb_emit_be16((u16)(0x23C0U | (src_mode << 3) | REG3(src))); /* MOVE.L src, abs32.L */
        m68_emit_data_abs32(data_offset);
        return 1;
    default:
        return 0;
    }
}

static void m68r_bcopy(u8 dst, u8 src, u8 len) {
    size_t br_zero;
    if (src != M68K_A4)
        m68_move_l_rr(M68K_A4, src);
    if (dst != M68K_A3)
        m68_move_l_rr(M68K_A3, dst);
    if (len != M68K_D5)
        m68_move_l_rr(M68K_D5, len);
    cb_emit_be16(0x4A85U); /* TST.L D5 */
    br_zero = cb_pc();
    cb_emit_be16(0x6F00U); cb_emit_be16(0); /* BLE.W done */
    cb_emit_be16(0x16DCU);                   /* loop: MOVE.B (A4)+, (A3)+ */
    cb_emit_be16(0x5385U);                   /* SUBQ.L #1, D5 */
    cb_emit_be16(0x66FAU);                   /* BNE.S loop (-6) */
    cb_patch_locally_be16(br_zero + 2, (u16)(i16)((i32)cb_pc() - (i32)(br_zero + 2)));
}

static size_t m68r_br_fwd(BranchCond cond, u8 reg) {
    size_t pos;
    if (cond == BR_JZ) {
        if (IS_AREG(reg)) {
            cb_emit_be16((u16)(0xB0FCU | (REG3(reg) << 9))); /* CMPA.W #0, An */
            cb_emit_be16(0);
        } else {
            cb_emit_be16((u16)(0x4A80U | REG3(reg))); /* TST.L Dn */
        }
        pos = cb_pc();
        cb_emit_be16(0x6700U); /* BEQ.W */
        cb_emit_be16(0);
    } else {
        pos = cb_pc();
        cb_emit_be16(0x6000U); /* BRA.W */
        cb_emit_be16(0);
    }
    return pos;
}

static void m68r_br_back(BranchCond cond, u8 reg, size_t target_addr) {
    if (cond == BR_JZ) {
        i32 diff;
        if (IS_AREG(reg)) {
            cb_emit_be16((u16)(0xB0FCU | (REG3(reg) << 9)));
            cb_emit_be16(0);
        } else {
            cb_emit_be16((u16)(0x4A80U | REG3(reg)));
        }
        diff = (i32)target_addr - (i32)(cb_cur_addr() + 2);
        if (diff >= -128 && diff <= -2) {
            cb_emit_be16((u16)(0x6700U | ((u16)diff & 0xFFU))); /* BEQ.S */
        } else if (diff >= -32768 && diff <= 32767) {
            cb_emit_be16(0x6700U); /* BEQ.W */
            cb_emit_be16((u16)(i16)diff);
        } else {
            ir4_die("m68k backward branch out of 16-bit range");
        }
    } else {
        i32 diff = (i32)target_addr - (i32)(cb_cur_addr() + 2);
        if (diff >= -128 && diff <= -2) {
            cb_emit_be16((u16)(0x6000U | ((u16)diff & 0xFFU))); /* BRA.S */
        } else if (diff >= -32768 && diff <= 32767) {
            cb_emit_be16(0x6000U); /* BRA.W */
            cb_emit_be16((u16)(i16)diff);
        } else {
            if (m68k_hunk_mode)
                cb_add_code_reloc32(cb_pc() + 2, 0);
            cb_emit_be16(0x4EF9U); /* JMP abs32 */
            cb_emit_be32((u32)(m68k_load_base + target_addr));
        }
    }
}

static u16 m68_inv_cc(IrOp op) {
    /* Return Bcc condition code that branches when comparison is FALSE */
    return m68_cond_code(op) ^ 1U;
}

static int m68r_cmp_br_fwd(IrOp op, int has_imm, i32 imm, u8 lhs, u8 rhs, size_t *patch_off) {
    u16 cc = m68_inv_cc(op);
    if (has_imm)
        m68_emit_cmp_imm(lhs, imm);
    else
        m68_emit_cmp(lhs, rhs);
    *patch_off = cb_pc();
    cb_emit_be16((u16)(0x6000U | (cc << 8))); /* Bcc.W */
    cb_emit_be16(0);
    return 1;
}

static int m68r_cmp_br_back(IrOp op, int has_imm, i32 imm, u8 lhs, u8 rhs, size_t target_addr) {
    u16 cc = m68_inv_cc(op);
    i32 diff;
    if (has_imm)
        m68_emit_cmp_imm(lhs, imm);
    else
        m68_emit_cmp(lhs, rhs);
    diff = (i32)target_addr - (i32)(cb_cur_addr() + 2);
    if (diff >= -128 && diff <= -2) {
        cb_emit_be16((u16)(0x6000U | (cc << 8) | ((u16)diff & 0xFFU))); /* Bcc.S */
        return 1;
    }
    if (diff < -32768 || diff > 32767)
        return 0;
    cb_emit_be16((u16)(0x6000U | (cc << 8)));
    cb_emit_be16((u16)(i16)diff);
    return 1;
}

static size_t m68r_emit_jtab(u8 reg, int count) {
    size_t tbl_off;
    int i;
    /* LSL.L #2, Dn */
    cb_emit_be16((u16)(0xE588U | REG3(reg)));
    /* LEA table(PC), A3 (table is 8 bytes after LEA ext word) */
    cb_emit_be16(0x47FAU);
    cb_emit_be16(8);
    /* ADDA.L 0(A3, Dn.L), A3 */
    cb_emit_be16(0xD7F3U);
    cb_emit_be16((u16)(((u16)REG3(reg) << 12) | 0x0800U));
    /* JMP (A3) */
    cb_emit_be16(0x4ED3U);
    tbl_off = cb_pc();
    for (i = 0; i < count; i++) {
        cb_emit_be32(0);
    }
    return tbl_off;
}

static void m68r_icall(u8 reg) {
    cb_emit_be16((u16)(0x4E90U | REG3(reg))); /* JSR (An) */
}

static u8 parse_m68k_ext_reg(const char *s) {
    if (s && (s[0] == 'D' || s[0] == 'd') && s[1] >= '0' && s[1] <= '7' && s[2] == '\0')
        return (u8)(s[1] - '0');
    if (s && (s[0] == 'A' || s[0] == 'a') && s[1] >= '0' && s[1] <= '6' && s[2] == '\0')
        return (u8)(8 + (s[1] - '0'));
    ir4_die("invalid m68k extern register name");
    return 0;
}

static void m68r_call_extern(const FnSig *sig, const u8 *arg_regs) {
    static const u8 callee_regs[4] = {M68K_A2, M68K_D7, M68K_D6, M68K_D3};
    size_t k, m;
    u8 save_mask = 0;
    u32 saved_bytes = 4;
    u32 ovf_idx = 0;
    if (!FN_FLAG(sig, FN_FL_HAS_ADDR) || !FN_HAS_EXT(sig))
        ir4_die("m68k extern requires explicit LVO address and register mapping");

    for (k = 0; k < sig->in_cnt; k++) {
        u8 dst = parse_m68k_ext_reg(FN_EXT_IN_REG(sig, k));
        for (m = 0; m < 4; m++) {
            if (dst == callee_regs[m])
                save_mask |= (u8)(1U << m);
        }
    }

    for (m = 0; m < 4; m++) {
        if (save_mask & (u8)(1U << m)) {
            m68_push_reg(callee_regs[m]);
            saved_bytes += 4;
        }
    }
    m68_push_reg(M68K_FP); /* preserve A6 frame pointer */
    for (k = 0; k < sig->in_cnt; k++) {
        if (arg_regs[k] == 0xFFU) {
            u32 disp = saved_bytes + (u32)(k * 4) + ovf_idx * 4U;
            cb_emit_be16(0x2F2FU); /* MOVE.L d16(A7),-(A7) */
            cb_emit_be16((u16)(i16)disp);
            ovf_idx++;
        } else {
            m68_push_reg(arg_regs[k]);
        }
    }
    for (k = sig->in_cnt; k > 0; k--) {
        u8 dst = parse_m68k_ext_reg(FN_EXT_IN_REG(sig, k - 1));
        m68_pop_reg(dst);
    }
    cb_emit_be16(0x4EAEU); /* JSR d16(A6) */
    cb_emit_be16((u16)sig->addr);
    m68_pop_reg(M68K_FP); /* restore A6 frame pointer */
    for (m = 4; m > 0; m--) {
        if (save_mask & (u8)(1U << (m - 1)))
            m68_pop_reg(callee_regs[m - 1]);
    }

    if (sig->out_cnt == 1) {
        const char *out_name = FN_EXT_OUT_REG(sig);
        u8 out_r = out_name[0] ? parse_m68k_ext_reg(out_name) : M68K_D0;
        u8 dst_r = (FN_OUT_TYPE(sig, 0) == TY_A) ? M68K_A0 : M68K_D0;
        m68r_mov_reg(dst_r, out_r, FN_OUT_TYPE(sig, 0));
    }
}

const RegBackend reg_be_m68k = {
    4,
    {{1, 3, m68r_gp_stk, 3, m68r_gp_loc, {M68K_D4, M68K_D5, M68K_D4}},
     {0, 0, NULL, 0, NULL, {0, 0, 0}},
     {1, 2, m68r_addr_stk, 1, m68r_addr_loc, {M68K_A3, M68K_A4, M68K_A3}}},
    m68_cur_addr,
    m68r_fn_begin,
    m68r_fn_end,
    m68r_spill_store,
    m68r_spill_load,
    m68r_local_addr,
    m68r_sp_adj,
    m68r_store_out_arg,
    m68r_mov_reg,
    m68r_mov_imm,
    m68r_mov_uimm32,
    m68r_mov_fconst,
    m68r_load_data_addr,
    m68r_load_fn_addr,
    m68r_alu_reg,
    m68r_alu_imm,
    m68r_fp_op,
    m68r_load_mem,
    m68r_store_mem,
    m68r_bcopy,
    m68r_br_fwd,
    m68r_br_back,
    m68r_cmp_br_fwd,
    m68r_cmp_br_back,
    m68_patch_fwd,
    m68r_emit_jtab,
    m68_patch_jtab,
    m68_call,
    m68r_icall,
    m68r_call_extern, NULL, NULL, m68r_tail_call,
    m68r_load_data_mem, m68r_store_data_mem,
    m68r_load_local_mem, m68r_store_local_mem,
    m68r_load_out_ret, m68r_store_caller_ret};
