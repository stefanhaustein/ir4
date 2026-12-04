/* ir_emit.c - Reachability DCE and Pass 2 IR-to-backend lowering */
#include "internal.h"
#if IR4_TARGET_65816
#include "backend/65816.h"
#endif
#if IR4_TARGET_ARM64 || IR4_TARGET_RV32 || IR4_TARGET_M68K || IR4_TARGET_65816
#include "backend/reg_lower.h"
#endif
#include "codebuf.h"

#define IR4_HAS_STACK_BE (IR4_TARGET_Z80 || IR4_TARGET_EZ80 || IR4_TARGET_6502 || IR4_TARGET_BC)
#define HOT_CODE_INLINE_MAX 16

typedef struct {
    u32 sec_id;
    size_t call_pc;
    size_t call_addr;
    size_t fn_idx;
    Bool is_fn_ptr;
} FwdCall;

VEC_OF(FwdCallVec, FwdCall);

static FwdCallVec fwd_calls;
static size_t heap_start_off = 0;

#if IR4_HAS_STACK_BE
typedef struct {
    size_t patch_offset;
    size_t target_ir;
} PendingBr;

typedef struct {
    size_t patch_offset;
    size_t idx;
    size_t count;
    size_t target_ir;
} PendingJtab;

VEC_OF(PendingBrVec, PendingBr);
VEC_OF(PendingJtabVec, PendingJtab);
VEC_OF(U8Vec, u8);

static U8Vec br_tgt;
#endif

void ir_emit_reset(void) {
    fwd_calls.len = 0;
    heap_start_off = 0;
}

static void add_cg_edge(SizeVec *fwd_to, SizeVec *fwd_next, size_t *fwd_head,
                        SizeVec *rev_to, SizeVec *rev_next, size_t *rev_head,
                        size_t u, size_t v) {
    size_t e = fwd_to->len;
    VEC_PUSH(*fwd_to, v);
    VEC_PUSH(*fwd_next, fwd_head[u]);
    fwd_head[u] = e;
    VEC_PUSH(*rev_to, u);
    VEC_PUSH(*rev_next, rev_head[v]);
    rev_head[v] = e;
}

static int can_inline_hot_code(size_t fidx, size_t *out_len) {
    FnSig *sig = &ir_unit.fn_sigs.data[fidx];
    FnIR *cw = &ir_unit.fn_irs.data[fidx];
    if (!ir4_has_opt(IR4_OPT_CODE_INL) || !cw->is_code || !FN_FLAG(sig, FN_FL_HOT) ||
        cw->raw_len == 0 || cw->raw_len > HOT_CODE_INLINE_MAX)
        return 0;
    if (strcmp(be->name, "6502") != 0 && strcmp(be->name, "z80") != 0 &&
        strcmp(be->name, "ez80") != 0)
        return 0;
    *out_len = cw->raw_len;
    return 1;
}

static void mark_reachable(size_t root) {
    SizeVec stack;
    stack.data = NULL;
    stack.len = 0;
    stack.cap = 0;
    VEC_PUSH(stack, root);
    while (stack.len > 0) {
        size_t fidx = stack.data[--stack.len];
        FnIR *w = &ir_unit.fn_irs.data[fidx];
        if (FN_FLAG(&ir_unit.fn_sigs.data[fidx], FN_FL_EXTERN))
            continue;
        if (!FN_FLAG(&ir_unit.fn_sigs.data[fidx], FN_FL_DEFINED))
            ir4_die("called 'fwd' function was never defined");
        if (w->reachable)
            continue;
        w->reachable = 1;
        if (w->is_code)
            continue;
        fn_ir_ensure(w);
        {
            const IrInstr *ins = FN_IR_PTR(w);
            const IrInstr *end = ins + w->ir_len;
            for (; ins < end; ins++) {
                if (ins->kind == IR_CALL) {
                    size_t inl_len = 0;
                    if (!can_inline_hot_code(ins->u.fn_idx, &inl_len))
                        VEC_PUSH(stack, ins->u.fn_idx);
                } else if (ins->kind == IR_PUSH_FN) {
                    VEC_PUSH(stack, ins->u.fn_idx);
                }
            }
        }
        fn_ir_drop(w);
    }
    free(stack.data);
}

static void emit_raw_code_block(size_t raw_start, size_t raw_len, size_t reloc_start,
                                  size_t reloc_cnt) {
    size_t i;
    size_t base_pc = cb_pc();
    size_t base_addr = be->cur_addr();
    for (i = 0; i < raw_len; i++) {
        cb_emit8(ir_unit.raw_code_buf.data[raw_start + i]);
    }
    for (i = 0; i < reloc_cnt; i++) {
        const CodeReloc *rel = &ir_unit.code_relocs.data[reloc_start + i];
        size_t pc = base_pc + rel->ir_off;
        if (rel->kind == CODE_REL_SELF) {
            cb_patch_locally16(pc, (u16)(base_addr + rel->addend));
        } else if (rel->kind == CODE_REL_STACK) {
#if IR4_TARGET_6502
            if (be == &be_6502 && be_6502_stack_zp_base() != 0) {
                cb_patch_locally16(pc, (u16)(be_6502_stack_zp_base() + rel->addend));
            } else
#endif
            {
                cb_add_data_reloc(pc, be->stack_data_off() + rel->addend);
            }
        } else if (rel->kind == CODE_REL_DATA) {
            if (be->addr_bytes == 3)
                cb_add_data_reloc24(pc, rel->addend);
            else if (be->addr_bytes == 2)
                cb_add_data_reloc(pc, rel->addend);
            else
                ir4_die("'&' in raw code is only supported on 16-bit and 24-bit targets");
        }
    }
}

#if IR4_HAS_STACK_BE
static int ir_is_br_target(const FnIR *w, size_t ir_idx) {
    (void)w;
    return br_tgt.data[ir_idx] != 0;
}

static int ir_can_fuse(const FnIR *w, size_t i, size_t extra) {
    size_t k;
    if (!ir4_get_opt_level())
        return 0;
    if (i + extra >= w->ir_len)
        return 0;
    for (k = 1; k <= extra; k++) {
        if (ir_is_br_target(w, i + k))
            return 0;
    }
    return 1;
}

