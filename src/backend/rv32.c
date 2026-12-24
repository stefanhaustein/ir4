/* rv32.c - RISC-V RV32IM Register-Stack Backend for IR4th
 * Uniform 32-bit cells (W:, A:, and F: are all 4 bytes).
 * Register & Frame Convention:
 *   - sp (x2):  Hardware call/frame stack (ra, fp, locals, spills)
 *   - fp (x8):  Frame pointer (locals & spills at [fp, #-...])
 *   - s2 (x18): Data segment base pointer (set by startup stub)
 *   - s3..s11 (x19..x27): Frame locals
 *   - a0..a7, t3..t6 (x10..x17, x28..x31): Expression stack & call args
 *   - t0..t2 (x5..x7): Scratch
 */
#include "codebuf.h"
#include "backend/reg_lower.h"
#include "backend/rv32.h"
#include "backend/rv32_fp.h"

#define RV_LOAD_BASE 0x80000000UL

#define RV_ZERO 0
#define RV_RA 1
#define RV_SP 2
#define RV_T0 5
#define RV_T1 6
#define RV_T2 7
#define RV_FP 8
#define RV_A0 10
#define RV_A1 11
#define RV_DB 18

static size_t rv_fp_addr = 0;
static int rv_obj_mode = 0;

void be_rv32_set_obj(int obj) {
    rv_obj_mode = obj;
    rv_fp_addr = 0;
}

static u32 read32(size_t offset) {
    u8 d[4];
    cb_read_code(d, offset, 4);
    return (u32)d[0] | ((u32)d[1] << 8) | ((u32)d[2] << 16) | ((u32)d[3] << 24);
}

enum { HRV_FP = 0 };

static void rv_emit_helpers(void) {
    size_t base_pc;
    size_t i;
    if (!cb_helper_needed(HRV_FP) || cb_helper_addr(HRV_FP) != 0)
        return;

    cb_begin_sec(cb_cur_addr());
    base_pc = cb_pc();
    rv_fp_addr = cb_cur_addr();
    cb_set_helper_addr(HRV_FP, rv_fp_addr);
    for (i = 0; i < sizeof(be_rv32_fp); i++) {
        cb_emit8(be_rv32_fp[i]);
    }
    for (i = 0; i < (size_t)BE_RV32_FP_RELOC32_CNT; i++) {
        u16 off = be_rv32_fp_relocs32[i * 2];
        u16 tgt = be_rv32_fp_relocs32[i * 2 + 1];
        cb_patch_locally32(base_pc + off, (u32)(RV_LOAD_BASE + rv_fp_addr + tgt));
    }
    for (i = 0; i < (size_t)BE_RV32_FP_RELOC_PAIR_CNT; i++) {
        u16 hi_off = be_rv32_fp_reloc_pairs[i * 3];
        u16 lo_off = be_rv32_fp_reloc_pairs[i * 3 + 1];
        u16 tgt = be_rv32_fp_reloc_pairs[i * 3 + 2];
        u32 addr = (u32)(RV_LOAD_BASE + rv_fp_addr + tgt);
        u32 hi = (addr + 0x800UL) & 0xFFFFF000UL;
        u32 lo = (addr - hi) & 0xFFFUL;
        u32 hi_ins = read32(base_pc + hi_off);
        u32 lo_ins = read32(base_pc + lo_off);
        cb_patch_locally32(base_pc + hi_off, (hi_ins & 0x00000FFFUL) | hi);
        cb_patch_locally32(base_pc + lo_off, (lo_ins & 0x000FFFFFUL) | (lo << 20));
    }
    cb_end_sec();
}

static void rv_call_fp_helper(u16 entry) {
    cb_add_helper_reloc(HRV_FP, entry, cb_pc(), cb_cur_addr());
    cb_emit32(0);
}

u32 enc_r(u32 f7, u32 rs2, u32 rs1, u32 f3, u32 rd, u32 op) {
    return (f7 << 25) | (rs2 << 20) | (rs1 << 15) | (f3 << 12) | (rd << 7) | op;
}

u32 enc_i(i32 imm, u32 rs1, u32 f3, u32 rd, u32 op) {
    return (((u32)imm & 0xFFFUL) << 20) | (rs1 << 15) | (f3 << 12) | (rd << 7) | op;
}

u32 enc_s(i32 imm, u32 rs2, u32 rs1, u32 f3) {
    u32 u = (u32)imm;
    return (((u >> 5) & 0x7FUL) << 25) | (rs2 << 20) | (rs1 << 15) | (f3 << 12) |
           ((u & 0x1FUL) << 7) | 0x23UL;
}

u32 enc_b(i32 imm, u32 rs2, u32 rs1, u32 f3) {
    u32 u = (u32)imm;
    return (((u >> 12) & 1UL) << 31) | (((u >> 5) & 0x3FUL) << 25) | (rs2 << 20) | (rs1 << 15) |
           (f3 << 12) | (((u >> 1) & 0xFUL) << 8) | (((u >> 11) & 1UL) << 7) | 0x63UL;
}

