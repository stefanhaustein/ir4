/* ir_emit.c - Reachability DCE and Pass 2 IR-to-backend lowering */
#include "internal.h"
#if IR4_TARGET_65816
#include "backend/65816.h"
#endif
#if IR4_TARGET_ARM64 || IR4_TARGET_RV32 || IR4_TARGET_M68K || IR4_TARGET_65816
#include "backend/reg_lower.h"
#endif
#include "codebuf.h"
#include "i4o.h"

#define IR4_HAS_STACK_BE (IR4_TARGET_Z80 || IR4_TARGET_Z80_24 || IR4_TARGET_EZ80 || IR4_TARGET_6502 || IR4_TARGET_BC)
#define IR4_HAS_BANK_BE  (IR4_TARGET_Z80 || IR4_TARGET_Z80_24 || IR4_TARGET_6502)
#define HOT_CODE_INLINE_MAX 16

VEC_OF(UnitFwdCallVec, UnitFwdCall);

static UnitFwdCallVec fwd_calls;
static u16 cur_emit_uid = 0;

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

static SizeVec ir_addr;
static U8Vec br_tgt;
#endif

static void push_fwd_call(u32 sec, size_t call_pc, size_t call_addr, size_t fn_idx, u8 is_fn_ptr) {
    const FnSig *tsig = &ir_unit.fn_sigs.data[fn_idx];
    UnitFwdCall *ufc = VEC_ADD(fwd_calls);
    ufc->sec_id = sec;
    ufc->call_pc = call_pc;
    ufc->call_addr = call_addr;
    ufc->is_fn_ptr = is_fn_ptr;
    if (FN_FLAG(tsig, FN_FL_IMPORT)) {
        ufc->target_unit = tsig->import_unit;
        ufc->target_fn = tsig->import_idx;
    } else {
        ufc->target_unit = cur_emit_uid;
        ufc->target_fn = (u32)fn_idx;
    }
}

void ir_emit_reset(void) {
    free(fwd_calls.data);
    fwd_calls.data = NULL;
    fwd_calls.len = 0;
    fwd_calls.cap = 0;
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

#if IR4_TARGET_6502 || IR4_TARGET_EZ80
static int get_be_compact(void);
#endif

static int can_inline_hot_code(size_t fidx, size_t *out_len) {
    FnSig *sig = &ir_unit.fn_sigs.data[fidx];
    FnIR *cw = &ir_unit.fn_irs.data[fidx];
    if (!ir4_has_opt(IR4_OPT_CODE_INL) || !cw->is_code || !FN_FLAG(sig, FN_FL_HOT) ||
        FN_FLAG(sig, FN_FL_PINNED) || cw->raw_len == 0 || cw->raw_len > HOT_CODE_INLINE_MAX)
        return 0;
    if (!(be->flags & BE_FL_RAW_CODE))
        return 0;
#if IR4_TARGET_6502 || IR4_TARGET_EZ80
    if (get_be_compact() == 1)
        return 0;
#endif
    *out_len = cw->raw_len;
    return 1;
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
            if (be->addr_bytes == 3 && !(be->flags & BE_FL_CODE16)) {
                cb_patch_locally24(pc, (u32)(base_addr + rel->addend));
                cb_add_sec_reloc(3, pc, base_addr + rel->addend);
            } else {
                cb_patch_locally16(pc, (u16)(base_addr + rel->addend));
                cb_add_sec_reloc(2, pc, base_addr + rel->addend);
            }
        } else if (rel->kind == CODE_REL_STACK) {
#if IR4_TARGET_6502
            if (be == &be_6502 && be_6502_stack_zp_base() != 0) {
                cb_patch_locally16(pc, (u16)(be_6502_stack_zp_base() + rel->addend));
            } else
#endif
            {
                cb_set_data_target(0, CB_DATA_RT_BSS);
                cb_add_data_reloc(pc, be->stack_data_off() + rel->addend);
                cb_reset_data_target();
            }
        } else if (rel->kind == CODE_REL_DATA) {
            cb_set_data_target(rel->target_unit, rel->data_region);
            if (be->addr_bytes == 3)
                cb_add_data_reloc24(pc, rel->addend);
            else if (be->addr_bytes == 2)
                cb_add_data_reloc(pc, rel->addend);
            else
                ir4_die("'&' in raw code is only supported on 16-bit and 24-bit targets");
            cb_reset_data_target();
        } else if (rel->kind == CODE_REL_FN) {
            u32 sec = cb_cur_sec_id();
            size_t addr = base_addr + rel->ir_off;
            push_fwd_call(sec, pc - cb_sec_pc(sec), addr - cb_sec_addr(sec), rel->addend,
                          FWD_RAW_FN);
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
        if (be->peep_fence)
            be->peep_fence();
        return;
    }
    if (ir4_has_opt(IR4_OPT_TAIL_CALL) &&
        be->tail_call && ir_can_fuse(w, i, 1) &&
        FN_IR_PTR(w)[i + 1].kind == IR_FN_END &&
        sig->out_cnt == ir_unit.fn_sigs.data[target].out_cnt) {
        size_t call_addr = be->cur_addr();
        size_t call_pc = cb_pc();
        if (be->tail_call(0, sig, &ir_unit.fn_sigs.data[target], FN_LOCALS_PTR(w),
                          (int)w->loc_len)) {
            u32 sec = cb_cur_sec_id();
            push_fwd_call(sec, call_pc - cb_sec_pc(sec), call_addr - cb_sec_addr(sec), target, 0);
            *ip = i + 1;
            return;
        }
    }
    {
        size_t call_addr = be->cur_addr();
        size_t call_pc = cb_pc();
        be->call(0);
        {
            u32 sec = cb_cur_sec_id();
            push_fwd_call(sec, call_pc - cb_sec_pc(sec), call_addr - cb_sec_addr(sec), target, 0);
        }
    }
}
#endif /* IR4_HAS_STACK_BE */

static u32 emit_fn(size_t fidx) {
    FnSig *sig = &ir_unit.fn_sigs.data[fidx];
    FnIR *w = &ir_unit.fn_irs.data[fidx];
    u32 sec_id;
#if IR4_HAS_STACK_BE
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
        sec_id = cb_begin_sec(be->cur_addr());
        emit_raw_code_block(w->raw_start, w->raw_len, w->reloc_start, w->reloc_cnt);
        if (!be->emit_raw_ret)
            ir4_die("'code' is not supported on this backend");
        be->emit_raw_ret();
        cb_end_sec();
        return sec_id;
    }

