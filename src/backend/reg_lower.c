/* reg_lower.c - Shared depth-indexed register-stack lowering for RISC backends */
#include "backend/reg_lower.h"
#include "codebuf.h"
#include "frontend/internal.h"

typedef enum {
    VK_REG = 0,
    VK_CONST,
    VK_UCONST,
    VK_FCONST,
    VK_LOCAL,
    VK_DATA,
    VK_LADDR
} VKind;

typedef struct {
    StackType type;
    VKind kind;
    u8 data_region;
    u16 data_unit;
    union {
        i32 imm;
        u32 uimm;
        double fval;
        int slot;       /* local slot */
        size_t data_off; /* data offset */
    } u;
} VSlot;

typedef struct {
    size_t patch_offset;
    int target_ir;
} RegPendingBr;

typedef struct {
    size_t patch_offset;
    int idx;
    int count;
    int target_ir;
} RegPendingJtab;

VEC_OF(RegPendingBrVec, RegPendingBr);
VEC_OF(RegPendingJtabVec, RegPendingJtab);

#ifdef __IR4_16__
#define MAX_VSTACK 62
#else
#define MAX_VSTACK 254
#endif

#define SAVED_TYPE_BYTES ((MAX_VSTACK + 3) / 4)

typedef struct {
    u8 valid;
    u8 depth;
    u8 types[SAVED_TYPE_BYTES];
} SavedStack;

static void saved_set_type(SavedStack *ss, int idx, StackType ty) {
    int b = idx >> 2;
    u8 sh = (u8)((idx & 3) << 1);
    u8 v = (u8)(((unsigned)ty - 1U) & 3U);
    ss->types[b] = (u8)((ss->types[b] & (u8)~(3U << sh)) | (u8)(v << sh));
}

static StackType saved_get_type(const SavedStack *ss, int idx) {
    int b = idx >> 2;
    u8 sh = (u8)((idx & 3) << 1);
    return (StackType)(((ss->types[b] >> sh) & 3U) + 1U);
}

static SavedStack *s_saved = NULL;
static int s_saved_cap = 0;
static u16 *s_br_tgt = NULL;
static i16 *s_loop_delta = NULL;
static size_t *s_ir_addr = NULL;
static int s_ir_cap = 0;
static u8 *s_loc_addr_taken = NULL;
static u8 *s_loc_is_reg = NULL;
static u8 *s_loc_reg = NULL;
static i32 *s_loc_off = NULL;
static u32 *s_loc_weight = NULL;
static int s_loc_cap = 0;

static void ensure_ir_scratch(int need) {
    if (need > s_ir_cap) {
        int ncap = need + (need >> 2);
        if (ncap < 64)
            ncap = 64;
        free(s_br_tgt);
        free(s_loop_delta);
        free(s_ir_addr);
        s_br_tgt = (u16 *)malloc((size_t)ncap * sizeof(u16));
        s_loop_delta = (i16 *)malloc((size_t)ncap * sizeof(i16));
        s_ir_addr = (size_t *)malloc((size_t)ncap * sizeof(size_t));
        if (!s_br_tgt || !s_loop_delta || !s_ir_addr)
            ir4_die("out of memory in reg_lower");
        s_ir_cap = ncap;
    }
}

static void ensure_saved_scratch(int need) {
    if (need > s_saved_cap) {
        int ncap = need + (need >> 2);
        if (ncap < 16)
            ncap = 16;
        free(s_saved);
        s_saved = (SavedStack *)malloc((size_t)ncap * sizeof(SavedStack));
        if (!s_saved)
            ir4_die("out of memory in reg_lower");
        s_saved_cap = ncap;
    }
}

static void ensure_loc_scratch(int need) {
    if (need < 1)
        need = 1;
    if (need > s_loc_cap) {
        int ncap = need + (need >> 2);
        if (ncap < 16)
            ncap = 16;
        free(s_loc_addr_taken);
        free(s_loc_is_reg);
        free(s_loc_reg);
        free(s_loc_off);
        free(s_loc_weight);
        s_loc_addr_taken = (u8 *)malloc((size_t)ncap);
        s_loc_is_reg = (u8 *)malloc((size_t)ncap);
        s_loc_reg = (u8 *)malloc((size_t)ncap);
        s_loc_off = (i32 *)malloc((size_t)ncap * sizeof(i32));
        s_loc_weight = (u32 *)malloc((size_t)ncap * sizeof(u32));
        if (!s_loc_addr_taken || !s_loc_is_reg || !s_loc_reg || !s_loc_off || !s_loc_weight)
            ir4_die("out of memory in reg_lower");
        s_loc_cap = ncap;
    }
}

static void check_vstack_push(int depth) {
    if (depth >= MAX_VSTACK)
        ir4_die("expression stack depth exceeds register backend limit");
}

static StackType alu_result_type(IrOp op) {
    if (op >= OP_FADD && op <= OP_FNEG)
        return TY_F;
    if (op == OP_W2F || op == OP_I322F)
        return TY_F;
    if (op == OP_W2A || op == OP_AADD || op == OP_ASUB || op == OP_AADD32)
        return TY_A;
    if (op == OP_W2I32 || op == OP_U2I32 || op == OP_F2I32 ||
        (op >= OP_ADD32 && op <= OP_RSHR32))
        return TY_I32;
    if (op == OP_AFETCH)
        return TY_A;
    if (op == OP_FFETCH)
        return TY_F;
    if (op == OP_I32FETCH)
        return TY_I32;
    return TY_W;
}

static int op_arity(IrOp op) {
    if (op == OP_BCOPY)
        return 3;
    if (op == OP_INVERT || op == OP_INV32 || op == OP_FNEG ||
        op == OP_SEXT || op == OP_W2A || op == OP_A2W ||
        op == OP_W2F || op == OP_F2W || op == OP_I322F || op == OP_F2I32 ||
        op == OP_W2I32 || op == OP_U2I32 || op == OP_I322W ||
        (op >= OP_I8FETCH && op <= OP_I32FETCH &&
         op != OP_I8STORE && op != OP_I16STORE && op != OP_STORE &&
         op != OP_ASTORE && op != OP_FSTORE && op != OP_I32STORE))
        return 1;
    return 2;
}

static int is_mem_store(IrOp op) {
    switch (op) {
    case OP_I8STORE:
    case OP_I16STORE:
    case OP_STORE:
    case OP_ASTORE:
    case OP_FSTORE:
    case OP_I32STORE:
    case OP_SI8STORE:
    case OP_SI16STORE:
    case OP_SSTORE:
    case OP_SASTORE:
    case OP_SFSTORE:
        return 1;
    default:
        return 0;
    }
}

static int is_swapped_store(IrOp op) {
    return op >= OP_SI8STORE && op <= OP_SFSTORE;
}

static int is_mem_load(IrOp op) {
    switch (op) {
    case OP_I8FETCH:
    case OP_U8FETCH:
    case OP_I16FETCH:
    case OP_U16FETCH:
    case OP_FETCH:
    case OP_AFETCH:
    case OP_FFETCH:
    case OP_I32FETCH:
        return 1;
    default:
        return 0;
    }
}

static int is_fp_alu(IrOp op) {
    return (op >= OP_FADD && op <= OP_FNEG) ||
           (op >= OP_FEQ && op <= OP_FGE) ||
           op == OP_W2F || op == OP_F2W || op == OP_I322F || op == OP_F2I32;
}

static int is_divmod(IrOp op) {
    return op == OP_DIVMOD || op == OP_UDIVMOD || op == OP_DIVMOD32 || op == OP_UDIVMOD32;
}

static i32 mem_op_bytes(IrOp op) {
    switch (op) {
    case OP_I8FETCH:
    case OP_U8FETCH:
    case OP_I8STORE:
    case OP_SI8STORE:
        return 1;
    case OP_I16FETCH:
    case OP_U16FETCH:
    case OP_I16STORE:
    case OP_SI16STORE:
        return 2;
    default:
        return 4;
    }
}

typedef struct {
    const RegBackend *rbe;
    VSlot stk[MAX_VSTACK];
    int depth;
    u8 *loc_is_reg;
    u8 *loc_reg;
    i32 *loc_off;
    i32 local_bytes;
} RegState;

static const RegBank *bank_for(const RegBackend *rbe, StackType type) {
    if (type == TY_F && rbe->banks[RB_FP].enabled)
        return &rbe->banks[RB_FP];
    if (type == TY_A && rbe->banks[RB_ADDR].enabled)
        return &rbe->banks[RB_ADDR];
    return &rbe->banks[RB_GP];
}

static u8 scratch_for(const RegBackend *rbe, StackType type, u8 idx) {
    return bank_for(rbe, type)->scratch[idx];
}

static int slot_in_reg(const RegState *st, int idx, StackType type) {
    return idx < (int)bank_for(st->rbe, type)->num_stk_regs;
}

