/* test_reg_lower.c - Unit tests for RegBank / RB_ADDR register lowering */
#include "backend/reg_lower.h"
#include "codebuf.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const u8 *ir4_type_pool = NULL;
const char *ir4_str_pool = NULL;
IrInstr *ir4_ir_pool = NULL;
LocalVar *ir4_local_pool = NULL;
static u8 mock_type_pool[64];
static size_t mock_type_len = 0;
static char mock_str_pool[256];
static size_t mock_str_len = 0;
static IrVec mock_ir_pool;
static LocalVec mock_local_pool;

static void set_mock_name(FnSig *s, const char *name) {
    size_t n = strlen(name) + 1;
    s->name_off = (u32)mock_str_len;
    memcpy(mock_str_pool + mock_str_len, name, n);
    mock_str_len += n;
    ir4_str_pool = mock_str_pool;
}

const IrInstr *frontend_fn_ir_ptr(const FnIR *w) {
    return mock_ir_pool.data + w->ir_off;
}

const LocalVar *frontend_fn_locals_ptr(const FnIR *w) {
    return mock_local_pool.data + w->loc_off;
}

static IrInstr *add_mock_ir(FnIR *fn) {
    IrInstr *ins;
    if (fn->ir_len == 0)
        fn->ir_off = (u32)mock_ir_pool.len;
    ins = VEC_ADD(mock_ir_pool);
    memset(ins, 0, sizeof(*ins));
    fn->ir_len++;
    ir4_ir_pool = mock_ir_pool.data;
    return ins;
}

static LocalVar *add_mock_local(FnIR *fn) {
    LocalVar *lv;
    if (fn->loc_len == 0)
        fn->loc_off = (u32)mock_local_pool.len;
    lv = VEC_ADD(mock_local_pool);
    memset(lv, 0, sizeof(*lv));
    fn->loc_len++;
    ir4_local_pool = mock_local_pool.data;
    return lv;
}

static void set_mock_types(FnSig *s, const u8 *types, u8 in_cnt, u8 out_cnt) {
    u8 total = (u8)(in_cnt + out_cnt);
    s->in_cnt = in_cnt;
    s->out_cnt = out_cnt;
    s->type_off = (u32)mock_type_len;
    if (total > 0) {
        memcpy(mock_type_pool + mock_type_len, types, total);
        mock_type_len += total;
    }
    ir4_type_pool = mock_type_pool;
}

void ir4_die(const char *msg) {
    fprintf(stderr, "%s\n", msg);
    exit(1);
}

int ir4_get_opt_level(void) { return 1; }
int ir4_has_opt(u32 mask) { (void)mask; return 1; }

/* Mock 68k-like register numbering: D0..D7 = 0..7, A0..A5 = 10..15 */
static const u8 mock_gp_stk[4] = {0, 1, 2, 3};
static const u8 mock_gp_loc[2] = {4, 5};
static const u8 mock_addr_stk[2] = {10, 11};
static const u8 mock_addr_loc[1] = {12};

typedef struct {
    u8 got_loc_is_reg[4];
    u8 got_loc_reg[4];
    u8 begin_used_loc[RB_COUNT];
    u8 end_used_loc[RB_COUNT];
    u8 swap_saw_addr_to_gp;
    u8 aadd_dst;
    u8 aadd_lhs;
    u8 aadd_rhs;
    u8 aeq_dst;
    u8 aeq_lhs;
    u8 aeq_rhs;
    u8 loc_add_dst;
    u8 loc_add_lhs;
    u8 loc_add_rhs;
    u8 loc_add_seen;
    u8 loc_spill_load_reg;
    u8 loc_spill_store_reg;
    u8 out_arg_reg;
    u8 out_arg_called;
    u8 icall_reg;
    u8 icall_called;
    u8 ext_arg_regs[4];
    u8 ext_called;
    u8 mov_log[16][3]; /* [dst, src, type] */
    size_t mov_cnt;
    i32 load_mem_off;
    u8 load_mem_cnt;
    size_t data_mem_offs[4];
    u8 data_mem_cnt;
} MockLog;

static MockLog g_log;

static size_t m_cur_addr(void) { return cb_pc(); }