#if IR4_TARGET_ARM64 || IR4_TARGET_RV32 || IR4_TARGET_M68K || IR4_TARGET_65816
    {
        const RegBackend *rbe = (const RegBackend *)be->reg_be;
        if (rbe) {
            RegFwdCallVec reg_fwd;
            size_t rf;
            int is_816 = (be->flags & BE_FL_RELAX_65816) != 0;
            int relax_tries = 0;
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
                sec_id = cb_begin_sec(start_addr);
                reg_lower_fn(rbe, sig, w, &ir_unit.fn_sigs, &ir_unit.fn_irs, &ir_unit.jtab_targets,
                             CB_HEAP_START_OFF, &reg_fwd);
#if IR4_TARGET_65816
                if (is_816 && be_65816_need_relax()) {
                    cb_restore(cp);
                    be_65816_invalidate_from(start_addr);
                    fwd_calls.len = fc_len;
                    if (++relax_tries > 16)
                        ir4_die("65816 branch relaxation did not converge");
                    goto retry_reg_emit;
                }
                if (is_816 && be->cur_addr() > start_addr &&
                    (be->cur_addr() - start_addr) > 0x10000UL) {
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
                (void)is_816;
#endif
            }
            cb_end_sec();
            for (rf = 0; rf < reg_fwd.len; rf++) {
                push_fwd_call(reg_fwd.data[rf].sec_id, reg_fwd.data[rf].call_pc,
                              reg_fwd.data[rf].call_addr, reg_fwd.data[rf].fn_idx,
                              reg_fwd.data[rf].is_fn_ptr);
            }
            free(reg_fwd.data);
            return sec_id;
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
    sec_id = cb_begin_sec(be->cur_addr());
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
                cb_set_data_target(ins->data_unit, ins->data_region);
                if (ir4_has_opt(IR4_OPT_DATA_MEM) && ir_can_fuse(w, i, 1) &&
                    FN_IR_PTR(w)[i + 1].kind == IR_ALU_OP &&
                    be->data_mem &&
                    be->data_mem(FN_IR_PTR(w)[i + 1].u.op, ins->u.offset)) {
                    cb_reset_data_target();
                    i++;
                    break;
                }
                be->push_data(ins->u.offset);
                cb_reset_data_target();
                break;
            case IR_PUSH_HEAP_START:
                be->push_data(CB_HEAP_START_OFF);
                break;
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
                u32 sec = cb_cur_sec_id();
                push_fwd_call(sec, fn_pc - cb_sec_pc(sec), fn_addr - cb_sec_addr(sec), target, 1);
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
    return sec_id;
#endif /* IR4_HAS_STACK_BE */
}

static void compute_unit_recursion(u16 uid, const IrUnit *all_units) {
    size_t n_fns = ir_unit.fn_sigs.len;
    size_t n_nodes = n_fns + 1;
    size_t icall_hub = n_fns;
    size_t f;
    if (n_fns == 0)
        return;
    {
        Bool *addr_taken = (Bool *)vec_calloc(n_fns, sizeof(Bool));
        Bool *self_loop = (Bool *)vec_calloc(n_fns, sizeof(Bool));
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
            if (is_c && cb_get_data_init_reloc_unit(di) == uid && tv < n_fns)
                addr_taken[tv] = true;
        }
        for (f = 0; f < n_fns; f++) {
            const FnSig *fs = &ir_unit.fn_sigs.data[f];
            FnIR *w = &ir_unit.fn_irs.data[f];
            u32 stamp = (u32)(f + 1);
            const IrInstr *ins, *end;
            if (FN_FLAG(fs, FN_FL_EXTERN) || FN_FLAG(fs, FN_FL_IMPORT) ||
                !FN_FLAG(fs, FN_FL_DEFINED) || w->is_code)
                continue;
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
                    } else if (callee < n_fns) {
                        const FnSig *cs = &ir_unit.fn_sigs.data[callee];
                        if (FN_FLAG(cs, FN_FL_IMPORT)) {
                            if (FN_FLAG(&all_units[cs->import_unit].fn_sigs.data[cs->import_idx],
                                        FN_FL_DOES_ICALL)) {
                                if (seen_stamp[icall_hub] != stamp) {
                                    seen_stamp[icall_hub] = stamp;
                                    add_cg_edge(&fwd_to, &fwd_next, fwd_head,
                                                &rev_to, &rev_next, rev_head, f, icall_hub);
                                }
                            }
                        } else if (seen_stamp[callee] != stamp) {
                            seen_stamp[callee] = stamp;
                            add_cg_edge(&fwd_to, &fwd_next, fwd_head,
                                        &rev_to, &rev_next, rev_head, f, callee);
                        }
                    }
                } else if (ins->kind == IR_ICALL) {
                    if (seen_stamp[icall_hub] != stamp) {
                        seen_stamp[icall_hub] = stamp;
                        add_cg_edge(&fwd_to, &fwd_next, fwd_head,
                                    &rev_to, &rev_next, rev_head, f, icall_hub);
                    }
                }
            }
        }
        for (f = 0; f < n_fns; f++) {
            const FnSig *fs = &ir_unit.fn_sigs.data[f];
            if (addr_taken[f] && !FN_FLAG(fs, FN_FL_EXTERN) && !FN_FLAG(fs, FN_FL_IMPORT) &&
                FN_FLAG(fs, FN_FL_DEFINED)) {
                add_cg_edge(&fwd_to, &fwd_next, fwd_head,
                            &rev_to, &rev_next, rev_head, icall_hub, f);
            }
        }

        /* Mark fn_does_icall for all functions that can reach icall_hub (BFS on rev_head) */
        {
            size_t qh = 0, qt = 0;
            memset(state, 0, n_nodes);
            dfs_node[qt++] = icall_hub;
            state[icall_hub] = 1;
            while (qh < qt) {
                size_t u = dfs_node[qh++];
                size_t e = rev_head[u];
                while (e != (size_t)-1) {
                    size_t p = rev_to.data[e];
                    if (state[p] == 0) {
                        state[p] = 1;
                        dfs_node[qt++] = p;
                        if (p < n_fns)
                            FN_SET_FLAG(&ir_unit.fn_sigs.data[p], FN_FL_DOES_ICALL);
                    }
                    e = rev_next.data[e];
                }
            }
            memset(state, 0, n_nodes);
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
        for (s = order_len; s > 0; s--) {
            size_t root = order[s - 1];
            size_t dfs_len, comp_len = 0, j;
            if (state[root] != 1)
                continue;
            state[root] = 2;
            dfs_node[0] = root;
            dfs_edge[0] = rev_head[root];
            dfs_len = 1;
            while (dfs_len > 0) {
                size_t u = dfs_node[dfs_len - 1];
                size_t e = dfs_edge[dfs_len - 1];
                if (e != (size_t)-1) {
                    size_t v = rev_to.data[e];
                    dfs_edge[dfs_len - 1] = rev_next.data[e];
                    if (state[v] == 1) {
                        state[v] = 2;
                        dfs_node[dfs_len] = v;
                        dfs_edge[dfs_len] = rev_head[v];
                        dfs_len++;
                    }
                } else {
                    dfs_len--;
                    comp[comp_len++] = u;
                }
            }
            if (comp_len > 1) {
                for (j = 0; j < comp_len; j++) {
                    if (comp[j] < n_fns)
                        FN_SET_FLAG(&ir_unit.fn_sigs.data[comp[j]], FN_FL_RECURSIVE);
                }
            } else if (comp_len == 1) {
                size_t u = comp[0];
                if (u < n_fns) {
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
        const FnSig *sig = &ir_unit.fn_sigs.data[f];
        if (!FN_FLAG(sig, FN_FL_EXTERN) && !FN_FLAG(sig, FN_FL_IMPORT) &&
            FN_FLAG(sig, FN_FL_DEFINED) && !ir_unit.fn_irs.data[f].is_code) {
            size_t ilen = ir_unit.fn_irs.data[f].ir_len;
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
            const FnSig *sig = &ir_unit.fn_sigs.data[f];
            FnIR *w = &ir_unit.fn_irs.data[f];
            size_t i;
            if (FN_FLAG(sig, FN_FL_EXTERN) || FN_FLAG(sig, FN_FL_IMPORT) ||
                !FN_FLAG(sig, FN_FL_DEFINED) || w->is_code)
                continue;
            fn_compact[f] = !FN_FLAG(sig, FN_FL_HOT);
            if (FN_FLAG(sig, FN_FL_HOT)) {
                native_budget = (est[f] < native_budget) ? (native_budget - est[f]) : 0;
            }
            if (FN_FLAG(sig, FN_FL_RECURSIVE))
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
        }
        for (pass = 0; pass < 2; pass++) {
            for (f = 0; f < ir_unit.fn_sigs.len; f++) {
                const FnSig *sig = &ir_unit.fn_sigs.data[f];
                FnIR *w = &ir_unit.fn_irs.data[f];
                size_t i;
                if (FN_FLAG(sig, FN_FL_EXTERN) || FN_FLAG(sig, FN_FL_IMPORT) ||
                    !FN_FLAG(sig, FN_FL_DEFINED) || w->is_code || heat[f] == 0)
                    continue;
                for (i = 0; i < w->ir_len; i++) {
                    const IrInstr *ins = &FN_IR_PTR(w)[i];
                    if (ins->kind == IR_CALL && heat[ins->u.fn_idx] < heat[f]) {
                        heat[ins->u.fn_idx] += heat[f] / 2;
                    }
                }
            }
        }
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

static void ensure_rt_bss_allocs(void) {
    if (be->alloc_rt_bss)
        be->alloc_rt_bss();
}

static void ensure_rt_heap_alloc(const IrUnit *all_units, size_t num_units) {
    size_t u;
    for (u = 0; u < num_units; u++) {
        if (all_units[u].cb.has_rt_init_relocs) {
            (void)cb_heap_ptr_off(be->word_bytes);
            return;
        }
    }
}

void emit_unit(u16 uid, const IrUnit *all_units, size_t num_units, FILE *i4o_fp) {
    IrUnit *out = &ir_unit;
    size_t f, n_fns = ir_unit.fn_sigs.len;
    size_t total_fwd_len = 0;
    int pass;
    Bool *fn_compact = NULL;
#if IR4_TARGET_6502 || IR4_TARGET_EZ80
    int saved_compact = get_be_compact();
#endif
    (void)num_units;

    cur_emit_uid = uid;
    memset(&out->cb, 0, sizeof(out->cb));
    out->fwd_calls = NULL;
    out->fwd_calls_len = 0;
    for (f = 0; f < n_fns; f++) {
        FnSig *s = &ir_unit.fn_sigs.data[f];
        s->sec_id = CB_NO_SEC;
        s->bank = 0;
    }

    compute_unit_recursion(uid, all_units);

    ensure_rt_bss_allocs();

#if IR4_TARGET_6502 || IR4_TARGET_EZ80
    if (!cb_is_banked() && saved_compact == 2 && n_fns > 0) {
        fn_compact = select_compact_fns();
    }
#endif

    cb_begin_unit_emit(i4o_fp);
    {
        u8 def_reg = CB_DATA_BSS;
#if IR4_TARGET_6502
        if (be == &be_6502)
            def_reg = CB_DATA_RT_BSS;
#endif
#if IR4_TARGET_EZ80
        if (be == &be_ez80)
            def_reg = CB_DATA_RT_BSS;
#endif
        cb_set_data_default(uid, def_reg);
    }
    fwd_calls.len = 0;

    for (pass = 0; pass < 2; pass++) {
        for (f = 0; f < n_fns; f++) {
            FnSig *sig = &ir_unit.fn_sigs.data[f];
            const FnIR *w = &ir_unit.fn_irs.data[f];
            if (FN_FLAG(sig, FN_FL_EXTERN) || FN_FLAG(sig, FN_FL_IMPORT) ||
                !FN_FLAG(sig, FN_FL_DEFINED))
                continue;
            if ((w->is_code ? 0 : 1) != pass)
                continue;
#if IR4_TARGET_6502 || IR4_TARGET_EZ80
            if (cb_is_banked()) {
                set_be_compact(0);
            } else if (FN_FLAG(sig, FN_FL_HOT)) {
                set_be_compact(0);
            } else if (fn_compact) {
                set_be_compact(fn_compact[f] ? 1 : 0);
            } else if (saved_compact == 2) {
                set_be_compact(0);
            }
#endif
            if (w->is_code)
                FN_SET_FLAG(sig, FN_FL_IS_CODE);
            fwd_calls.len = 0;
            sig->sec_id = emit_fn(f);
            cb_flush_unit_sec(sig->sec_id, fwd_calls.data, sizeof(UnitFwdCall),
                              (u32)fwd_calls.len);
            total_fwd_len += fwd_calls.len;
            fwd_calls.len = 0;
        }
    }

#if IR4_TARGET_6502 || IR4_TARGET_EZ80
    set_be_compact(saved_compact);
#endif
    free(fn_compact);
#if IR4_HAS_STACK_BE
    free(ir_addr.data);
    ir_addr.data = NULL;
    ir_addr.len = 0;
    ir_addr.cap = 0;
    free(br_tgt.data);
    br_tgt.data = NULL;
    br_tgt.len = 0;
    br_tgt.cap = 0;
#endif

    free(fwd_calls.data);
    fwd_calls.data = NULL;
    fwd_calls.len = 0;
    fwd_calls.cap = 0;
    out->fwd_calls = NULL;
    out->fwd_calls_len = total_fwd_len;
    cb_end_unit_emit(&out->cb);
    cb_set_data_default(0, CB_DATA_INIT);
}

static void read_unit_sec_fwd(const CbUnitCode *uc, u32 sec_id, UnitFwdCallVec *out) {
    const CbCodeSec *s = &uc->secs[sec_id];
    size_t i;
    out->len = 0;
    if (s->fwd_len == 0)
        return;
    VEC_ENSURE(*out, s->fwd_len);
    cb_read_unit_sec_tail(uc, sec_id, s->len + (size_t)s->relocs_len * sizeof(CbReloc), out->data,
                          (size_t)s->fwd_len * sizeof(UnitFwdCall));
    out->len = s->fwd_len;
    if (uc->unit_remap) {
        for (i = 0; i < out->len; i++) {
            if (out->data[i].target_unit < uc->unit_remap_len)
                out->data[i].target_unit = uc->unit_remap[out->data[i].target_unit];
        }
    }
}

static void resolve_import_ref(const IrUnit *all_units, size_t num_units, u16 u, u32 f,
                               u16 *out_u, u32 *out_f) {
    const FnSig *s;
    if ((size_t)u >= num_units || (size_t)f >= all_units[u].fn_sigs.len)
        ir4_die("corrupt .i4o function reference");
    s = &all_units[u].fn_sigs.data[f];
    if (FN_FLAG(s, FN_FL_IMPORT)) {
        u16 iu = s->import_unit;
        u32 ifn = s->import_idx;
        if ((size_t)iu >= num_units || (size_t)ifn >= all_units[iu].fn_sigs.len)
            ir4_die("corrupt .i4o import reference");
        *out_u = iu;
        *out_f = ifn;
    } else {
        *out_u = u;
        *out_f = f;
    }
}

static void load_unit_secs(IrUnit *all_units, size_t num_units) {
    size_t u;
    for (u = 0; u < num_units; u++) {
        if (i4o_load_unit_secs(&all_units[u].cb) != 0)
            ir4_die("cannot load unit secs from .i4o");
    }
}

static void link_live_unit_data(IrUnit *all_units, size_t num_units, u8 **sec_alive,
                                const u8 *unit_data_live) {
    size_t u, c;
    u16 hmask = 0, hid;

    for (u = 0; u < num_units; u++) {
        const CbUnitCode *uc = &all_units[u].cb;
        for (c = 0; c < uc->secs_len; c++) {
            if (sec_alive[u][c])
                hmask |= uc->secs[c].helpers_mask;
        }
    }
    for (hid = 0; hid < CB_MAX_HELPERS; hid++) {
        if (hmask & (u16)(1U << hid))
            cb_require_helper(hid);
    }

    ensure_rt_heap_alloc(all_units, num_units);
    ensure_rt_bss_allocs();
    cb_begin_data_link(num_units);
    for (u = 0; u < num_units; u++) {
        CbUnitCode *uc = &all_units[u].cb;
        if (!unit_data_live[u])
            continue;
        if (uc->code_path && i4o_load_unit_data(uc) != 0)
            ir4_die("cannot load unit data from .i4o");
        cb_link_unit_init((u16)u, uc);
        if (uc->code_path) {
            free(uc->init_data);
            uc->init_data = NULL;
        }
    }
    cb_link_rt_data();
    for (u = 0; u < num_units; u++) {
        if (unit_data_live[u])
            cb_link_unit_bss((u16)u, &all_units[u].cb);
    }
    for (u = 0; u < num_units; u++) {
        CbUnitCode *uc = &all_units[u].cb;
        if (!unit_data_live[u])
            continue;
        cb_link_unit_init_relocs((u16)u, uc);
        if (uc->code_path) {
            free(uc->data_init_relocs);
            uc->data_init_relocs = NULL;
        }
    }
    cb_finalize_data_link();
}

static void resolve_fwd_imports(IrUnit *all_units, size_t num_units) {
    size_t u, f;

    for (u = 0; u < num_units; u++) {
        for (f = 0; f < all_units[u].fn_sigs.len; f++) {
            FnSig *s = &all_units[u].fn_sigs.data[f];
            const char *nm;
            size_t du, df;
            if (FN_FLAG(s, FN_FL_DEFINED) || FN_FLAG(s, FN_FL_IMPORT) ||
                FN_FLAG(s, FN_FL_EXTERN) || !s->name_off)
                continue;
            nm = (const char *)(all_units[u].str_pool.data + s->name_off);
            for (du = 0; du < num_units; du++) {
                for (df = 0; df < all_units[du].fn_sigs.len; df++) {
                    FnSig *ds = &all_units[du].fn_sigs.data[df];
                    if (FN_FLAG(ds, FN_FL_DEFINED) && !FN_FLAG(ds, FN_FL_IMPORT) && ds->name_off &&
                        strcmp(nm, (const char *)(all_units[du].str_pool.data + ds->name_off)) == 0) {
                        s->flags |= FN_FL_IMPORT;
                        s->import_unit = (u16)du;
                        s->import_idx = (u32)df;
                        if (FN_FLAG(s, FN_FL_ADDR_TAKEN))
                            FN_SET_FLAG(ds, FN_FL_ADDR_TAKEN);
                        du = num_units;
                        break;
                    }
                }
            }
        }
    }
}

static int find_unit_fn(IrUnit *all_units, size_t num_units, const char *name,
                        u16 *out_u, u32 *out_f) {
    size_t u, f;
    for (u = 0; u < num_units; u++) {
        const IrUnit *uu = &all_units[u];
        for (f = 0; f < uu->fn_sigs.len; f++) {
            const FnSig *s = &uu->fn_sigs.data[f];
            if (FN_FLAG(s, FN_FL_IMPORT) || FN_FLAG(s, FN_FL_EXTERN) || !s->name_off)
                continue;
            if (strcmp((const char *)(uu->str_pool.data + s->name_off), name) == 0) {
                *out_u = (u16)u;
                *out_f = (u32)f;
                return 1;
            }
        }
    }
    return 0;
}

static void mark_live_functions(IrUnit *all_units, size_t num_units, int main_idx,
                                u8 **alive, u8 **sec_alive, u8 *unit_data_live,
                                UnitFwdCallVec *sec_fwd) {
    UnitFnRefVec q;
    u16 *dq = (u16 *)vec_calloc(num_units > 0 ? num_units : 1, sizeof(u16));
    size_t qh = 0, dqh = 0, dqt = 0, u, f, c;
    u16 seen_helpers = 0;

    q.data = NULL;
    q.len = 0;
    q.cap = 0;

    if (main_idx >= 0) {
        if ((size_t)main_idx >= all_units[0].fn_sigs.len)
            ir4_die("main function index out of bounds");
        alive[0][main_idx] = 1;
        {
            UnitFnRef *r = VEC_ADD(q);
            r->unit_id = 0;
            r->fn_idx = (u32)main_idx;
        }
        for (u = 0; u < num_units; u++) {
            for (f = 0; f < all_units[u].fn_sigs.len; f++) {
                const FnSig *s = &all_units[u].fn_sigs.data[f];
                const char *nm;
                if (FN_FLAG(s, FN_FL_IMPORT) || FN_FLAG(s, FN_FL_EXTERN) || !s->name_off)
                    continue;
                nm = (const char *)(all_units[u].str_pool.data + s->name_off);
                if ((strcmp(nm, "__ami_get_a5") == 0 || strcmp(nm, "__ami_exit_stub") == 0 ||
                     (cb_is_banked() && (strcmp(nm, "__rt_bank_call") == 0 ||
                                         strcmp(nm, "__rt_map_code_bank") == 0))) &&
                    !alive[u][f]) {
                    UnitFnRef *r = VEC_ADD(q);
                    alive[u][f] = 1;
                    r->unit_id = (u16)u;
                    r->fn_idx = (u32)f;
                }
            }
        }
    } else {
        for (u = 0; u < num_units; u++) {
            if (!unit_data_live[u]) {
                unit_data_live[u] = 1;
                dq[dqt++] = (u16)u;
            }
            for (f = 0; f < all_units[u].fn_sigs.len; f++) {
                const FnSig *s = &all_units[u].fn_sigs.data[f];
                if (!FN_FLAG(s, FN_FL_EXTERN) && !FN_FLAG(s, FN_FL_IMPORT) &&
                    FN_FLAG(s, FN_FL_DEFINED)) {
                    UnitFnRef *r = VEC_ADD(q);
                    alive[u][f] = 1;
                    r->unit_id = (u16)u;
                    r->fn_idx = (u32)f;
                }
            }
        }
    }

    while (qh < q.len || dqh < dqt) {
        while (qh < q.len) {
            UnitFnRef cur = q.data[qh++];
            const IrUnit *cu = &all_units[cur.unit_id];
            const FnSig *csig = &cu->fn_sigs.data[cur.fn_idx];
            const CbReloc *rarr;
            size_t rlen = 0, ri;
            u32 sec;
            if (FN_FLAG(csig, FN_FL_EXTERN))
                continue;
            if (!FN_FLAG(csig, FN_FL_DEFINED))
                ir4_die("called 'fwd' function was never defined");
            sec = csig->sec_id;
            if (sec == CB_NO_SEC)
                continue;
            if ((size_t)sec >= cu->cb.secs_len)
                ir4_die("corrupt .i4o section index");
            sec_alive[cur.unit_id][sec] = 1;
            if (be->helper_fn_name && cu->cb.secs[sec].helpers_mask) {
                u16 hm = cu->cb.secs[sec].helpers_mask & (u16)~seen_helpers;
                u16 hid;
                seen_helpers |= hm;
                for (hid = 0; hm != 0 && hid < CB_MAX_HELPERS; hid++) {
                    if (hm & (u16)(1U << hid)) {
                        const char *hname = be->helper_fn_name(hid);
                        u16 hu;
                        u32 hf;
                        hm &= (u16)~(1U << hid);
                        if (hname && find_unit_fn(all_units, num_units, hname, &hu, &hf) &&
                            !alive[hu][hf]) {
                            UnitFnRef *nr = VEC_ADD(q);
                            alive[hu][hf] = 1;
                            nr->unit_id = hu;
                            nr->fn_idx = hf;
                        }
                    }
                }
            }
            rarr = cb_read_unit_sec_relocs(&cu->cb, sec, &rlen);
            for (ri = 0; ri < rlen; ri++) {
                const CbReloc *r = &rarr[ri];
                if (r->kind == CB_REL_DATA &&
                    (r->u.data.target_region == CB_DATA_INIT ||
                     r->u.data.target_region == CB_DATA_BSS) &&
                    (size_t)r->u.data.target_unit < num_units &&
                    !unit_data_live[r->u.data.target_unit]) {
                    unit_data_live[r->u.data.target_unit] = 1;
                    dq[dqt++] = r->u.data.target_unit;
                }
            }
            read_unit_sec_fwd(&cu->cb, sec, sec_fwd);
            for (c = 0; c < sec_fwd->len; c++) {
                const UnitFwdCall *fc = &sec_fwd->data[c];
                u16 tu;
                u32 tf;
                resolve_import_ref(all_units, num_units, fc->target_unit, fc->target_fn, &tu, &tf);
                if (!alive[tu][tf]) {
                    UnitFnRef *nr = VEC_ADD(q);
                    alive[tu][tf] = 1;
                    nr->unit_id = tu;
                    nr->fn_idx = tf;
                }
            }
        }
        while (dqh < dqt) {
            u16 du = dq[dqh++];
            CbUnitCode *duc = &all_units[du].cb;
            size_t di;
            if (duc->code_path && i4o_load_unit_data(duc) != 0)
                ir4_die("cannot load unit data from .i4o");
            for (di = 0; di < duc->data_init_relocs_len; di++) {
                const CbDataInitReloc *dr = &duc->data_init_relocs[di];
                if (dr->is_code) {
                    u16 tu;
                    u32 tf;
                    resolve_import_ref(all_units, num_units, du, (u32)dr->target_val, &tu, &tf);
                    if (!alive[tu][tf]) {
                        UnitFnRef *nr = VEC_ADD(q);
                        alive[tu][tf] = 1;
                        nr->unit_id = tu;
                        nr->fn_idx = tf;
                    }
                } else if ((dr->target_region == CB_DATA_INIT ||
                            dr->target_region == CB_DATA_BSS) &&
                           (size_t)dr->target_unit < num_units &&
                           !unit_data_live[dr->target_unit]) {
                    unit_data_live[dr->target_unit] = 1;
                    dq[dqt++] = dr->target_unit;
                }
            }
        }
    }
    free(dq);
    free(q.data);
}

#if IR4_HAS_BANK_BE
#define IR4_BANK_VENEER_BYTES 6

typedef struct {
    u16 target_unit;
    u32 target_fn;
    size_t veneer_addr;
    size_t patch_pc;
} BankVeneer;

VEC_OF(BankVeneerVec, BankVeneer);

static size_t uf_find_fn(size_t *parent, size_t x) {
    size_t r = x;
    while (parent[r] != r)
        r = parent[r];
    while (parent[x] != r) {
        size_t nxt = parent[x];
        parent[x] = r;
        x = nxt;
    }
    return r;
}

static void build_raw_fn_components(IrUnit *all_units, size_t num_units, u8 **alive,
                                    const size_t *base, size_t alloc_fns, UnitFwdCallVec *sec_fwd,
                                    size_t *comp_parent, size_t *comp_head, size_t *comp_next) {
    size_t *comp_tail = (size_t *)malloc(alloc_fns * sizeof(size_t));
    size_t i, u, f, c;
    int changed;

    if (!comp_tail)
        ir4_die("out of memory in build_raw_fn_components");
    do {
        changed = 0;
        for (u = 0; u < num_units; u++) {
            const CbUnitCode *uc = &all_units[u].cb;
            for (f = 0; f < all_units[u].fn_sigs.len; f++) {
                const FnSig *s = &all_units[u].fn_sigs.data[f];
                if (!alive[u][f] || s->sec_id == CB_NO_SEC || s->bank != 0 ||
                    uc->secs[s->sec_id].fwd_len == 0)
                    continue;
                read_unit_sec_fwd(uc, s->sec_id, sec_fwd);
                for (c = 0; c < sec_fwd->len; c++) {
                    const UnitFwdCall *fc = &sec_fwd->data[c];
                    u16 tu;
                    u32 tf;
                    FnSig *ts;
                    if (fc->is_fn_ptr != FWD_RAW_FN)
                        continue;
                    resolve_import_ref(all_units, num_units, fc->target_unit, fc->target_fn, &tu,
                                       &tf);
                    ts = &all_units[tu].fn_sigs.data[tf];
                    if (ts->bank == 0xFFFFU) {
                        if (FN_FLAG(s, FN_FL_PINNED))
                            ir4_die("pinned 'code' block cannot reference non-pinned function");
                        ts->bank = 0;
                        changed = 1;
                    }
                }
            }
        }
    } while (changed);

    for (i = 0; i < alloc_fns; i++) {
        comp_parent[i] = i;
        comp_head[i] = (size_t)-1;
        comp_tail[i] = (size_t)-1;
        comp_next[i] = (size_t)-1;
    }
    for (u = 0; u < num_units; u++) {
        const CbUnitCode *uc = &all_units[u].cb;
        for (f = 0; f < all_units[u].fn_sigs.len; f++) {
            const FnSig *s = &all_units[u].fn_sigs.data[f];
            if (s->bank != 0xFFFFU || uc->secs[s->sec_id].fwd_len == 0)
                continue;
            read_unit_sec_fwd(uc, s->sec_id, sec_fwd);
            for (c = 0; c < sec_fwd->len; c++) {
                const UnitFwdCall *fc = &sec_fwd->data[c];
                u16 tu;
                u32 tf;
                if (fc->is_fn_ptr != FWD_RAW_FN)
                    continue;
                resolve_import_ref(all_units, num_units, fc->target_unit, fc->target_fn, &tu, &tf);
                if (all_units[tu].fn_sigs.data[tf].bank == 0xFFFFU) {
                    size_t ra = uf_find_fn(comp_parent, base[u] + f);
                    size_t rb = uf_find_fn(comp_parent, base[tu] + tf);
                    if (ra != rb)
                        comp_parent[rb] = ra;
                }
            }
        }
    }
    for (u = num_units; u-- > 0;) {
        for (f = 0; f < all_units[u].fn_sigs.len; f++) {
            if (all_units[u].fn_sigs.data[f].bank == 0xFFFFU) {
                size_t gid = base[u] + f;
                size_t root = uf_find_fn(comp_parent, gid);
                if (comp_head[root] == (size_t)-1)
                    comp_head[root] = gid;
                else
                    comp_next[comp_tail[root]] = gid;
                comp_tail[root] = gid;
            }
        }
    }
    free(comp_tail);
}

static u16 assign_live_code_banks(IrUnit *all_units, size_t num_units, int main_idx, u8 **alive,
                                  UnitFwdCallVec *sec_fwd, size_t **out_fn_base) {
    size_t *base;
    size_t *comp_parent, *comp_head, *comp_next;
    u16 *gid_u;
    u32 *gid_f;
    u16 *bank_stamp;
    u32 *fn_stamp;
    size_t total_fns, alloc_fns, u, f, c, cur_bytes = 0, bank_size;
    u32 cur_tag = 0;
    u16 cur_bank = 1;

    *out_fn_base = NULL;
    if (!cb_is_banked() || !be->emit_bank_veneer)
        return 0;

    base = (size_t *)malloc((num_units + 1) * sizeof(size_t));
    if (!base)
        ir4_die("out of memory in assign_live_code_banks");
    base[0] = 0;
    for (u = 0; u < num_units; u++)
        base[u + 1] = base[u] + all_units[u].fn_sigs.len;
    total_fns = base[num_units];
    alloc_fns = total_fns > 0 ? total_fns : 1;

    gid_u = (u16 *)vec_calloc(alloc_fns, sizeof(u16));
    gid_f = (u32 *)vec_calloc(alloc_fns, sizeof(u32));

    for (u = 0; u < num_units; u++) {
        for (f = 0; f < all_units[u].fn_sigs.len; f++) {
            FnSig *s = &all_units[u].fn_sigs.data[f];
            size_t gid = base[u] + f;
            gid_u[gid] = (u16)u;
            gid_f[gid] = (u32)f;
            s->bank = (!alive[u][f] || FN_FLAG(s, FN_FL_EXTERN) || FN_FLAG(s, FN_FL_IMPORT) ||
                       s->sec_id == CB_NO_SEC ||
                       (!(be->flags & BE_FL_BANK_MAIN) && main_idx >= 0 && u == 0 &&
                        (int)f == main_idx) ||
                       FN_FLAG(s, FN_FL_PINNED))
                          ? 0
                          : 0xFFFFU;
        }
    }

    comp_parent = (size_t *)malloc(alloc_fns * sizeof(size_t));
    comp_head = (size_t *)malloc(alloc_fns * sizeof(size_t));
    comp_next = (size_t *)malloc(alloc_fns * sizeof(size_t));
    if (!comp_parent || !comp_head || !comp_next)
        ir4_die("out of memory in assign_live_code_banks");
    build_raw_fn_components(all_units, num_units, alive, base, alloc_fns, sec_fwd, comp_parent,
                            comp_head, comp_next);

    bank_stamp = (u16 *)vec_calloc(alloc_fns, sizeof(u16));
    fn_stamp = (u32 *)vec_calloc(alloc_fns, sizeof(u32));
    bank_size = cb_bank_size();

    for (u = num_units; u-- > 0;) {
        for (f = 0; f < all_units[u].fn_sigs.len; f++) {
            FnSig *s = &all_units[u].fn_sigs.data[f];
            size_t root, m, slen = 0, new_v = 0, reclaim = 0;
            int attempt;
            if (s->bank != 0xFFFFU)
                continue;
            root = uf_find_fn(comp_parent, base[u] + f);
            for (m = comp_head[root]; m != (size_t)-1; m = comp_next[m]) {
                u16 mu = gid_u[m];
                u32 mf = gid_f[m];
                slen += all_units[mu].cb.secs[all_units[mu].fn_sigs.data[mf].sec_id].len;
            }
            if (slen > bank_size) {
                char msg[160];
                const char *fnm = (const char *)(all_units[u].str_pool.data + s->name_off);
                sprintf(msg, "function '%.64s' (%lu bytes) exceeds code bank size (%lu bytes)",
                        fnm, (unsigned long)slen, (unsigned long)bank_size);
                ir4_die(msg);
            }

            for (attempt = 0; attempt < 2; attempt++) {
                cur_tag++;
                new_v = 0;
                reclaim = 0;
                for (m = comp_head[root]; m != (size_t)-1; m = comp_next[m]) {
                    u16 mu = gid_u[m];
                    u32 mf = gid_f[m];
                    const FnSig *ms = &all_units[mu].fn_sigs.data[mf];
                    if (bank_stamp[m] == cur_bank)
                        reclaim += IR4_BANK_VENEER_BYTES;
                    if (all_units[mu].cb.secs[ms->sec_id].fwd_len == 0)
                        continue;
                    read_unit_sec_fwd(&all_units[mu].cb, ms->sec_id, sec_fwd);
                    for (c = 0; c < sec_fwd->len; c++) {
                        const UnitFwdCall *fc = &sec_fwd->data[c];
                        u16 tu, tb;
                        u32 tf;
                        size_t tid;
                        if (fc->is_fn_ptr != FWD_CALL)
                            continue;
                        resolve_import_ref(all_units, num_units, fc->target_unit, fc->target_fn,
                                           &tu, &tf);
                        tid = base[tu] + tf;
                        if (uf_find_fn(comp_parent, tid) == root)
                            continue;
                        tb = all_units[tu].fn_sigs.data[tf].bank;
                        if (tb != 0 && tb != cur_bank && bank_stamp[tid] != cur_bank &&
                            fn_stamp[tid] != cur_tag) {
                            fn_stamp[tid] = cur_tag;
                            new_v++;
                        }
                    }
                }
                if (attempt == 1 || cur_bytes == 0 ||
                    cur_bytes + slen + new_v * IR4_BANK_VENEER_BYTES <= bank_size + reclaim)
                    break;
                if (cur_bank >= 0xFFFEU)
                    ir4_die("code bank limit exceeded");
                cur_bank++;
                cur_bytes = 0;
            }
            for (m = comp_head[root]; m != (size_t)-1; m = comp_next[m])
                all_units[gid_u[m]].fn_sigs.data[gid_f[m]].bank = cur_bank;
            cur_bytes = cur_bytes + slen + new_v * IR4_BANK_VENEER_BYTES - reclaim;
            for (m = comp_head[root]; m != (size_t)-1; m = comp_next[m]) {
                u16 mu = gid_u[m];
                u32 mf = gid_f[m];
                const FnSig *ms = &all_units[mu].fn_sigs.data[mf];
                if (all_units[mu].cb.secs[ms->sec_id].fwd_len == 0)
                    continue;
                read_unit_sec_fwd(&all_units[mu].cb, ms->sec_id, sec_fwd);
                for (c = 0; c < sec_fwd->len; c++) {
                    const UnitFwdCall *fc = &sec_fwd->data[c];
                    u16 tu, tb;
                    u32 tf;
                    if (fc->is_fn_ptr != FWD_CALL)
                        continue;
                    resolve_import_ref(all_units, num_units, fc->target_unit, fc->target_fn, &tu,
                                       &tf);
                    tb = all_units[tu].fn_sigs.data[tf].bank;
                    if (tb != 0 && tb != cur_bank)
                        bank_stamp[base[tu] + tf] = cur_bank;
                }
            }
        }
    }

    free(comp_next);
    free(comp_head);
    free(comp_parent);
    free(gid_f);
    free(gid_u);
    free(fn_stamp);
    free(bank_stamp);
    if (cur_bytes == 0) {
        free(base);
        return 0;
    }
    *out_fn_base = base;
    return cur_bank;
}

static void add_bank_veneer(BankVeneerVec *veneers, u16 *stamp, const size_t *base,
                            const IrUnit *all_units, u16 b, u16 tu, u32 tf) {
    u16 tb = all_units[tu].fn_sigs.data[tf].bank;
    size_t tid = base[tu] + tf;
    if (tb != 0 && tb != b && stamp[tid] != (u16)(b + 1U)) {
        BankVeneer *v = VEC_ADD(*veneers);
        stamp[tid] = (u16)(b + 1U);
        v->target_unit = tu;
        v->target_fn = tf;
        v->veneer_addr = cb_cur_addr();
        v->patch_pc = be->emit_bank_veneer(tb);
    }
}

static void emit_veneers_for_bank(const IrUnit *all_units, size_t num_units, u16 b, u8 **alive,
                                  const size_t *fn_base, u16 *vstamp, UnitFwdCallVec *sec_fwd,
                                  BankVeneerVec *veneers, size_t *bank_vstart) {
    size_t u, f, c;
    bank_vstart[b] = veneers->len;
    for (u = num_units; u-- > 0;) {
        const CbUnitCode *uc = &all_units[u].cb;
        for (f = 0; f < all_units[u].fn_sigs.len; f++) {
            const FnSig *s = &all_units[u].fn_sigs.data[f];
            if (!alive[u][f] || s->sec_id == CB_NO_SEC || uc->secs[s->sec_id].fwd_len == 0)
                continue;
            if (b != 0 && s->bank != b)
                continue;
            read_unit_sec_fwd(uc, s->sec_id, sec_fwd);
            for (c = 0; c < sec_fwd->len; c++) {
                const UnitFwdCall *fc = &sec_fwd->data[c];
                u16 tu;
                u32 tf;
                if ((fc->is_fn_ptr == FWD_FN_PTR && b == 0 && be->addr_bytes < 3) ||
                    (fc->is_fn_ptr == FWD_CALL && s->bank == b)) {
                    resolve_import_ref(all_units, num_units, fc->target_unit, fc->target_fn, &tu,
                                       &tf);
                    add_bank_veneer(veneers, vstamp, fn_base, all_units, b, tu, tf);
                }
            }
        }
    }
    if (b == 0 && be->addr_bytes < 3) {
        for (c = 0; c < cb_data_init_reloc_count(); c++) {
            size_t po, tv;
            u8 ab;
            Bool is_c;
            cb_get_data_init_reloc(c, &po, &tv, &ab, &is_c);
            if (is_c) {
                u16 tu;
                u32 tf;
                resolve_import_ref(all_units, num_units, cb_get_data_init_reloc_unit(c), (u32)tv,
                                   &tu, &tf);
                add_bank_veneer(veneers, vstamp, fn_base, all_units, 0, tu, tf);
            }
        }
    }
    bank_vstart[b + 1] = veneers->len;
}

static size_t find_veneer_addr(const BankVeneerVec *veneers, const size_t *bank_vstart,
                               u16 caller_bank, u16 tu, u32 tf) {
    size_t vi;
    for (vi = bank_vstart[caller_bank]; vi < bank_vstart[caller_bank + 1]; vi++) {
        const BankVeneer *v = &veneers->data[vi];
        if (v->target_unit == tu && v->target_fn == tf)
            return v->veneer_addr;
    }
    ir4_die("missing bank call veneer");
    return 0;
}
#endif

static void layout_live_sections(IrUnit *all_units, size_t num_units, u16 max_bank,
                                 u8 **alive, u8 **sec_alive, u32 **sec_map
#if IR4_HAS_BANK_BE
                                 , const size_t *fn_base, UnitFwdCallVec *sec_fwd,
                                 BankVeneerVec *veneers, size_t *bank_vstart
#endif
                                 ) {
    u16 b;
    size_t u, f, c;
#if IR4_HAS_BANK_BE
    u16 *vstamp = bank_vstart
                      ? (u16 *)vec_calloc(fn_base[num_units] > 0 ? fn_base[num_units] : 1,
                                          sizeof(u16))
                      : NULL;
#endif

    cb_begin_link();
    for (u = 0; u < num_units; u++) {
        for (f = 0; f < all_units[u].fn_sigs.len; f++) {
            FnSig *s = &all_units[u].fn_sigs.data[f];
            if (!alive[u][f] && !FN_FLAG(s, FN_FL_EXTERN)) {
                s->addr = 0;
                FN_CLR_FLAG(s, FN_FL_HAS_ADDR);
            }
        }
    }
    for (b = 0; b <= max_bank; b++) {
        int pass;
        if (cb_is_banked() && b > 0)
            cb_begin_bank(b);
        for (pass = 0; pass < 2; pass++) {
            for (u = num_units; u-- > 0;) {
                for (f = 0; f < all_units[u].fn_sigs.len; f++) {
                    u32 old_sec, new_sec;
                    size_t final_addr = 0;
                    if (!alive[u][f] || all_units[u].fn_sigs.data[f].sec_id == CB_NO_SEC)
                        continue;
                    if (cb_is_banked() && all_units[u].fn_sigs.data[f].bank != b)
                        continue;
                    {
                        int is_code = FN_FLAG(&all_units[u].fn_sigs.data[f], FN_FL_IS_CODE);
                        if ((pass == 0 && !is_code) || (pass != 0 && is_code))
                            continue;
                    }
                    old_sec = all_units[u].fn_sigs.data[f].sec_id;
                    if (be->flags & BE_FL_BANK_64K) {
                        size_t slen = all_units[u].cb.secs[old_sec].len;
                        size_t cstart = cb_cur_addr();
                        if (slen > 0 && ((cstart >> 16) != ((cstart + slen - 1U) >> 16))) {
                            size_t pad = 0x10000UL - (cstart & 0xFFFFUL);
                            while (pad-- > 0)
                                cb_emit8(0);
                        }
                    }
                    new_sec = cb_append_unit_sec_bytes(&all_units[u].cb, old_sec, &final_addr);
                    sec_map[u][old_sec] = new_sec;
                    frontend_set_fn_addr((u16)u, (u32)f, final_addr);
                }
            }
        }
        if (b == 0 && be->emit_helpers) {
            u16 hmask = 0;
            u16 hid;
            for (u = 0; u < num_units; u++) {
                const CbUnitCode *uc = &all_units[u].cb;
                for (c = 0; c < uc->secs_len; c++) {
                    if (sec_alive[u][c])
                        hmask |= uc->secs[c].helpers_mask;
                }
            }
            for (hid = 0; hid < CB_MAX_HELPERS; hid++) {
                if (be->helper_fn_name && cb_helper_addr(hid) == 0) {
                    const char *hname = be->helper_fn_name(hid);
                    u16 hu;
                    u32 hf;
                    if (hname && find_unit_fn(all_units, num_units, hname, &hu, &hf) &&
                        alive[hu][hf] && all_units[hu].fn_sigs.data[hf].addr != 0) {
                        cb_set_helper_addr(hid, all_units[hu].fn_sigs.data[hf].addr);
                    }
                }
                if (hmask & (u16)(1U << hid))
                    cb_require_helper(hid);
            }
            be->emit_helpers();
        }
#if IR4_HAS_BANK_BE
        if (bank_vstart)
            emit_veneers_for_bank(all_units, num_units, b, alive, fn_base, vstamp, sec_fwd,
                                  veneers, bank_vstart);
#endif
    }
#if IR4_HAS_BANK_BE
    free(vstamp);
    if (bank_vstart) {
        size_t vi;
        for (vi = 0; vi < veneers->len; vi++) {
            const BankVeneer *v = &veneers->data[vi];
            cb_patch_globally16(v->patch_pc,
                                (u16)all_units[v->target_unit].fn_sigs.data[v->target_fn].addr);
        }
    }
#endif
    if (cb_is_banked())
        cb_end_banks();

    for (u = 0; u < num_units; u++) {
        free(all_units[u].cb.ext_names);
        all_units[u].cb.ext_names = NULL;
    }
    cb_flush();
    cb_patch_rel_data_relocs();
}

static void patch_link_relocs(IrUnit *all_units, size_t num_units, u8 **alive, u32 **sec_map,
                              UnitFwdCallVec *sec_fwd
#if IR4_HAS_BANK_BE
                              , const BankVeneerVec *veneers, const size_t *bank_vstart
#endif
                              ) {
    size_t u, c;

    ir4_status("Patching relocations...");
    for (u = 0; u < num_units; u++) {
        const CbUnitCode *uc = &all_units[u].cb;
        size_t f;
        for (f = 0; f < all_units[u].fn_sigs.len; f++) {
            const FnSig *csig = &all_units[u].fn_sigs.data[f];
            u32 old_sec = csig->sec_id;
            u32 new_sec;
            if (!alive[u][f] || old_sec == CB_NO_SEC)
                continue;
            new_sec = sec_map[u][old_sec];
            if (new_sec == CB_NO_SEC || uc->secs[old_sec].fwd_len == 0)
                continue;
            read_unit_sec_fwd(uc, old_sec, sec_fwd);
            for (c = 0; c < sec_fwd->len; c++) {
                const UnitFwdCall *fc = &sec_fwd->data[c];
                size_t abs_pc = cb_sec_pc(new_sec) + fc->call_pc;
                size_t abs_addr = cb_sec_addr(new_sec) + fc->call_addr;
                size_t target_addr;
                u16 tu;
                u32 tf;
                resolve_import_ref(all_units, num_units, fc->target_unit, fc->target_fn, &tu, &tf);
                target_addr = all_units[tu].fn_sigs.data[tf].addr;
#if IR4_HAS_BANK_BE
                if (bank_vstart) {
                    u16 tbank = all_units[tu].fn_sigs.data[tf].bank;
                    if (fc->is_fn_ptr == FWD_RAW_FN) {
                        if (tbank != 0 && tbank != csig->bank)
                            ir4_die("raw 'code' '&' target is in a different code bank");
                    } else if (fc->is_fn_ptr == FWD_FN_PTR && be->addr_bytes >= 3) {
                        target_addr |= ((size_t)tbank << 16);
                    } else {
                        u16 vbank = (fc->is_fn_ptr == FWD_FN_PTR) ? 0 : csig->bank;
                        if (tbank != 0 && tbank != vbank)
                            target_addr = find_veneer_addr(veneers, bank_vstart, vbank, tu, tf);
                    }
                }
#endif
                if (fc->is_fn_ptr == FWD_RAW_FN) {
                    if (be->addr_bytes == 3 && !(be->flags & BE_FL_CODE16))
                        cb_patch_globally24(abs_pc, (u32)target_addr);
                    else
                        cb_patch_globally16(abs_pc, (u16)target_addr);
                } else if (fc->is_fn_ptr == FWD_FN_PTR) {
                    be->patch_fn(abs_pc, abs_addr, target_addr);
                } else {
                    be->patch_call(abs_pc, abs_addr, target_addr);
                }
            }
        }
    }
    {
        size_t cur = 0;
        const CbReloc *r;
        while ((r = cb_next_reloc(CB_REL_HELPER, &cur)) != NULL) {
            size_t abs_pc = (r->sec_id == CB_NO_SEC) ? r->off : (cb_sec_pc(r->sec_id) + r->off);
            size_t abs_addr = (r->sec_id == CB_NO_SEC) ? r->off : (cb_sec_addr(r->sec_id) + r->off);
            size_t addr = cb_helper_addr(r->u.helper.helper_id);
            if (addr == 0)
                ir4_die("unemitted runtime helper");
            be->patch_call(abs_pc, abs_addr, addr + r->u.helper.entry_off);
        }
    }
    for (u = 0; u < num_units; u++) {
        const CbUnitCode *uc = &all_units[u].cb;
        for (c = 0; c < uc->secs_len; c++) {
            u32 new_sec = sec_map[u][c];
            size_t rlen = 0, ri;
            const CbReloc *rarr;
            if (new_sec == CB_NO_SEC || uc->secs[c].helpers_mask == 0)
                continue;
            rarr = cb_read_unit_sec_relocs(uc, (u32)c, &rlen);
            for (ri = 0; ri < rlen; ri++) {
                const CbReloc *r = &rarr[ri];
                size_t addr;
                if (r->kind != CB_REL_HELPER)
                    continue;
                addr = cb_helper_addr(r->u.helper.helper_id);
                if (addr == 0)
                    ir4_die("unemitted runtime helper");
                be->patch_call(cb_sec_pc(new_sec) + r->off, cb_sec_addr(new_sec) + r->off,
                               addr + r->u.helper.entry_off);
            }
        }
    }
    cb_flush();
    for (c = 0; c < cb_data_init_reloc_count(); c++) {
        size_t po, tv;
        u8 ab;
        Bool is_c;
        cb_get_data_init_reloc(c, &po, &tv, &ab, &is_c);
        if (is_c) {
            u16 tu;
            u32 tf;
            size_t target_addr;
            resolve_import_ref(all_units, num_units, cb_get_data_init_reloc_unit(c), (u32)tv, &tu,
                               &tf);
            target_addr = all_units[tu].fn_sigs.data[tf].addr;
#if IR4_HAS_BANK_BE
            if (bank_vstart && all_units[tu].fn_sigs.data[tf].bank != 0) {
                if (be->addr_bytes >= 3)
                    target_addr |= ((size_t)all_units[tu].fn_sigs.data[tf].bank << 16);
                else
                    target_addr = find_veneer_addr(veneers, bank_vstart, 0, tu, tf);
            }
#endif
            cb_patch_data_init_reloc(c, target_addr);
        }
    }
}

void link_program(IrUnit *all_units, size_t num_units, int main_idx) {
    u8 **alive = (u8 **)vec_calloc(num_units, sizeof(u8 *));
    u32 **sec_map = (u32 **)vec_calloc(num_units, sizeof(u32 *));
    u8 **sec_alive = (u8 **)vec_calloc(num_units > 0 ? num_units : 1, sizeof(u8 *));
    u8 *unit_data_live = (u8 *)vec_calloc(num_units > 0 ? num_units : 1, sizeof(u8));
    UnitFwdCallVec sec_fwd;
#if IR4_HAS_BANK_BE
    BankVeneerVec veneers;
    size_t *fn_base = NULL;
    size_t *bank_vstart = NULL;
#endif
    size_t u;
    u16 max_bank = 0;

    sec_fwd.data = NULL;
    sec_fwd.len = 0;
    sec_fwd.cap = 0;
#if IR4_HAS_BANK_BE
    veneers.data = NULL;
    veneers.len = 0;
    veneers.cap = 0;
#endif

    for (u = 0; u < num_units; u++) {
        size_t nf = all_units[u].fn_sigs.len;
        size_t ns = all_units[u].cb.secs_len;
        if (nf > 0)
            alive[u] = (u8 *)vec_calloc(nf, sizeof(u8));
        if (ns > 0) {
            size_t s;
            sec_map[u] = (u32 *)malloc(ns * sizeof(u32));
            sec_alive[u] = (u8 *)vec_calloc(ns, sizeof(u8));
            if (!sec_map[u])
                ir4_die("out of memory in link_program");
            for (s = 0; s < ns; s++)
                sec_map[u][s] = CB_NO_SEC;
        }
    }

    ir4_status("Linking sections...");
    load_unit_secs(all_units, num_units);
    resolve_fwd_imports(all_units, num_units);
    mark_live_functions(all_units, num_units, main_idx, alive, sec_alive, unit_data_live, &sec_fwd);
    link_live_unit_data(all_units, num_units, sec_alive, unit_data_live);
#if IR4_HAS_BANK_BE
    max_bank = assign_live_code_banks(all_units, num_units, main_idx, alive, &sec_fwd, &fn_base);
    if (max_bank > 0)
        bank_vstart = (size_t *)vec_calloc((size_t)max_bank + 2, sizeof(size_t));
    layout_live_sections(all_units, num_units, max_bank, alive, sec_alive, sec_map, fn_base,
                         &sec_fwd, &veneers, bank_vstart);
    patch_link_relocs(all_units, num_units, alive, sec_map, &sec_fwd, &veneers, bank_vstart);
    free(fn_base);
    free(bank_vstart);
    free(veneers.data);
#else
    layout_live_sections(all_units, num_units, max_bank, alive, sec_alive, sec_map);
    patch_link_relocs(all_units, num_units, alive, sec_map, &sec_fwd);
#endif

    free(unit_data_live);
    free(sec_fwd.data);
    for (u = 0; u < num_units; u++) {
        free(alive[u]);
        free(sec_map[u]);
        free(sec_alive[u]);
        free(all_units[u].fwd_calls);
        all_units[u].fwd_calls = NULL;
        all_units[u].fwd_calls_len = 0;
    }
    free(alive);
    free(sec_map);
    free(sec_alive);
}