u32 enc_u(u32 imm20, u32 rd, u32 op) { return (imm20 & 0xFFFFF000UL) | (rd << 7) | op; }

u32 enc_j(i32 imm, u32 rd) {
    u32 u = (u32)imm;
    return (((u >> 20) & 1UL) << 31) | (((u >> 1) & 0x3FFUL) << 21) | (((u >> 11) & 1UL) << 20) |
           (((u >> 12) & 0xFFUL) << 12) | (rd << 7) | 0x6FUL;
}

static void rv_addi(u32 rd, u32 rs1, i32 imm) { cb_emit32(enc_i(imm, rs1, 0, rd, 0x13UL)); }
static void rv_lw(u32 rd, i32 off, u32 rs1) { cb_emit32(enc_i(off, rs1, 2, rd, 0x03UL)); }
static void rv_sw(u32 rs2, i32 off, u32 rs1) { cb_emit32(enc_s(off, rs2, rs1, 2)); }

static void rv_li(u32 rd, u32 val) {
    i32 sval = (i32)val;
    if (sval >= -2048 && sval <= 2047) {
        rv_addi(rd, RV_ZERO, sval);
    } else {
        u32 hi = (val + 0x800UL) & 0xFFFFF000UL;
        i32 lo = (i32)(val - hi);
        cb_emit32(enc_u(hi, rd, 0x37UL)); /* LUI */
        if (lo != 0)
            rv_addi(rd, rd, lo);
    }
}

static size_t rv_cur_addr(void) { return cb_cur_addr(); }

static void rv_call(size_t target_addr) {
    i32 diff = (i32)target_addr - (i32)cb_cur_addr();
    cb_emit32(enc_j(diff, RV_RA));
}

static void rv_emit_extern_call(const char *name) {
    cb_add_extern_reloc(cb_pc(), name);
    cb_emit32(enc_u(0, RV_T0, 0x37UL));           /* LUI t0, 0 */
    rv_addi(RV_T0, RV_T0, 0);                     /* ADDI t0, t0, 0 */
    cb_emit32(enc_i(0, RV_T0, 0, RV_RA, 0x67UL)); /* JALR ra, 0(t0) */
}

static IrOp rv_norm32(IrOp op) {
    switch (op) {
    case OP_ADD32:
        return OP_ADD;
    case OP_SUB32:
        return OP_SUB;
    case OP_MUL32:
        return OP_MUL;
    case OP_DIV32:
        return OP_DIV;
    case OP_MOD32:
        return OP_MOD;
    case OP_UDIV32:
        return OP_UDIV;
    case OP_UMOD32:
        return OP_UMOD;
    case OP_AND32:
        return OP_AND;
    case OP_OR32:
        return OP_OR;
    case OP_XOR32:
        return OP_XOR;
    case OP_SHL32:
        return OP_LSHIFT;
    case OP_ASHR32:
        return OP_ARSHIFT;
    case OP_RSHR32:
        return OP_RSHIFT;
    case OP_EQ32:
        return OP_EQ;
    case OP_NE32:
        return OP_NE;
    case OP_LT32:
        return OP_LT;
    case OP_GT32:
        return OP_GT;
    case OP_LE32:
        return OP_LE;
    case OP_GE32:
        return OP_GE;
    case OP_ULT32:
        return OP_ULT;
    case OP_UGT32:
        return OP_UGT;
    case OP_ULE32:
        return OP_ULE;
    case OP_UGE32:
        return OP_UGE;
    default:
        return op;
    }
}

static void rv_patch_jtab(size_t patch_offset, size_t idx, size_t count, size_t target_addr) {
    (void)count;
    cb_patch_locally32(patch_offset + idx * 4, (u32)((i32)target_addr - (i32)patch_offset));
}

static void rv_patch_fwd(size_t patch_offset) {
    i32 diff = (i32)cb_pc() - (i32)patch_offset;
    cb_patch_locally32(patch_offset, enc_j(diff, RV_ZERO));
}

static void rv_patch_call(size_t call_pc, size_t call_addr, size_t target_addr) {
    i32 diff = (i32)target_addr - (i32)call_addr;
    cb_patch_globally32(call_pc, enc_j(diff, RV_RA));
}

static void rv_patch_fn(size_t patch_pc, size_t patch_addr, size_t target_addr) {
    i32 diff = (i32)target_addr - (i32)patch_addr;
    u32 hi = (u32)((diff + 0x800) & 0xFFFFF000L);
    i32 lo = diff - (i32)hi;
    u32 rd = (read32(patch_pc) >> 7) & 0x1FUL;
    cb_patch_globally32(patch_pc, enc_u(hi, rd, 0x17UL));
    cb_patch_globally32(patch_pc + 4, enc_i(lo, rd, 0, rd, 0x13UL));
}

static void rv_emit_raw_ret(void) { cb_emit32(0x00008067UL); }