static u8 slot_reg(const RegState *st, int idx, StackType type) {
    return bank_for(st->rbe, type)->stk_regs[idx];
}

static i32 slot_spill_off(const RegState *st, int idx) {
    return st->local_bytes + (i32)((idx + 1) * (int)st->rbe->word_bytes);
}

static void store_to_slot(const RegState *st, int idx, u8 src_reg, StackType type) {
    if (slot_in_reg(st, idx, type)) {
        u8 dst = slot_reg(st, idx, type);
        if (dst != src_reg)
            st->rbe->mov_reg(dst, src_reg, type);
    } else {
        st->rbe->spill_store(src_reg, type, slot_spill_off(st, idx));
    }
}

static void load_from_slot(const RegState *st, int idx, u8 dst_reg, StackType type) {
    if (slot_in_reg(st, idx, type)) {
        u8 src = slot_reg(st, idx, type);
        if (src != dst_reg)
            st->rbe->mov_reg(dst_reg, src, type);
    } else {
        st->rbe->spill_load(dst_reg, type, slot_spill_off(st, idx));
    }
}

static void materialize_slot(RegState *st, int idx) {
    VSlot *v = &st->stk[idx];
    u8 dst;
    int in_reg = slot_in_reg(st, idx, v->type);

    if (v->kind == VK_REG)
        return;

    dst = in_reg ? slot_reg(st, idx, v->type) : scratch_for(st->rbe, v->type, 0);

    switch (v->kind) {
    case VK_CONST:
        if (v->type == TY_W && st->rbe->mov_imm_w && ir4_has_opt(IR4_OPT_ALU_IMM))
            st->rbe->mov_imm_w(dst, v->u.imm);
        else
            st->rbe->mov_imm(dst, v->u.imm);
        break;
    case VK_UCONST:
        st->rbe->mov_uimm32(dst, v->u.uimm);
        break;
    case VK_FCONST:
        st->rbe->mov_fconst(dst, v->u.fval);
        break;
    case VK_LOCAL:
        if (st->loc_is_reg[v->u.slot]) {
            if (dst != st->loc_reg[v->u.slot])
                st->rbe->mov_reg(dst, st->loc_reg[v->u.slot], v->type);
        } else {
            st->rbe->spill_load(dst, v->type, st->loc_off[v->u.slot]);
        }
        break;
    case VK_DATA:
        cb_set_data_target(v->data_unit, v->data_region);
        st->rbe->load_data_addr(dst, v->u.data_off);
        cb_reset_data_target();
        break;
    case VK_LADDR:
        st->rbe->local_addr(dst, st->loc_off[v->u.slot]);
        break;
    case VK_REG:
        break;
    }

    if (!in_reg)
        st->rbe->spill_store(dst, v->type, slot_spill_off(st, idx));

    v->kind = VK_REG;
}

static void flush_all(RegState *st) {
    int i;
    for (i = 0; i < st->depth; i++)
        materialize_slot(st, i);
}

static void flush_local_refs(RegState *st, int local_slot) {
    int i;
    for (i = 0; i < st->depth; i++) {
        if (st->stk[i].kind == VK_LOCAL && st->stk[i].u.slot == local_slot)
            materialize_slot(st, i);
    }
}

static u8 read_slot_to_reg(RegState *st, int idx, u8 fallback_reg) {
    const VSlot *v = &st->stk[idx];
    if (v->kind == VK_REG && slot_in_reg(st, idx, v->type))
        return slot_reg(st, idx, v->type);
    if (v->kind == VK_LOCAL && st->loc_is_reg[v->u.slot])
        return st->loc_reg[v->u.slot];
    if (v->kind == VK_REG) {
        st->rbe->spill_load(fallback_reg, v->type, slot_spill_off(st, idx));
        return fallback_reg;
    }
    if (v->kind == VK_CONST) {
        if (v->type == TY_W && st->rbe->mov_imm_w)
            st->rbe->mov_imm_w(fallback_reg, v->u.imm);
        else
            st->rbe->mov_imm(fallback_reg, v->u.imm);
        return fallback_reg;
    }
    if (v->kind == VK_UCONST) {
        st->rbe->mov_uimm32(fallback_reg, v->u.uimm);
        return fallback_reg;
    }
    if (v->kind == VK_FCONST) {
        st->rbe->mov_fconst(fallback_reg, v->u.fval);
        return fallback_reg;
    }
    if (v->kind == VK_LOCAL) {
        st->rbe->spill_load(fallback_reg, v->type, st->loc_off[v->u.slot]);
        return fallback_reg;
    }
    if (v->kind == VK_DATA) {
        cb_set_data_target(v->data_unit, v->data_region);
        st->rbe->load_data_addr(fallback_reg, v->u.data_off);
        cb_reset_data_target();
        return fallback_reg;
    }
    st->rbe->local_addr(fallback_reg, st->loc_off[v->u.slot]);
    return fallback_reg;
}

static u8 read_slot_typed(RegState *st, int idx, u8 scratch_idx) {
    return read_slot_to_reg(st, idx, scratch_for(st->rbe, st->stk[idx].type, scratch_idx));
}

static u8 dst_reg_for(const RegState *st, int idx, StackType type) {
    if (slot_in_reg(st, idx, type))
        return slot_reg(st, idx, type);
    return scratch_for(st->rbe, type, 0);
}

static void commit_dst(RegState *st, int idx, StackType type, u8 dst_reg) {
    st->stk[idx].type = type;
    st->stk[idx].kind = VK_REG;
    if (!slot_in_reg(st, idx, type))
        st->rbe->spill_store(dst_reg, type, slot_spill_off(st, idx));
}

static void save_live_below(RegState *st, int keep_below) {
    int i;
    for (i = 0; i < keep_below; i++) {
        materialize_slot(st, i);
        if (slot_in_reg(st, i, st->stk[i].type)) {
            st->rbe->spill_store(slot_reg(st, i, st->stk[i].type), st->stk[i].type,
                                 slot_spill_off(st, i));
        }
    }
}

static void restore_live_below(RegState *st, int keep_below) {
    int i;
    for (i = 0; i < keep_below; i++) {
        if (slot_in_reg(st, i, st->stk[i].type)) {
            st->rbe->spill_load(slot_reg(st, i, st->stk[i].type), st->stk[i].type,
                                slot_spill_off(st, i));
            st->stk[i].kind = VK_REG;
        }
    }
}

static void save_branch_state(SavedStack *saved, const u16 *br_tgt_map, int target_ir,
                              int ir_len, const RegState *st) {
    int i;
    u16 tid;
    SavedStack *ss;
    if (target_ir > ir_len)
        return;
    tid = br_tgt_map[target_ir];
    if (!tid)
        return;
    ss = &saved[tid - 1];
    ss->valid = 1;
    ss->depth = (u8)st->depth;
    for (i = 0; i < st->depth && i < MAX_VSTACK; i++)
        saved_set_type(ss, i, st->stk[i].type);
}