static void m_fn_begin(const char *name, const u8 used_loc_regs[RB_COUNT], u32 frame_bytes,
                       size_t param_cnt, const LocalVar *locals, const u8 *loc_is_reg,
                       const u8 *loc_reg, const i32 *loc_off, size_t total_locals) {
    size_t i;
    (void)name;
    (void)frame_bytes;
    (void)param_cnt;
    (void)locals;
    (void)loc_off;
    for (i = 0; i < RB_COUNT; i++)
        g_log.begin_used_loc[i] = used_loc_regs[i];
    for (i = 0; i < total_locals && i < 4; i++) {
        g_log.got_loc_is_reg[i] = loc_is_reg[i];
        g_log.got_loc_reg[i] = loc_reg[i];
    }
}

static void m_fn_end(const u8 used_loc_regs[RB_COUNT], u32 frame_bytes) {
    size_t i;
    (void)frame_bytes;
    for (i = 0; i < RB_COUNT; i++)
        g_log.end_used_loc[i] = used_loc_regs[i];
}
static void m_spill_store(u8 reg, StackType type, i32 frame_off) {
    (void)frame_off;
    if (type == TY_A && g_log.loc_add_seen && !g_log.loc_spill_store_reg)
        g_log.loc_spill_store_reg = reg;
}
static void m_spill_load(u8 reg, StackType type, i32 frame_off) {
    (void)frame_off;
    if (type == TY_A && reg == 14)
        g_log.loc_spill_load_reg = reg;
}
static void m_local_addr(u8 dst_reg, i32 frame_off) {
    (void)dst_reg;
    (void)frame_off;
}
static void m_sp_adj(i32 delta) { (void)delta; }
static void m_store_out_arg(u8 src_reg, StackType type, u32 sp_off) {
    (void)type;
    (void)sp_off;
    g_log.out_arg_reg = src_reg;
    g_log.out_arg_called++;
}
static void m_mov_reg(u8 dst, u8 src, StackType type) {
    if (g_log.mov_cnt < 16) {
        g_log.mov_log[g_log.mov_cnt][0] = dst;
        g_log.mov_log[g_log.mov_cnt][1] = src;
        g_log.mov_log[g_log.mov_cnt][2] = (u8)type;
        g_log.mov_cnt++;
    }
}
static void m_mov_imm(u8 dst, i32 val) {
    (void)dst;
    (void)val;
}
static void m_mov_uimm32(u8 dst, u32 val) {
    (void)dst;
    (void)val;
}
static void m_mov_fconst(u8 dst, double val) {
    (void)dst;
    (void)val;
}
static void m_load_data_addr(u8 dst, size_t offset) {
    (void)dst;
    (void)offset;
}
static size_t m_load_fn_addr(u8 dst, size_t target_addr) {
    (void)dst;
    (void)target_addr;
    return 0;
}
static void m_alu_reg(IrOp op, u8 dst, u8 lhs, u8 rhs) {
    if ((op == OP_ADD || op == OP_AADD) && lhs == 14) {
        g_log.loc_add_dst = dst;
        g_log.loc_add_lhs = lhs;
        g_log.loc_add_rhs = rhs;
        g_log.loc_add_seen = 1;
    } else if (op == OP_AADD) {
        g_log.aadd_dst = dst;
        g_log.aadd_lhs = lhs;
        g_log.aadd_rhs = rhs;
    } else if (op == OP_AEQ) {
        g_log.aeq_dst = dst;
        g_log.aeq_lhs = lhs;
        g_log.aeq_rhs = rhs;
    }
}
static int m_alu_imm(IrOp op, u8 dst, u8 lhs, i32 imm) {
    (void)op;
    (void)dst;
    (void)lhs;
    (void)imm;
    return 0;
}
static void m_fp_op(IrOp op, u8 dst, u8 lhs, u8 rhs) {
    (void)op;
    (void)dst;
    (void)lhs;
    (void)rhs;
}
static void m_load_mem(IrOp op, u8 dst, u8 base, i32 off) {
    (void)op;
    (void)dst;
    (void)base;
    g_log.load_mem_off = off;
    g_log.load_mem_cnt++;
}
static int m_load_data_mem(IrOp op, u8 dst, size_t data_offset) {
    (void)op;
    (void)dst;
    if (g_log.data_mem_cnt < 4)
        g_log.data_mem_offs[g_log.data_mem_cnt++] = data_offset;
    return 1;
}
static void m_store_mem(IrOp op, u8 src, u8 base, i32 off) {
    (void)op;
    (void)src;
    (void)base;
    (void)off;
}
static void m_emit_bcopy(u8 dst, u8 src, u8 len) {
    (void)dst;
    (void)src;
    (void)len;
}
static size_t m_br_fwd(BranchCond cond, u8 reg) {
    (void)cond;
    (void)reg;
    return 0;
}
static void m_br_back(BranchCond cond, u8 reg, size_t target_addr) {
    (void)cond;
    (void)reg;
    (void)target_addr;
}
static int m_cmp_br_fwd(IrOp op, int has_imm, i32 imm, u8 lhs, u8 rhs, size_t *patch_off) {
    (void)op;
    (void)has_imm;
    (void)imm;
    (void)lhs;
    (void)rhs;
    (void)patch_off;
    return 0;
}
static int m_cmp_br_back(IrOp op, int has_imm, i32 imm, u8 lhs, u8 rhs, size_t target_addr) {
    (void)op;
    (void)has_imm;
    (void)imm;
    (void)lhs;
    (void)rhs;
    (void)target_addr;
    return 0;
}
static void m_patch_fwd(size_t patch_off) { (void)patch_off; }
static size_t m_emit_jtab(u8 reg, size_t count) {
    (void)reg;
    (void)count;
    return 0;
}
static void m_patch_jtab(size_t patch_offset, size_t idx, size_t count, size_t target_addr) {
    (void)patch_offset;
    (void)idx;
    (void)count;
    (void)target_addr;
}
static void m_call(size_t target_addr) { (void)target_addr; }
static void m_icall(u8 reg) {
    g_log.icall_reg = reg;
    g_log.icall_called++;
}
static void m_call_extern(const FnSig *sig, const u8 *arg_regs) {
    size_t i;
    for (i = 0; i < sig->in_cnt && i < 4; i++)
        g_log.ext_arg_regs[i] = arg_regs[i];
    g_log.ext_called++;
}