const Backend be_rv32 = {"rv32",
                         4,
                         4,
                         4,
                         rv_cur_addr,
                         NULL,
                         NULL,
                         rv_call,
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
                         rv_patch_fwd,
                         NULL,
                         rv_patch_jtab,
                         rv_patch_call,
                         NULL,
                         rv_patch_fn,
                         NULL,
                         NULL,
                         NULL,
                         false,
                         4,
                         rv_emit_helpers,
                         0,
                         &reg_be_rv32,
                         rv_emit_raw_ret,
                         NULL,
                         NULL,
                         NULL};

/* --- Register-Stack Backend (reg_be_rv32) --- */
static const u8 rvr_stk_regs[12] = {10, 11, 12, 13, 14, 15, 16, 17, 28, 29, 30, 31};
static const u8 rvr_loc_regs[9] = {19, 20, 21, 22, 23, 24, 25, 26, 27};

static void rvr_mov_reg(u8 dst, u8 src, StackType type) {
    (void)type;
    if (dst != src)
        rv_addi(dst, src, 0);
}

static void rvr_mov_imm(u8 dst, i32 val) { rv_li(dst, (u32)val); }
static void rvr_mov_uimm32(u8 dst, u32 val) { rv_li(dst, val); }

static void rvr_mov_fconst(u8 dst, double val) {
    float f = (float)val;
    u32 bits;
    memcpy(&bits, &f, 4);
    rv_li(dst, bits);
}

static void rvr_spill_store(u8 reg, StackType type, i32 frame_off) {
    i32 off = -frame_off;
    (void)type;
    if (off >= -2048 && off <= 2047) {
        rv_sw(reg, off, RV_FP);
    } else {
        u32 tmp = (reg != RV_T2) ? RV_T2 : RV_T1;
        rv_li(tmp, (u32)off);
        cb_emit32(enc_r(0x00, tmp, RV_FP, 0, tmp, 0x33UL));
        rv_sw(reg, 0, tmp);
    }
}

static void rvr_spill_load(u8 reg, StackType type, i32 frame_off) {
    i32 off = -frame_off;
    (void)type;
    if (off >= -2048 && off <= 2047) {
        rv_lw(reg, off, RV_FP);
    } else {
        u32 tmp = (reg != RV_T2) ? RV_T2 : RV_T1;
        rv_li(tmp, (u32)off);
        cb_emit32(enc_r(0x00, tmp, RV_FP, 0, tmp, 0x33UL));
        rv_lw(reg, 0, tmp);
    }
}

static void rvr_local_addr(u8 dst, i32 frame_off) {
    i32 off = -frame_off;
    if (off >= -2048 && off <= 2047) {
        rv_addi(dst, RV_FP, off);
    } else {
        rv_li(dst, (u32)off);
        cb_emit32(enc_r(0x00, dst, RV_FP, 0, dst, 0x33UL));
    }
}

static void rvr_load_data_addr(u8 dst, size_t offset) {
    if (offset == CB_HEAP_START_OFF) {
        size_t ptr_off = cb_heap_ptr_off(4);
        cb_set_data_target(0, CB_DATA_RT_INIT);
        rvr_load_data_addr(dst, ptr_off);
        cb_emit32(enc_i(0, dst, 2, dst, 0x03UL)); /* LW rd, 0(rd) */
        cb_reset_data_target();
        return;
    }
    cb_add_data_reloc_kind(CB_DREL_RV32_OFF32, cb_pc(), dst, offset);
    cb_emit32(enc_u(0, dst, 0x37UL));
    cb_emit32(enc_i(0, dst, 0, dst, 0x13UL));
    cb_emit32(enc_r(0x00, dst, RV_DB, 0, dst, 0x33UL));
}

static size_t rvr_load_fn_addr(u8 dst, size_t target_addr) {
    size_t pc = cb_pc();
    i32 diff = (i32)target_addr - (i32)cb_cur_addr();
    u32 hi = (u32)((diff + 0x800) & 0xFFFFF000L);
    i32 lo = diff - (i32)hi;
    cb_emit32(enc_u(hi, dst, 0x17UL));
    cb_emit32(enc_i(lo, dst, 0, dst, 0x13UL));
    return pc;
}

static void rvr_sp_adj(i32 delta) {
    if (delta == 0)
        return;
    if (delta >= -2048 && delta <= 2047) {
        rv_addi(RV_SP, RV_SP, delta);
    } else {
        rv_li(RV_T2, (u32)delta);
        cb_emit32(enc_r(0x00, RV_T2, RV_SP, 0, RV_SP, 0x33UL));
    }
}

static void rvr_store_out_arg(u8 src_reg, StackType type, u32 sp_off) {
    (void)type;
    if (sp_off <= 2047) {
        rv_sw(src_reg, (i32)sp_off, RV_SP);
    } else {
        u32 tmp = (src_reg != RV_T2) ? RV_T2 : RV_T1;
        rv_li(tmp, sp_off);
        cb_emit32(enc_r(0x00, tmp, RV_SP, 0, tmp, 0x33UL));
        rv_sw(src_reg, 0, tmp);
    }
}