static void emit_push_w_instr(const FnIR *w, size_t *ip, PendingBrVec *pending,
                              const SizeVec *ir_addr) {
    size_t i = *ip;
    const IrInstr *ins = &FN_IR_PTR(w)[i];
    if (ir_can_fuse(w, i, 1) && FN_IR_PTR(w)[i + 1].kind == IR_LOCAL_OP) {
        const IrInstr *nins = &FN_IR_PTR(w)[i + 1];
        if (nins->u.loc.op == LOCAL_ADD && be->local_add_imm &&
            be->local_add_imm(nins->u.loc.slot, nins->u.loc.type, nins->u.loc.stack_bytes,
                              ins->u.w)) {
            *ip = i + 1;
            return;
        }
    }
    if (ir_can_fuse(w, i, 2) && FN_IR_PTR(w)[i + 1].kind == IR_ALU_OP &&
        FN_IR_PTR(w)[i + 2].kind == IR_ALU_OP) {
        IrOp aop = FN_IR_PTR(w)[i + 1].u.op;
        IrOp mop = FN_IR_PTR(w)[i + 2].u.op;
        if ((aop == OP_AADD || aop == OP_ASUB) && mop >= OP_I8FETCH && mop <= OP_I32STORE &&
            be->mem_imm) {
            i32 w_imm = (be->word_bytes == 2) ? (i32)(i16)(u16)ins->u.w : ins->u.w;
            i32 off = (aop == OP_ASUB) ? (i32)(0UL - (u32)w_imm) : w_imm;
            if (be->mem_imm(mop, off)) {
                *ip = i + 2;
                return;
            }
        }
    }
    if (ir_can_fuse(w, i, 1) && FN_IR_PTR(w)[i + 1].kind == IR_ALU_OP) {
        IrOp aop = FN_IR_PTR(w)[i + 1].u.op;
        i32 imm = ins->u.w;
        if (aop == OP_ADD || aop == OP_SUB || aop == OP_AADD || aop == OP_ASUB) {
            int is_addr = (aop == OP_AADD || aop == OP_ASUB);
            i32 w_imm = (be->word_bytes == 2) ? (i32)(i16)(u16)imm : imm;
            i32 delta = (aop == OP_SUB || aop == OP_ASUB) ? (i32)(0UL - (u32)w_imm) : w_imm;
            if (be->add_imm && be->add_imm(is_addr, delta)) {
                *ip = i + 1;
                return;
            }
        } else if (aop >= OP_EQ && aop <= OP_AGT) {
            if (ir4_has_opt(IR4_OPT_CMP_BR) && ir_can_fuse(w, i, 2)) {
                const IrInstr *bins = &FN_IR_PTR(w)[i + 2];
                if (bins->kind == IR_BR_FWD && bins->u.br.cond == BR_JZ && be->cmp_br_fwd) {
                    size_t patch_off = 0;
                    if (be->cmp_br_fwd(aop, 1, imm, &patch_off)) {
                        PendingBr *pb = VEC_ADD(*pending);
                        pb->patch_offset = patch_off;
                        pb->target_ir = bins->u.br.target;
                        *ip = i + 2;
                        return;
                    }
                } else if (bins->kind == IR_BR_BACK && bins->u.br.cond == BR_JZ &&
                           be->cmp_br_back) {
                    if (be->cmp_br_back(aop, 1, imm, ir_addr->data[bins->u.br.target])) {
                        *ip = i + 2;
                        return;
                    }
                }
            }
            if (aop <= OP_UGE && be->cmp_imm && be->cmp_imm(aop, imm)) {
                *ip = i + 1;
                return;
            }
        } else if (aop == OP_LSHIFT || aop == OP_RSHIFT || aop == OP_ARSHIFT ||
                   aop == OP_SHL32 || aop == OP_RSHR32 || aop == OP_ASHR32) {
            u8 max_sh = (aop >= OP_SHL32 || be->word_bytes == 4) ? 31
                        : (be->word_bytes == 8)                  ? 63
                                                                 : (u8)(be->word_bytes * 8 - 1);
            if (imm >= 0 && imm <= (i32)max_sh && be->shift_imm && be->shift_imm(aop, (u8)imm)) {
                *ip = i + 1;
                return;
            }
        } else if (aop == OP_AND || aop == OP_OR || aop == OP_XOR) {
            if (be->bit_imm && be->bit_imm(aop, imm)) {
                *ip = i + 1;
                return;
            }
        }
    }
    be->push_w(ins->u.w);
}

static void emit_local_instr(const FnIR *w, size_t *ip) {
    size_t i = *ip;
    const IrInstr *ins = &FN_IR_PTR(w)[i];
    int is_addr = (ins->u.loc.op == LOCAL_ADDR && be->local_mem != NULL);
    int is_deref = (ins->u.loc.op == LOCAL_GET && ins->u.loc.type == TY_A &&
                    be->local_deref != NULL);
    if (ir4_has_opt(IR4_OPT_LOCAL_MEM) && (is_addr || is_deref)) {
        int (*fn)(int, i32, IrOp, size_t) = is_addr ? be->local_mem : be->local_deref;
        if (ir_can_fuse(w, i, 3) && FN_IR_PTR(w)[i + 1].kind == IR_PUSH_W &&
            FN_IR_PTR(w)[i + 2].kind == IR_ALU_OP && FN_IR_PTR(w)[i + 3].kind == IR_ALU_OP) {
            IrOp aop = FN_IR_PTR(w)[i + 2].u.op;
            IrOp mop = FN_IR_PTR(w)[i + 3].u.op;
            if ((aop == OP_AADD || aop == OP_ASUB) && mop >= OP_I8FETCH && mop <= OP_I32STORE) {
                i32 imm = FN_IR_PTR(w)[i + 1].u.w;
                i32 w_imm = (be->word_bytes == 2) ? (i32)(i16)(u16)imm : imm;
                i32 off = (aop == OP_ASUB) ? (i32)(0UL - (u32)w_imm) : w_imm;
                if (fn(ins->u.loc.slot, off, mop, ins->u.loc.stack_bytes)) {
                    *ip = i + 3;
                    return;
                }
            }
        } else if (ir_can_fuse(w, i, 1) && FN_IR_PTR(w)[i + 1].kind == IR_ALU_OP) {
            IrOp mop = FN_IR_PTR(w)[i + 1].u.op;
            if (mop >= OP_I8FETCH && mop <= OP_I32STORE &&
                fn(ins->u.loc.slot, 0, mop, ins->u.loc.stack_bytes)) {
                *ip = i + 1;
                return;
            }
        }
    }
    be->local_op(ins->u.loc.op, ins->u.loc.slot, ins->u.loc.type, ins->u.loc.stack_bytes);
}