static const RegBackend mock_rbe = {
    4,
    {{1, 4, mock_gp_stk, 2, mock_gp_loc, {6, 7, 8}},
     {0, 0, NULL, 0, NULL, {0, 0, 0}},
     {1, 2, mock_addr_stk, 1, mock_addr_loc, {13, 14, 13}}},
    m_cur_addr, m_fn_begin, m_fn_end, m_spill_store, m_spill_load, m_local_addr, m_sp_adj,
    m_store_out_arg, m_mov_reg, m_mov_imm, m_mov_uimm32, m_mov_fconst, m_load_data_addr,
    m_load_fn_addr, m_alu_reg, m_alu_imm, m_fp_op, m_load_mem, m_store_mem, m_emit_bcopy,
    m_br_fwd, m_br_back, m_cmp_br_fwd, m_cmp_br_back, m_patch_fwd, m_emit_jtab, m_patch_jtab,
    m_call, m_icall, m_call_extern, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL};

static void push_ir(FnIR *fn, IrKind kind, IrOp op) {
    IrInstr *ins = add_mock_ir(fn);
    ins->kind = kind;
    ins->u.op = op;
}

static void push_stk(FnIR *fn, StackOp op) {
    IrInstr *ins = add_mock_ir(fn);
    ins->kind = IR_STACK_OP;
    ins->u.stk.op = op;
}