static u16 *prescan_fn(const RegBackend *rbe, const FnSig *sig, const FnIR *w,
                       const FnSigVec *fn_sigs, const IntVec *jtab_targets,
                       u8 *loc_addr_taken, u32 *loc_weight, int *out_max_depth,
                       int *out_spill_depth, int *out_tgt_cnt) {
    int i, ir_len = (int)w->ir_len;
    int depth = 0, spill_depth = 0;
    int max_depth = sig->out_cnt;
    int min_stk_regs = 16;
    int tgt_cnt = 0;
    StackType types[MAX_VSTACK];
    SavedStack *saved;
    u16 *br_tgt = s_br_tgt;
    i16 *loop_delta = s_loop_delta;
    int loop_depth = 0;
    int dead = 0;
    const IrInstr *ins;

    memset(br_tgt, 0, ((size_t)ir_len + 1) * sizeof(u16));
    memset(loop_delta, 0, ((size_t)ir_len + 1) * sizeof(i16));

    for (i = 0; i < RB_COUNT; i++) {
        if (rbe->banks[i].enabled && (int)rbe->banks[i].num_stk_regs < min_stk_regs)
            min_stk_regs = rbe->banks[i].num_stk_regs;
    }
    if ((int)sig->out_cnt > min_stk_regs && (int)sig->out_cnt > spill_depth)
        spill_depth = sig->out_cnt;

    for (i = 0, ins = FN_IR_PTR(w); i < ir_len; i++, ins++) {
        if (ins->kind == IR_LOCAL_OP && ins->u.loc.op == LOCAL_ADDR)
            loc_addr_taken[ins->u.loc.slot] = 1;
        if (ins->kind == IR_BR_BACK && ins->u.br.target <= i) {
            loop_delta[ins->u.br.target]++;
            loop_delta[i + 1]--;
        }
        if ((ins->kind == IR_BR_FWD || ins->kind == IR_BR_BACK) &&
            ins->u.br.target <= ir_len)
            br_tgt[ins->u.br.target] = 1;
        if (ins->kind == IR_JTAB) {
            int k;
            for (k = 0; k < ins->u.jtab.count; k++) {
                int t = jtab_targets->data[ins->u.jtab.start + k];
                if (t <= ir_len)
                    br_tgt[t] = 1;
            }
        }
    }
    for (i = 0; i <= ir_len; i++) {
        if (br_tgt[i]) {
            if (tgt_cnt >= 32766)
                ir4_die("too many branch targets in reg_lower");
            tgt_cnt++;
            br_tgt[i] = (u16)tgt_cnt;
        }
    }
    ensure_saved_scratch(tgt_cnt);
    saved = s_saved;
    for (i = 0; i < tgt_cnt; i++)
        saved[i].valid = 0;
    *out_tgt_cnt = tgt_cnt;

    for (i = 0, ins = FN_IR_PTR(w); i <= ir_len; i++, ins++) {
        u16 tid = br_tgt[i];
        loop_depth += (int)loop_delta[i];
        if (tid && saved[tid - 1].valid) {
            int k;
            const SavedStack *ss = &saved[tid - 1];
            depth = ss->depth;
            for (k = 0; k < depth; k++)
                types[k] = saved_get_type(ss, k);
            dead = 0;
        } else if (tid && dead) {
            depth = 0;
            dead = 0;
        }
        if (i == ir_len)
            break;
        if (dead)
            continue;
        if (tid && depth > spill_depth)
            spill_depth = depth;
        {
            switch (ins->kind) {
            case IR_FN_END:
                dead = 1;
                break;
            case IR_PUSH_W:
                check_vstack_push(depth);
                types[depth++] = TY_W;
                break;
            case IR_PUSH_A:
            case IR_PUSH_DATA:
            case IR_PUSH_HEAP_START:
            case IR_PUSH_FN:
                check_vstack_push(depth);
                types[depth++] = TY_A;
                break;
            case IR_PUSH_F:
                check_vstack_push(depth);
                types[depth++] = TY_F;
                break;
            case IR_PUSH_I32:
                check_vstack_push(depth);
                types[depth++] = TY_I32;
                break;
            case IR_LOCAL_OP:
                if (ins->u.loc.op == LOCAL_GET || ins->u.loc.op == LOCAL_SET) {
                    int sh = loop_depth > 0 ? (loop_depth > 4 ? 12 : loop_depth * 3) : 0;
                    u32 w_add = (u32)1 << sh;
                    int slot = ins->u.loc.slot;
                    if (loc_weight[slot] <= 0xFFFFFFFFU - w_add)
                        loc_weight[slot] += w_add;
                    else
                        loc_weight[slot] = 0xFFFFFFFFU;
                }
                if (ins->u.loc.op == LOCAL_GET) {
                    check_vstack_push(depth);
                    types[depth++] = ins->u.loc.type;
                } else if (ins->u.loc.op == LOCAL_ADDR) {
                    check_vstack_push(depth);
                    types[depth++] = TY_A;
                } else {
                    depth--;
                }
                break;
            case IR_STACK_OP:
                if (ins->u.stk.op == OP_DUP) {
                    check_vstack_push(depth);
                    types[depth] = types[depth - 1];
                    depth++;
                } else if (ins->u.stk.op == OP_DROP) {
                    depth--;
                } else if (ins->u.stk.op == OP_SWAP) {
                    StackType tmp = types[depth - 1];
                    types[depth - 1] = types[depth - 2];
                    types[depth - 2] = tmp;
                }
                break;
            case IR_ALU_OP:
                if (ins->u.op == OP_BCOPY) {
                    depth -= 3;
                } else if (is_mem_store(ins->u.op)) {
                    depth -= 2;
                } else if (is_divmod(ins->u.op)) {
                    StackType rty = alu_result_type(ins->u.op);
                    types[depth - 2] = rty;
                    types[depth - 1] = rty;
                } else {
                    int ar = op_arity(ins->u.op);
                    depth -= ar;
                    if (!rbe->banks[RB_FP].enabled && is_fp_alu(ins->u.op) && depth > spill_depth)
                        spill_depth = depth;
                    check_vstack_push(depth);
                    types[depth++] = alu_result_type(ins->u.op);
                }
                break;
            case IR_CALL:
            case IR_CALL_EXTERN: {
                const FnSig *csig = &fn_sigs->data[ins->u.fn_idx];
                int k;
                depth -= csig->in_cnt;
                if (depth > spill_depth)
                    spill_depth = depth;
                for (k = 0; k < (int)csig->out_cnt; k++) {
                    check_vstack_push(depth);
                    types[depth++] = FN_OUT_TYPE(csig, k);
                }
                break;
            }
            case IR_ICALL: {
                int k;
                depth -= (int)ins->u.icall.in_cnt + 1;
                if (depth > spill_depth)
                    spill_depth = depth;
                for (k = 0; k < (int)ins->u.icall.out_cnt; k++) {
                    check_vstack_push(depth);
                    types[depth] = (StackType)ins->u.icall.out_types[k];
                    depth++;
                    if (depth > max_depth)
                        max_depth = depth;
                }
                break;
            }
            case IR_BR_FWD:
                if (ins->u.br.cond == BR_JZ)
                    depth--;
                if (depth > spill_depth)
                    spill_depth = depth;
                if (ins->u.br.target <= ir_len && br_tgt[ins->u.br.target]) {
                    int k;
                    SavedStack *ss = &saved[br_tgt[ins->u.br.target] - 1];
                    ss->valid = 1;
                    ss->depth = (u8)depth;
                    for (k = 0; k < depth; k++)
                        saved_set_type(ss, k, types[k]);
                }
                if (ins->u.br.cond == BR_JMP)
                    dead = 1;
                break;
            case IR_BR_BACK:
                if (ins->u.br.cond == BR_JZ)
                    depth--;
                else
                    dead = 1;
                if (!dead && depth > spill_depth)
                    spill_depth = depth;
                break;
            case IR_JTAB:
                depth--;
                if (depth > spill_depth)
                    spill_depth = depth;
                dead = 1;
                break;
            default:
                break;
            }
            if (depth > max_depth)
                max_depth = depth;
            if (depth > min_stk_regs && depth > spill_depth)
                spill_depth = depth;
        }
    }
    *out_max_depth = max_depth;
    *out_spill_depth = spill_depth;
    return br_tgt;
}

static int try_load_data_mem(const RegBackend *rbe, const VSlot *bs, IrOp op, u8 dst, i32 off) {
    int ok;
    if (!ir4_has_opt(IR4_OPT_DATA_MEM) || bs->kind != VK_DATA ||
        bs->u.data_off == CB_HEAP_START_OFF || !rbe->load_data_mem ||
        (off < 0 && bs->u.data_off < (size_t)(-off)))
        return 0;
    cb_set_data_target(bs->data_unit, bs->data_region);
    ok = rbe->load_data_mem(op, dst, (size_t)((long)bs->u.data_off + (long)off));
    cb_reset_data_target();
    return ok;
}

static int try_store_data_mem(RegState *st, const VSlot *bs, int val_idx, IrOp op, i32 off) {
    u8 val;
    int ok;
    if (!ir4_has_opt(IR4_OPT_DATA_MEM) || bs->kind != VK_DATA ||
        bs->u.data_off == CB_HEAP_START_OFF || !st->rbe->store_data_mem ||
        (off < 0 && bs->u.data_off < (size_t)(-off)))
        return 0;
    val = read_slot_typed(st, val_idx, 1);
    cb_set_data_target(bs->data_unit, bs->data_region);
    ok = st->rbe->store_data_mem(op, val, (size_t)((long)bs->u.data_off + (long)off));
    cb_reset_data_target();
    return ok;
}

static int invert_cmp_op(IrOp op, IrOp *out) {
    switch (op) {
    case OP_EQ:  *out = OP_NE; return 1;
    case OP_NE:  *out = OP_EQ; return 1;
    case OP_LT:  *out = OP_GE; return 1;
    case OP_GE:  *out = OP_LT; return 1;
    case OP_GT:  *out = OP_LE; return 1;
    case OP_LE:  *out = OP_GT; return 1;
    case OP_ULT: *out = OP_UGE; return 1;
    case OP_UGE: *out = OP_ULT; return 1;
    case OP_UGT: *out = OP_ULE; return 1;
    case OP_ULE: *out = OP_UGT; return 1;
    case OP_AEQ: *out = OP_ANE; return 1;
    case OP_ANE: *out = OP_AEQ; return 1;
    case OP_ALT: *out = OP_AGE; return 1;
    case OP_AGE: *out = OP_ALT; return 1;
    case OP_AGT: *out = OP_ALE; return 1;
    case OP_ALE: *out = OP_AGT; return 1;
    default: return 0;
    }
}