static void rvr_load_out_ret(u8 dst_reg, StackType type, u32 sp_off) {
    (void)type;
    if (sp_off <= 2047) {
        rv_lw(dst_reg, (i32)sp_off, RV_SP);
    } else {
        u32 tmp = (dst_reg != RV_T2) ? RV_T2 : RV_T1;
        rv_li(tmp, sp_off);
        cb_emit32(enc_r(0x00, tmp, RV_SP, 0, tmp, 0x33UL));
        rv_lw(dst_reg, 0, tmp);
    }
}

static void rvr_store_caller_ret(u8 src_reg, StackType type, u32 slot_idx) {
    rvr_spill_store(src_reg, type, -(i32)(8U + slot_idx * 4U));
}

static void rvr_fn_begin(const char *name, const u8 used_loc_regs[RB_COUNT], u32 frame_bytes,
                         size_t param_cnt, const LocalVar *locals, const u8 *loc_is_reg,
                         const u8 *loc_reg, const i32 *loc_off, size_t total_locals) {
    u8 gp_used = used_loc_regs[RB_GP];
    u32 save_bytes = (u32)gp_used * 4U;
    u32 total_frame = frame_bytes + save_bytes;
    size_t i;
    (void)name;

    rv_addi(RV_SP, RV_SP, -8);
    rv_sw(RV_RA, 4, RV_SP);
    rv_sw(RV_FP, 0, RV_SP);
    rv_addi(RV_FP, RV_SP, 0);

    if (total_frame > 0) {
        if (total_frame <= 2047) {
            rv_addi(RV_SP, RV_SP, -(i32)total_frame);
        } else {
            rv_li(RV_T0, (u32)(-(i32)total_frame));
            cb_emit32(enc_r(0x00, RV_T0, RV_SP, 0, RV_SP, 0x33UL));
        }
    }

    for (i = 0; i < gp_used; i++) {
        rvr_spill_store(rvr_loc_regs[i], TY_W, (i32)(frame_bytes + (i + 1) * 4));
    }

    for (i = 0; i < param_cnt; i++) {
        if (i < 12) {
            u8 src = rvr_stk_regs[i];
            if (loc_is_reg[i])
                rvr_mov_reg(loc_reg[i], src, locals[i].type);
            else
                rvr_spill_store(src, locals[i].type, loc_off[i]);
        } else {
            i32 caller_frame_off = -(i32)(8 + (i - 12) * 4);
            if (loc_is_reg[i]) {
                rvr_spill_load(loc_reg[i], locals[i].type, caller_frame_off);
            } else {
                rvr_spill_load(RV_T0, locals[i].type, caller_frame_off);
                rvr_spill_store(RV_T0, locals[i].type, loc_off[i]);
            }
        }
    }

    for (i = param_cnt; i < total_locals; i++) {
        if (locals[i].size > 0)
            continue;
        if (loc_is_reg[i])
            rv_addi(loc_reg[i], RV_ZERO, 0);
        else
            rvr_spill_store(RV_ZERO, locals[i].type, loc_off[i]);
    }
}

static void rvr_fn_end(const u8 used_loc_regs[RB_COUNT], u32 frame_bytes) {
    u8 gp_used = used_loc_regs[RB_GP];
    u8 i;
    for (i = 0; i < gp_used; i++) {
        rvr_spill_load(rvr_loc_regs[i], TY_W, (i32)(frame_bytes + (i + 1) * 4));
    }
    rv_addi(RV_SP, RV_FP, 0);
    rv_lw(RV_FP, 0, RV_SP);
    rv_lw(RV_RA, 4, RV_SP);
    rv_addi(RV_SP, RV_SP, 8);
    cb_emit32(enc_i(0, RV_RA, 0, RV_ZERO, 0x67UL));
}