static int test_aadd32_cases(void) {
    FnSigVec fn_sigs;
    FnIRVec fn_irs;
    SizeVec jtab_targets;
    RegFwdCallVec fwd_calls;
    FnSig *sig;
    FnIR *fn;
    LocalVar *lv;
    IrInstr *ins;
    RegBackend rbe = mock_rbe;
    rbe.load_data_mem = m_load_data_mem;

    memset(&g_log, 0, sizeof(g_log));
    memset(&fn_sigs, 0, sizeof(fn_sigs));
    memset(&fn_irs, 0, sizeof(fn_irs));
    memset(&jtab_targets, 0, sizeof(jtab_targets));
    memset(&fwd_calls, 0, sizeof(fwd_calls));
    cb_reset(0, false);

    mock_type_len = 0;
    mock_str_len = 0;
    mock_ir_pool.len = 0;
    mock_local_pool.len = 0;
    sig = VEC_ADD(fn_sigs);
    memset(sig, 0, sizeof(*sig));
    set_mock_name(sig, "aadd32_test");
    {
        u8 t[1] = {TY_A};
        set_mock_types(sig, t, 1, 0);
    }

    fn = VEC_ADD(fn_irs);
    memset(fn, 0, sizeof(*fn));
    fn->param_cnt = 1;
    lv = add_mock_local(fn);
    memset(lv, 0, sizeof(*lv));
    lv->type = TY_A;

    /* 1) VK_DATA(0x100) + >64KB positive i32 (0x10004) via OP_AADD32 + OP_FETCH */
    ins = add_mock_ir(fn);
    memset(ins, 0, sizeof(*ins));
    ins->kind = IR_PUSH_DATA;
    ins->u.offset = 0x100;
    ins = add_mock_ir(fn);
    memset(ins, 0, sizeof(*ins));
    ins->kind = IR_PUSH_I32;
    ins->u.w = 0x10004L;
    push_ir(fn, IR_ALU_OP, OP_AADD32);
    push_ir(fn, IR_ALU_OP, OP_FETCH);
    push_stk(fn, OP_DROP);

    /* 2) VK_DATA(0x100) + negative i32 (-4) via OP_AADD32 + OP_FETCH */
    ins = add_mock_ir(fn);
    memset(ins, 0, sizeof(*ins));
    ins->kind = IR_PUSH_DATA;
    ins->u.offset = 0x100;
    ins = add_mock_ir(fn);
    memset(ins, 0, sizeof(*ins));
    ins->kind = IR_PUSH_I32;
    ins->u.w = -4L;
    push_ir(fn, IR_ALU_OP, OP_AADD32);
    push_ir(fn, IR_ALU_OP, OP_FETCH);
    push_stk(fn, OP_DROP);

    /* 3) Runtime TY_A param + constant i32 (12) via OP_AADD32 + OP_FETCH (fused load_mem) */
    ins = add_mock_ir(fn);
    memset(ins, 0, sizeof(*ins));
    ins->kind = IR_LOCAL_OP;
    ins->u.loc.op = LOCAL_GET;
    ins->u.loc.slot = 0;
    ins->u.loc.type = TY_A;
    ins = add_mock_ir(fn);
    memset(ins, 0, sizeof(*ins));
    ins->kind = IR_PUSH_I32;
    ins->u.w = 12L;
    push_ir(fn, IR_ALU_OP, OP_AADD32);
    push_ir(fn, IR_ALU_OP, OP_FETCH);
    push_stk(fn, OP_DROP);

    push_ir(fn, IR_FN_END, 0);

    reg_lower_fn(&rbe, sig, fn, &fn_sigs, &fn_irs, &jtab_targets, 0, &fwd_calls);

    if (g_log.data_mem_cnt != 2 || g_log.data_mem_offs[0] != 0x10104UL ||
        g_log.data_mem_offs[1] != 0xFCUL) {
        fprintf(stderr, "FAIL aadd32 data folding: cnt=%u offs=[%lu,%lu]\n",
                (unsigned)g_log.data_mem_cnt, (unsigned long)g_log.data_mem_offs[0],
                (unsigned long)g_log.data_mem_offs[1]);
        return 1;
    }
    if (g_log.load_mem_cnt != 1 || g_log.load_mem_off != 12) {
        fprintf(stderr, "FAIL aadd32 fused load_mem: cnt=%u off=%ld\n",
                (unsigned)g_log.load_mem_cnt, (long)g_log.load_mem_off);
        return 1;
    }
    return 0;
}