static void emit_call_instr(const FnIR *w, const FnSig *sig, size_t *ip) {
    size_t i = *ip;
    size_t target = FN_IR_PTR(w)[i].u.fn_idx;
    size_t inl_len = 0;
    if (FN_FLAG(&ir_unit.fn_sigs.data[target], FN_FL_EXTERN)) {
        be->call_extern(&ir_unit.fn_sigs.data[target]);
        return;
    }
    if (can_inline_hot_code(target, &inl_len)) {
        emit_raw_code_block(ir_unit.fn_irs.data[target].raw_start, inl_len,
                            ir_unit.fn_irs.data[target].reloc_start, ir_unit.fn_irs.data[target].reloc_cnt);
        return;
    }
    if (ir4_has_opt(IR4_OPT_TAIL_CALL) &&
        be->tail_call && ir_can_fuse(w, i, 1) &&
        FN_IR_PTR(w)[i + 1].kind == IR_FN_END &&
        sig->out_cnt == ir_unit.fn_sigs.data[target].out_cnt) {
        size_t call_addr = be->cur_addr();
        size_t call_pc = cb_pc();
#if IR4_TARGET_6502
        if (be == &be_6502) {
            be_6502_set_call_bank(ir_unit.fn_sigs.data[target].bank);
        }
#endif
#if IR4_TARGET_Z80
        if (be == &be_z80) {
            be_z80_set_call_bank(ir_unit.fn_sigs.data[target].bank);
        }
#endif
        if (be->tail_call(0, sig, &ir_unit.fn_sigs.data[target], FN_LOCALS_PTR(w),
                          (int)w->loc_len)) {
            u32 sec = cb_cur_sec_id();
            FwdCall *fc = VEC_ADD(fwd_calls);
            fc->sec_id = sec;
            fc->call_pc = call_pc - cb_sec_pc(sec);
            fc->call_addr = call_addr - cb_sec_addr(sec);
            fc->fn_idx = target;
            fc->is_fn_ptr = 0;
            *ip = i + 1;
            return;
        }
    }
    {
        size_t call_addr = be->cur_addr();
        size_t call_pc = cb_pc();
#if IR4_TARGET_6502
        if (be == &be_6502) {
            be_6502_set_call_bank(ir_unit.fn_sigs.data[target].bank);
        }
#endif
#if IR4_TARGET_Z80
        if (be == &be_z80) {
            be_z80_set_call_bank(ir_unit.fn_sigs.data[target].bank);
        }
#endif
        be->call(0);
        {
            u32 sec = cb_cur_sec_id();
            FwdCall *fc = VEC_ADD(fwd_calls);
            fc->sec_id = sec;
            fc->call_pc = call_pc - cb_sec_pc(sec);
            fc->call_addr = call_addr - cb_sec_addr(sec);
            fc->fn_idx = target;
            fc->is_fn_ptr = 0;
        }
    }
}
#endif /* IR4_HAS_STACK_BE */