static void rvr_alu_reg(IrOp op, u8 dst, u8 lhs, u8 rhs) {
    op = rv_norm32(op);
    switch (op) {
    case OP_ADD:
    case OP_AADD:
        cb_emit32(enc_r(0x00, rhs, lhs, 0, dst, 0x33UL));
        break;
    case OP_SUB:
    case OP_ASUB:
    case OP_ADIFF:
        cb_emit32(enc_r(0x20, rhs, lhs, 0, dst, 0x33UL));
        break;
    case OP_MUL:
        cb_emit32(enc_r(0x01, rhs, lhs, 0, dst, 0x33UL));
        break;
    case OP_DIV:
        cb_emit32(enc_r(0x01, rhs, lhs, 4, dst, 0x33UL));
        break;
    case OP_UDIV:
        cb_emit32(enc_r(0x01, rhs, lhs, 5, dst, 0x33UL));
        break;
    case OP_MOD:
        cb_emit32(enc_r(0x01, rhs, lhs, 6, dst, 0x33UL));
        break;
    case OP_UMOD:
        cb_emit32(enc_r(0x01, rhs, lhs, 7, dst, 0x33UL));
        break;
    case OP_AND:
        cb_emit32(enc_r(0x00, rhs, lhs, 7, dst, 0x33UL));
        break;
    case OP_OR:
        cb_emit32(enc_r(0x00, rhs, lhs, 6, dst, 0x33UL));
        break;
    case OP_XOR:
        cb_emit32(enc_r(0x00, rhs, lhs, 4, dst, 0x33UL));
        break;
    case OP_LSHIFT:
        cb_emit32(enc_r(0x00, rhs, lhs, 1, dst, 0x33UL));
        break;
    case OP_RSHIFT:
        cb_emit32(enc_r(0x00, rhs, lhs, 5, dst, 0x33UL));
        break;
    case OP_ARSHIFT:
        cb_emit32(enc_r(0x20, rhs, lhs, 5, dst, 0x33UL));
        break;
    case OP_INVERT:
    case OP_INV32:
        cb_emit32(enc_i(-1, lhs, 4, dst, 0x13UL));
        break;
    case OP_SEXT:
        cb_emit32(enc_i(24, lhs, 1, dst, 0x13UL));
        cb_emit32(enc_i(0x400 | 24, dst, 5, dst, 0x13UL));
        break;
    case OP_W2A:
    case OP_A2W:
    case OP_W2I32:
    case OP_U2I32:
    case OP_I322W:
        rvr_mov_reg(dst, lhs, TY_W);
        break;
    case OP_EQ:
    case OP_AEQ:
        cb_emit32(enc_r(0x00, rhs, lhs, 4, dst, 0x33UL));
        cb_emit32(enc_i(1, dst, 3, dst, 0x13UL));
        cb_emit32(enc_r(0x20, dst, RV_ZERO, 0, dst, 0x33UL));
        break;
    case OP_NE:
    case OP_ANE:
        cb_emit32(enc_r(0x00, rhs, lhs, 4, dst, 0x33UL));
        cb_emit32(enc_r(0x00, dst, RV_ZERO, 3, dst, 0x33UL));
        cb_emit32(enc_r(0x20, dst, RV_ZERO, 0, dst, 0x33UL));
        break;
    case OP_LT:
        cb_emit32(enc_r(0x00, rhs, lhs, 2, dst, 0x33UL));
        cb_emit32(enc_r(0x20, dst, RV_ZERO, 0, dst, 0x33UL));
        break;
    case OP_GT:
        cb_emit32(enc_r(0x00, lhs, rhs, 2, dst, 0x33UL));
        cb_emit32(enc_r(0x20, dst, RV_ZERO, 0, dst, 0x33UL));
        break;
    case OP_LE:
        cb_emit32(enc_r(0x00, lhs, rhs, 2, dst, 0x33UL));
        cb_emit32(enc_i(1, dst, 4, dst, 0x13UL));
        cb_emit32(enc_r(0x20, dst, RV_ZERO, 0, dst, 0x33UL));
        break;
    case OP_GE:
        cb_emit32(enc_r(0x00, rhs, lhs, 2, dst, 0x33UL));
        cb_emit32(enc_i(1, dst, 4, dst, 0x13UL));
        cb_emit32(enc_r(0x20, dst, RV_ZERO, 0, dst, 0x33UL));
        break;
    case OP_ULT:
    case OP_ALT:
        cb_emit32(enc_r(0x00, rhs, lhs, 3, dst, 0x33UL));
        cb_emit32(enc_r(0x20, dst, RV_ZERO, 0, dst, 0x33UL));
        break;
    case OP_UGT:
    case OP_AGT:
        cb_emit32(enc_r(0x00, lhs, rhs, 3, dst, 0x33UL));
        cb_emit32(enc_r(0x20, dst, RV_ZERO, 0, dst, 0x33UL));
        break;
    case OP_ULE:
        cb_emit32(enc_r(0x00, lhs, rhs, 3, dst, 0x33UL));
        cb_emit32(enc_i(1, dst, 4, dst, 0x13UL));
        cb_emit32(enc_r(0x20, dst, RV_ZERO, 0, dst, 0x33UL));
        break;
    case OP_UGE:
        cb_emit32(enc_r(0x00, rhs, lhs, 3, dst, 0x33UL));
        cb_emit32(enc_i(1, dst, 4, dst, 0x13UL));
        cb_emit32(enc_r(0x20, dst, RV_ZERO, 0, dst, 0x33UL));
        break;
    default:
        ir4_die("unimplemented RV32 reg ALU op");
    }
}