static void lower_alu_instr(RegState *st, const FnIR *w, const IrInstr *ins, const u16 *br_tgt_map,
                            SavedStack *saved, const size_t *ir_addr, RegPendingBrVec *pending,
                            int *ip) {
    const RegBackend *rbe = st->rbe;
    const i32 *loc_off = st->loc_off;
    int i = *ip;
    int ir_len = (int)w->ir_len;
    IrOp op = ins->u.op;

    /* Fused base + offset memory access: [base, off, AADD/ASUB/AADD32, mem] */
    if (ir4_has_opt(IR4_OPT_ALU_IMM) && (op == OP_AADD || op == OP_ASUB || op == OP_AADD32) &&
        i + 1 < ir_len && !br_tgt_map[i + 1] &&
        ins[1].kind == IR_ALU_OP &&
        st->stk[st->depth - 1].kind == VK_CONST &&
        (is_mem_load(ins[1].u.op) ||
         (is_mem_store(ins[1].u.op) &&
          !is_swapped_store(ins[1].u.op)))) {
        IrOp mop = ins[1].u.op;
        i32 off = (op == OP_ASUB) ? -st->stk[st->depth - 1].u.imm : st->stk[st->depth - 1].u.imm;
        st->depth--; /* pop const off */
        if (is_mem_load(mop)) {
            StackType rty = alu_result_type(mop);
            u8 dst = dst_reg_for(st, st->depth - 1, rty);
            const VSlot *bs = &st->stk[st->depth - 1];
            if (try_load_data_mem(rbe, bs, mop, dst, off)) {
                commit_dst(st, st->depth - 1, rty, dst);
            } else if (ir4_has_opt(IR4_OPT_LOCAL_MEM) && bs->kind == VK_LADDR &&
                       rbe->load_local_mem &&
                       off >= 0 && off + mem_op_bytes(mop) <= loc_off[bs->u.slot] &&
                       rbe->load_local_mem(mop, dst, loc_off[bs->u.slot] - off)) {
                commit_dst(st, st->depth - 1, rty, dst);
            } else {
                u8 base = read_slot_typed(st, st->depth - 1, 0);
                rbe->load_mem(mop, dst, base, off);
                commit_dst(st, st->depth - 1, rty, dst);
            }
        } else {
            const VSlot *bs = &st->stk[st->depth - 1];
            if (try_store_data_mem(st, bs, st->depth - 2, mop, off)) {
                st->depth -= 2;
                *ip = i + 1;
                return;
            } else if (ir4_has_opt(IR4_OPT_LOCAL_MEM) && bs->kind == VK_LADDR &&
                       rbe->store_local_mem &&
                       off >= 0 && off + mem_op_bytes(mop) <= loc_off[bs->u.slot]) {
                u8 val = read_slot_typed(st, st->depth - 2, 1);
                if (rbe->store_local_mem(mop, val, loc_off[bs->u.slot] - off)) {
                    st->depth -= 2;
                    *ip = i + 1;
                    return;
                }
            }
            {
                u8 base = read_slot_typed(st, st->depth - 1, 0);
                u8 val = read_slot_typed(st, st->depth - 2, 1);
                rbe->store_mem(mop, val, base, off);
                st->depth -= 2;
            }
        }
        *ip = i + 1;
        return;
    }

    /* Fused compare + conditional branch (including `<cmp> 0 = jz`) */
    if (ir4_has_opt(IR4_OPT_CMP_BR) && op >= OP_EQ && op <= OP_AGE &&
        i + 1 < ir_len && !br_tgt_map[i + 1]) {
        const IrInstr *bins = NULL;
        IrOp cmp_op = op;
        int adv = 0;
        if ((ins[1].kind == IR_BR_FWD || ins[1].kind == IR_BR_BACK) &&
            ins[1].u.br.cond == BR_JZ) {
            bins = &ins[1];
            adv = 1;
        } else if (i + 3 < ir_len && !br_tgt_map[i + 2] && !br_tgt_map[i + 3] &&
                   (ins[1].kind == IR_PUSH_W || ins[1].kind == IR_PUSH_I32) &&
                   ins[1].u.w == 0 &&
                   ins[2].kind == IR_ALU_OP &&
                   (ins[2].u.op == OP_EQ || ins[2].u.op == OP_EQ32) &&
                   (ins[3].kind == IR_BR_FWD || ins[3].kind == IR_BR_BACK) &&
                   ins[3].u.br.cond == BR_JZ &&
                   invert_cmp_op(op, &cmp_op)) {
            bins = &ins[3];
            adv = 3;
        }
        if (bins) {
            const VSlot *rs = &st->stk[st->depth - 1];
            int has_imm = (rs->kind == VK_CONST) ||
                          ((cmp_op == OP_AEQ || cmp_op == OP_ANE) && rs->kind == VK_UCONST &&
                           rs->u.uimm == 0);
            i32 imm = (rs->kind == VK_CONST) ? rs->u.imm : 0;
            u8 lhs = read_slot_typed(st, st->depth - 2, 0);
            u8 rhs = has_imm ? 0 : read_slot_typed(st, st->depth - 1, 1);
            int old_depth = st->depth;
            st->depth -= 2;
            flush_all(st);
            if (bins->kind == IR_BR_FWD) {
                size_t patch_off = 0;
                if (rbe->cmp_br_fwd(cmp_op, has_imm, imm, lhs, rhs, &patch_off)) {
                    RegPendingBr *pb = VEC_ADD(*pending);
                    pb->patch_offset = patch_off;
                    pb->target_ir = bins->u.br.target;
                    save_branch_state(saved, br_tgt_map, bins->u.br.target, ir_len, st);
                    *ip = i + adv;
                    return;
                }
            } else {
                if (rbe->cmp_br_back(cmp_op, has_imm, imm, lhs, rhs,
                                     ir_addr[bins->u.br.target])) {
                    *ip = i + adv;
                    return;
                }
            }
            st->depth = old_depth;
        }
    }

    if (op == OP_BCOPY) {
        u8 len = read_slot_typed(st, st->depth - 1, 2);
        u8 src = read_slot_typed(st, st->depth - 2, 1);
        u8 dst = read_slot_typed(st, st->depth - 3, 0);
        rbe->emit_bcopy(dst, src, len);
        st->depth -= 3;
    } else if (is_mem_load(op)) {
        StackType rty = alu_result_type(op);
        u8 dst = dst_reg_for(st, st->depth - 1, rty);
        const VSlot *bs = &st->stk[st->depth - 1];
        if (try_load_data_mem(rbe, bs, op, dst, 0)) {
            commit_dst(st, st->depth - 1, rty, dst);
        } else if (ir4_has_opt(IR4_OPT_LOCAL_MEM) && bs->kind == VK_LADDR &&
                   rbe->load_local_mem &&
                   rbe->load_local_mem(op, dst, loc_off[bs->u.slot])) {
            commit_dst(st, st->depth - 1, rty, dst);
        } else {
            u8 base = read_slot_typed(st, st->depth - 1, 0);
            rbe->load_mem(op, dst, base, 0);
            commit_dst(st, st->depth - 1, rty, dst);
        }
    } else if (is_mem_store(op)) {
        int swapped = is_swapped_store(op);
        int base_idx = swapped ? (st->depth - 2) : (st->depth - 1);
        int val_idx = swapped ? (st->depth - 1) : (st->depth - 2);
        const VSlot *bs = &st->stk[base_idx];
        if (try_store_data_mem(st, bs, val_idx, op, 0)) {
            st->depth -= 2;
            return;
        } else if (ir4_has_opt(IR4_OPT_LOCAL_MEM) && bs->kind == VK_LADDR &&
                   rbe->store_local_mem) {
            u8 val = read_slot_typed(st, val_idx, 1);
            if (rbe->store_local_mem(op, val, loc_off[bs->u.slot])) {
                st->depth -= 2;
                return;
            }
        }
        {
            u8 base = read_slot_typed(st, base_idx, 0);
            u8 val = read_slot_typed(st, val_idx, 1);
            rbe->store_mem(op, val, base, 0);
        }
        st->depth -= 2;
    } else if (is_fp_alu(op)) {
        int ar = op_arity(op);
        StackType rty = alu_result_type(op);
        if (!rbe->banks[RB_FP].enabled) {
            int base_d = st->depth - ar;
            u8 lhs, rhs = 0, dst;
            save_live_below(st, base_d);
            lhs = read_slot_typed(st, base_d, 0);
            if (ar == 2)
                rhs = read_slot_typed(st, base_d + 1, 1);
            dst = dst_reg_for(st, base_d, rty);
            rbe->fp_op(op, dst, lhs, rhs);
            commit_dst(st, base_d, rty, dst);
            restore_live_below(st, base_d);
            st->depth = base_d + 1;
        } else {
            u8 lhs = read_slot_typed(st, st->depth - ar, 0);
            u8 rhs = (ar == 2) ? read_slot_typed(st, st->depth - 1, 1) : 0;
            u8 dst = dst_reg_for(st, st->depth - ar, rty);
            rbe->fp_op(op, dst, lhs, rhs);
            commit_dst(st, st->depth - ar, rty, dst);
            st->depth -= (ar - 1);
        }
    } else if (is_divmod(op)) {
        StackType rty = alu_result_type(op);
        IrOp div_op = (op == OP_DIVMOD)     ? OP_DIV
                      : (op == OP_UDIVMOD)  ? OP_UDIV
                      : (op == OP_DIVMOD32) ? OP_DIV32
                                            : OP_UDIV32;
        IrOp mul_op = (rty == TY_I32) ? OP_MUL32 : OP_MUL;
        IrOp sub_op = (rty == TY_I32) ? OP_SUB32 : OP_SUB;
        u8 lhs = read_slot_typed(st, st->depth - 2, 0);
        u8 rhs = read_slot_typed(st, st->depth - 1, 1);
        u8 s0 = scratch_for(rbe, rty, 0);
        u8 s1 = scratch_for(rbe, rty, 1);
        u8 s2 = scratch_for(rbe, rty, 2);
        u8 orig_lhs = lhs;
        if (s2 != s0 && s2 != s1) {
            rbe->alu_reg(div_op, s2, lhs, rhs);
            rbe->alu_reg(mul_op, s1, s2, rhs);
            rbe->alu_reg(sub_op, s0, lhs, s1);
            store_to_slot(st, st->depth - 1, s2, rty);
            store_to_slot(st, st->depth - 2, s0, rty);
        } else {
            rbe->alu_reg(div_op, s0, lhs, rhs);
            rbe->alu_reg(mul_op, s1, s0, rhs);
            store_to_slot(st, st->depth - 1, s0, rty);
            if (orig_lhs == s0)
                orig_lhs = read_slot_typed(st, st->depth - 2, 0);
            rbe->alu_reg(sub_op, s0, orig_lhs, s1);
            store_to_slot(st, st->depth - 2, s0, rty);
        }
        st->stk[st->depth - 2].type = rty;
        st->stk[st->depth - 2].kind = VK_REG;
        st->stk[st->depth - 1].type = rty;
        st->stk[st->depth - 1].kind = VK_REG;
    } else if (op_arity(op) == 1) {
        u8 lhs = read_slot_typed(st, st->depth - 1, 0);
        StackType rty = alu_result_type(op);
        u8 dst = dst_reg_for(st, st->depth - 1, rty);
        rbe->alu_reg(op, dst, lhs, 0);
        commit_dst(st, st->depth - 1, rty, dst);
    } else {
        /* Binary int/addr/i32 ALU or comparison */
        StackType rty = alu_result_type(op);
        if (ir4_has_opt(IR4_OPT_DATA_MEM) &&
            (rbe->load_data_mem || rbe->store_data_mem) &&
            st->stk[st->depth - 2].kind == VK_DATA &&
            st->stk[st->depth - 2].u.data_off != CB_HEAP_START_OFF &&
            st->stk[st->depth - 1].kind == VK_CONST &&
            (((op == OP_AADD || op == OP_AADD32) && st->stk[st->depth - 1].u.imm >= 0) ||
             (op == OP_ASUB && st->stk[st->depth - 1].u.imm >= 0 &&
              st->stk[st->depth - 2].u.data_off >= (size_t)st->stk[st->depth - 1].u.imm))) {
            size_t off = (size_t)st->stk[st->depth - 1].u.imm;
            st->stk[st->depth - 2].u.data_off = (op == OP_ASUB)
                                                    ? (st->stk[st->depth - 2].u.data_off - off)
                                                    : (st->stk[st->depth - 2].u.data_off + off);
            st->depth--;
        } else {
            u8 lhs = read_slot_typed(st, st->depth - 2, 0);
            u8 dst = dst_reg_for(st, st->depth - 2, rty);
            if (ir4_has_opt(IR4_OPT_ALU_IMM) && st->stk[st->depth - 1].kind == VK_CONST &&
                rbe->alu_imm(op, dst, lhs, st->stk[st->depth - 1].u.imm)) {
                commit_dst(st, st->depth - 2, rty, dst);
                st->depth--;
            } else {
                u8 rhs = read_slot_typed(st, st->depth - 1, 1);
                rbe->alu_reg(op, dst, lhs, rhs);
                commit_dst(st, st->depth - 2, rty, dst);
                st->depth--;
            }
        }
    }
}