static void emit_fn(size_t fidx) {
    FnSig *sig = &ir_unit.fn_sigs.data[fidx];
    FnIR *w = &ir_unit.fn_irs.data[fidx];
#if IR4_HAS_STACK_BE
    static SizeVec ir_addr;
    PendingBrVec pending;
    PendingJtabVec pending_jtab;
    size_t i, p;

    pending.data = NULL;
    pending.len = 0;
    pending.cap = 0;
    pending_jtab.data = NULL;
    pending_jtab.len = 0;
    pending_jtab.cap = 0;
#endif

    if (w->is_code) {
        if (strcmp(be->name, "65816") == 0) {
            size_t cstart = be->cur_addr();
            if ((cstart >> 16) != ((cstart + w->raw_len + 1) >> 16)) {
                size_t pad = 0x10000UL - (cstart & 0xFFFFUL);
                while (pad-- > 0)
                    cb_emit8(0);
            }
        }
        sig->addr = be->cur_addr();
        FN_SET_FLAG(sig, FN_FL_HAS_ADDR);
        cb_begin_sec(sig->addr);
        emit_raw_code_block(w->raw_start, w->raw_len, w->reloc_start, w->reloc_cnt);
        if (strcmp(be->name, "6502") == 0)
            cb_emit8(0x60); /* RTS */
        else if (strcmp(be->name, "65816") == 0)
            cb_emit8(0x6B); /* RTL */
        else if (strcmp(be->name, "z80") == 0 || strcmp(be->name, "ez80") == 0)
            cb_emit8(0xC9); /* RET */
        else if (strcmp(be->name, "rv32") == 0)
            cb_emit32(0x00008067UL); /* RET (JALR x0, 0(ra)) */
        else
            ir4_die("'code' is not supported on this backend");
        cb_end_sec();
        return;
    }

    fn_ir_ensure(w);

#if IR4_TARGET_ARM64 || IR4_TARGET_RV32 || IR4_TARGET_M68K || IR4_TARGET_65816
    {
        const RegBackend *rbe = NULL;
#if IR4_TARGET_ARM64
        if (strcmp(be->name, "arm64") == 0)
            rbe = &reg_be_arm64;
#endif
#if IR4_TARGET_RV32
        if (strcmp(be->name, "rv32") == 0)
            rbe = &reg_be_rv32;
#endif
#if IR4_TARGET_M68K
        if (strcmp(be->name, "m68k") == 0)
            rbe = &reg_be_m68k;
#endif
#if IR4_TARGET_65816
        if (strcmp(be->name, "65816") == 0)
            rbe = &reg_be_65816;
#endif
        if (rbe) {
            RegFwdCallVec reg_fwd;
            size_t rf;
            int is_816 = (strcmp(be->name, "65816") == 0);
            int relax_tries = 0;
            int bank_padded = 0;
            reg_fwd.data = NULL;
            reg_fwd.len = 0;
            reg_fwd.cap = 0;
#if IR4_TARGET_65816
            if (is_816) {
                (void)be_65816_rstack_off();
                be_65816_set_cur_recursive(FN_FLAG(sig, FN_FL_RECURSIVE));
                be_65816_relax_reset();
            }
#endif
        retry_reg_emit:
            {
                CbCheckpoint cp = cb_checkpoint();
                size_t start_addr = be->cur_addr();
                size_t fc_len = fwd_calls.len;
                reg_fwd.len = 0;
                cb_begin_sec(start_addr);
                reg_lower_fn(rbe, sig, w, &ir_unit.fn_sigs, &ir_unit.fn_irs, &ir_unit.jtab_targets,
                             is_816 ? CB_HEAP_START_OFF : heap_start_off, &reg_fwd);
#if IR4_TARGET_65816
                if (is_816 && be_65816_need_relax()) {
                    cb_restore(cp);
                    be_65816_invalidate_from(start_addr);
                    fwd_calls.len = fc_len;
                    if (++relax_tries > 16)
                        ir4_die("65816 branch relaxation did not converge");
                    goto retry_reg_emit;
                }
                if (is_816 && !bank_padded && be->cur_addr() > start_addr &&
                    ((start_addr >> 16) != (be->cur_addr() >> 16))) {
                    size_t pad = 0x10000UL - (start_addr & 0xFFFFUL);
                    cb_restore(cp);
                    be_65816_invalidate_from(start_addr);
                    be_65816_relax_reset();
                    fwd_calls.len = fc_len;
                    while (pad-- > 0)
                        cb_emit8(0);
                    bank_padded = 1;
                    relax_tries = 0;
                    goto retry_reg_emit;
                }
                if (is_816 && be->cur_addr() > start_addr &&
                    ((start_addr >> 16) != (be->cur_addr() >> 16))) {
                    char buf[300];
                    sprintf(buf, "function '%.200s' (%lu bytes) exceeds 64 KB 65816 bank limit",
                            FN_NAME(sig), (unsigned long)(be->cur_addr() - start_addr));
                    ir4_die(buf);
                }
#else
                (void)cp;
                (void)start_addr;
                (void)fc_len;
                (void)relax_tries;
                (void)bank_padded;
                (void)is_816;
#endif
            }
            cb_end_sec();
            for (rf = 0; rf < reg_fwd.len; rf++) {
                FwdCall fc;
                fc.sec_id = reg_fwd.data[rf].sec_id;
                fc.call_pc = reg_fwd.data[rf].call_pc;
                fc.call_addr = reg_fwd.data[rf].call_addr;
                fc.fn_idx = reg_fwd.data[rf].fn_idx;
                fc.is_fn_ptr = reg_fwd.data[rf].is_fn_ptr;
                VEC_PUSH(fwd_calls, fc);
            }
            free(reg_fwd.data);
            fn_ir_drop(w);
            return;
        }
    }
#endif

#if IR4_HAS_STACK_BE
    VEC_ENSURE(ir_addr, w->ir_len + 1);
    VEC_ENSURE(br_tgt, w->ir_len + 1);
    memset(br_tgt.data, 0, w->ir_len + 1);
    for (i = 0; i < w->ir_len; i++) {
        const IrInstr *bi = &FN_IR_PTR(w)[i];
        if ((bi->kind == IR_BR_FWD || bi->kind == IR_BR_BACK) && (size_t)bi->u.br.target <= w->ir_len) {
            br_tgt.data[bi->u.br.target] = 1;
        } else if (bi->kind == IR_JTAB) {
            size_t k;
            for (k = 0; k < (size_t)bi->u.jtab.count; k++) {
                size_t tir = ir_unit.jtab_targets.data[bi->u.jtab.start + k];
                if (tir <= w->ir_len)
                    br_tgt.data[tir] = 1;
            }
        }
    }
    sig->addr = be->cur_addr();
    FN_SET_FLAG(sig, FN_FL_HAS_ADDR);
    cb_begin_sec(sig->addr);
    be->fn_begin(FN_NAME(sig), w->param_cnt, FN_LOCALS_PTR(w), (int)w->loc_len,
                 FN_FLAG(sig, FN_FL_RECURSIVE));

    for (i = 0; i <= w->ir_len; i++) {
        if (be->peep_fence && ir_is_br_target(w, i))
            be->peep_fence();
        p = 0;
        while (p < pending.len) {
            if (pending.data[p].target_ir == i) {
                be->patch_fwd(pending.data[p].patch_offset);
                pending.data[p] = pending.data[--pending.len];
            } else {
                p++;
            }
        }
        p = 0;
        while (p < pending_jtab.len) {
            if (pending_jtab.data[p].target_ir == i) {
                be->patch_jtab(pending_jtab.data[p].patch_offset, pending_jtab.data[p].idx,
                               pending_jtab.data[p].count, be->cur_addr());
                pending_jtab.data[p] = pending_jtab.data[--pending_jtab.len];
            } else {
                p++;
            }
        }
        if (i == w->ir_len)
            break;
        ir_addr.data[i] = be->cur_addr();
        {
            const IrInstr *ins = &FN_IR_PTR(w)[i];
            switch (ins->kind) {
            case IR_FN_END:
                be->fn_end(sig, FN_LOCALS_PTR(w), (int)w->loc_len);
                break;
            case IR_PUSH_W:
                emit_push_w_instr(w, &i, &pending, &ir_addr);
                break;
            case IR_PUSH_A:
                be->push_a(ins->u.a);
                break;
            case IR_PUSH_F:
                be->push_f(ins->u.f);
                break;
            case IR_PUSH_I32:
                be->push_i32(ins->u.w);
                break;
            case IR_PUSH_DATA:
                if (ir4_has_opt(IR4_OPT_DATA_MEM) && ir_can_fuse(w, i, 1) &&
                    FN_IR_PTR(w)[i + 1].kind == IR_ALU_OP &&
                    be->data_mem &&
                    be->data_mem(FN_IR_PTR(w)[i + 1].u.op, ins->u.offset)) {
                    i++;
                    break;
                }
                be->push_data(ins->u.offset);
                break;
            case IR_PUSH_HEAP_START: {
                size_t off = CB_HEAP_START_OFF;
#if IR4_TARGET_ARM64
                if (be == &be_arm64) off = heap_start_off;
#endif
#if IR4_TARGET_RV32
                if (be == &be_rv32) off = heap_start_off;
#endif
                be->push_data(off);
                break;
            }
            case IR_LOCAL_OP:
                emit_local_instr(w, &i);
                break;
            case IR_STACK_OP:
                be->stack_op(ins->u.stk.op, ins->u.stk.t1, ins->u.stk.t2);
                break;
            case IR_ALU_OP:
                if (ir4_has_opt(IR4_OPT_CMP_BR) && ins->u.op >= OP_EQ && ins->u.op <= OP_AGT &&
                    ir_can_fuse(w, i, 1)) {
                    const IrInstr *bins = &FN_IR_PTR(w)[i + 1];
                    if (bins->kind == IR_BR_FWD && bins->u.br.cond == BR_JZ && be->cmp_br_fwd) {
                        size_t patch_off = 0;
                        if (be->cmp_br_fwd(ins->u.op, 0, 0, &patch_off)) {
                            PendingBr *pb = VEC_ADD(pending);
                            pb->patch_offset = patch_off;
                            pb->target_ir = bins->u.br.target;
                            i++;
                            break;
                        }
                    } else if (bins->kind == IR_BR_BACK && bins->u.br.cond == BR_JZ &&
                               be->cmp_br_back) {
                        if (be->cmp_br_back(ins->u.op, 0, 0, ir_addr.data[bins->u.br.target])) {
                            i++;
                            break;
                        }
                    }
                }
                be->op(ins->u.op);
                break;
            case IR_CALL:
                emit_call_instr(w, sig, &i);
                break;
            case IR_PUSH_FN: {
                size_t target = ins->u.fn_idx;
                size_t fn_addr = be->cur_addr();
                size_t fn_pc = be->push_fn(0);
                {
                    u32 sec = cb_cur_sec_id();
                    FwdCall *fc = VEC_ADD(fwd_calls);
                    fc->sec_id = sec;
                    fc->call_pc = fn_pc - cb_sec_pc(sec);
                    fc->call_addr = fn_addr - cb_sec_addr(sec);
                    fc->fn_idx = target;
                    fc->is_fn_ptr = 1;
                }
                break;
            }
            case IR_ICALL:
                be->icall();
                break;
            case IR_CALL_EXTERN:
                be->call_extern(&ir_unit.fn_sigs.data[ins->u.fn_idx]);
                break;
            case IR_BR_FWD: {
                PendingBr *pb = VEC_ADD(pending);
                pb->patch_offset = be->emit_br_fwd(ins->u.br.cond);
                pb->target_ir = ins->u.br.target;
                break;
            }
            case IR_BR_BACK:
                be->emit_br_back(ins->u.br.cond, ir_addr.data[ins->u.br.target]);
                break;
            case IR_JTAB: {
                size_t tbl_off, k;
                if (!be->emit_jtab || !be->patch_jtab)
                    ir4_die("'jtab' is not supported on this backend");
                tbl_off = be->emit_jtab(ins->u.jtab.count);
                for (k = 0; k < (size_t)ins->u.jtab.count; k++) {
                    size_t tir = ir_unit.jtab_targets.data[ins->u.jtab.start + k];
                    if (tir <= i) {
                        be->patch_jtab(tbl_off, k, ins->u.jtab.count, ir_addr.data[tir]);
                    } else {
                        PendingJtab *pj = VEC_ADD(pending_jtab);
                        pj->patch_offset = tbl_off;
                        pj->idx = k;
                        pj->count = ins->u.jtab.count;
                        pj->target_ir = tir;
                    }
                }
                break;
            }
            }
        }
    }
    cb_end_sec();
    free(pending.data);
    free(pending_jtab.data);
    fn_ir_drop(w);
#endif /* IR4_HAS_STACK_BE */
}