static int rvr_alu_imm(IrOp op, u8 dst, u8 lhs, i32 imm) {
    op = rv_norm32(op);
    if (op == OP_ADD || op == OP_AADD || op == OP_SUB || op == OP_ASUB) {
        i32 delta = (op == OP_SUB || op == OP_ASUB) ? -imm : imm;
        if (delta == 0) {
            rvr_mov_reg(dst, lhs, TY_W);
            return 1;
        }
        if (delta < -2048 || delta > 2047)
            return 0;
        rv_addi(dst, lhs, delta);
        return 1;
    }
    if (op == OP_AND || op == OP_OR || op == OP_XOR) {
        u32 f3 = (op == OP_AND) ? 7 : (op == OP_OR) ? 6 : 4;
        if (imm < -2048 || imm > 2047)
            return 0;
        cb_emit32(enc_i(imm, lhs, f3, dst, 0x13UL));
        return 1;
    }
    if (op == OP_LSHIFT || op == OP_RSHIFT || op == OP_ARSHIFT) {
        u32 c;
        if (imm < 0 || imm > 31)
            return 0;
        c = (u32)imm;
        if (c == 0) {
            rvr_mov_reg(dst, lhs, TY_W);
            return 1;
        }
        if (op == OP_LSHIFT)
            cb_emit32(enc_i((i32)c, lhs, 1, dst, 0x13UL));
        else if (op == OP_RSHIFT)
            cb_emit32(enc_i((i32)c, lhs, 5, dst, 0x13UL));
        else
            cb_emit32(enc_i((i32)(0x400U | c), lhs, 5, dst, 0x13UL));
        return 1;
    }
    if (imm >= -2048 && imm <= 2047) {
        if ((op == OP_ULT || op == OP_UGE) && imm < 0)
            return 0;
        switch (op) {
        case OP_EQ:
        case OP_NE:
            if (imm == -2048)
                return 0;
            if (imm != 0)
                rv_addi(dst, lhs, -imm);
            else
                rvr_mov_reg(dst, lhs, TY_W);
            if (op == OP_EQ)
                cb_emit32(enc_i(1, dst, 3, dst, 0x13UL));
            else
                cb_emit32(enc_r(0x00, dst, RV_ZERO, 3, dst, 0x33UL));
            cb_emit32(enc_r(0x20, dst, RV_ZERO, 0, dst, 0x33UL));
            return 1;
        case OP_LT:
        case OP_GE:
            cb_emit32(enc_i(imm, lhs, 2, dst, 0x13UL));
            if (op == OP_GE)
                cb_emit32(enc_i(1, dst, 4, dst, 0x13UL));
            cb_emit32(enc_r(0x20, dst, RV_ZERO, 0, dst, 0x33UL));
            return 1;
        case OP_ULT:
        case OP_UGE:
            cb_emit32(enc_i(imm, lhs, 3, dst, 0x13UL));
            if (op == OP_UGE)
                cb_emit32(enc_i(1, dst, 4, dst, 0x13UL));
            cb_emit32(enc_r(0x20, dst, RV_ZERO, 0, dst, 0x33UL));
            return 1;
        case OP_LE:
        case OP_GT:
            if (imm == 2047)
                return 0;
            cb_emit32(enc_i(imm + 1, lhs, 2, dst, 0x13UL));
            if (op == OP_GT)
                cb_emit32(enc_i(1, dst, 4, dst, 0x13UL));
            cb_emit32(enc_r(0x20, dst, RV_ZERO, 0, dst, 0x33UL));
            return 1;
        default:
            break;
        }
    }
    return 0;
}

static void rvr_fp_op(IrOp op, u8 dst, u8 lhs, u8 rhs) {
    if (op == OP_FNEG) {
        cb_emit32(enc_u(0x80000000UL, RV_T2, 0x37UL));
        cb_emit32(enc_r(0x00, RV_T2, lhs, 4, dst, 0x33UL));
        return;
    }
    int is_unary = (op == OP_W2F || op == OP_F2W || op == OP_I322F || op == OP_F2I32);
    if (lhs == RV_A1 && rhs == RV_A0) {
        rvr_mov_reg(RV_T2, lhs, TY_W);
        rvr_mov_reg(RV_A1, rhs, TY_W);
        rvr_mov_reg(RV_A0, RV_T2, TY_W);
    } else if (rhs == RV_A0 && !is_unary) {
        rvr_mov_reg(RV_A1, rhs, TY_W);
        rvr_mov_reg(RV_A0, lhs, TY_W);
    } else {
        rvr_mov_reg(RV_A0, lhs, TY_W);
        if (!is_unary)
            rvr_mov_reg(RV_A1, rhs, TY_W);
    }

    if (op >= OP_FADD && op <= OP_FDIV) {
        if (rv_obj_mode) {
            const char *fn = (op == OP_FADD)   ? "__addsf3"
                             : (op == OP_FSUB) ? "__subsf3"
                             : (op == OP_FMUL) ? "__mulsf3"
                                               : "__divsf3";
            rv_emit_extern_call(fn);
        } else {
            u16 entry = (op == OP_FADD)   ? RT_FP_ADD
                        : (op == OP_FSUB) ? RT_FP_SUB
                        : (op == OP_FMUL) ? RT_FP_MUL
                                          : RT_FP_DIV;
            rv_call_fp_helper(entry);
        }
        rvr_mov_reg(dst, RV_A0, TY_W);
    } else if (op >= OP_FEQ && op <= OP_FGT) {
        if (rv_obj_mode) {
            const char *fn = (op == OP_FEQ)   ? "__eqsf2"
                             : (op == OP_FNE) ? "__nesf2"
                             : (op == OP_FLT) ? "__ltsf2"
                                              : "__gtsf2";
            rv_emit_extern_call(fn);
        } else {
            rv_call_fp_helper(RT_FP_CMP);
        }
        if (op == OP_FEQ)
            cb_emit32(enc_i(1, RV_A0, 3, dst, 0x13UL));
        else if (op == OP_FNE)
            cb_emit32(enc_r(0x00, RV_A0, RV_ZERO, 3, dst, 0x33UL));
        else if (op == OP_FLT)
            cb_emit32(enc_r(0x00, RV_ZERO, RV_A0, 2, dst, 0x33UL));
        else
            cb_emit32(enc_r(0x00, RV_A0, RV_ZERO, 2, dst, 0x33UL));
        cb_emit32(enc_r(0x20, dst, RV_ZERO, 0, dst, 0x33UL));
    } else if (op == OP_W2F || op == OP_I322F) {
        if (rv_obj_mode) {
            rv_emit_extern_call("__floatsisf");
        } else {
            rv_call_fp_helper(RT_FP_ITOF);
        }
        rvr_mov_reg(dst, RV_A0, TY_W);
    } else if (op == OP_F2W || op == OP_F2I32) {
        if (rv_obj_mode) {
            rv_emit_extern_call("__fixsfsi");
        } else {
            rv_call_fp_helper(RT_FP_FTOI);
        }
        rvr_mov_reg(dst, RV_A0, TY_W);
    }
}