void reg_lower_fn(const RegBackend *rbe, FnSig *sig, FnIR *w,
                    const FnSigVec *fn_sigs, const FnIRVec *fn_irs,
                    const IntVec *jtab_targets, size_t heap_start_off,
                    RegFwdCallVec *fwd_calls) {
    int i, ir_len = (int)w->ir_len, loc_len = (int)w->loc_len;
    int max_depth = 0, spill_depth = 0;
    u8 used_loc_regs[RB_COUNT] = {0, 0, 0};
    u8 *loc_addr_taken;
    u8 *loc_is_reg;
    u8 *loc_reg;
    i32 *loc_off;
    u32 *loc_weight;
    u16 *br_tgt_map;
    int tgt_cnt = 0;
    i32 local_bytes = 0;
    int has_addr_local = 0;
    u32 frame_bytes;
    RegState st;
    SavedStack *saved;
    size_t *ir_addr;
    RegPendingBrVec pending;
    RegPendingJtabVec pending_jtab;
    int dead = 0;
    const IrInstr *ins;

    ensure_ir_scratch(ir_len + 1);
    ensure_loc_scratch(loc_len);
    loc_addr_taken = s_loc_addr_taken;
    loc_is_reg = s_loc_is_reg;
    loc_reg = s_loc_reg;
    loc_off = s_loc_off;
    loc_weight = s_loc_weight;
    if (loc_len > 0) {
        memset(loc_addr_taken, 0, (size_t)loc_len);
        memset(loc_is_reg, 0, (size_t)loc_len);
        memset(loc_reg, 0, (size_t)loc_len);
        memset(loc_off, 0, (size_t)loc_len * sizeof(i32));
        memset(loc_weight, 0, (size_t)loc_len * sizeof(u32));
    }
    pending.data = NULL;
    pending.len = 0;
    pending.cap = 0;
    pending_jtab.data = NULL;
    pending_jtab.len = 0;
    pending_jtab.cap = 0;

    br_tgt_map = prescan_fn(rbe, sig, w, fn_sigs, jtab_targets, loc_addr_taken, loc_weight,
                            &max_depth, &spill_depth, &tgt_cnt);

    saved = s_saved;
    ir_addr = s_ir_addr;

    for (i = 0; i < tgt_cnt; i++)
        saved[i].valid = 0;

    if (ir4_has_opt(IR4_OPT_LOC_REGS)) {
        int bi;
        for (bi = 0; bi < RB_COUNT; bi++) {
            const RegBank *bk = &rbe->banks[bi];
            if (!bk->enabled)
                continue;
            while (used_loc_regs[bi] < bk->num_loc_regs) {
                int best = -1;
                u32 best_w = 0;
                int j;
                for (j = 0; j < loc_len; j++) {
                    if (loc_is_reg[j] || FN_LOCALS_PTR(w)[j].size > 0 || loc_addr_taken[j])
                        continue;
                    if (bank_for(rbe, FN_LOCALS_PTR(w)[j].type) != bk)
                        continue;
                    if (best < 0 || loc_weight[j] > best_w) {
                        best_w = loc_weight[j];
                        best = j;
                    }
                }
                if (best < 0)
                    break;
                loc_is_reg[best] = 1;
                loc_reg[best] = bk->loc_regs[used_loc_regs[bi]++];
            }
        }
    }

    for (i = 0; i < loc_len; i++) {
        if (!loc_is_reg[i]) {
            i32 sz = (FN_LOCALS_PTR(w)[i].size > 0)
                         ? (i32)((FN_LOCALS_PTR(w)[i].size + (size_t)(rbe->word_bytes - 1)) &
                                 ~(size_t)(rbe->word_bytes - 1))
                         : (i32)rbe->word_bytes;
            local_bytes += sz;
            loc_off[i] = local_bytes;
            if (loc_addr_taken[i] || FN_LOCALS_PTR(w)[i].size > 0)
                has_addr_local = 1;
        }
    }

    frame_bytes = (u32)(local_bytes + (i32)(spill_depth * (int)rbe->word_bytes));
    if (rbe->word_bytes == 8)
        frame_bytes = (frame_bytes + 15U) & ~15U;

    sig->addr = rbe->cur_addr();
    FN_SET_FLAG(sig, FN_FL_HAS_ADDR);

    rbe->fn_begin(FN_NAME(sig), used_loc_regs, frame_bytes, w->param_cnt, FN_LOCALS_PTR(w),
                  loc_is_reg, loc_reg, loc_off, loc_len);

    st.rbe = rbe;
    st.depth = 0;
    st.loc_is_reg = loc_is_reg;
    st.loc_reg = loc_reg;
    st.loc_off = loc_off;
    st.local_bytes = local_bytes;

    for (i = 0, ins = FN_IR_PTR(w); i <= ir_len; i++, ins++) {
        u16 tid = br_tgt_map[i];
        int br_tgt = (tid != 0);
        if (br_tgt && !dead)
            flush_all(&st);

        if (br_tgt) {
            int pj;
            pj = 0;
            while (pj < pending.len) {
                if (pending.data[pj].target_ir == i) {
                    rbe->patch_fwd(pending.data[pj].patch_offset);
                    pending.data[pj] = pending.data[--pending.len];
                } else {
                    pj++;
                }
            }
            pj = 0;
            while (pj < pending_jtab.len) {
                if (pending_jtab.data[pj].target_ir == i) {
                    rbe->patch_jtab(pending_jtab.data[pj].patch_offset, pending_jtab.data[pj].idx,
                                    pending_jtab.data[pj].count, rbe->cur_addr());
                    pending_jtab.data[pj] = pending_jtab.data[--pending_jtab.len];
                } else {
                    pj++;
                }
            }
        }

        if (tid && saved[tid - 1].valid) {
            int k;
            const SavedStack *ss = &saved[tid - 1];
            st.depth = ss->depth;
            for (k = 0; k < st.depth; k++) {
                st.stk[k].type = saved_get_type(ss, k);
                st.stk[k].kind = VK_REG;
            }
            dead = 0;
        } else if (br_tgt && dead) {
            /* Unmarked label target (e.g. '::' after jmp) starts with empty stack */
            st.depth = 0;
            dead = 0;
        }

        if (i == ir_len)
            break;

        ir_addr[i] = rbe->cur_addr();
        if (dead)
            continue;

        {
            switch (ins->kind) {
            case IR_FN_END: {
                int ret_k, ret_slot = 0;
                flush_all(&st);
                for (ret_k = 0; ret_k < (int)sig->out_cnt; ret_k++) {
                    StackType ot = FN_OUT_TYPE(sig, ret_k);
                    if (!slot_in_reg(&st, ret_k, ot)) {
                        u8 tmp;
                        if (!rbe->store_caller_ret)
                            ir4_die("return value count exceeds register bank limit");
                        tmp = read_slot_typed(&st, ret_k, 0);
                        rbe->store_caller_ret(tmp, ot, (u32)ret_slot);
                        ret_slot++;
                    }
                }
                rbe->fn_end(used_loc_regs, frame_bytes);
                dead = 1;
                break;
            }

            case IR_PUSH_W:
                check_vstack_push(st.depth);
                st.stk[st.depth].type = TY_W;
                st.stk[st.depth].kind = VK_CONST;
                st.stk[st.depth].u.imm = ins->u.w;
                st.depth++;
                break;

            case IR_PUSH_A:
                check_vstack_push(st.depth);
                st.stk[st.depth].type = TY_A;
                st.stk[st.depth].kind = VK_UCONST;
                st.stk[st.depth].u.uimm = ins->u.a;
                st.depth++;
                break;

            case IR_PUSH_F:
                check_vstack_push(st.depth);
                st.stk[st.depth].type = TY_F;
                st.stk[st.depth].kind = VK_FCONST;
                st.stk[st.depth].u.fval = ins->u.f;
                st.depth++;
                break;

            case IR_PUSH_I32:
                check_vstack_push(st.depth);
                st.stk[st.depth].type = TY_I32;
                st.stk[st.depth].kind = VK_CONST;
                st.stk[st.depth].u.imm = ins->u.w;
                st.depth++;
                break;

            case IR_PUSH_DATA:
                check_vstack_push(st.depth);
                st.stk[st.depth].type = TY_A;
                st.stk[st.depth].kind = VK_DATA;
                st.stk[st.depth].data_region = ins->data_region;
                st.stk[st.depth].data_unit = ins->data_unit;
                st.stk[st.depth].u.data_off = ins->u.offset;
                st.depth++;
                break;

            case IR_PUSH_HEAP_START:
                check_vstack_push(st.depth);
                st.stk[st.depth].type = TY_A;
                st.stk[st.depth].kind = VK_DATA;
                st.stk[st.depth].data_region = CB_DATA_INIT;
                st.stk[st.depth].data_unit = 0;
                st.stk[st.depth].u.data_off = heap_start_off;
                st.depth++;
                break;

            case IR_PUSH_FN: {
                int target = ins->u.fn_idx;
                size_t fn_addr = rbe->cur_addr();
                u8 dst;
                size_t fn_pc;
                check_vstack_push(st.depth);
                dst = dst_reg_for(&st, st.depth, TY_A);
                fn_pc = rbe->load_fn_addr(dst, 0);
                commit_dst(&st, st.depth, TY_A, dst);
                st.depth++;
                {
                    u32 sec = cb_cur_sec_id();
                    RegFwdCall *fc = VEC_ADD(*fwd_calls);
                    fc->sec_id = sec;
                    fc->call_pc = fn_pc - cb_sec_pc(sec);
                    fc->call_addr = fn_addr - cb_sec_addr(sec);
                    fc->fn_idx = target;
                    fc->is_fn_ptr = 1;
                }
                break;
            }

            case IR_LOCAL_OP: {
                int slot = ins->u.loc.slot;
                if (ins->u.loc.op == LOCAL_GET) {
                    check_vstack_push(st.depth);
                    st.stk[st.depth].type = ins->u.loc.type;
                    st.stk[st.depth].kind = VK_LOCAL;
                    st.stk[st.depth].u.slot = slot;
                    st.depth++;
                } else if (ins->u.loc.op == LOCAL_ADDR) {
                    check_vstack_push(st.depth);
                    st.stk[st.depth].type = TY_A;
                    st.stk[st.depth].kind = VK_LADDR;
                    st.stk[st.depth].u.slot = slot;
                    st.depth++;
                } else if (ins->u.loc.op == LOCAL_SET) {
                    flush_local_refs(&st, slot);
                    st.depth--;
                    if (loc_is_reg[slot]) {
                        u8 src = read_slot_to_reg(&st, st.depth, loc_reg[slot]);
                        if (src != loc_reg[slot])
                            rbe->mov_reg(loc_reg[slot], src, ins->u.loc.type);
                    } else {
                        u8 src = read_slot_typed(&st, st.depth, 0);
                        rbe->spill_store(src, ins->u.loc.type, loc_off[slot]);
                    }
                } else { /* LOCAL_ADD */
                    IrOp add_op = (ins->u.loc.type == TY_A)     ? OP_AADD
                                  : (ins->u.loc.type == TY_I32) ? OP_ADD32
                                                                : OP_ADD;
                    flush_local_refs(&st, slot);
                    st.depth--;
                    if (loc_is_reg[slot]) {
                        if (ir4_has_opt(IR4_OPT_ALU_IMM) && st.stk[st.depth].kind == VK_CONST &&
                            rbe->alu_imm(add_op, loc_reg[slot], loc_reg[slot],
                                         st.stk[st.depth].u.imm)) {
                            /* fused in place */
                        } else {
                            u8 rhs = read_slot_typed(&st, st.depth, 0);
                            rbe->alu_reg(add_op, loc_reg[slot], loc_reg[slot], rhs);
                        }
                    } else {
                        u8 rhs = read_slot_typed(&st, st.depth, 0);
                        u8 ltmp = scratch_for(rbe, ins->u.loc.type, 1);
                        rbe->spill_load(ltmp, ins->u.loc.type, loc_off[slot]);
                        rbe->alu_reg(add_op, ltmp, ltmp, rhs);
                        rbe->spill_store(ltmp, ins->u.loc.type, loc_off[slot]);
                    }
                }
                break;
            }

            case IR_STACK_OP:
                if (ins->u.stk.op == OP_DROP) {
                    st.depth--;
                } else if (ins->u.stk.op == OP_DUP) {
                    const VSlot *top = &st.stk[st.depth - 1];
                    check_vstack_push(st.depth);
                    if (top->kind != VK_REG) {
                        st.stk[st.depth] = *top;
                    } else {
                        u8 src = read_slot_typed(&st, st.depth - 1, 0);
                        u8 dst = dst_reg_for(&st, st.depth, top->type);
                        if (dst != src)
                            rbe->mov_reg(dst, src, top->type);
                        commit_dst(&st, st.depth, top->type, dst);
                    }
                    st.depth++;
                } else if (ins->u.stk.op == OP_SWAP) {
                    VSlot *a = &st.stk[st.depth - 2];
                    VSlot *b = &st.stk[st.depth - 1];
                    if (a->kind != VK_REG && b->kind != VK_REG) {
                        VSlot tmp = *a;
                        *a = *b;
                        *b = tmp;
                    } else {
                        StackType ta = a->type;
                        StackType tb = b->type;
                        u8 ra, rb, tmp;
                        materialize_slot(&st, st.depth - 2);
                        materialize_slot(&st, st.depth - 1);
                        ra = read_slot_typed(&st, st.depth - 2, 0);
                        rb = read_slot_typed(&st, st.depth - 1, 1);
                        tmp = (bank_for(rbe, ta) == &rbe->banks[RB_GP])
                                  ? scratch_for(rbe, ta, 2)
                                  : scratch_for(rbe, ta, 0);
                        if (tmp == ra) {
                            store_to_slot(&st, st.depth - 1, ra, ta);
                            store_to_slot(&st, st.depth - 2, rb, tb);
                        } else {
                            rbe->mov_reg(tmp, ra, ta);
                            store_to_slot(&st, st.depth - 2, rb, tb);
                            store_to_slot(&st, st.depth - 1, tmp, ta);
                        }
                        a->type = tb;
                        b->type = ta;
                        a->kind = VK_REG;
                        b->kind = VK_REG;
                    }
                }
                break;

            case IR_ALU_OP: {
                int old_i = i;
                lower_alu_instr(&st, w, ins, br_tgt_map, saved, ir_addr, &pending, &i);
                if (i != old_i)
                    ins += (i - old_i);
                break;
            }

            case IR_CALL: {
                int target = ins->u.fn_idx;
                const FnSig *csig = &fn_sigs->data[target];
                int in_cnt = csig->in_cnt;
                int out_cnt = csig->out_cnt;
                int base_d = st.depth - in_cnt;
                int stk_cnt = 0;
                int out_stk_cnt = 0, max_stk_cnt;
                u32 out_arg_bytes;
                int k, out_slot = 0;
                size_t call_addr, call_pc;

                if (fn_irs->data[target].is_code) {
                    u8 arg_regs[8];
                    if (!rbe->call_code)
                        ir4_die("calling raw 'code' word is unsupported in register backend");
                    if (in_cnt > 8)
                        ir4_die("code word arg count exceeds limit");
                    for (k = 0; k < in_cnt; k++) {
                        if (!slot_in_reg(&st, k, FN_IN_TYPE(csig, k)))
                            ir4_die("code word arg count exceeds register bank limit");
                    }
                    for (k = 0; k < out_cnt; k++) {
                        if (!slot_in_reg(&st, k, FN_OUT_TYPE(csig, k)))
                            ir4_die("code word return count exceeds register bank limit");
                    }
                    save_live_below(&st, base_d);
                    for (k = 0; k < in_cnt; k++)
                        materialize_slot(&st, base_d + k);
                    for (k = 0; k < in_cnt; k++) {
                        StackType aty = FN_IN_TYPE(csig, k);
                        u8 dst = slot_reg(&st, k, aty);
                        load_from_slot(&st, base_d + k, dst, aty);
                        arg_regs[k] = dst;
                    }
                    call_addr = rbe->cur_addr();
                    call_pc = cb_pc();
                    rbe->call_code(csig, arg_regs);
                    {
                        u32 sec = cb_cur_sec_id();
                        RegFwdCall *fc = VEC_ADD(*fwd_calls);
                        fc->sec_id = sec;
                        fc->call_pc = call_pc - cb_sec_pc(sec);
                        fc->call_addr = call_addr - cb_sec_addr(sec);
                        fc->fn_idx = target;
                        fc->is_fn_ptr = 0;
                    }
                    for (k = out_cnt; k > 0; k--) {
                        int idx = k - 1;
                        StackType ot = FN_OUT_TYPE(csig, idx);
                        u8 src;
                        check_vstack_push(base_d + idx);
                        src = slot_reg(&st, idx, ot);
                        store_to_slot(&st, base_d + idx, src, ot);
                        st.stk[base_d + idx].type = ot;
                        st.stk[base_d + idx].kind = VK_REG;
                    }
                    restore_live_below(&st, base_d);
                    st.depth = base_d + out_cnt;
                    break;
                }

                for (k = 0; k < in_cnt; k++) {
                    if (!slot_in_reg(&st, k, FN_IN_TYPE(csig, k)))
                        stk_cnt++;
                }
                for (k = 0; k < out_cnt; k++) {
                    if (!slot_in_reg(&st, k, FN_OUT_TYPE(csig, k)))
                        out_stk_cnt++;
                }
                max_stk_cnt = (stk_cnt > out_stk_cnt) ? stk_cnt : out_stk_cnt;
                out_arg_bytes = (u32)(((u32)max_stk_cnt * (u32)rbe->word_bytes + 15U) & ~15U);

                if (ir4_has_opt(IR4_OPT_TAIL_CALL) && rbe->tail_call && !has_addr_local &&
                    (!cb_is_banked() || csig == sig) &&
                    base_d == 0 && out_arg_bytes == 0 &&
                    sig->out_cnt == csig->out_cnt && strcmp(FN_NAME(sig), "main") != 0 &&
                    i + 1 < ir_len && ins[1].kind == IR_FN_END &&
                    !br_tgt_map[i + 1]) {
                    for (k = 0; k < in_cnt; k++)
                        materialize_slot(&st, k);
                    for (k = 0; k < in_cnt; k++) {
                        StackType aty = FN_IN_TYPE(csig, k);
                        load_from_slot(&st, k, slot_reg(&st, k, aty), aty);
                    }
                    call_addr = rbe->cur_addr();
                    call_pc = rbe->tail_call(0, used_loc_regs, frame_bytes);
                    {
                        u32 sec = cb_cur_sec_id();
                        RegFwdCall *fc = VEC_ADD(*fwd_calls);
                        fc->sec_id = sec;
                        fc->call_pc = call_pc - cb_sec_pc(sec);
                        fc->call_addr = call_addr - cb_sec_addr(sec);
                        fc->fn_idx = target;
                        fc->is_fn_ptr = 0;
                    }
                    st.depth = out_cnt;
                    dead = 1;
                    i++;
                    ins++;
                    break;
                }

                save_live_below(&st, base_d);
                for (k = 0; k < in_cnt; k++)
                    materialize_slot(&st, base_d + k);
                if (out_arg_bytes > 0) {
                    rbe->sp_adj(-(i32)out_arg_bytes);
                    for (k = 0; k < in_cnt; k++) {
                        StackType aty = FN_IN_TYPE(csig, k);
                        if (!slot_in_reg(&st, k, aty)) {
                            u8 tmp = scratch_for(rbe, aty, 0);
                            load_from_slot(&st, base_d + k, tmp, aty);
                            rbe->store_out_arg(tmp, aty, (u32)(out_slot * (int)rbe->word_bytes));
                            out_slot++;
                        }
                    }
                }
                for (k = 0; k < in_cnt; k++) {
                    StackType aty = FN_IN_TYPE(csig, k);
                    if (slot_in_reg(&st, k, aty))
                        load_from_slot(&st, base_d + k, slot_reg(&st, k, aty), aty);
                }

                call_addr = rbe->cur_addr();
                call_pc = cb_pc();
                rbe->call(0);
                {
                    u32 sec = cb_cur_sec_id();
                    RegFwdCall *fc = VEC_ADD(*fwd_calls);
                    fc->sec_id = sec;
                    fc->call_pc = call_pc - cb_sec_pc(sec);
                    fc->call_addr = call_addr - cb_sec_addr(sec);
                    fc->fn_idx = target;
                    fc->is_fn_ptr = 0;
                }

                for (k = out_cnt; k > 0; k--) {
                    int idx = k - 1;
                    StackType ot = FN_OUT_TYPE(csig, idx);
                    if (slot_in_reg(&st, idx, ot)) {
                        u8 src = slot_reg(&st, idx, ot);
                        check_vstack_push(base_d + idx);
                        store_to_slot(&st, base_d + idx, src, ot);
                        st.stk[base_d + idx].type = ot;
                        st.stk[base_d + idx].kind = VK_REG;
                    }
                }
                if (out_stk_cnt > 0) {
                    int ret_slot = 0;
                    for (k = 0; k < out_cnt; k++) {
                        StackType ot = FN_OUT_TYPE(csig, k);
                        if (!slot_in_reg(&st, k, ot)) {
                            u8 dst = dst_reg_for(&st, base_d + k, ot);
                            if (!rbe->load_out_ret)
                                ir4_die("return value count exceeds register bank limit");
                            check_vstack_push(base_d + k);
                            rbe->load_out_ret(dst, ot, (u32)(ret_slot * (int)rbe->word_bytes));
                            commit_dst(&st, base_d + k, ot, dst);
                            ret_slot++;
                        }
                    }
                }
                if (out_arg_bytes > 0)
                    rbe->sp_adj((i32)out_arg_bytes);
                restore_live_below(&st, base_d);
                st.depth = base_d + out_cnt;
                break;
            }

            case IR_ICALL: {
                int in_cnt = ins->u.icall.in_cnt;
                int out_cnt = ins->u.icall.out_cnt;
                int base_d = st.depth - 1 - in_cnt;
                int stk_cnt = 0;
                int out_stk_cnt = 0, max_stk_cnt;
                u32 out_arg_bytes;
                int k, out_slot = 0;
                u8 target_reg;

                for (k = 0; k < in_cnt; k++) {
                    if (!slot_in_reg(&st, k, st.stk[base_d + k].type))
                        stk_cnt++;
                }
                for (k = 0; k < out_cnt; k++) {
                    if (!slot_in_reg(&st, k, (StackType)ins->u.icall.out_types[k]))
                        out_stk_cnt++;
                }
                max_stk_cnt = (stk_cnt > out_stk_cnt) ? stk_cnt : out_stk_cnt;
                out_arg_bytes = (u32)(((u32)max_stk_cnt * (u32)rbe->word_bytes + 15U) & ~15U);

                save_live_below(&st, base_d);
                for (k = 0; k < in_cnt; k++)
                    materialize_slot(&st, base_d + k);
                materialize_slot(&st, st.depth - 1);
                if (out_arg_bytes > 0) {
                    rbe->sp_adj(-(i32)out_arg_bytes);
                    for (k = 0; k < in_cnt; k++) {
                        StackType aty = st.stk[base_d + k].type;
                        if (!slot_in_reg(&st, k, aty)) {
                            u8 tmp = scratch_for(rbe, aty, 0);
                            load_from_slot(&st, base_d + k, tmp, aty);
                            rbe->store_out_arg(tmp, aty, (u32)(out_slot * (int)rbe->word_bytes));
                            out_slot++;
                        }
                    }
                }
                for (k = 0; k < in_cnt; k++) {
                    StackType aty = st.stk[base_d + k].type;
                    if (slot_in_reg(&st, k, aty))
                        load_from_slot(&st, base_d + k, slot_reg(&st, k, aty), aty);
                }
                target_reg = scratch_for(rbe, TY_A, 0);
                load_from_slot(&st, st.depth - 1, target_reg, TY_A);
                rbe->icall(target_reg);

                for (k = out_cnt; k > 0; k--) {
                    int idx = k - 1;
                    StackType ot = (StackType)ins->u.icall.out_types[idx];
                    if (slot_in_reg(&st, idx, ot)) {
                        u8 src = slot_reg(&st, idx, ot);
                        check_vstack_push(base_d + idx);
                        store_to_slot(&st, base_d + idx, src, ot);
                        st.stk[base_d + idx].type = ot;
                        st.stk[base_d + idx].kind = VK_REG;
                    }
                }
                if (out_stk_cnt > 0) {
                    int ret_slot = 0;
                    for (k = 0; k < out_cnt; k++) {
                        StackType ot = (StackType)ins->u.icall.out_types[k];
                        if (!slot_in_reg(&st, k, ot)) {
                            u8 dst = dst_reg_for(&st, base_d + k, ot);
                            if (!rbe->load_out_ret)
                                ir4_die("return value count exceeds register bank limit");
                            check_vstack_push(base_d + k);
                            rbe->load_out_ret(dst, ot, (u32)(ret_slot * (int)rbe->word_bytes));
                            commit_dst(&st, base_d + k, ot, dst);
                            ret_slot++;
                        }
                    }
                }
                if (out_arg_bytes > 0)
                    rbe->sp_adj((i32)out_arg_bytes);
                restore_live_below(&st, base_d);
                st.depth = base_d + out_cnt;
                break;
            }

            case IR_CALL_EXTERN: {
                const FnSig *csig = &fn_sigs->data[ins->u.fn_idx];
                int in_cnt = csig->in_cnt;
                int out_cnt = csig->out_cnt;
                int base_d = st.depth - in_cnt;
                u8 arg_regs[16];
                int bank_idx[RB_COUNT] = {0, 0, 0};
                u32 out_arg_bytes = 0;
                u32 out_slot = 0;
                int k;

                if (in_cnt > 16)
                    ir4_die("extern arg count exceeds limit");
                if (out_cnt > 1)
                    ir4_die("extern supports at most 1 return value in register backend");
                for (k = 0; k < in_cnt; k++) {
                    const RegBank *bk = bank_for(rbe, FN_IN_TYPE(csig, k));
                    int bi = (int)(bk - rbe->banks);
                    if (bank_idx[bi] >= (int)bk->num_stk_regs || bank_idx[bi] >= 8) {
                        if (!rbe->store_out_arg)
                            ir4_die("extern arg count exceeds register bank limit");
                        out_arg_bytes += rbe->word_bytes;
                    } else {
                        bank_idx[bi]++;
                    }
                }

                save_live_below(&st, base_d);
                for (k = 0; k < in_cnt; k++)
                    materialize_slot(&st, base_d + k);
                if (out_arg_bytes > 0) {
                    rbe->sp_adj(-(i32)out_arg_bytes);
                    memset(bank_idx, 0, sizeof(bank_idx));
                    for (k = 0; k < in_cnt; k++) {
                        StackType aty = FN_IN_TYPE(csig, k);
                        const RegBank *bk = bank_for(rbe, aty);
                        int bi = (int)(bk - rbe->banks);
                        if (bank_idx[bi] >= (int)bk->num_stk_regs || bank_idx[bi] >= 8) {
                            u8 tmp = scratch_for(rbe, aty, 0);
                            load_from_slot(&st, base_d + k, tmp, aty);
                            rbe->store_out_arg(tmp, aty, (u32)(out_slot * rbe->word_bytes));
                            out_slot++;
                        } else {
                            bank_idx[bi]++;
                        }
                    }
                }
                memset(bank_idx, 0, sizeof(bank_idx));
                for (k = 0; k < in_cnt; k++) {
                    StackType aty = FN_IN_TYPE(csig, k);
                    const RegBank *bk = bank_for(rbe, aty);
                    int bi = (int)(bk - rbe->banks);
                    if (bank_idx[bi] >= (int)bk->num_stk_regs || bank_idx[bi] >= 8) {
                        arg_regs[k] = 0xFFU;
                    } else {
                        u8 dst = bk->stk_regs[bank_idx[bi]++];
                        load_from_slot(&st, base_d + k, dst, aty);
                        arg_regs[k] = dst;
                    }
                }
                rbe->call_extern(csig, arg_regs);
                if (out_arg_bytes > 0)
                    rbe->sp_adj((i32)out_arg_bytes);
                if (out_cnt == 1) {
                    StackType ot = FN_OUT_TYPE(csig, 0);
                    u8 ret_reg;
                    check_vstack_push(base_d);
                    ret_reg = slot_reg(&st, 0, ot);
                    store_to_slot(&st, base_d, ret_reg, ot);
                    st.stk[base_d].type = ot;
                    st.stk[base_d].kind = VK_REG;
                }
                restore_live_below(&st, base_d);
                st.depth = base_d + out_cnt;
                break;
            }

            case IR_BR_FWD: {
                u8 cond_reg = 0;
                RegPendingBr *pb;
                if (ins->u.br.cond == BR_JZ) {
                    cond_reg = read_slot_typed(&st, st.depth - 1, 0);
                    st.depth--;
                }
                flush_all(&st);
                pb = VEC_ADD(pending);
                pb->patch_offset = rbe->br_fwd(ins->u.br.cond, cond_reg);
                pb->target_ir = ins->u.br.target;
                save_branch_state(saved, br_tgt_map, ins->u.br.target, ir_len, &st);
                if (ins->u.br.cond == BR_JMP)
                    dead = 1;
                break;
            }

            case IR_BR_BACK: {
                u8 cond_reg = 0;
                if (ins->u.br.cond == BR_JZ) {
                    cond_reg = read_slot_typed(&st, st.depth - 1, 0);
                    st.depth--;
                }
                flush_all(&st);
                rbe->br_back(ins->u.br.cond, cond_reg, ir_addr[ins->u.br.target]);
                if (ins->u.br.cond == BR_JMP)
                    dead = 1;
                break;
            }

            case IR_JTAB: {
                u8 idx_reg = read_slot_typed(&st, st.depth - 1, 0);
                size_t tbl_off;
                int k, cnt = ins->u.jtab.count;
                st.depth--;
                flush_all(&st);
                tbl_off = rbe->emit_jtab(idx_reg, cnt);
                for (k = 0; k < cnt; k++) {
                    int tir = jtab_targets->data[ins->u.jtab.start + k];
                    if (tir <= i) {
                        rbe->patch_jtab(tbl_off, k, cnt, ir_addr[tir]);
                    } else {
                        RegPendingJtab *pj = VEC_ADD(pending_jtab);
                        pj->patch_offset = tbl_off;
                        pj->idx = k;
                        pj->count = cnt;
                        pj->target_ir = tir;
                    }
                }
                dead = 1;
                break;
            }

            default:
                break;
            }
        }
    }

    free(pending.data);
    free(pending_jtab.data);
}