void run_reachability_dce(void) {
    int main_idx = ir4_find_fn("main");
    size_t f;

    /* Synthesize the `__cleanup` dispatcher body: run `cleanup` blocks in reverse source order */
    {
        FnIR *cw = &ir_unit.fn_irs.data[ir_unit.cleanup_dispatch_idx];
        IrInstr *cins;
        size_t k;
        for (k = ir_unit.cleanup_fns.len; k > 0; k--) {
            cins = emit_ir(IR_CALL, cw);
            cins->u.fn_idx = ir_unit.cleanup_fns.data[k - 1];
        }
        emit_ir(IR_FN_END, cw);
    }

    if (main_idx >= 0 && ir_unit.fn_sigs.data[main_idx].in_cnt == 0 &&
        (ir_unit.init_fns.len > 0 || ir_unit.cleanup_fns.len > 0)) {
        size_t wrap_idx;
        FnSig *wsig;
        FnIR *ww;
        IrInstr *ins;
        size_t k;
        ir_unit.fn_sigs.data[main_idx].name_off = ir_unit_add_str("__main_body");
        register_fn_sym(intern_str("__main_body"), (size_t)main_idx);
        wrap_idx = alloc_fn(&wsig, &ww);
        wsig->name_off = ir_unit_add_str("main");
        FN_SET_FLAG(wsig, FN_FL_DEFINED);
        register_fn_sym(intern_str("main"), wrap_idx);
        {
            FnSig *msig = &ir_unit.fn_sigs.data[main_idx];
            fn_sig_set_types(wsig, NULL, 0,
                             msig->out_cnt ? (FN_TYPES_PTR(msig) + msig->in_cnt) : NULL,
                             msig->out_cnt);
        }
        for (k = 0; k < ir_unit.init_fns.len; k++) {
            ins = emit_ir(IR_CALL, ww);
            ins->u.fn_idx = ir_unit.init_fns.data[k];
        }
        ins = emit_ir(IR_CALL, ww);
        ins->u.fn_idx = (size_t)main_idx;
        if (ir_unit.cleanup_fns.len > 0) {
            ins = emit_ir(IR_CALL, ww);
            ins->u.fn_idx = ir_unit.cleanup_dispatch_idx;
        }
        emit_ir(IR_FN_END, ww);
        main_idx = (int)wrap_idx;
    }
    if (main_idx >= 0) {
        size_t di;
        ir4_status("Analyzing reachability...");
        mark_reachable((size_t)main_idx);
        for (di = 0; di < cb_data_init_reloc_count(); di++) {
            size_t po, tv;
            u8 ab;
            Bool is_c;
            cb_get_data_init_reloc(di, &po, &tv, &ab, &is_c);
            if (is_c)
                mark_reachable(tv);
        }
    } else {
        for (f = 0; f < ir_unit.fn_sigs.len; f++) {
            if (!FN_FLAG(&ir_unit.fn_sigs.data[f], FN_FL_EXTERN) && FN_FLAG(&ir_unit.fn_sigs.data[f], FN_FL_DEFINED))
                ir_unit.fn_irs.data[f].reachable = true;
        }
    }

    /* Free IR and local metadata of unreachable functions before Pass 2 lowering */
    for (f = 0; f < ir_unit.fn_sigs.len; f++) {
        FnIR *w = &ir_unit.fn_irs.data[f];
        if (!w->reachable && !w->is_code && !FN_FLAG(&ir_unit.fn_sigs.data[f], FN_FL_EXTERN)) {
            free_sig_vecs(&ir_unit.fn_sigs.data[f]);
            w->ir_start = 0;
            w->ir_len = 0;
            w->loc_start = 0;
            w->loc_len = 0;
        }
    }

    {
        size_t n_fns = ir_unit.fn_sigs.len;
        size_t n_nodes = n_fns + 1;
        size_t icall_hub = n_fns;
        Bool *addr_taken = (Bool *)vec_calloc(n_fns ? n_fns : 1, sizeof(Bool));
        Bool *self_loop = (Bool *)vec_calloc(n_fns ? n_fns : 1, sizeof(Bool));
        u8 *state = (u8 *)vec_calloc(n_nodes, sizeof(u8));
        u32 *seen_stamp = (u32 *)vec_calloc(n_nodes, sizeof(u32));
        size_t *fwd_head = (size_t *)malloc(n_nodes * sizeof(size_t));
        size_t *rev_head = (size_t *)malloc(n_nodes * sizeof(size_t));
        size_t *dfs_node = (size_t *)malloc(n_nodes * sizeof(size_t));
        size_t *dfs_edge = (size_t *)malloc(n_nodes * sizeof(size_t));
        size_t *order = (size_t *)malloc(n_nodes * sizeof(size_t));
        size_t *comp = (size_t *)malloc(n_nodes * sizeof(size_t));
        SizeVec fwd_to, fwd_next, rev_to, rev_next;
        size_t di, s, order_len = 0;

        if (!fwd_head || !rev_head || !dfs_node || !dfs_edge || !order || !comp)
            ir4_die("out of memory in recursion analysis");
        for (s = 0; s < n_nodes; s++) {
            fwd_head[s] = (size_t)-1;
            rev_head[s] = (size_t)-1;
        }
        fwd_to.data = NULL; fwd_to.len = 0; fwd_to.cap = 0;
        fwd_next.data = NULL; fwd_next.len = 0; fwd_next.cap = 0;
        rev_to.data = NULL; rev_to.len = 0; rev_to.cap = 0;
        rev_next.data = NULL; rev_next.len = 0; rev_next.cap = 0;

        for (di = 0; di < cb_data_init_reloc_count(); di++) {
            size_t po, tv;
            u8 ab;
            Bool is_c;
            cb_get_data_init_reloc(di, &po, &tv, &ab, &is_c);
            if (is_c && tv < n_fns)
                addr_taken[tv] = true;
        }
        for (f = 0; f < n_fns; f++) {
            FnIR *w = &ir_unit.fn_irs.data[f];
            u32 stamp = (u32)(f + 1);
            const IrInstr *ins, *end;
            if (!w->reachable || FN_FLAG(&ir_unit.fn_sigs.data[f], FN_FL_EXTERN) || w->is_code)
                continue;
            fn_ir_ensure(w);
            ins = FN_IR_PTR(w);
            end = ins + w->ir_len;
            for (; ins < end; ins++) {
                if (ins->kind == IR_PUSH_FN) {
                    if ((size_t)ins->u.fn_idx < n_fns)
                        addr_taken[ins->u.fn_idx] = true;
                } else if (ins->kind == IR_CALL) {
                    size_t callee = ins->u.fn_idx;
                    if (callee == f) {
                        self_loop[f] = true;
                    } else if (callee < n_fns && seen_stamp[callee] != stamp) {
                        seen_stamp[callee] = stamp;
                        add_cg_edge(&fwd_to, &fwd_next, fwd_head,
                                    &rev_to, &rev_next, rev_head, f, callee);
                    }
                } else if (ins->kind == IR_ICALL) {
                    if (seen_stamp[icall_hub] != stamp) {
                        seen_stamp[icall_hub] = stamp;
                        add_cg_edge(&fwd_to, &fwd_next, fwd_head,
                                    &rev_to, &rev_next, rev_head, f, icall_hub);
                    }
                }
            }
            fn_ir_drop(w);
        }
        for (f = 0; f < n_fns; f++) {
            if (addr_taken[f] && ir_unit.fn_irs.data[f].reachable) {
                add_cg_edge(&fwd_to, &fwd_next, fwd_head,
                            &rev_to, &rev_next, rev_head, icall_hub, f);
            }
        }

        /* Iterative Kosaraju Pass 1: finish order on forward graph */
        for (s = 0; s < n_nodes; s++) {
            size_t dfs_len;
            if (state[s] != 0)
                continue;
            state[s] = 1;
            dfs_node[0] = s;
            dfs_edge[0] = fwd_head[s];
            dfs_len = 1;
            while (dfs_len > 0) {
                size_t u = dfs_node[dfs_len - 1];
                size_t e = dfs_edge[dfs_len - 1];
                if (e != (size_t)-1) {
                    size_t v = fwd_to.data[e];
                    dfs_edge[dfs_len - 1] = fwd_next.data[e];
                    if (state[v] == 0) {
                        state[v] = 1;
                        dfs_node[dfs_len] = v;
                        dfs_edge[dfs_len] = fwd_head[v];
                        dfs_len++;
                    }
                } else {
                    dfs_len--;
                    order[order_len++] = u;
                }
            }
        }

        /* Iterative Kosaraju Pass 2: SCCs on reverse graph */
        memset(state, 0, n_nodes);
        while (order_len > 0) {
            size_t root = order[--order_len];
            size_t dfs_len, comp_len = 0, j;
            if (state[root] != 0)
                continue;
            state[root] = 1;
            dfs_node[0] = root;
            dfs_len = 1;
            while (dfs_len > 0) {
                size_t u = dfs_node[--dfs_len];
                size_t e;
                comp[comp_len++] = u;
                for (e = rev_head[u]; e != (size_t)-1; e = rev_next.data[e]) {
                    size_t v = rev_to.data[e];
                    if (state[v] == 0) {
                        state[v] = 1;
                        dfs_node[dfs_len++] = v;
                    }
                }
            }
            if (comp_len > 1) {
                for (j = 0; j < comp_len; j++) {
                    if (comp[j] < n_fns && ir_unit.fn_irs.data[comp[j]].reachable)
                        FN_SET_FLAG(&ir_unit.fn_sigs.data[comp[j]], FN_FL_RECURSIVE);
                }
            } else {
                size_t u = comp[0];
                if (u < n_fns && ir_unit.fn_irs.data[u].reachable) {
                    if (self_loop[u])
                        FN_SET_FLAG(&ir_unit.fn_sigs.data[u], FN_FL_RECURSIVE);
                    else
                        FN_CLR_FLAG(&ir_unit.fn_sigs.data[u], FN_FL_RECURSIVE);
                }
            }
        }

        free(fwd_to.data);
        free(fwd_next.data);
        free(rev_to.data);
        free(rev_next.data);
        free(comp);
        free(order);
        free(dfs_edge);
        free(dfs_node);
        free(rev_head);
        free(fwd_head);
        free(seen_stamp);
        free(state);
        free(self_loop);
        free(addr_taken);
    }
}