static u32 rvr_mem_f3(IrOp op) {
    switch (op) {
    case OP_I8FETCH:
    case OP_I8STORE:
    case OP_SI8STORE:
        return 0;
    case OP_U8FETCH:
        return 4;
    case OP_I16FETCH:
    case OP_I16STORE:
    case OP_SI16STORE:
        return 1;
    case OP_U16FETCH:
        return 5;
    default:
        return 2;
    }
}

static void rvr_load_mem(IrOp op, u8 dst, u8 base, i32 off) {
    u32 f3 = rvr_mem_f3(op);
    if (off >= -2048 && off <= 2047) {
        cb_emit32(enc_i(off, base, f3, dst, 0x03UL));
    } else {
        rv_li(RV_T2, (u32)off);
        cb_emit32(enc_r(0x00, RV_T2, base, 0, RV_T2, 0x33UL));
        cb_emit32(enc_i(0, RV_T2, f3, dst, 0x03UL));
    }
}

static void rvr_store_mem(IrOp op, u8 src, u8 base, i32 off) {
    u32 f3 = rvr_mem_f3(op);
    if (off >= -2048 && off <= 2047) {
        cb_emit32(enc_s(off, src, base, f3));
    } else {
        rv_li(RV_T2, (u32)off);
        cb_emit32(enc_r(0x00, RV_T2, base, 0, RV_T2, 0x33UL));
        cb_emit32(enc_s(0, src, RV_T2, f3));
    }
}

static void rvr_bcopy(u8 dst, u8 src, u8 len) {
    rvr_mov_reg(RV_T0, dst, TY_W);
    rvr_mov_reg(RV_T1, src, TY_W);
    rvr_mov_reg(RV_T2, len, TY_W);
    cb_emit32(enc_b(24, RV_ZERO, RV_T2, 0));
    cb_emit32(enc_i(0, RV_T1, 4, RV_A0, 0x03UL));
    cb_emit32(enc_s(0, RV_A0, RV_T0, 0));
    cb_emit32(enc_i(1, RV_T1, 0, RV_T1, 0x13UL));
    cb_emit32(enc_i(1, RV_T0, 0, RV_T0, 0x13UL));
    cb_emit32(enc_i(-1, RV_T2, 0, RV_T2, 0x13UL));
    cb_emit32(enc_b(-20, RV_ZERO, RV_T2, 1));
}

static size_t rvr_br_fwd(BranchCond cond, u8 reg) {
    size_t pos;
    if (cond == BR_JZ)
        cb_emit32(enc_b(8, RV_ZERO, reg, 1));
    pos = cb_pc();
    cb_emit32(enc_j(0, RV_ZERO));
    return pos;
}

static void rvr_br_back(BranchCond cond, u8 reg, size_t target_addr) {
    i32 diff;
    if (cond == BR_JZ) {
        diff = (i32)target_addr - (i32)cb_cur_addr();
        if (diff >= -4096 && diff <= 4094) {
            cb_emit32(enc_b(diff, RV_ZERO, reg, 0));
        } else {
            cb_emit32(enc_b(8, RV_ZERO, reg, 1));
            diff = (i32)target_addr - (i32)cb_cur_addr();
            cb_emit32(enc_j(diff, RV_ZERO));
        }
    } else {
        diff = (i32)target_addr - (i32)cb_cur_addr();
        cb_emit32(enc_j(diff, RV_ZERO));
    }
}