static int test_ext_overflow_cases(void) {
    FnSigVec fn_sigs;
    FnIRVec fn_irs;
    SizeVec jtab_targets;
    RegFwdCallVec fwd_calls;
    FnSig *sig, *ext_sig;
    FnIR *fn, *ext_fn;
    IrInstr *ins;
    int i;

    memset(&g_log, 0, sizeof(g_log));
    memset(&fn_sigs, 0, sizeof(fn_sigs));
    memset(&fn_irs, 0, sizeof(fn_irs));
    memset(&jtab_targets, 0, sizeof(jtab_targets));
    memset(&fwd_calls, 0, sizeof(fwd_calls));
    cb_reset(0, false);

    sig = VEC_ADD(fn_sigs);
    memset(sig, 0, sizeof(*sig));
    set_mock_name(sig, "ext_ovf_test");
    fn = VEC_ADD(fn_irs);
    memset(fn, 0, sizeof(*fn));

    ext_sig = VEC_ADD(fn_sigs);
    memset(ext_sig, 0, sizeof(*ext_sig));
    set_mock_name(ext_sig, "ChangeSprite");
    ext_sig->flags = FN_FL_EXTERN;
    {
        u8 t[4] = {TY_A, TY_A, TY_A, TY_A};
        set_mock_types(ext_sig, t, 4, 0);
    }
    sig = &fn_sigs.data[0];
    ext_fn = VEC_ADD(fn_irs);
    memset(ext_fn, 0, sizeof(*ext_fn));
    fn = &fn_irs.data[0];

    for (i = 0; i < 4; i++) {
        ins = add_mock_ir(fn);
        memset(ins, 0, sizeof(*ins));
        ins->kind = IR_PUSH_DATA;
        ins->u.offset = (size_t)(0x100 + i * 16);
    }
    ins = add_mock_ir(fn);
    memset(ins, 0, sizeof(*ins));
    ins->kind = IR_CALL_EXTERN;
    ins->u.fn_idx = 1;
    push_ir(fn, IR_FN_END, 0);

    reg_lower_fn(&mock_rbe, sig, fn, &fn_sigs, &fn_irs, &jtab_targets, 0, &fwd_calls);

    if (g_log.ext_called != 1 || g_log.out_arg_called != 2 ||
        g_log.ext_arg_regs[0] != 10 || g_log.ext_arg_regs[1] != 11 ||
        g_log.ext_arg_regs[2] != 0xFFU || g_log.ext_arg_regs[3] != 0xFFU) {
        fprintf(stderr, "FAIL CALL_EXTERN 4x :a overflow: ext=%d out_arg=%d regs=[%d,%d,%d,%d]\n",
                g_log.ext_called, g_log.out_arg_called,
                g_log.ext_arg_regs[0], g_log.ext_arg_regs[1],
                g_log.ext_arg_regs[2], g_log.ext_arg_regs[3]);
        return 1;
    }
    return 0;
}