static u16 assign_code_banks(void) {
    u16 max_bank = 0;
    size_t margin = 4096;
    u32 soft_cap;
    u32 bytes_per_ir = 32;
    u16 cur_b = 1;
    u32 cur_sz = 0;
    size_t f;

#if IR4_TARGET_Z80
    if (be == &be_z80) {
        bytes_per_ir = 8;
    }
#endif
    soft_cap = (u32)(cb_bank_size() > margin ? cb_bank_size() - margin : cb_bank_size());

    for (f = 0; f < ir_unit.fn_sigs.len; f++) {
        FnSig *sig = &ir_unit.fn_sigs.data[f];
        FnIR *w = &ir_unit.fn_irs.data[f];
        if (FN_FLAG(sig, FN_FL_EXTERN) || !w->reachable) {
            sig->bank = 0;
            continue;
        }
        if (FN_FLAG(sig, FN_FL_HOT) || FN_FLAG(sig, FN_FL_ADDR_TAKEN) || w->is_code ||
            strcmp(FN_NAME(sig), "main") == 0 || strcmp(FN_NAME(sig), "init") == 0) {
            sig->bank = 0;
        } else {
            u32 est_sz = (u32)(fn_ir_len(w) * bytes_per_ir);
            if (est_sz == 0)
                est_sz = 16;
            if (cur_sz > 0 && cur_sz + est_sz > soft_cap) {
                cur_b++;
                cur_sz = 0;
            }
            sig->bank = cur_b;
            cur_sz += est_sz;
            if (cur_b > max_bank)
                max_bank = cur_b;
        }
    }
    return max_bank;
}