static int rvr_cmp_br_emit(IrOp op, int has_imm, i32 imm, u8 lhs, u8 rhs, int is_fwd,
                           size_t target_addr, size_t *patch_off) {
    u32 rs1 = lhs;
    u32 rs2 = rhs;
    u32 f3_true, f3_false;
    int swap_ops = 0;

    switch (op) {
    case OP_EQ:
    case OP_AEQ:
        f3_true = 0; f3_false = 1; break;
    case OP_NE:
    case OP_ANE:
        f3_true = 1; f3_false = 0; break;
    case OP_LT:
        f3_true = 4; f3_false = 5; break;
    case OP_GE:
        f3_true = 5; f3_false = 4; break;
    case OP_GT:
        swap_ops = 1; f3_true = 4; f3_false = 5; break;
    case OP_LE:
        swap_ops = 1; f3_true = 5; f3_false = 4; break;
    case OP_ULT:
    case OP_ALT:
        f3_true = 6; f3_false = 7; break;
    case OP_UGE:
        f3_true = 7; f3_false = 6; break;
    case OP_UGT:
    case OP_AGT:
        swap_ops = 1; f3_true = 6; f3_false = 7; break;
    case OP_ULE:
        swap_ops = 1; f3_true = 7; f3_false = 6; break;
    default:
        return 0;
    }

    if (has_imm) {
        if (imm == 0) {
            rs2 = RV_ZERO;
        } else {
            rv_li(RV_T2, (u32)imm);
            rs2 = RV_T2;
        }
    }
    if (swap_ops) {
        u32 tmp = rs1;
        rs1 = rs2;
        rs2 = tmp;
    }
    if (is_fwd) {
        cb_emit32(enc_b(8, rs2, rs1, f3_true));
        *patch_off = cb_pc();
        cb_emit32(enc_j(0, RV_ZERO));
    } else {
        i32 diff = (i32)target_addr - (i32)cb_cur_addr();
        if (diff >= -4096 && diff <= 4094) {
            cb_emit32(enc_b(diff, rs2, rs1, f3_false));
        } else {
            cb_emit32(enc_b(8, rs2, rs1, f3_true));
            diff = (i32)target_addr - (i32)cb_cur_addr();
            cb_emit32(enc_j(diff, RV_ZERO));
        }
    }
    return 1;
}

static int rvr_cmp_br_fwd(IrOp op, int has_imm, i32 imm, u8 lhs, u8 rhs, size_t *patch_off) {
    return rvr_cmp_br_emit(op, has_imm, imm, lhs, rhs, 1, 0, patch_off);
}

static int rvr_cmp_br_back(IrOp op, int has_imm, i32 imm, u8 lhs, u8 rhs, size_t target_addr) {
    return rvr_cmp_br_emit(op, has_imm, imm, lhs, rhs, 0, target_addr, NULL);
}

static size_t rvr_emit_jtab(u8 reg, size_t count) {
    size_t tbl_off, k;
    cb_emit32(enc_i(2, reg, 1, RV_T0, 0x13UL));
    cb_emit32(0x00000317UL); /* AUIPC t1, 0 */
    cb_emit32(enc_i(24, RV_T1, 0, RV_T1, 0x13UL));
    cb_emit32(enc_r(0x00, RV_T0, RV_T1, 0, RV_T2, 0x33UL));
    rv_lw(RV_T0, 0, RV_T2);
    cb_emit32(enc_r(0x00, RV_T0, RV_T1, 0, RV_T0, 0x33UL));
    cb_emit32(enc_i(0, RV_T0, 0, RV_ZERO, 0x67UL));
    tbl_off = cb_pc();
    for (k = 0; k < count; k++)
        cb_emit32(0);
    return tbl_off;
}

static void rvr_icall(u8 reg) { cb_emit32(enc_i(0, reg, 0, RV_RA, 0x67UL)); }

static void rvr_call_extern(const FnSig *sig, const u8 *arg_regs) {
    (void)arg_regs; /* stk_regs[0..7] are already a0..a7 */
    if (sig->in_cnt > 8 || sig->out_cnt > 1)
        ir4_die("RV32 extern supports at most 8 args and 1 return");
    if (FN_FLAG(sig, FN_FL_HAS_ADDR)) {
        rv_li(RV_T0, (u32)sig->addr);
        cb_emit32(enc_i(0, RV_T0, 0, RV_RA, 0x67UL));
    } else {
        rv_emit_extern_call(FN_NAME(sig));
    }
}

const RegBackend reg_be_rv32 = {
    4,
    {{1, 12, rvr_stk_regs, 9, rvr_loc_regs, {5, 6, 7}},
     {0, 0, NULL, 0, NULL, {0, 0, 0}},
     {0, 0, NULL, 0, NULL, {0, 0, 0}}},
    rv_cur_addr, rvr_fn_begin, rvr_fn_end, rvr_spill_store, rvr_spill_load,
    rvr_local_addr, rvr_sp_adj, rvr_store_out_arg, rvr_mov_reg, rvr_mov_imm,
    rvr_mov_uimm32, rvr_mov_fconst, rvr_load_data_addr, rvr_load_fn_addr,
    rvr_alu_reg, rvr_alu_imm, rvr_fp_op, rvr_load_mem, rvr_store_mem, rvr_bcopy,
    rvr_br_fwd, rvr_br_back, rvr_cmp_br_fwd, rvr_cmp_br_back, rv_patch_fwd,
    rvr_emit_jtab, rv_patch_jtab, rv_call, rvr_icall, rvr_call_extern, NULL, NULL, NULL, NULL, NULL, NULL, NULL,
    rvr_load_out_ret, rvr_store_caller_ret};