int main(void) {
    FnSigVec fn_sigs;
    FnIRVec fn_irs;
    SizeVec jtab_targets;
    RegFwdCallVec fwd_calls;
    FnSig *sig_main, *sig_callee, *sig_ext;
    FnIR *ir_main, *ir_callee, *ir_ext;
    LocalVar *lv;
    IrInstr *ins;

    memset(&g_log, 0, sizeof(g_log));
    memset(&fn_sigs, 0, sizeof(fn_sigs));
    memset(&fn_irs, 0, sizeof(fn_irs));
    memset(&jtab_targets, 0, sizeof(jtab_targets));
    memset(&fwd_calls, 0, sizeof(fwd_calls));
    cb_reset(0, false);

    mock_type_len = 0;
    mock_str_len = 0;
    mock_ir_pool.len = 0;
    mock_local_pool.len = 0;
    sig_callee = VEC_ADD(fn_sigs);
    memset(sig_callee, 0, sizeof(*sig_callee));
    set_mock_name(sig_callee, "callee");
    {
        u8 t[3] = {TY_A, TY_A, TY_A};
        set_mock_types(sig_callee, t, 3, 0);
    }
    ir_callee = VEC_ADD(fn_irs);
    memset(ir_callee, 0, sizeof(*ir_callee));

    sig_ext = VEC_ADD(fn_sigs);
    memset(sig_ext, 0, sizeof(*sig_ext));
    set_mock_name(sig_ext, "ext_fn");
    {
        u8 t[4] = {TY_W, TY_A, TY_W, TY_A};
        set_mock_types(sig_ext, t, 4, 0);
    }
    ir_ext = VEC_ADD(fn_irs);
    memset(ir_ext, 0, sizeof(*ir_ext));

    sig_main = VEC_ADD(fn_sigs);
    memset(sig_main, 0, sizeof(*sig_main));
    set_mock_name(sig_main, "main");
    ir_main = VEC_ADD(fn_irs);
    memset(ir_main, 0, sizeof(*ir_main));
    ir_callee = &fn_irs.data[0];
    ir_ext = &fn_irs.data[1];

    /* Locals: [0]=TY_W (D4), [1]=TY_A (A2), [2]=TY_A (spilled) */
    lv = add_mock_local(ir_main);
    memset(lv, 0, sizeof(*lv));
    lv->type = TY_W;
    lv = add_mock_local(ir_main);
    memset(lv, 0, sizeof(*lv));
    lv->type = TY_A;
    lv = add_mock_local(ir_main);
    memset(lv, 0, sizeof(*lv));
    lv->type = TY_A;

    /* 1) AADD: [A0(10), D1(1)] -> A0(10) */
    ins = add_mock_ir(ir_main);
    memset(ins, 0, sizeof(*ins));
    ins->kind = IR_PUSH_DATA;
    ins = add_mock_ir(ir_main);
    memset(ins, 0, sizeof(*ins));
    ins->kind = IR_PUSH_W;
    ins->u.w = 4;
    push_ir(ir_main, IR_ALU_OP, OP_AADD);

    /* 2) AEQ: [A0(10), A1(11)] -> D0(0) */
    ins = add_mock_ir(ir_main);
    memset(ins, 0, sizeof(*ins));
    ins->kind = IR_PUSH_DATA;
    push_ir(ir_main, IR_ALU_OP, OP_AEQ);

    /* 3) Cross-bank SWAP: [D0(0), A1(11)] -> [A0(10), D1(1)] */
    ins = add_mock_ir(ir_main);
    memset(ins, 0, sizeof(*ins));
    ins->kind = IR_PUSH_DATA;
    push_stk(ir_main, OP_SWAP);
    push_stk(ir_main, OP_DROP);
    push_stk(ir_main, OP_DROP);

    /* 4) Asymmetric CALL(3 x TY_A): arg 2 must spill via addr_scratch(13) */
    ins = add_mock_ir(ir_main);
    memset(ins, 0, sizeof(*ins));
    ins->kind = IR_PUSH_DATA;
    ins = add_mock_ir(ir_main);
    memset(ins, 0, sizeof(*ins));
    ins->kind = IR_PUSH_DATA;
    ins = add_mock_ir(ir_main);
    memset(ins, 0, sizeof(*ins));
    ins->kind = IR_PUSH_DATA;
    ins = add_mock_ir(ir_main);
    memset(ins, 0, sizeof(*ins));
    ins->kind = IR_CALL;
    ins->u.fn_idx = 0;

    /* 5) ICALL with 3 x TY_A args (arg 2 spills via addr_scratch 13) + target (13) */
    ins = add_mock_ir(ir_main);
    memset(ins, 0, sizeof(*ins));
    ins->kind = IR_PUSH_DATA;
    ins = add_mock_ir(ir_main);
    memset(ins, 0, sizeof(*ins));
    ins->kind = IR_PUSH_DATA;
    ins = add_mock_ir(ir_main);
    memset(ins, 0, sizeof(*ins));
    ins->kind = IR_PUSH_DATA;
    ins = add_mock_ir(ir_main);
    memset(ins, 0, sizeof(*ins));
    ins->kind = IR_PUSH_DATA;
    ins = add_mock_ir(ir_main);
    memset(ins, 0, sizeof(*ins));
    ins->kind = IR_ICALL;
    ins->u.icall.in_cnt = 3;
    ins->u.icall.out_cnt = 0;

    /* 6) LOCAL_ADD on spilled TY_A local (slot 2) */
    ins = add_mock_ir(ir_main);
    memset(ins, 0, sizeof(*ins));
    ins->kind = IR_PUSH_W;
    ins->u.w = 8;
    ins = add_mock_ir(ir_main);
    memset(ins, 0, sizeof(*ins));
    ins->kind = IR_LOCAL_OP;
    ins->u.loc.op = LOCAL_ADD;
    ins->u.loc.type = TY_A;
    ins->u.loc.slot = 2;

    /* 7) CALL_EXTERN with mixed (TY_W, TY_A, TY_W, TY_A) -> D0(0), A0(10), D1(1), A1(11) */
    ins = add_mock_ir(ir_main);
    memset(ins, 0, sizeof(*ins));
    ins->kind = IR_PUSH_W;
    ins->u.w = 1;
    ins = add_mock_ir(ir_main);
    memset(ins, 0, sizeof(*ins));
    ins->kind = IR_PUSH_DATA;
    ins = add_mock_ir(ir_main);
    memset(ins, 0, sizeof(*ins));
    ins->kind = IR_PUSH_W;
    ins->u.w = 2;
    ins = add_mock_ir(ir_main);
    memset(ins, 0, sizeof(*ins));
    ins->kind = IR_PUSH_DATA;
    ins = add_mock_ir(ir_main);
    memset(ins, 0, sizeof(*ins));
    ins->kind = IR_CALL_EXTERN;
    ins->u.fn_idx = 1;

    push_ir(ir_main, IR_FN_END, 0);

    reg_lower_fn(&mock_rbe, sig_main, ir_main, &fn_sigs, &fn_irs, &jtab_targets, 0, &fwd_calls);

    if (g_log.begin_used_loc[RB_GP] != 1 || g_log.begin_used_loc[RB_ADDR] != 1 ||
        g_log.end_used_loc[RB_GP] != 1 || g_log.end_used_loc[RB_ADDR] != 1) {
        fprintf(stderr, "FAIL used_loc_regs propagation\n");
        return 1;
    }

    if (!g_log.got_loc_is_reg[0] || g_log.got_loc_reg[0] != 4 ||
        !g_log.got_loc_is_reg[1] || g_log.got_loc_reg[1] != 12 ||
        g_log.got_loc_is_reg[2]) {
        fprintf(stderr, "FAIL locals alloc: (%d,%d) (%d,%d) (%d,%d)\n",
                g_log.got_loc_is_reg[0], g_log.got_loc_reg[0],
                g_log.got_loc_is_reg[1], g_log.got_loc_reg[1],
                g_log.got_loc_is_reg[2], g_log.got_loc_reg[2]);
        return 1;
    }
    if (g_log.aadd_dst != 10 || g_log.aadd_lhs != 13 || g_log.aadd_rhs != 7) {
        fprintf(stderr, "FAIL AADD regs: dst=%d lhs=%d rhs=%d\n",
                g_log.aadd_dst, g_log.aadd_lhs, g_log.aadd_rhs);
        return 1;
    }
    if (g_log.aeq_dst != 0 || g_log.aeq_lhs != 10 || g_log.aeq_rhs != 14) {
        fprintf(stderr, "FAIL AEQ regs: dst=%d lhs=%d rhs=%d\n",
                g_log.aeq_dst, g_log.aeq_lhs, g_log.aeq_rhs);
        return 1;
    }
    if (g_log.out_arg_called != 2 || g_log.out_arg_reg != 13) {
        fprintf(stderr, "FAIL out_arg: called=%d reg=%d\n",
                g_log.out_arg_called, g_log.out_arg_reg);
        return 1;
    }
    if (g_log.icall_called != 1 || g_log.icall_reg != 13) {
        fprintf(stderr, "FAIL icall: called=%d reg=%d\n",
                g_log.icall_called, g_log.icall_reg);
        return 1;
    }
    if (!g_log.loc_add_seen || g_log.loc_spill_load_reg != 14 || g_log.loc_spill_store_reg != 14 ||
        g_log.loc_add_dst != 14 || g_log.loc_add_lhs != 14 || g_log.loc_add_rhs != 6) {
        fprintf(stderr, "FAIL spilled TY_A LOCAL_ADD\n");
        return 1;
    }
    if (g_log.ext_called != 1 || g_log.ext_arg_regs[0] != 0 || g_log.ext_arg_regs[1] != 10 ||
        g_log.ext_arg_regs[2] != 1 || g_log.ext_arg_regs[3] != 11) {
        fprintf(stderr, "FAIL CALL_EXTERN mixed args: [%d,%d,%d,%d]\n",
                g_log.ext_arg_regs[0], g_log.ext_arg_regs[1],
                g_log.ext_arg_regs[2], g_log.ext_arg_regs[3]);
        return 1;
    }
    /* Cross-bank SWAP should move D0->D8(scratch2), A1->A0(10), D8->D1(1) */
    if (g_log.mov_cnt < 3 ||
        g_log.mov_log[0][0] != 8 || g_log.mov_log[0][1] != 0 || g_log.mov_log[0][2] != TY_W ||
        g_log.mov_log[1][0] != 10 || g_log.mov_log[1][1] != 11 || g_log.mov_log[1][2] != TY_A ||
        g_log.mov_log[2][0] != 1 || g_log.mov_log[2][1] != 8 || g_log.mov_log[2][2] != TY_W) {
        fprintf(stderr, "FAIL cross-bank SWAP moves\n");
        return 1;
    }

    if (test_aadd32_cases() != 0)
        return 1;
    if (test_ext_overflow_cases() != 0)
        return 1;

    printf("OK: test_reg_lower\n");
    return 0;
}