#if IR4_TARGET_6502 || IR4_TARGET_EZ80
static int get_be_compact(void) {
#if IR4_TARGET_6502
    if (be == &be_6502)
        return be_6502_get_compact();
#endif
#if IR4_TARGET_EZ80
    if (be == &be_ez80)
        return be_ez80_get_compact();
#endif
    return 0;
}

static void set_be_compact(int c) {
#if IR4_TARGET_6502
    if (be == &be_6502)
        be_6502_set_compact(c);
#endif
#if IR4_TARGET_EZ80
    if (be == &be_ez80)
        be_ez80_set_compact(c);
#endif
}

static Bool *select_compact_fns(void) {
    Bool *fn_compact = NULL;
    u32 *est = (u32 *)vec_calloc(ir_unit.fn_sigs.len, sizeof(u32));
    u32 *heat = (u32 *)vec_calloc(ir_unit.fn_sigs.len, sizeof(u32));
    u32 total_est = 0;
    u32 compact_thresh = 10240;
    u32 native_budget = 6144;
    size_t max_ir = 1;
    size_t f;

#if IR4_TARGET_EZ80
    if (be == &be_ez80 && (cb_cur_addr() - cb_pc()) < 0x0B0000UL) {
        free(est);
        free(heat);
        return NULL;
    }
#endif

    for (f = 0; f < ir_unit.fn_sigs.len; f++) {
        if (!FN_FLAG(&ir_unit.fn_sigs.data[f], FN_FL_EXTERN) && ir_unit.fn_irs.data[f].reachable &&
            !ir_unit.fn_irs.data[f].is_code) {
            size_t ilen = fn_ir_len(&ir_unit.fn_irs.data[f]);
            est[f] = (u32)(ilen * 10);
            total_est += est[f];
            if (ilen > max_ir)
                max_ir = ilen;
        }
    }
    if (total_est > compact_thresh) {
        u8 *depth = (u8 *)vec_calloc(max_ir, sizeof(u8));
        int pass;
        fn_compact = (Bool *)vec_calloc(ir_unit.fn_sigs.len, sizeof(Bool));
        for (f = 0; f < ir_unit.fn_sigs.len; f++) {
            FnIR *w = &ir_unit.fn_irs.data[f];
            size_t i;
            if (FN_FLAG(&ir_unit.fn_sigs.data[f], FN_FL_EXTERN) || !w->reachable || w->is_code)
                continue;
            fn_ir_ensure(w);
            fn_compact[f] = !FN_FLAG(&ir_unit.fn_sigs.data[f], FN_FL_HOT);
            if (FN_FLAG(&ir_unit.fn_sigs.data[f], FN_FL_HOT))
                heat[f] += 10000;
            if (FN_FLAG(&ir_unit.fn_sigs.data[f], FN_FL_RECURSIVE))
                heat[f] += 100;
            memset(depth, 0, w->ir_len);
            for (i = 0; i < w->ir_len; i++) {
                const IrInstr *ins = &FN_IR_PTR(w)[i];
                if (ins->kind == IR_BR_BACK) {
                    size_t k;
                    for (k = ins->u.br.target; k <= i; k++) {
                        if (depth[k] < 255)
                            depth[k]++;
                    }
                }
            }
            for (i = 0; i < w->ir_len; i++) {
                const IrInstr *ins = &FN_IR_PTR(w)[i];
                u32 wgt = (depth[i] == 0) ? 0 : (depth[i] == 1 ? 10 : 100);
                heat[f] += wgt;
                if (ins->kind == IR_CALL && wgt > 0) {
                    heat[ins->u.fn_idx] += wgt * 4;
                }
            }
            fn_ir_drop(w);
        }
        /* Propagate loop heat one hop to callees of hot functions */
        for (pass = 0; pass < 2; pass++) {
            for (f = 0; f < ir_unit.fn_sigs.len; f++) {
                FnIR *w = &ir_unit.fn_irs.data[f];
                size_t i;
                if (FN_FLAG(&ir_unit.fn_sigs.data[f], FN_FL_EXTERN) || !w->reachable || w->is_code ||
                    heat[f] == 0)
                    continue;
                fn_ir_ensure(w);
                for (i = 0; i < w->ir_len; i++) {
                    const IrInstr *ins = &FN_IR_PTR(w)[i];
                    if (ins->kind == IR_CALL && heat[ins->u.fn_idx] < heat[f]) {
                        heat[ins->u.fn_idx] += heat[f] / 2;
                    }
                }
                fn_ir_drop(w);
            }
        }
        /* Greedily keep hottest functions (by heat/byte) native up to budget */
        for (;;) {
            size_t best_f = ir_unit.fn_sigs.len;
            u32 best_score = 0;
            for (f = 0; f < ir_unit.fn_sigs.len; f++) {
                u32 score;
                if (!fn_compact[f] || heat[f] == 0 || est[f] > native_budget)
                    continue;
                score = (heat[f] * 100) / (est[f] ? est[f] : 1);
                if (score > best_score) {
                    best_score = score;
                    best_f = f;
                }
            }
            if (best_f == ir_unit.fn_sigs.len)
                break;
            fn_compact[best_f] = false;
            native_budget -= est[best_f];
        }
        free(depth);
    }
    free(est);
    free(heat);
    return fn_compact;
}
#endif

void emit_program(void) {
#if IR4_TARGET_6502 || IR4_TARGET_EZ80
    int saved_compact = get_be_compact();
#endif
    Bool *fn_compact = NULL;
    u16 max_bank = 0;
    size_t f;
    size_t c;

#if IR4_TARGET_6502
    if (be == &be_6502)
        (void)be_6502_stack_data_off();
#endif
#if IR4_TARGET_65816
    if (strcmp(be->name, "65816") == 0)
        (void)be_65816_rstack_off();
#endif
    heap_start_off = cb_alloc_data(0, be->word_bytes);

    if (cb_is_banked() && ir_unit.fn_sigs.len > 0) {
        max_bank = assign_code_banks();
    }
#if IR4_TARGET_6502 || IR4_TARGET_EZ80
    else if (saved_compact == 2 && ir_unit.fn_sigs.len > 0) {
        fn_compact = select_compact_fns();
    }
#endif

    if (cb_is_banked()) {
        u16 b;
#if IR4_TARGET_6502 || IR4_TARGET_EZ80
        set_be_compact(0);
#endif
        for (b = 0; b <= max_bank; b++) {
            int pass;
            if (b > 0)
                cb_begin_bank(b);
            for (pass = 0; pass < 2; pass++) {
                for (f = 0; f < ir_unit.fn_sigs.len; f++) {
                    if (!FN_FLAG(&ir_unit.fn_sigs.data[f], FN_FL_EXTERN) &&
                        ir_unit.fn_irs.data[f].reachable &&
                        ir_unit.fn_sigs.data[f].bank == b &&
                        (ir_unit.fn_irs.data[f].is_code ? 0 : 1) == pass) {
                        emit_fn(f);
                        cb_flush();
                    }
                }
            }
#if IR4_TARGET_6502 || IR4_TARGET_Z80
            if (b == 0 && max_bank > 0 && (
#if IR4_TARGET_6502
                be == &be_6502
#else
                0
#endif
                ||
#if IR4_TARGET_Z80
                be == &be_z80
#else
                0
#endif
                )) {
                int need_mul = 0, need_div = 0, need_icall = 0, need_fp = 0;
                for (f = 0; f < ir_unit.fn_sigs.len; f++) {
                    FnIR *w = &ir_unit.fn_irs.data[f];
                    size_t i;
                    if (FN_FLAG(&ir_unit.fn_sigs.data[f], FN_FL_EXTERN) || !w->reachable ||
                        ir_unit.fn_sigs.data[f].bank == 0)
                        continue;
                    fn_ir_ensure(w);
                    for (i = 0; i < w->ir_len; i++) {
                        const IrInstr *ins = &FN_IR_PTR(w)[i];
                        if (ins->kind == IR_ICALL) {
                            need_icall = 1;
                        } else if (ins->kind == IR_ALU_OP) {
                            IrOp op = ins->u.op;
                            if (op == OP_MUL)
                                need_mul = 1;
                            else if (op == OP_DIV || op == OP_MOD || op == OP_UDIV ||
                                     op == OP_UMOD || op == OP_DIVMOD || op == OP_UDIVMOD)
                                need_div = 1;
                            else if ((op >= OP_FADD && op <= OP_FDIV) ||
                                     (op >= OP_FEQ && op <= OP_FGT) || op == OP_W2F ||
                                     op == OP_F2W)
                                need_fp = 1;
                        }
                    }
                    fn_ir_drop(w);
                }
#if IR4_TARGET_6502
                if (be == &be_6502)
                    be_6502_ensure_helpers(need_mul, need_div, need_icall, need_fp);
#endif
#if IR4_TARGET_Z80
                if (be == &be_z80)
                    be_z80_ensure_helpers(need_mul, need_div, need_icall, need_fp);
#endif
            }
#endif
            if (b == 0 && be->emit_helpers) {
                be->emit_helpers();
                cb_flush();
            }
        }
        cb_end_banks();
    } else {
        int reach_total = 0;
        int reach_done = 0;
        int pass;
        for (f = 0; f < ir_unit.fn_sigs.len; f++) {
            if (!FN_FLAG(&ir_unit.fn_sigs.data[f], FN_FL_EXTERN) && ir_unit.fn_irs.data[f].reachable)
                reach_total++;
        }
        ir4_status_prog("Generating code", 0, reach_total);
        for (pass = 0; pass < 2; pass++) {
            for (f = 0; f < ir_unit.fn_sigs.len; f++) {
                if (!FN_FLAG(&ir_unit.fn_sigs.data[f], FN_FL_EXTERN) &&
                    ir_unit.fn_irs.data[f].reachable &&
                    (ir_unit.fn_irs.data[f].is_code ? 0 : 1) == pass) {
#if IR4_TARGET_6502 || IR4_TARGET_EZ80
                    if (FN_FLAG(&ir_unit.fn_sigs.data[f], FN_FL_HOT))
                        set_be_compact(0);
                    else if (fn_compact)
                        set_be_compact(fn_compact[f] ? 1 : 0);
                    else if (saved_compact == 2)
                        set_be_compact(0);
#endif
                    emit_fn(f);
                    cb_flush();
                    reach_done++;
                    if ((reach_done & 15) == 0 || reach_done == reach_total)
                        ir4_status_prog("Generating code", reach_done, reach_total);
                }
            }
        }
    }
#if IR4_TARGET_6502 || IR4_TARGET_EZ80
    set_be_compact(saved_compact);
#endif
    free(fn_compact);

    if (be->emit_helpers)
        be->emit_helpers();

    ir4_status("Patching relocations...");
    for (c = 0; c < fwd_calls.len; c++) {
        size_t abs_pc = cb_sec_pc(fwd_calls.data[c].sec_id) + fwd_calls.data[c].call_pc;
        size_t abs_addr = cb_sec_addr(fwd_calls.data[c].sec_id) + fwd_calls.data[c].call_addr;
        if (fwd_calls.data[c].is_fn_ptr) {
            be->patch_fn(abs_pc, abs_addr,
                         ir_unit.fn_sigs.data[fwd_calls.data[c].fn_idx].addr);
        } else {
            be->patch_call(abs_pc, abs_addr,
                           ir_unit.fn_sigs.data[fwd_calls.data[c].fn_idx].addr);
        }
    }
    for (c = 0; c < cb_helper_reloc_count(); c++) {
        size_t abs_pc, abs_addr, addr;
        u16 hid, entry_off;
        cb_get_helper_reloc(c, &abs_pc, &abs_addr, &hid, &entry_off);
        addr = cb_helper_addr(hid);
        if (addr == 0)
            ir4_die("unemitted runtime helper");
        be->patch_call(abs_pc, abs_addr, addr + entry_off);
    }
    for (c = 0; c < cb_data_init_reloc_count(); c++) {
        size_t po, tv;
        u8 ab;
        Bool is_c;
        cb_get_data_init_reloc(c, &po, &tv, &ab, &is_c);
        if (is_c) {
            cb_patch_data_init_reloc(c, ir_unit.fn_sigs.data[tv].addr);
        }
    }
    fn_ir_cleanup();
}
