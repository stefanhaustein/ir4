/* z80.c - Unified Z80 16-bit (z80) and 24-bit banked (z80_24) Machine-Code Backend
 *
 * Calling & Register Conventions:
 *   - Shared: word_bytes = 2 (:i), float_bytes = 4 (:f = IEEE-754 binary32), hardware SP data stack.
 *   - z80 (16x16): addr_bytes = 2 (2-byte SP slot); non-recursive scalars in static 16-bit BSS,
 *     :bytes aggregates on SP; direct 16-bit memory addressing.
 *   - z80_24 (16x24): addr_bytes = 3 (4-byte SP slot [lo16, hi16] with D=0, 3-byte in memory);
 *     all scalar locals & params live on pinned SP; :bytes aggregates in 24-bit static BSS (-O1)
 *     or 48 KB 24-bit frame stack (recursive / -O0); platform MMU hooks via BeZ80_24Config.
 */
#include "codebuf.h"
#include "backend/z80.h"
#include "backend/z80_24.h"

#if IR4_TARGET_Z80 && IR4_TARGET_Z80_24
static int z80_is24 = 0;
#define Z80_IS24() (z80_is24)
#define Z80_SET_MODE(v) (z80_is24 = (v))
#elif IR4_TARGET_Z80_24
#define Z80_IS24() 1
#define Z80_SET_MODE(v) ((void)0)
#else
#define Z80_IS24() 0
#define Z80_SET_MODE(v) ((void)0)
#endif

/* =========================================================================
 * Shared Core State, Emitters, ALU, Comparisons, Branches & Math Helpers
 * ========================================================================= */

#define Z24_BSTACK_BYTES 49152UL

enum {
    HZ80_MUL = 0,
    HZ80_UDIVMOD,
    HZ80_SDIVMOD,
    HZ80_ICALL,
    HZ80_MAT,
    HZ80_MAT_VP,
    HZ80_BCOPY,
    HZ80_BFRAME,
    HZ80_BANK_CALL
};

static u16 rt_mul_addr = 0;
static u16 rt_udivmod_addr = 0;
static u16 rt_sdivmod_addr = 0;
static u16 rt_icall_addr = 0;
static u16 z80_local_bytes = 0;
static u16 z24_bframe_bytes = 0;
static size_t z80_last_push_pc = 0;
static u8 z80_last_push_op = 0;
enum { Z24_MAT_NONE = 0, Z24_MAT_DATA = 1, Z24_MAT_LOCAL = 2 };
static u8 z24_mat_kind = Z24_MAT_NONE;
static size_t rt_scratch_off = 0;
static u8 rt_scratch_inited = 0;
static size_t rt_bstack_off = 0;
static u8 rt_bstack_inited = 0;
static u8 z80_has_z80n_mul = 0;
static BeZ80_24Config z24_cfg = {0, 0, 0, 0, 0, 0x7FFF, 0, 0, 0};

void be_z80_set_z80n(int enable) {
    z80_has_z80n_mul = (u8)(enable != 0);
}

static void z80_alloc_rt_bss_common(void) {
    if (!(Z80_IS24() && z24_cfg.ret_scratch_addr != 0) && !rt_scratch_inited) {
        rt_scratch_off = cb_alloc_rt_bss(10, 2);
        rt_scratch_inited = 1;
    }
    if (Z80_IS24() && cb_helper_needed(HZ80_BFRAME) && !rt_bstack_inited) {
        rt_bstack_off = cb_alloc_rt_bss(Z24_BSTACK_BYTES, 2);
        rt_bstack_inited = 1;
    }
}

static void z80_emit_scratch_addr(u8 off) {
    if (Z80_IS24() && z24_cfg.ret_scratch_addr != 0) {
        cb_emit16((u16)(z24_cfg.ret_scratch_addr + off));
    } else {
        z80_alloc_rt_bss_common();
        cb_add_rt_bss_reloc(cb_pc(), rt_scratch_off + off);
        cb_emit16(0);
    }
}

static u8 z80_slot_bytes(StackType t) {
    if (t == TY_F || t == TY_I32 || (Z80_IS24() && t == TY_A))
        return 4;
    return 2;
}

static void z80_emit_jp(u8 op, u16 addr) {
    cb_add_sec_reloc(2, cb_pc() + 1, addr);
    cb_emit8_16(op, addr);
}

static void z80_patch_jp(size_t patch_offset, u16 addr) {
    cb_patch_locally16(patch_offset, addr);
    cb_add_sec_reloc(2, patch_offset, addr);
}

/* Invalidate the 1-instruction PUSH->POP peephole cache. */
static void z80_peep_barrier(void) { z80_last_push_op = 0; }

/* Invalidate both PUSH->POP peephole and z80_24 basic-block data window cache. */
static void z80_peep_fence(void) {
    z80_last_push_op = 0;
    if (Z80_IS24())
        z24_mat_kind = Z24_MAT_NONE;
}

static void z80_push(u8 op) {
    cb_emit8(op);
    if (ir4_get_opt_level()) {
        z80_last_push_op = op;
        z80_last_push_pc = cb_pc();
    }
}

static void z80_pop(u8 op) {
    if (z80_last_push_op != 0 && cb_pc() == z80_last_push_pc) {
        if ((op == Z80_POP_HL && z80_last_push_op == Z80_PUSH_HL) ||
            (op == Z80_POP_DE && z80_last_push_op == Z80_PUSH_DE)) {
            cb_rewind(1);
            z80_last_push_op = 0;
            return;
        }
        if (op == Z80_POP_DE && z80_last_push_op == Z80_PUSH_HL) {
            cb_rewind(1);
            cb_emit8(Z80_LD_D_H);
            cb_emit8(Z80_LD_E_L);
            z80_last_push_op = 0;
            return;
        }
        if (op == Z80_POP_HL && z80_last_push_op == Z80_PUSH_DE) {
            cb_rewind(1);
            cb_emit8(Z80_LD_H_D);
            cb_emit8(Z80_LD_L_E);
            z80_last_push_op = 0;
            return;
        }
    }
    z80_last_push_op = 0;
    cb_emit8(op);
}

/* --- Prefixed & Multi-byte Z80 Helpers --- */
static void z80_sbc_hl_bc(void) { cb_emit8_8(Z80_PFX_ED, Z80_ED_SBC_HL_BC); }
static void z80_sbc_hl_de(void) { cb_emit8_8(Z80_PFX_ED, Z80_ED_SBC_HL_DE); }
static void z80_adc_hl_de(void) { cb_emit8_8(Z80_PFX_ED, Z80_ED_ADC_HL_DE); }
static void z80_adc_hl_hl(void) { cb_emit8_8(Z80_PFX_ED, Z80_ED_ADC_HL_HL); }
static void z80_ldir(void) { cb_emit8_8(Z80_PFX_ED, Z80_ED_LDIR); }

static void z80_rl_b(void) { cb_emit8_8(Z80_PFX_CB, 0x10); }
static void z80_rl_c(void) { cb_emit8_8(Z80_PFX_CB, 0x11); }
static void z80_rl_d(void) { cb_emit8_8(Z80_PFX_CB, 0x12); }
static void z80_rl_e(void) { cb_emit8_8(Z80_PFX_CB, 0x13); }
static void z80_rr_e(void) { cb_emit8_8(Z80_PFX_CB, 0x1B); }
static void z80_rr_h(void) { cb_emit8_8(Z80_PFX_CB, 0x1C); }
static void z80_rr_l(void) { cb_emit8_8(Z80_PFX_CB, 0x1D); }
static void z80_sla_c(void) { cb_emit8_8(Z80_PFX_CB, 0x21); }
static void z80_sra_d(void) { cb_emit8_8(Z80_PFX_CB, 0x2A); }
static void z80_sra_h(void) { cb_emit8_8(Z80_PFX_CB, 0x2C); }
static void z80_srl_d(void) { cb_emit8_8(Z80_PFX_CB, 0x3A); }
static void z80_srl_h(void) { cb_emit8_8(Z80_PFX_CB, 0x3C); }

static void z80_zero_hl_bytes(u8 nbytes) {
    u8 k;
    for (k = 0; k < nbytes; k++) {
        cb_emit8_8(Z80_LD_MHL_N, 0x00);
        if (k + 1 < nbytes)
            cb_emit8(Z80_INC_HL);
    }
}

static void z80_neg_hl(void) {
    cb_emit8(Z80_XOR_A);
    cb_emit8(Z80_SUB_L);
    cb_emit8(Z80_LD_L_A);
    cb_emit8(Z80_SBC_A_A);
    cb_emit8(Z80_SUB_H);
    cb_emit8(Z80_LD_H_A);
}

static void z80_neg_de(void) {
    cb_emit8(Z80_XOR_A);
    cb_emit8(Z80_SUB_E);
    cb_emit8(Z80_LD_E_A);
    cb_emit8(Z80_SBC_A_A);
    cb_emit8(Z80_SUB_D);
    cb_emit8(Z80_LD_D_A);
}

static size_t z80_cur_addr(void) { return cb_cur_addr(); }

static void z80_call(size_t target_addr) {
    if (Z80_IS24())
        z24_mat_kind = Z24_MAT_NONE;
    cb_emit8_16(Z80_CALL, (u16)target_addr);
}

static void z80_call_helper(u16 hid, u16 entry_off) {
    cb_add_helper_reloc(hid, entry_off, cb_pc(), cb_cur_addr());
    if (hid == HZ80_MUL || hid == HZ80_UDIVMOD || hid == HZ80_SDIVMOD || hid == HZ80_BFRAME) {
        cb_emit8_16(Z80_CALL, 0);
        return;
    }
    z80_call(0);
}

static void z80_fn_end(const FnSig *sig, const LocalVar *locals, int total_locals) {
    int i;
    u16 param_bytes = 0;
    u16 out_bytes = 0;
    u8 out_words;
    u8 extra_words = 0;
    (void)locals;
    (void)total_locals;

    for (i = 0; i < (int)sig->in_cnt; i++)
        param_bytes += z80_slot_bytes(FN_IN_TYPE(sig, i));
    for (i = 0; i < (int)sig->out_cnt; i++)
        out_bytes += z80_slot_bytes(FN_OUT_TYPE(sig, i));
    out_words = (u8)(out_bytes / 2);
    /* DE, BC, DE', BC' hold up to 4 16-bit words; words 5..8 spill to scratch */
    {
        typedef char ir4_z80_max_outs_check[(IR4_MAX_OUTS <= 4) ? 1 : -1];
        (void)sizeof(ir4_z80_max_outs_check);
    }
    if (out_words > 8)
        ir4_die("Z80 return values exceed 16 bytes");

    if (Z80_IS24() && z24_bframe_bytes > 0) {
        z80_peep_barrier();
        cb_emit8_16(Z80_LD_BC_NN, z24_bframe_bytes);
        z80_call_helper(HZ80_BFRAME, 6);
    }

    /* Pop return values from evaluation stack before unwinding locals */
    if (out_words >= 1)
        z80_pop(Z80_POP_DE);
    if (out_words >= 2)
        cb_emit8(Z80_POP_BC);
    if (out_words >= 3) {
        cb_emit8(Z80_EXX);
        cb_emit8(Z80_POP_DE);
        if (out_words >= 4)
            cb_emit8(Z80_POP_BC);
        cb_emit8(Z80_EXX);
    }
    if (out_words > 4) {
        u8 k;
        extra_words = (u8)(out_words - 4);
        for (k = 0; k < extra_words; k++) {
            cb_emit8(Z80_POP_HL);
            cb_emit8(Z80_LD_NN_HL);
            z80_emit_scratch_addr((u8)(k * 2));
        }
    }

    /* Drop non-parameter locals without disturbing DE/BC/DE'/BC' */
    if (z80_local_bytes > 0 && z80_local_bytes <= 8) {
        u16 words = (u16)(z80_local_bytes / 2);
        u16 k;
        for (k = 0; k < words; k++)
            cb_emit8(Z80_POP_AF);
    } else if (z80_local_bytes > 8) {
        cb_emit8_16(Z80_LD_HL_NN, z80_local_bytes);
        cb_emit8(Z80_ADD_HL_SP);
        cb_emit8(Z80_LD_SP_HL);
    }

    if (param_bytes == 0 && out_words == 0) {
        cb_emit8(Z80_RET);
        return;
    }

    cb_emit8(Z80_POP_HL); /* Return address */
    for (i = 0; i < (int)(param_bytes / 2); i++)
        cb_emit8(Z80_POP_AF);

    if (extra_words > 0) {
        u8 k;
        cb_emit8(Z80_LD_NN_HL);
        z80_emit_scratch_addr(8);
        for (k = extra_words; k > 0; k--) {
            cb_emit8(Z80_LD_HL_MNN);
            z80_emit_scratch_addr((u8)((k - 1) * 2));
            cb_emit8(Z80_PUSH_HL);
        }
        cb_emit8(Z80_LD_HL_MNN);
        z80_emit_scratch_addr(8);
    }
    if (out_words >= 3) {
        cb_emit8(Z80_EXX);
        if (out_words >= 4)
            cb_emit8(Z80_PUSH_BC);
        cb_emit8(Z80_PUSH_DE);
        cb_emit8(Z80_EXX);
    }
    if (out_words >= 2)
        cb_emit8(Z80_PUSH_BC);
    if (out_words >= 1)
        cb_emit8(Z80_PUSH_DE);

    cb_emit8(Z80_JP_HL);
}

static int z80_tail_call(size_t target_addr, const FnSig *sig, const FnSig *callee,
                         const LocalVar *locals, int total_locals) {
    (void)locals;
    (void)total_locals;
    if (cb_is_banked() && callee != sig)
        return 0;
    if (sig->in_cnt != 0 || callee->in_cnt != 0 || sig->out_cnt != callee->out_cnt ||
        z80_local_bytes > 0 || (Z80_IS24() && z24_bframe_bytes > 0))
        return 0;
    z80_peep_fence();
    cb_emit8_16(Z80_JP, (u16)target_addr);
    return 1;
}

static void z80_call_extern(const FnSig *sig) {
    u8 used_bc = 0;
    u8 used_de = 0;
    u8 used_hl = 0;
    int i;

    if (!FN_FLAG(sig, FN_FL_HAS_ADDR))
        ir4_die("Z80 extern requires a fixed address");
    if (sig->out_cnt > 1)
        ir4_die("Z80 extern supports at most 1 return value");

    z80_peep_barrier();
    for (i = sig->in_cnt; i > 0; i--) {
        const char *r = FN_EXT_IN_REG(sig, i - 1);
        int is_a24 = (Z80_IS24() && FN_IN_TYPE(sig, i - 1) == TY_A);
        if (strcmp(r, "BC") == 0 || strcmp(r, "C") == 0) {
            cb_emit8(Z80_POP_BC);
            used_bc = 1;
        } else if (strcmp(r, "B") == 0) {
            cb_emit8(Z80_POP_BC);
            cb_emit8(Z80_LD_B_C);
            used_bc = 1;
        } else if (strcmp(r, "DE") == 0 || strcmp(r, "E") == 0) {
            cb_emit8(Z80_POP_DE);
            used_de = 1;
        } else if (strcmp(r, "D") == 0) {
            cb_emit8(Z80_POP_DE);
            cb_emit8(Z80_LD_D_E);
            used_de = 1;
        } else if (strcmp(r, "HL") == 0 || strcmp(r, "L") == 0) {
            cb_emit8(Z80_POP_HL);
            used_hl = 1;
        } else if (strcmp(r, "H") == 0) {
            cb_emit8(Z80_POP_HL);
            cb_emit8(Z80_LD_H_L);
            used_hl = 1;
        } else if (strcmp(r, "A") == 0) {
            if (!used_hl) {
                cb_emit8(Z80_POP_HL);
                cb_emit8(Z80_LD_A_L);
            } else if (!used_de) {
                cb_emit8(Z80_POP_DE);
                cb_emit8(Z80_LD_A_E);
            } else if (!used_bc) {
                cb_emit8(Z80_POP_BC);
                cb_emit8(Z80_LD_A_C);
            } else
                ir4_die("Z80 extern: no free register pair for A");
        } else {
            ir4_die("unknown Z80 extern register");
        }
        if (is_a24)
            cb_emit8(Z80_POP_AF);
    }

    z80_call(sig->addr);

    if (sig->out_cnt == 1) {
        const char *r = FN_EXT_OUT_REG(sig);
        int is_a24 = (Z80_IS24() && FN_OUT_TYPE(sig, 0) == TY_A);
        if (!Z80_IS24()) {
            if (strcmp(r, "HL") == 0) {
                z80_push(Z80_PUSH_HL);
                return;
            } else if (strcmp(r, "DE") == 0) {
                z80_push(Z80_PUSH_DE);
                return;
            } else if (strcmp(r, "BC") == 0) {
                cb_emit8(Z80_PUSH_BC);
                return;
            }
        }
        if (strcmp(r, "DE") == 0) {
            cb_emit8(Z80_EX_DE_HL);
        } else if (strcmp(r, "BC") == 0) {
            cb_emit8(Z80_LD_H_B);
            cb_emit8(Z80_LD_L_C);
        } else if (strcmp(r, "A") == 0) {
            cb_emit8(Z80_LD_L_A);
            cb_emit8_8(Z80_LD_H_N, 0x00);
        } else if (strcmp(r, "B") == 0) {
            cb_emit8(Z80_LD_L_B);
            cb_emit8_8(Z80_LD_H_N, 0x00);
        } else if (strcmp(r, "C") == 0) {
            cb_emit8(Z80_LD_L_C);
            cb_emit8_8(Z80_LD_H_N, 0x00);
        } else if (strcmp(r, "D") == 0) {
            cb_emit8(Z80_LD_L_D);
            cb_emit8_8(Z80_LD_H_N, 0x00);
        } else if (strcmp(r, "E") == 0) {
            cb_emit8(Z80_LD_L_E);
            cb_emit8_8(Z80_LD_H_N, 0x00);
        } else if (strcmp(r, "H") == 0) {
            cb_emit8(Z80_LD_L_H);
            cb_emit8_8(Z80_LD_H_N, 0x00);
        } else if (strcmp(r, "L") == 0) {
            cb_emit8_8(Z80_LD_H_N, 0x00);
        } else if (strcmp(r, "HL") != 0) {
            ir4_die("unknown Z80 extern return register");
        }
        if (is_a24) {
            cb_emit8_16(Z80_LD_DE_NN, 0x0000);
            cb_emit8(Z80_PUSH_DE);
        }
        z80_push(Z80_PUSH_HL);
    }
}

static void z80_push_w(i32 val) {
    cb_emit8_16(Z80_LD_HL_NN, (u16)val);
    z80_push(Z80_PUSH_HL);
}

static void z80_push_i32(i32 val) {
    u32 u = (u32)val;
    cb_emit8_16(Z80_LD_HL_NN, (u16)((u >> 16) & 0xFFFFU));
    cb_emit8(Z80_PUSH_HL);
    cb_emit8_16(Z80_LD_HL_NN, (u16)(u & 0xFFFFU));
    z80_push(Z80_PUSH_HL);
}

static void z80_push_f(double val) {
    float f = (float)val;
    u32 bits;
    memcpy(&bits, &f, 4);
    z80_push_i32((i32)bits);
}

static void z80_stack_op(StackOp op, StackType t1, StackType t2) {
    u8 is4_1 = (z80_slot_bytes(t1) == 4);
    u8 is4_2 = (z80_slot_bytes(t2) == 4);
    switch (op) {
    case OP_DUP:
        if (is4_1) {
            z80_pop(Z80_POP_DE);
            cb_emit8(Z80_POP_BC);
            cb_emit8(Z80_PUSH_BC);
            cb_emit8(Z80_PUSH_DE);
            cb_emit8(Z80_PUSH_BC);
            z80_push(Z80_PUSH_DE);
        } else {
            z80_pop(Z80_POP_HL);
            cb_emit8(Z80_PUSH_HL);
            z80_push(Z80_PUSH_HL);
        }
        break;
    case OP_DROP:
        z80_pop(Z80_POP_HL);
        if (is4_1)
            cb_emit8(Z80_POP_HL);
        break;
    case OP_SWAP:
        if (!is4_1 && !is4_2) {
            z80_pop(Z80_POP_HL);
            cb_emit8(Z80_EX_SP_HL);
            z80_push(Z80_PUSH_HL);
        } else if (is4_1 && !is4_2) {
            z80_pop(Z80_POP_DE);
            cb_emit8(Z80_POP_BC);
            cb_emit8(Z80_POP_HL);
            cb_emit8(Z80_PUSH_BC);
            cb_emit8(Z80_PUSH_DE);
            z80_push(Z80_PUSH_HL);
        } else if (!is4_1 && is4_2) {
            z80_pop(Z80_POP_HL);
            cb_emit8(Z80_POP_DE);
            cb_emit8(Z80_POP_BC);
            cb_emit8(Z80_PUSH_HL);
            cb_emit8(Z80_PUSH_BC);
            z80_push(Z80_PUSH_DE);
        } else {
            z80_pop(Z80_POP_DE);
            cb_emit8(Z80_POP_HL);
            cb_emit8(Z80_POP_BC);
            cb_emit8(Z80_EX_SP_HL);
            cb_emit8(Z80_PUSH_DE);
            cb_emit8(Z80_PUSH_HL);
            cb_emit8(Z80_PUSH_BC);
        }
        break;
    default:
        ir4_die("unimplemented Z80 stack op");
    }
}

static void z80_alu_hl_de(u8 op_e, u8 op_d) {
    cb_emit8(Z80_LD_A_L);
    cb_emit8(op_e);
    cb_emit8(Z80_LD_L_A);
    cb_emit8(Z80_LD_A_H);
    cb_emit8(op_d);
    cb_emit8(Z80_LD_H_A);
}

static void z80_sub32_hl_bc_de(void) {
    cb_emit8(Z80_OR_A);
    z80_sbc_hl_bc();
    cb_emit8(Z80_EX_SP_HL);
    z80_sbc_hl_de();
    cb_emit8(Z80_POP_DE);
}

static void z80_emit_signed_cmp_result(u8 invert) {
    /* Signed lhs < rhs iff (S ^ P/V) */
    u16 a0 = (u16)cb_cur_addr();
    u8 cc = invert ? Z80_JP_P : Z80_JP_M;
    z80_emit_jp(Z80_JP_PE, (u16)(a0 + 11)); /* ovf */
    z80_emit_jp(cc, (u16)(a0 + 14));        /* set_true */
    cb_emit8_16(Z80_LD_HL_NN, 0x0000);      /* set_false */
    cb_emit8_8(Z80_JR, 0x06);               /* done */
    z80_emit_jp(cc, (u16)(a0 + 6));         /* ovf: set_false */
    cb_emit8_16(Z80_LD_HL_NN, 0x0001);      /* set_true */
}

static void z80_int_alu(IrOp op) {
    z80_pop(Z80_POP_DE); /* rhs */
    cb_emit8(Z80_POP_HL); /* lhs */

    switch (op) {
    case OP_ADD:
    case OP_AADD:
    case OP_AADD32:
        cb_emit8(Z80_ADD_HL_DE);
        break;
    case OP_SUB:
    case OP_ASUB:
    case OP_ADIFF:
        cb_emit8(Z80_OR_A);
        z80_sbc_hl_de();
        break;
    case OP_MUL:
        z80_call_helper(HZ80_MUL, 0);
        break;
    case OP_DIV:
        z80_call_helper(HZ80_SDIVMOD, 0);
        break;
    case OP_MOD:
        z80_call_helper(HZ80_SDIVMOD, 0);
        cb_emit8(Z80_EX_DE_HL);
        break;
    case OP_UDIV:
        z80_call_helper(HZ80_UDIVMOD, 0);
        break;
    case OP_UMOD:
        z80_call_helper(HZ80_UDIVMOD, 0);
        cb_emit8(Z80_EX_DE_HL);
        break;
    case OP_DIVMOD:
        z80_call_helper(HZ80_SDIVMOD, 0);
        cb_emit8(Z80_PUSH_DE);
        break;
    case OP_UDIVMOD:
        z80_call_helper(HZ80_UDIVMOD, 0);
        cb_emit8(Z80_PUSH_DE);
        break;
    case OP_AND:
        z80_alu_hl_de(Z80_AND_E, Z80_AND_D);
        break;
    case OP_OR:
        z80_alu_hl_de(Z80_OR_E, Z80_OR_D);
        break;
    case OP_XOR:
        z80_alu_hl_de(Z80_XOR_E, Z80_XOR_D);
        break;
    case OP_LSHIFT:
        cb_emit8(Z80_LD_B_E);
        cb_emit8(Z80_INC_B);
        cb_emit8_8(Z80_JR, 1);
        cb_emit8(Z80_ADD_HL_HL);
        cb_emit8_8(Z80_DJNZ, (u8)-3);
        break;
    case OP_RSHIFT:
        cb_emit8(Z80_LD_B_E);
        cb_emit8(Z80_INC_B);
        cb_emit8_8(Z80_JR, 4);
        z80_srl_h();
        z80_rr_l();
        cb_emit8_8(Z80_DJNZ, (u8)-6);
        break;
    case OP_ARSHIFT:
        cb_emit8(Z80_LD_B_E);
        cb_emit8(Z80_INC_B);
        cb_emit8_8(Z80_JR, 4);
        z80_sra_h();
        z80_rr_l();
        cb_emit8_8(Z80_DJNZ, (u8)-6);
        break;
    default:
        ir4_die("unimplemented Z80 ALU op");
    }
    z80_push(Z80_PUSH_HL);
}

static void z80_emit_cmp_flags_to_bool(IrOp op) {
    switch (op) {
    case OP_EQ:
    case OP_AEQ:
        cb_emit8_16(Z80_LD_HL_NN, 0x0001);
        cb_emit8_8(Z80_JR_Z, 3);
        cb_emit8_16(Z80_LD_HL_NN, 0x0000);
        break;
    case OP_NE:
    case OP_ANE:
        cb_emit8_16(Z80_LD_HL_NN, 0x0001);
        cb_emit8_8(Z80_JR_NZ, 3);
        cb_emit8_16(Z80_LD_HL_NN, 0x0000);
        break;
    case OP_ULT:
    case OP_UGT:
    case OP_ALT:
    case OP_AGT:
        cb_emit8_16(Z80_LD_HL_NN, 0x0001);
        cb_emit8_8(Z80_JR_C, 3);
        cb_emit8_16(Z80_LD_HL_NN, 0x0000);
        break;
    case OP_UGE:
    case OP_ULE:
    case OP_AGE:
    case OP_ALE:
        cb_emit8_16(Z80_LD_HL_NN, 0x0001);
        cb_emit8_8(Z80_JR_NC, 3);
        cb_emit8_16(Z80_LD_HL_NN, 0x0000);
        break;
    case OP_LT:
    case OP_GT:
        z80_emit_signed_cmp_result(0);
        break;
    case OP_GE:
    case OP_LE:
        z80_emit_signed_cmp_result(1);
        break;
    default:
        ir4_die("unimplemented Z80 comparison op");
    }
    z80_push(Z80_PUSH_HL);
}

static void z80_int_cmp(IrOp op) {
    if (op == OP_GT || op == OP_LE || op == OP_UGT || op == OP_ULE || op == OP_AGT ||
        op == OP_ALE) {
        z80_pop(Z80_POP_HL); /* rhs */
        cb_emit8(Z80_POP_DE); /* lhs */
    } else {
        z80_pop(Z80_POP_DE); /* rhs */
        cb_emit8(Z80_POP_HL); /* lhs */
    }

    cb_emit8(Z80_OR_A);
    z80_sbc_hl_de();
    z80_emit_cmp_flags_to_bool(op);
}

static int z80_cmp_imm(IrOp op, i32 imm) {
    u16 v = (u16)imm;
    u8 swap_ops;

    if (op < OP_EQ || op > OP_UGE)
        return 0;

    if (v == 0) {
        if (op == OP_EQ || op == OP_NE) {
            z80_pop(Z80_POP_HL);
            cb_emit8(Z80_LD_A_H);
            cb_emit8(Z80_OR_L);
            z80_emit_cmp_flags_to_bool(op);
            return 1;
        }
        if (op == OP_LT || op == OP_GE) {
            z80_pop(Z80_POP_HL);
            cb_emit8(Z80_LD_A_H);
            if (op == OP_GE)
                cb_emit8(Z80_CPL);
            cb_emit8(Z80_RLCA);
            cb_emit8_8(Z80_AND_N, 0x01);
            cb_emit8(Z80_LD_L_A);
            cb_emit8_8(Z80_LD_H_N, 0x00);
            z80_push(Z80_PUSH_HL);
            return 1;
        }
    }

    swap_ops = (op == OP_GT || op == OP_LE || op == OP_UGT || op == OP_ULE);
    if (swap_ops) {
        z80_pop(Z80_POP_DE);
        cb_emit8_16(Z80_LD_HL_NN, v);
    } else {
        z80_pop(Z80_POP_HL);
        cb_emit8_16(Z80_LD_DE_NN, v);
    }

    cb_emit8(Z80_OR_A);
    z80_sbc_hl_de();
    z80_emit_cmp_flags_to_bool(op);
    return 1;
}

static void z80_emit_deref_hl(IrOp op) {
    switch (op) {
    case OP_U8FETCH:
        cb_emit8(Z80_LD_L_MHL);
        cb_emit8_8(Z80_LD_H_N, 0x00);
        z80_push(Z80_PUSH_HL);
        break;
    case OP_I8FETCH:
        cb_emit8(Z80_LD_L_MHL);
        cb_emit8(Z80_LD_A_L);
        cb_emit8(Z80_RLA);
        cb_emit8(Z80_SBC_A_A);
        cb_emit8(Z80_LD_H_A);
        z80_push(Z80_PUSH_HL);
        break;
    case OP_I8STORE:
        cb_emit8(Z80_POP_DE);
        cb_emit8(Z80_LD_MHL_E);
        break;
    case OP_AFETCH:
        if (Z80_IS24()) {
            cb_emit8(Z80_LD_E_MHL);
            cb_emit8(Z80_INC_HL);
            cb_emit8(Z80_LD_D_MHL);
            cb_emit8(Z80_INC_HL);
            cb_emit8(Z80_LD_C_MHL);
            cb_emit8_8(Z80_LD_B_N, 0x00);
            cb_emit8(Z80_PUSH_BC);
            z80_push(Z80_PUSH_DE);
            break;
        }
        /* fall through for 16-bit :a */
    case OP_FETCH:
    case OP_I16FETCH:
    case OP_U16FETCH:
        cb_emit8(Z80_LD_E_MHL);
        cb_emit8(Z80_INC_HL);
        cb_emit8(Z80_LD_D_MHL);
        cb_emit8(Z80_EX_DE_HL);
        z80_push(Z80_PUSH_HL);
        break;
    case OP_ASTORE:
        if (Z80_IS24()) {
            cb_emit8(Z80_POP_DE);
            cb_emit8(Z80_LD_MHL_E);
            cb_emit8(Z80_INC_HL);
            cb_emit8(Z80_LD_MHL_D);
            cb_emit8(Z80_INC_HL);
            cb_emit8(Z80_POP_DE);
            cb_emit8(Z80_LD_MHL_E);
            break;
        }
        /* fall through for 16-bit :a */
    case OP_STORE:
    case OP_I16STORE:
        cb_emit8(Z80_POP_DE);
        cb_emit8(Z80_LD_MHL_E);
        cb_emit8(Z80_INC_HL);
        cb_emit8(Z80_LD_MHL_D);
        break;
    case OP_FFETCH:
    case OP_I32FETCH:
        cb_emit8(Z80_LD_E_MHL);
        cb_emit8(Z80_INC_HL);
        cb_emit8(Z80_LD_D_MHL);
        cb_emit8(Z80_INC_HL);
        cb_emit8(Z80_LD_C_MHL);
        cb_emit8(Z80_INC_HL);
        cb_emit8(Z80_LD_B_MHL);
        cb_emit8(Z80_PUSH_BC);
        z80_push(Z80_PUSH_DE);
        break;
    case OP_FSTORE:
    case OP_I32STORE:
        cb_emit8(Z80_POP_DE);
        cb_emit8(Z80_LD_MHL_E);
        cb_emit8(Z80_INC_HL);
        cb_emit8(Z80_LD_MHL_D);
        cb_emit8(Z80_INC_HL);
        cb_emit8(Z80_POP_DE);
        cb_emit8(Z80_LD_MHL_E);
        cb_emit8(Z80_INC_HL);
        cb_emit8(Z80_LD_MHL_D);
        break;
    default:
        ir4_die("unexpected Z80 deref op");
    }
}

static void z80_common_op(IrOp op) {
    switch (op) {
    case OP_ADD:
    case OP_SUB:
    case OP_MUL:
    case OP_DIV:
    case OP_MOD:
    case OP_DIVMOD:
    case OP_UDIV:
    case OP_UMOD:
    case OP_UDIVMOD:
    case OP_AND:
    case OP_OR:
    case OP_XOR:
    case OP_LSHIFT:
    case OP_RSHIFT:
    case OP_ARSHIFT:
        z80_int_alu(op);
        break;
    case OP_INVERT:
        z80_pop(Z80_POP_HL);
        cb_emit8(Z80_LD_A_L);
        cb_emit8(Z80_CPL);
        cb_emit8(Z80_LD_L_A);
        cb_emit8(Z80_LD_A_H);
        cb_emit8(Z80_CPL);
        cb_emit8(Z80_LD_H_A);
        z80_push(Z80_PUSH_HL);
        break;
    case OP_FNEG:
        z80_pop(Z80_POP_HL);
        cb_emit8(Z80_POP_DE);
        cb_emit8(Z80_LD_A_D);
        cb_emit8_8(Z80_XOR_N, 0x80);
        cb_emit8(Z80_LD_D_A);
        cb_emit8(Z80_PUSH_DE);
        z80_push(Z80_PUSH_HL);
        break;
    case OP_FADD:
    case OP_FSUB:
    case OP_FMUL:
    case OP_FDIV:
    case OP_FEQ:
    case OP_FNE:
    case OP_FLT:
    case OP_FGT:
    case OP_FLE:
    case OP_FGE:
    case OP_W2F:
    case OP_F2W:
    case OP_I322F:
    case OP_F2I32:
        ir4_die("Z80 float ops handled by lib/fp32.ir4");
        break;
    case OP_EQ:
    case OP_NE:
    case OP_LT:
    case OP_GE:
    case OP_GT:
    case OP_LE:
    case OP_ULT:
    case OP_UGE:
    case OP_UGT:
    case OP_ULE:
        z80_int_cmp(op);
        break;
    case OP_SEXT:
        z80_pop(Z80_POP_HL);
        cb_emit8(Z80_LD_A_L);
        cb_emit8(Z80_RLA);
        cb_emit8(Z80_SBC_A_A);
        cb_emit8(Z80_LD_H_A);
        z80_push(Z80_PUSH_HL);
        break;
    case OP_W2I32:
        z80_pop(Z80_POP_DE);
        cb_emit8(Z80_LD_A_D);
        cb_emit8(Z80_RLA);
        cb_emit8(Z80_SBC_A_A);
        cb_emit8(Z80_LD_H_A);
        cb_emit8(Z80_LD_L_A);
        cb_emit8(Z80_PUSH_HL);
        z80_push(Z80_PUSH_DE);
        break;
    case OP_U2I32:
        z80_pop(Z80_POP_DE);
        cb_emit8_16(Z80_LD_HL_NN, 0x0000);
        cb_emit8(Z80_PUSH_HL);
        z80_push(Z80_PUSH_DE);
        break;
    case OP_I322W:
        z80_pop(Z80_POP_DE);
        cb_emit8(Z80_POP_HL);
        z80_push(Z80_PUSH_DE);
        break;
    case OP_INV32:
        z80_pop(Z80_POP_DE);
        cb_emit8(Z80_POP_HL);
        cb_emit8(Z80_LD_A_E);
        cb_emit8(Z80_CPL);
        cb_emit8(Z80_LD_E_A);
        cb_emit8(Z80_LD_A_D);
        cb_emit8(Z80_CPL);
        cb_emit8(Z80_LD_D_A);
        cb_emit8(Z80_LD_A_L);
        cb_emit8(Z80_CPL);
        cb_emit8(Z80_LD_L_A);
        cb_emit8(Z80_LD_A_H);
        cb_emit8(Z80_CPL);
        cb_emit8(Z80_LD_H_A);
        cb_emit8(Z80_PUSH_HL);
        z80_push(Z80_PUSH_DE);
        break;
    case OP_ADD32:
        z80_pop(Z80_POP_BC);
        cb_emit8(Z80_POP_DE);
        cb_emit8(Z80_POP_HL);
        cb_emit8(Z80_ADD_HL_BC);
        cb_emit8(Z80_EX_SP_HL);
        z80_adc_hl_de();
        cb_emit8(Z80_POP_DE);
        cb_emit8(Z80_PUSH_HL);
        z80_push(Z80_PUSH_DE);
        break;
    case OP_SUB32:
        z80_pop(Z80_POP_BC);
        cb_emit8(Z80_POP_DE);
        cb_emit8(Z80_POP_HL);
        z80_sub32_hl_bc_de();
        cb_emit8(Z80_PUSH_HL);
        z80_push(Z80_PUSH_DE);
        break;
    case OP_AND32:
    case OP_OR32:
    case OP_XOR32: {
        u8 lo_c = (op == OP_AND32) ? Z80_AND_C : (op == OP_OR32) ? Z80_OR_C : Z80_XOR_C;
        u8 lo_b = (op == OP_AND32) ? Z80_AND_B : (op == OP_OR32) ? Z80_OR_B : Z80_XOR_B;
        u8 hi_e = (op == OP_AND32) ? Z80_AND_E : (op == OP_OR32) ? Z80_OR_E : Z80_XOR_E;
        u8 hi_d = (op == OP_AND32) ? Z80_AND_D : (op == OP_OR32) ? Z80_OR_D : Z80_XOR_D;
        z80_pop(Z80_POP_BC);
        cb_emit8(Z80_POP_DE);
        cb_emit8(Z80_POP_HL);
        z80_alu_hl_de(lo_c, lo_b);
        cb_emit8(Z80_EX_SP_HL);
        z80_alu_hl_de(hi_e, hi_d);
        cb_emit8(Z80_POP_DE);
        cb_emit8(Z80_PUSH_HL);
        z80_push(Z80_PUSH_DE);
        break;
    }
    case OP_EQ32:
    case OP_NE32:
        z80_pop(Z80_POP_BC);
        cb_emit8(Z80_POP_DE);
        cb_emit8(Z80_POP_HL);
        z80_sub32_hl_bc_de();
        cb_emit8(Z80_LD_A_H);
        cb_emit8(Z80_OR_L);
        cb_emit8(Z80_OR_D);
        cb_emit8(Z80_OR_E);
        cb_emit8_8(op == OP_EQ32 ? Z80_JR_Z : Z80_JR_NZ, 0x05);
        cb_emit8_16(Z80_LD_HL_NN, 0x0000);
        cb_emit8_8(Z80_JR, 0x03);
        cb_emit8_16(Z80_LD_HL_NN, 0x0001);
        z80_push(Z80_PUSH_HL);
        break;
    case OP_ULT32:
    case OP_UGE32:
    case OP_UGT32:
    case OP_ULE32:
    case OP_LT32:
    case OP_GE32:
    case OP_GT32:
    case OP_LE32: {
        u8 swap_ops = (op == OP_UGT32 || op == OP_ULE32 || op == OP_GT32 || op == OP_LE32);
        u8 invert = (op == OP_UGE32 || op == OP_ULE32 || op == OP_GE32 || op == OP_LE32);
        u8 is_signed = (op >= OP_LT32 && op <= OP_GE32);
        if (swap_ops)
            z80_stack_op(OP_SWAP, TY_I32, TY_I32);
        z80_pop(Z80_POP_BC);
        cb_emit8(Z80_POP_DE);
        cb_emit8(Z80_POP_HL);
        z80_sub32_hl_bc_de();
        if (is_signed) {
            z80_emit_signed_cmp_result(invert);
        } else {
            cb_emit8_8(invert ? Z80_JR_NC : Z80_JR_C, 0x05);
            cb_emit8_16(Z80_LD_HL_NN, 0x0000);
            cb_emit8_8(Z80_JR, 0x03);
            cb_emit8_16(Z80_LD_HL_NN, 0x0001);
        }
        z80_push(Z80_PUSH_HL);
        break;
    }
    case OP_MUL32:
    case OP_DIV32:
    case OP_MOD32:
    case OP_DIVMOD32:
    case OP_UDIV32:
    case OP_UMOD32:
    case OP_UDIVMOD32:
    case OP_SHL32:
    case OP_RSHR32:
    case OP_ASHR32:
        ir4_die("Z80 i32 mul/div/shift handled by lib/i32.ir4");
        break;
    default:
        ir4_die("unimplemented Z80 op");
    }
}

static size_t z80_emit_br_fwd(BranchCond cond) {
    size_t patch_pos;
    if (cond == BR_JZ) {
        z80_pop(Z80_POP_HL);
        cb_emit8(Z80_LD_A_H);
        cb_emit8(Z80_OR_L);
        cb_emit8(Z80_JP_Z);
    } else {
        if (Z80_IS24())
            z24_mat_kind = Z24_MAT_NONE;
        cb_emit8(Z80_JP);
    }
    patch_pos = cb_pc();
    cb_emit16(0x0000);
    return patch_pos;
}

static void z80_emit_br_back(BranchCond cond, size_t target_addr) {
    if (cond == BR_JZ) {
        z80_pop(Z80_POP_HL);
        cb_emit8(Z80_LD_A_H);
        cb_emit8(Z80_OR_L);
        z80_emit_jp(Z80_JP_Z, (u16)target_addr);
    } else {
        if (Z80_IS24())
            z24_mat_kind = Z24_MAT_NONE;
        z80_emit_jp(Z80_JP, (u16)target_addr);
    }
}

static int z80_cmp_br_emit(IrOp op, int has_imm, i32 imm, int is_fwd, size_t target_addr,
                           size_t *patch_offset) {
    u8 swap_ops;
    u8 jcc = 0;

    if (op < OP_EQ || op > (Z80_IS24() ? OP_UGE : OP_AGE))
        return 0;

    if (has_imm && imm == 0 && (op == OP_EQ || op == OP_NE || op == OP_AEQ || op == OP_ANE)) {
        z80_pop(Z80_POP_HL);
        cb_emit8(Z80_LD_A_H);
        cb_emit8(Z80_OR_L);
        jcc = (op == OP_EQ || op == OP_AEQ) ? Z80_JP_NZ : Z80_JP_Z;
        if (is_fwd) {
            cb_emit8(jcc);
            *patch_offset = cb_pc();
            cb_emit16(0x0000);
        } else {
            z80_emit_jp(jcc, (u16)target_addr);
        }
        return 1;
    }

    swap_ops = (op == OP_GT || op == OP_LE || op == OP_UGT || op == OP_ULE || op == OP_AGT ||
                op == OP_ALE);
    if (has_imm) {
        if (swap_ops) {
            z80_pop(Z80_POP_DE);
            cb_emit8_16(Z80_LD_HL_NN, (u16)imm);
        } else {
            z80_pop(Z80_POP_HL);
            cb_emit8_16(Z80_LD_DE_NN, (u16)imm);
        }
    } else {
        if (swap_ops) {
            z80_pop(Z80_POP_HL);
            cb_emit8(Z80_POP_DE);
        } else {
            z80_pop(Z80_POP_DE);
            cb_emit8(Z80_POP_HL);
        }
    }

    cb_emit8(Z80_OR_A);
    z80_sbc_hl_de();

    switch (op) {
    case OP_EQ:
    case OP_AEQ:
        jcc = Z80_JP_NZ;
        break;
    case OP_NE:
    case OP_ANE:
        jcc = Z80_JP_Z;
        break;
    case OP_ULT:
    case OP_UGT:
    case OP_ALT:
    case OP_AGT:
        jcc = Z80_JP_NC;
        break;
    case OP_UGE:
    case OP_ULE:
    case OP_AGE:
    case OP_ALE:
        jcc = Z80_JP_C;
        break;
    case OP_LT:
    case OP_GT:
    case OP_GE:
    case OP_LE: {
        u16 a0 = (u16)cb_cur_addr();
        u8 is_lt = (op == OP_LT || op == OP_GT);
        if (is_fwd) {
            u8 skip_noov = is_lt ? Z80_JP_M : Z80_JP_P;
            u8 skip_ov = is_lt ? Z80_JP_P : Z80_JP_M;
            z80_emit_jp(Z80_JP_PE, (u16)(a0 + 8));
            z80_emit_jp(skip_noov, (u16)(a0 + 14));
            cb_emit8_8(Z80_JR, 3);
            z80_emit_jp(skip_ov, (u16)(a0 + 14));
            cb_emit8(Z80_JP);
            *patch_offset = cb_pc();
            cb_emit16(0x0000);
        } else {
            u8 j_noov = is_lt ? Z80_JP_P : Z80_JP_M;
            u8 j_ov = is_lt ? Z80_JP_M : Z80_JP_P;
            z80_emit_jp(Z80_JP_PE, (u16)(a0 + 8));
            z80_emit_jp(j_noov, (u16)target_addr);
            cb_emit8_8(Z80_JR, 3);
            z80_emit_jp(j_ov, (u16)target_addr);
        }
        return 1;
    }
    default:
        return 0;
    }

    if (is_fwd) {
        cb_emit8(jcc);
        *patch_offset = cb_pc();
        cb_emit16(0x0000);
    } else {
        z80_emit_jp(jcc, (u16)target_addr);
    }
    return 1;
}

static int z80_cmp_br_fwd(IrOp op, int has_imm, i32 imm, size_t *patch_offset) {
    return z80_cmp_br_emit(op, has_imm, imm, 1, 0, patch_offset);
}

static int z80_cmp_br_back(IrOp op, int has_imm, i32 imm, size_t target_addr) {
    return z80_cmp_br_emit(op, has_imm, imm, 0, target_addr, NULL);
}

static size_t z80_emit_jtab(int count) {
    size_t tbl_addr_pc, tbl_off;
    int k;
    u16 tbl_addr;
    z80_pop(Z80_POP_HL);
    if (Z80_IS24())
        z24_mat_kind = Z24_MAT_NONE;
    cb_emit8(Z80_ADD_HL_HL);
    tbl_addr = (u16)(cb_cur_addr() + 9);
    tbl_addr_pc = cb_pc() + 1;
    cb_emit8_16(Z80_LD_DE_NN, tbl_addr);
    cb_add_sec_reloc(2, tbl_addr_pc, tbl_addr);
    cb_emit8(Z80_ADD_HL_DE);
    cb_emit8(Z80_LD_E_MHL);
    cb_emit8(Z80_INC_HL);
    cb_emit8(Z80_LD_D_MHL);
    cb_emit8(Z80_EX_DE_HL);
    cb_emit8(Z80_JP_HL);
    tbl_off = cb_pc();
    for (k = 0; k < count; k++)
        cb_emit16(0x0000);
    return tbl_off;
}

static void z80_patch_jtab(size_t patch_offset, int idx, int count, size_t target_addr) {
    (void)count;
    cb_patch_locally16(patch_offset + (size_t)idx * 2, (u16)target_addr);
    cb_add_sec_reloc(2, patch_offset + (size_t)idx * 2, target_addr);
}

static void z80_patch_fwd(size_t patch_offset) {
    z80_peep_fence();
    z80_patch_jp(patch_offset, (u16)cb_cur_addr());
}

static int z80_add_imm(int is_addr, i32 imm) {
    if (imm == 0)
        return 1;
    if (Z80_IS24() && is_addr) {
        u16 lo16 = (u16)((u32)imm & 0xFFFFU);
        z80_pop(Z80_POP_HL);
        cb_emit8(Z80_POP_DE);
        cb_emit8_16(Z80_LD_BC_NN, lo16);
        cb_emit8(Z80_ADD_HL_BC);
        if (imm > 0) {
            cb_emit8_8(Z80_JR_NC, 1);
            cb_emit8(Z80_INC_E);
        } else {
            cb_emit8_8(Z80_JR_C, 1);
            cb_emit8(Z80_DEC_E);
        }
        cb_emit8(Z80_PUSH_DE);
        z80_push(Z80_PUSH_HL);
        return 1;
    }
    {
        i16 d = (i16)imm;
        if (d == 0)
            return 1;
        z80_pop(Z80_POP_HL);
        if (d >= -3 && d <= 3) {
            int k;
            u8 op = (d > 0) ? Z80_INC_HL : Z80_DEC_HL;
            int n = (d > 0) ? (int)d : (int)(-d);
            for (k = 0; k < n; k++)
                cb_emit8(op);
        } else {
            cb_emit8_16(Z80_LD_DE_NN, (u16)d);
            cb_emit8(Z80_ADD_HL_DE);
        }
        z80_push(Z80_PUSH_HL);
        return 1;
    }
}

static int z80_shift_imm(IrOp op, u8 count) {
    u8 k;
    if (count == 0)
        return 1;
    if (op == OP_SHL32) {
        if (count == 1 || count == 2) {
            z80_pop(Z80_POP_HL);
            cb_emit8(Z80_POP_DE);
            for (k = 0; k < count; k++) {
                cb_emit8(Z80_ADD_HL_HL);
                z80_rl_e();
                z80_rl_d();
            }
            cb_emit8(Z80_PUSH_DE);
            z80_push(Z80_PUSH_HL);
            return 1;
        }
        if (count == 16) {
            z80_pop(Z80_POP_HL);
            cb_emit8(Z80_POP_DE);
            cb_emit8_16(Z80_LD_DE_NN, 0x0000);
            cb_emit8(Z80_PUSH_HL);
            z80_push(Z80_PUSH_DE);
            return 1;
        }
        return 0;
    }
    if (op == OP_RSHR32) {
        if (count == 1 || count == 2) {
            z80_pop(Z80_POP_HL);
            cb_emit8(Z80_POP_DE);
            for (k = 0; k < count; k++) {
                z80_srl_d();
                z80_rr_e();
                z80_rr_h();
                z80_rr_l();
            }
            cb_emit8(Z80_PUSH_DE);
            z80_push(Z80_PUSH_HL);
            return 1;
        }
        if (count == 16) {
            z80_pop(Z80_POP_HL);
            cb_emit8(Z80_POP_DE);
            cb_emit8_16(Z80_LD_HL_NN, 0x0000);
            cb_emit8(Z80_PUSH_HL);
            z80_push(Z80_PUSH_DE);
            return 1;
        }
        return 0;
    }
    if (op == OP_ASHR32) {
        if (count == 1) {
            z80_pop(Z80_POP_HL);
            cb_emit8(Z80_POP_DE);
            z80_sra_d();
            z80_rr_e();
            z80_rr_h();
            z80_rr_l();
            cb_emit8(Z80_PUSH_DE);
            z80_push(Z80_PUSH_HL);
            return 1;
        }
        return 0;
    }
    if (op != OP_LSHIFT && op != OP_RSHIFT && op != OP_ARSHIFT)
        return 0;
    if (count >= 8) {
        if ((u8)(count - 8) > 4)
            return 0;
        z80_pop(Z80_POP_HL);
        if (op == OP_LSHIFT) {
            cb_emit8(Z80_LD_H_L);
            cb_emit8_8(Z80_LD_L_N, 0x00);
        } else if (op == OP_RSHIFT) {
            cb_emit8(Z80_LD_L_H);
            cb_emit8_8(Z80_LD_H_N, 0x00);
        } else {
            cb_emit8(Z80_LD_L_H);
            cb_emit8(Z80_LD_A_H);
            cb_emit8(Z80_RLA);
            cb_emit8(Z80_SBC_A_A);
            cb_emit8(Z80_LD_H_A);
        }
        count = (u8)(count - 8);
    } else {
        if (count > 4)
            return 0;
        z80_pop(Z80_POP_HL);
    }
    for (k = 0; k < count; k++) {
        if (op == OP_LSHIFT) {
            cb_emit8(Z80_ADD_HL_HL);
        } else if (op == OP_RSHIFT) {
            z80_srl_h();
            z80_rr_l();
        } else {
            z80_sra_h();
            z80_rr_l();
        }
    }
    z80_push(Z80_PUSH_HL);
    return 1;
}

static int z80_bit_imm(IrOp op, i32 imm) {
    u16 v = (u16)imm;
    u8 lo = (u8)(v & 0xFF);
    u8 hi = (u8)(v >> 8);
    if (op != OP_AND && op != OP_OR && op != OP_XOR)
        return 0;
    z80_pop(Z80_POP_HL);
    if (op == OP_AND) {
        if (lo == 0)
            cb_emit8_8(Z80_LD_L_N, 0x00);
        else if (lo != 0xFF) {
            cb_emit8(Z80_LD_A_L);
            cb_emit8_8(Z80_AND_N, lo);
            cb_emit8(Z80_LD_L_A);
        }
        if (hi == 0)
            cb_emit8_8(Z80_LD_H_N, 0x00);
        else if (hi != 0xFF) {
            cb_emit8(Z80_LD_A_H);
            cb_emit8_8(Z80_AND_N, hi);
            cb_emit8(Z80_LD_H_A);
        }
    } else if (op == OP_OR) {
        if (lo == 0xFF)
            cb_emit8_8(Z80_LD_L_N, 0xFF);
        else if (lo != 0) {
            cb_emit8(Z80_LD_A_L);
            cb_emit8_8(Z80_OR_N, lo);
            cb_emit8(Z80_LD_L_A);
        }
        if (hi == 0xFF)
            cb_emit8_8(Z80_LD_H_N, 0xFF);
        else if (hi != 0) {
            cb_emit8(Z80_LD_A_H);
            cb_emit8_8(Z80_OR_N, hi);
            cb_emit8(Z80_LD_H_A);
        }
    } else {
        if (lo != 0) {
            cb_emit8(Z80_LD_A_L);
            cb_emit8_8(Z80_XOR_N, lo);
            cb_emit8(Z80_LD_L_A);
        }
        if (hi != 0) {
            cb_emit8(Z80_LD_A_H);
            cb_emit8_8(Z80_XOR_N, hi);
            cb_emit8(Z80_LD_H_A);
        }
    }
    z80_push(Z80_PUSH_HL);
    return 1;
}

static void z80_patch_call(size_t call_pc, size_t call_addr, size_t target_addr) {
    (void)call_addr;
    cb_patch_globally16(call_pc + 1, (u16)target_addr);
}

static void z80_emit_mul_helper(void) {
    rt_mul_addr = (u16)cb_cur_addr();
    if ((Z80_IS24() && z24_cfg.has_z80n_mul) || (!Z80_IS24() && z80_has_z80n_mul)) {
        cb_emit8(Z80_LD_B_H);
        cb_emit8(Z80_LD_C_L);
        cb_emit8(Z80_LD_H_D);
        cb_emit8(Z80_LD_L_E);
        cb_emit8(Z80_LD_D_B);
        cb_emit8_8(Z80_PFX_ED, Z80_ED_MUL);
        cb_emit8(Z80_LD_A_E);
        cb_emit8(Z80_LD_D_H);
        cb_emit8(Z80_LD_E_C);
        cb_emit8_8(Z80_PFX_ED, Z80_ED_MUL);
        cb_emit8(Z80_ADD_A_E);
        cb_emit8(Z80_LD_D_L);
        cb_emit8(Z80_LD_E_C);
        cb_emit8_8(Z80_PFX_ED, Z80_ED_MUL);
        cb_emit8(Z80_ADD_A_D);
        cb_emit8(Z80_LD_H_A);
        cb_emit8(Z80_LD_L_E);
        cb_emit8(Z80_RET);
        return;
    }
    /* HL = HL * DE (16-bit); fast-path 8 iterations when H (B) == 0 */
    cb_emit8(Z80_LD_B_H);
    cb_emit8(Z80_LD_C_L);
    cb_emit8_16(Z80_LD_HL_NN, 0);
    cb_emit8(Z80_LD_A_B);
    cb_emit8(Z80_OR_A);
    cb_emit8_8(Z80_JR_Z, 4);
    cb_emit8_8(Z80_LD_A_N, 16);
    cb_emit8_8(Z80_JR, 3);
    cb_emit8(Z80_LD_B_C);
    cb_emit8_8(Z80_LD_A_N, 8);
    cb_emit8(Z80_ADD_HL_HL);
    z80_rl_c();
    z80_rl_b();
    cb_emit8_8(Z80_JR_NC, 1);
    cb_emit8(Z80_ADD_HL_DE);
    cb_emit8(Z80_DEC_A);
    cb_emit8_8(Z80_JR_NZ, (u8)-11);
    cb_emit8(Z80_RET);
}

static void z80_emit_udivmod_helper(void) {
    /* Input: HL = dividend, DE = divisor. Output: HL = quot, DE = rem */
    rt_udivmod_addr = (u16)cb_cur_addr();
    cb_emit8(Z80_LD_B_H);
    cb_emit8(Z80_LD_C_L);
    cb_emit8_16(Z80_LD_HL_NN, 0);
    cb_emit8(Z80_LD_A_B);
    cb_emit8(Z80_OR_A);
    cb_emit8_8(Z80_JR_Z, 4);
    cb_emit8_8(Z80_LD_A_N, 16);
    cb_emit8_8(Z80_JR, 4);
    cb_emit8(Z80_LD_B_C);
    cb_emit8(Z80_LD_C_L);
    cb_emit8_8(Z80_LD_A_N, 8);
    z80_sla_c();
    z80_rl_b();
    z80_adc_hl_hl();
    cb_emit8(Z80_OR_A);
    z80_sbc_hl_de();
    cb_emit8(Z80_INC_C);
    cb_emit8_8(Z80_JR_NC, 2);
    cb_emit8(Z80_ADD_HL_DE);
    cb_emit8(Z80_DEC_C);
    cb_emit8(Z80_DEC_A);
    cb_emit8_8(Z80_JR_NZ, (u8)-17);
    cb_emit8(Z80_EX_DE_HL);
    cb_emit8(Z80_LD_H_B);
    cb_emit8(Z80_LD_L_C);
    cb_emit8(Z80_RET);
}

static void z80_emit_sdivmod_helper(void) {
    /* Input: HL = a, DE = b. Output: HL = a / b, DE = a % b (trunc toward 0) */
    rt_sdivmod_addr = (u16)cb_cur_addr();
    cb_emit8(Z80_LD_A_H);
    cb_emit8(Z80_XOR_D);
    cb_emit8(Z80_PUSH_AF);
    cb_emit8(Z80_LD_A_H);
    cb_emit8(Z80_PUSH_AF);
    cb_emit8(Z80_OR_A);
    z80_emit_jp(Z80_JP_P, (u16)(cb_cur_addr() + 9));
    z80_neg_hl();
    cb_emit8(Z80_LD_A_D);
    cb_emit8(Z80_OR_A);
    z80_emit_jp(Z80_JP_P, (u16)(cb_cur_addr() + 9));
    z80_neg_de();
    z80_call(rt_udivmod_addr);
    cb_emit8(Z80_POP_AF);
    cb_emit8(Z80_OR_A);
    z80_emit_jp(Z80_JP_P, (u16)(cb_cur_addr() + 9));
    z80_neg_de();
    cb_emit8(Z80_POP_AF);
    cb_emit8(Z80_OR_A);
    z80_emit_jp(Z80_JP_P, (u16)(cb_cur_addr() + 9));
    z80_neg_hl();
    cb_emit8(Z80_RET);
}

static void z80_emit_raw_ret(void) { cb_emit8(Z80_RET); }

/* =========================================================================
 * 16-bit Flat Z80 Backend (be_z80)
 * ========================================================================= */
#if IR4_TARGET_Z80

VEC_OF(U16Vec, u16);
VEC_OF(U8Vec, u8);
static U16Vec z80_local_off;
static U8Vec z80_is_static_slot;
static u16 z80_static_base = 0;
static u16 z80_bank_call_addr = 0;

void be_z80_set_trampoline(u16 bank_call_addr) {
    Z80_SET_MODE(0);
    z80_bank_call_addr = bank_call_addr;
    rt_mul_addr = 0;
    rt_udivmod_addr = 0;
    rt_sdivmod_addr = 0;
    rt_icall_addr = 0;
    rt_scratch_off = 0;
    rt_scratch_inited = 0;
}

static void z80_alloc_rt_bss(void) {
    Z80_SET_MODE(0);
    z80_alloc_rt_bss_common();
}

static void z80_fn_begin(const char *name, int param_cnt, const LocalVar *locals,
                         int total_locals, Bool is_recursive) {
    int i;
    u16 off = 0;
    (void)name;
    Z80_SET_MODE(0);
    z80_peep_barrier();

    if (cb_pc() <= 3) {
        rt_mul_addr = 0;
        rt_udivmod_addr = 0;
        rt_sdivmod_addr = 0;
        rt_icall_addr = 0;
    }

    VEC_ENSURE(z80_local_off, total_locals);
    VEC_ENSURE(z80_is_static_slot, total_locals);
    for (i = 0; i < total_locals; i++)
        z80_is_static_slot.data[i] = 0;
    z80_static_base = 0;
    z24_bframe_bytes = 0;

    if (!is_recursive) {
        u16 static_bytes = 0;
        z80_local_bytes = 0;
        for (i = param_cnt; i < total_locals; i++) {
            if (locals[i].size > 0) {
                u16 sz = (u16)((locals[i].size + 1) & ~1);
                z80_local_off.data[i] = z80_local_bytes;
                z80_is_static_slot.data[i] = 0;
                z80_local_bytes += sz;
            } else {
                u16 sz = (u16)z80_slot_bytes(locals[i].type);
                z80_local_off.data[i] = static_bytes;
                z80_is_static_slot.data[i] = 1;
                static_bytes += sz;
            }
        }
        if (static_bytes > 0) {
            int hl_zeroed = 0;
            z80_static_base = (u16)cb_alloc_data(static_bytes, 1);
            for (i = param_cnt; i < total_locals; i++) {
                u16 addr_off;
                if (locals[i].size > 0)
                    continue;
                if (!hl_zeroed) {
                    cb_emit8_16(Z80_LD_HL_NN, 0x0000);
                    hl_zeroed = 1;
                }
                addr_off = (u16)(z80_static_base + z80_local_off.data[i]);
                cb_emit8(Z80_LD_NN_HL);
                cb_add_data_reloc(cb_pc(), addr_off);
                cb_emit16(0x0000);
                if (locals[i].type == TY_F || locals[i].type == TY_I32) {
                    cb_emit8(Z80_LD_NN_HL);
                    cb_add_data_reloc(cb_pc(), (u16)(addr_off + 2));
                    cb_emit16(0x0000);
                }
            }
        }
    } else {
        z80_local_bytes = 0;
        for (i = param_cnt; i < total_locals; i++) {
            u16 sz = (locals[i].size > 0) ? (u16)((locals[i].size + 1) & ~1)
                                          : (u16)z80_slot_bytes(locals[i].type);
            z80_local_off.data[i] = z80_local_bytes;
            z80_local_bytes += sz;
        }
    }

    /* Parameters stay in place above [local_bytes] + [2-byte return addr] */
    off = (u16)(z80_local_bytes + 2);
    for (i = param_cnt; i > 0; i--) {
        u8 idx = (u8)(i - 1);
        u8 sz = z80_slot_bytes(locals[idx].type);
        z80_local_off.data[idx] = off;
        off += sz;
    }

    /* Allocate & zero-initialize non-parameter SP locals */
    if (z80_local_bytes > 0) {
        u16 words = (u16)(z80_local_bytes / 2);
        if (words <= 8) {
            cb_emit8_16(Z80_LD_HL_NN, 0x0000);
            for (off = 0; off < words; off++)
                cb_emit8(Z80_PUSH_HL);
        } else {
            cb_emit8_16(Z80_LD_HL_NN, (u16)(0 - z80_local_bytes));
            cb_emit8(Z80_ADD_HL_SP);
            cb_emit8(Z80_LD_SP_HL);
            for (i = param_cnt; i < total_locals; i++) {
                if (locals[i].size == 0 && !z80_is_static_slot.data[i]) {
                    u8 sz = z80_slot_bytes(locals[i].type);
                    cb_emit8_16(Z80_LD_HL_NN, z80_local_off.data[i]);
                    cb_emit8(Z80_ADD_HL_SP);
                    z80_zero_hl_bytes(sz);
                }
            }
        }
    }
}

static void z80_push_a(u32 val) {
    cb_emit8_16(Z80_LD_HL_NN, (u16)val);
    z80_push(Z80_PUSH_HL);
}

static void z80_push_data(size_t offset) {
    cb_emit8(Z80_LD_HL_NN);
    cb_add_data_reloc(cb_pc(), offset);
    cb_emit16(0x0000);
    z80_push(Z80_PUSH_HL);
}

static void z80_local_get(int slot, StackType type, int stack_bytes) {
    u16 off;
    if (z80_is_static_slot.data[slot]) {
        u16 addr_off = (u16)(z80_static_base + z80_local_off.data[slot]);
        if (type == TY_F || type == TY_I32) {
            cb_emit8(Z80_LD_HL_MNN);
            cb_add_data_reloc(cb_pc(), (u16)(addr_off + 2));
            cb_emit16(0x0000);
            cb_emit8(Z80_PUSH_HL);
            cb_emit8(Z80_LD_HL_MNN);
            cb_add_data_reloc(cb_pc(), addr_off);
            cb_emit16(0x0000);
            z80_push(Z80_PUSH_HL);
        } else {
            cb_emit8(Z80_LD_HL_MNN);
            cb_add_data_reloc(cb_pc(), addr_off);
            cb_emit16(0x0000);
            z80_push(Z80_PUSH_HL);
        }
        return;
    }
    off = (u16)(z80_local_off.data[slot] + stack_bytes);
    if (type == TY_F || type == TY_I32) {
        u8 i;
        cb_emit8_16(Z80_LD_HL_NN, (u16)(off + 3));
        cb_emit8(Z80_ADD_HL_SP);
        for (i = 0; i < 2; i++) {
            cb_emit8(Z80_LD_D_MHL);
            cb_emit8(Z80_DEC_HL);
            cb_emit8(Z80_LD_E_MHL);
            if (i == 0)
                cb_emit8(Z80_DEC_HL);
            z80_push(Z80_PUSH_DE);
        }
    } else {
        cb_emit8_16(Z80_LD_HL_NN, off);
        cb_emit8(Z80_ADD_HL_SP);
        cb_emit8(Z80_LD_E_MHL);
        cb_emit8(Z80_INC_HL);
        cb_emit8(Z80_LD_D_MHL);
        z80_push(Z80_PUSH_DE);
    }
}

static void z80_local_set(int slot, StackType type, int stack_bytes) {
    u16 off;
    if (z80_is_static_slot.data[slot]) {
        u16 addr_off = (u16)(z80_static_base + z80_local_off.data[slot]);
        if (type == TY_F || type == TY_I32) {
            z80_pop(Z80_POP_HL);
            cb_emit8(Z80_LD_NN_HL);
            cb_add_data_reloc(cb_pc(), addr_off);
            cb_emit16(0x0000);
            cb_emit8(Z80_POP_HL);
            cb_emit8(Z80_LD_NN_HL);
            cb_add_data_reloc(cb_pc(), (u16)(addr_off + 2));
            cb_emit16(0x0000);
        } else {
            z80_pop(Z80_POP_HL);
            cb_emit8(Z80_LD_NN_HL);
            cb_add_data_reloc(cb_pc(), addr_off);
            cb_emit16(0x0000);
        }
        return;
    }
    off = (u16)(z80_local_off.data[slot] + stack_bytes);
    if (type == TY_F || type == TY_I32) {
        u8 i;
        cb_emit8_16(Z80_LD_HL_NN, (u16)(off + 4));
        cb_emit8(Z80_ADD_HL_SP);
        for (i = 0; i < 2; i++) {
            cb_emit8(Z80_POP_DE);
            cb_emit8(Z80_LD_MHL_E);
            cb_emit8(Z80_INC_HL);
            cb_emit8(Z80_LD_MHL_D);
            if (i == 0)
                cb_emit8(Z80_INC_HL);
        }
    } else {
        z80_pop(Z80_POP_DE);
        cb_emit8_16(Z80_LD_HL_NN, off);
        cb_emit8(Z80_ADD_HL_SP);
        cb_emit8(Z80_LD_MHL_E);
        cb_emit8(Z80_INC_HL);
        cb_emit8(Z80_LD_MHL_D);
    }
}

static void z80_local_addr(int slot, int stack_bytes) {
    u16 off;
    if (z80_is_static_slot.data[slot]) {
        z80_push_data((u16)(z80_static_base + z80_local_off.data[slot]));
        return;
    }
    off = (u16)(z80_local_off.data[slot] + stack_bytes);
    cb_emit8_16(Z80_LD_HL_NN, off);
    cb_emit8(Z80_ADD_HL_SP);
    z80_push(Z80_PUSH_HL);
}

static void z80_local_add(int slot, int stack_bytes) {
    u16 off;
    if (z80_is_static_slot.data[slot]) {
        u16 addr_off = (u16)(z80_static_base + z80_local_off.data[slot]);
        z80_pop(Z80_POP_DE);
        cb_emit8(Z80_LD_HL_MNN);
        cb_add_data_reloc(cb_pc(), addr_off);
        cb_emit16(0x0000);
        cb_emit8(Z80_ADD_HL_DE);
        cb_emit8(Z80_LD_NN_HL);
        cb_add_data_reloc(cb_pc(), addr_off);
        cb_emit16(0x0000);
        return;
    }
    off = (u16)(z80_local_off.data[slot] + stack_bytes);
    z80_pop(Z80_POP_DE);
    cb_emit8_16(Z80_LD_HL_NN, off);
    cb_emit8(Z80_ADD_HL_SP);
    cb_emit8(Z80_LD_A_MHL);
    cb_emit8(Z80_ADD_A_E);
    cb_emit8(Z80_LD_MHL_A);
    cb_emit8(Z80_INC_HL);
    cb_emit8(Z80_LD_A_MHL);
    cb_emit8(Z80_ADC_A_D);
    cb_emit8(Z80_LD_MHL_A);
}

static int z80_local_add_imm(int slot, StackType type, int stack_bytes, i32 imm) {
    i16 d = (i16)imm;
    (void)type;
    if (d == 0)
        return 1;
    if (z80_is_static_slot.data[slot]) {
        u16 addr_off = (u16)(z80_static_base + z80_local_off.data[slot]);
        cb_emit8(Z80_LD_HL_MNN);
        cb_add_data_reloc(cb_pc(), addr_off);
        cb_emit16(0x0000);
        if (d == 1) {
            cb_emit8(Z80_INC_HL);
        } else if (d == -1) {
            cb_emit8(Z80_DEC_HL);
        } else if (d == 2) {
            cb_emit8(Z80_INC_HL);
            cb_emit8(Z80_INC_HL);
        } else if (d == -2) {
            cb_emit8(Z80_DEC_HL);
            cb_emit8(Z80_DEC_HL);
        } else {
            cb_emit8_16(Z80_LD_DE_NN, (u16)d);
            cb_emit8(Z80_ADD_HL_DE);
        }
        cb_emit8(Z80_LD_NN_HL);
        cb_add_data_reloc(cb_pc(), addr_off);
        cb_emit16(0x0000);
        return 1;
    }
    if ((d > 0 && d <= 255) || (d < 0 && d >= -255)) {
        u16 off = (u16)(z80_local_off.data[slot] + stack_bytes);
        u8 mag = (u8)(d > 0 ? d : -d);
        cb_emit8_16(Z80_LD_HL_NN, off);
        cb_emit8(Z80_ADD_HL_SP);
        cb_emit8(Z80_LD_A_MHL);
        cb_emit8_8((d > 0) ? Z80_ADD_A_N : Z80_SUB_N, mag);
        cb_emit8(Z80_LD_MHL_A);
        cb_emit8(Z80_INC_HL);
        cb_emit8_8(Z80_JR_NC, 1);
        cb_emit8((d > 0) ? Z80_INC_MHL : Z80_DEC_MHL);
        return 1;
    }
    return 0;
}

static void z80_local_op(LocalOp op, int slot, StackType type, int stack_bytes) {
    if (op == LOCAL_GET)
        z80_local_get(slot, type, stack_bytes);
    else if (op == LOCAL_ADDR)
        z80_local_addr(slot, stack_bytes);
    else if (op == LOCAL_ADD)
        z80_local_add(slot, stack_bytes);
    else
        z80_local_set(slot, type, stack_bytes);
}

static int z80_data_mem(IrOp op, size_t data_offset) {
    switch (op) {
    case OP_U8FETCH:
        cb_emit8(Z80_LD_A_MNN);
        cb_add_data_reloc(cb_pc(), data_offset);
        cb_emit16(0x0000);
        cb_emit8(Z80_LD_L_A);
        cb_emit8_8(Z80_LD_H_N, 0x00);
        z80_push(Z80_PUSH_HL);
        return 1;
    case OP_I8FETCH:
        cb_emit8(Z80_LD_A_MNN);
        cb_add_data_reloc(cb_pc(), data_offset);
        cb_emit16(0x0000);
        cb_emit8(Z80_LD_L_A);
        cb_emit8(Z80_RLA);
        cb_emit8(Z80_SBC_A_A);
        cb_emit8(Z80_LD_H_A);
        z80_push(Z80_PUSH_HL);
        return 1;
    case OP_FETCH:
    case OP_AFETCH:
    case OP_I16FETCH:
    case OP_U16FETCH:
        cb_emit8(Z80_LD_HL_MNN);
        cb_add_data_reloc(cb_pc(), data_offset);
        cb_emit16(0x0000);
        z80_push(Z80_PUSH_HL);
        return 1;
    case OP_I8STORE:
        z80_pop(Z80_POP_HL);
        cb_emit8(Z80_LD_A_L);
        cb_emit8(Z80_LD_NN_A);
        cb_add_data_reloc(cb_pc(), data_offset);
        cb_emit16(0x0000);
        return 1;
    case OP_STORE:
    case OP_ASTORE:
    case OP_I16STORE:
        z80_pop(Z80_POP_HL);
        cb_emit8(Z80_LD_NN_HL);
        cb_add_data_reloc(cb_pc(), data_offset);
        cb_emit16(0x0000);
        return 1;
    case OP_FFETCH:
    case OP_I32FETCH:
        cb_emit8(Z80_LD_HL_MNN);
        cb_add_data_reloc(cb_pc(), (u16)(data_offset + 2));
        cb_emit16(0x0000);
        cb_emit8(Z80_PUSH_HL);
        cb_emit8(Z80_LD_HL_MNN);
        cb_add_data_reloc(cb_pc(), data_offset);
        cb_emit16(0x0000);
        z80_push(Z80_PUSH_HL);
        return 1;
    case OP_FSTORE:
    case OP_I32STORE:
        z80_pop(Z80_POP_HL);
        cb_emit8(Z80_LD_NN_HL);
        cb_add_data_reloc(cb_pc(), data_offset);
        cb_emit16(0x0000);
        cb_emit8(Z80_POP_HL);
        cb_emit8(Z80_LD_NN_HL);
        cb_add_data_reloc(cb_pc(), (u16)(data_offset + 2));
        cb_emit16(0x0000);
        return 1;
    default:
        return 0;
    }
}

static int z80_mem_imm(IrOp op, i32 off) {
    int swapped = (op >= OP_SI8STORE && op <= OP_SFSTORE);
    int is_i32 = (op == OP_I32FETCH || op == OP_I32STORE);
    if ((op < OP_I8FETCH || op > OP_FSTORE) && !swapped && !is_i32)
        return 0;

    if (swapped) {
        if (op == OP_SFSTORE) {
            z80_pop(Z80_POP_DE);
            cb_emit8(Z80_POP_BC);
            cb_emit8(Z80_POP_HL);
        } else {
            z80_pop(Z80_POP_DE); /* val */
            cb_emit8(Z80_POP_HL); /* addr */
        }
        if (off >= 1 && off <= 3) {
            i32 k;
            for (k = 0; k < off; k++)
                cb_emit8(Z80_INC_HL);
        } else if (off != 0) {
            if (op == OP_SFSTORE) {
                cb_emit8(Z80_PUSH_DE);
                cb_emit8_16(Z80_LD_DE_NN, (u16)(off & 0xFFFF));
                cb_emit8(Z80_ADD_HL_DE);
                cb_emit8(Z80_POP_DE);
            } else {
                cb_emit8_16(Z80_LD_BC_NN, (u16)(off & 0xFFFF));
                cb_emit8(Z80_ADD_HL_BC);
            }
        }
        if (op == OP_SI8STORE) {
            cb_emit8(Z80_LD_MHL_E);
        } else if (op == OP_SFSTORE) {
            cb_emit8(Z80_LD_MHL_E);
            cb_emit8(Z80_INC_HL);
            cb_emit8(Z80_LD_MHL_D);
            cb_emit8(Z80_INC_HL);
            cb_emit8(Z80_LD_MHL_C);
            cb_emit8(Z80_INC_HL);
            cb_emit8(Z80_LD_MHL_B);
        } else {
            cb_emit8(Z80_LD_MHL_E);
            cb_emit8(Z80_INC_HL);
            cb_emit8(Z80_LD_MHL_D);
        }
        return 1;
    }

    z80_pop(Z80_POP_HL);
    if (off >= 1 && off <= 3) {
        i32 k;
        for (k = 0; k < off; k++)
            cb_emit8(Z80_INC_HL);
    } else if (off >= -3 && off <= -1) {
        i32 k;
        for (k = 0; k < -off; k++)
            cb_emit8(Z80_DEC_HL);
    } else if (off != 0) {
        cb_emit8_16(Z80_LD_DE_NN, (u16)(off & 0xFFFF));
        cb_emit8(Z80_ADD_HL_DE);
    }

    z80_emit_deref_hl(op);
    return 1;
}

static void z80_op(IrOp op) {
    switch (op) {
    case OP_AADD:
    case OP_AADD32:
    case OP_ASUB:
    case OP_ADIFF:
        z80_int_alu(op);
        break;
    case OP_AEQ:
    case OP_ANE:
    case OP_ALT:
    case OP_AGE:
    case OP_AGT:
    case OP_ALE:
        z80_int_cmp(op);
        break;
    case OP_U8FETCH:
    case OP_I8FETCH:
    case OP_I8STORE:
    case OP_FETCH:
    case OP_AFETCH:
    case OP_I16FETCH:
    case OP_U16FETCH:
    case OP_STORE:
    case OP_ASTORE:
    case OP_I16STORE:
    case OP_FFETCH:
    case OP_FSTORE:
    case OP_SI8STORE:
    case OP_SI16STORE:
    case OP_SSTORE:
    case OP_SASTORE:
    case OP_SFSTORE:
    case OP_I32FETCH:
    case OP_I32STORE:
        z80_mem_imm(op, 0);
        break;
    case OP_BCOPY:
        z80_pop(Z80_POP_BC); /* len */
        cb_emit8(Z80_POP_HL); /* src */
        cb_emit8(Z80_POP_DE); /* dst */
        cb_emit8(Z80_LD_A_B);
        cb_emit8(Z80_OR_C);
        cb_emit8_8(Z80_JR_Z, 0x02);
        z80_ldir();
        break;
    case OP_W2A:
    case OP_A2W:
        /* 16-bit word and 16-bit address are identical on Z80 */
        break;
    default:
        z80_common_op(op);
        break;
    }
}

static int z80_local_mem(int slot, i32 off, IrOp op, int stack_bytes) {
    (void)stack_bytes;
    if (!z80_is_static_slot.data[slot])
        return 0;
    return z80_data_mem(op, (u16)(z80_static_base + z80_local_off.data[slot] + off));
}

static int z80_local_deref(int slot, i32 off, IrOp op, int stack_bytes) {
    if (op < OP_I8FETCH || op > OP_I32STORE)
        return 0;
    z80_peep_barrier();
    if (z80_is_static_slot.data[slot]) {
        u16 addr_off = (u16)(z80_static_base + z80_local_off.data[slot]);
        cb_emit8(Z80_LD_HL_MNN);
        cb_add_data_reloc(cb_pc(), addr_off);
        cb_emit16(0x0000);
    } else {
        u16 sp_off = (u16)(z80_local_off.data[slot] + stack_bytes);
        cb_emit8_16(Z80_LD_HL_NN, sp_off);
        cb_emit8(Z80_ADD_HL_SP);
        cb_emit8(Z80_LD_E_MHL);
        cb_emit8(Z80_INC_HL);
        cb_emit8(Z80_LD_D_MHL);
        cb_emit8(Z80_EX_DE_HL);
    }
    if (off >= 1 && off <= 3) {
        i32 k;
        for (k = 0; k < off; k++)
            cb_emit8(Z80_INC_HL);
    } else if (off >= -3 && off <= -1) {
        i32 k;
        for (k = 0; k < -off; k++)
            cb_emit8(Z80_DEC_HL);
    } else if (off != 0) {
        cb_emit8_16(Z80_LD_DE_NN, (u16)(off & 0xFFFF));
        cb_emit8(Z80_ADD_HL_DE);
    }
    z80_emit_deref_hl(op);
    return 1;
}

static size_t z80_push_fn(size_t target_addr) {
    size_t pc = cb_pc();
    cb_emit8_16(Z80_LD_HL_NN, (u16)target_addr);
    z80_push(Z80_PUSH_HL);
    return pc;
}

static void z80_patch_fn(size_t patch_pc, size_t patch_addr, size_t target_addr) {
    (void)patch_addr;
    cb_patch_globally16(patch_pc + 1, (u16)target_addr);
}

static void z80_icall(void) {
    z80_pop(Z80_POP_HL);
    z80_call_helper(HZ80_ICALL, 0);
}

void be_z80_ensure_helpers(int need_mul, int need_div, int need_icall, int need_fp) {
    (void)need_fp;
    if (need_mul)
        cb_require_helper(HZ80_MUL);
    if (need_div)
        cb_require_helper(HZ80_SDIVMOD);
    if (need_icall)
        cb_require_helper(HZ80_ICALL);
}

static void z80_emit_helpers(void) {
    Z80_SET_MODE(0);
    if (cb_helper_needed(HZ80_MUL) && cb_helper_addr(HZ80_MUL) == 0) {
        cb_begin_sec(cb_cur_addr());
        z80_emit_mul_helper();
        cb_set_helper_addr(HZ80_MUL, rt_mul_addr);
        cb_end_sec();
    }
    if ((cb_helper_needed(HZ80_UDIVMOD) || cb_helper_needed(HZ80_SDIVMOD)) &&
        cb_helper_addr(HZ80_UDIVMOD) == 0) {
        cb_begin_sec(cb_cur_addr());
        z80_emit_udivmod_helper();
        cb_set_helper_addr(HZ80_UDIVMOD, rt_udivmod_addr);
        cb_end_sec();
    }
    if (cb_helper_needed(HZ80_SDIVMOD) && cb_helper_addr(HZ80_SDIVMOD) == 0) {
        cb_begin_sec(cb_cur_addr());
        z80_emit_sdivmod_helper();
        cb_set_helper_addr(HZ80_SDIVMOD, rt_sdivmod_addr);
        cb_end_sec();
    }
    if (cb_helper_needed(HZ80_ICALL) && cb_helper_addr(HZ80_ICALL) == 0) {
        cb_begin_sec(cb_cur_addr());
        rt_icall_addr = (u16)cb_cur_addr();
        cb_set_helper_addr(HZ80_ICALL, rt_icall_addr);
        cb_emit8(Z80_JP_HL);
        cb_end_sec();
    }
}

void be_z80_emit_zero_bss(void) {
    size_t bss_off;
    size_t bss_sz;

    (void)cb_alloc_data(0, 2);
    bss_off = cb_init_data_size();
    bss_sz = cb_data_size() - bss_off;
    if (bss_sz == 0)
        return;

    cb_emit8(Z80_LD_HL_NN);
    cb_add_data_reloc(cb_pc(), bss_off);
    cb_emit16(0x0000);
    cb_emit8_8(Z80_LD_MHL_N, 0x00);
    if (bss_sz > 1) {
        cb_emit8(Z80_LD_DE_NN);
        cb_add_data_reloc(cb_pc(), bss_off + 1);
        cb_emit16(0x0000);
        cb_emit8(Z80_LD_BC_NN);
        cb_emit16((u16)(bss_sz - 1));
        z80_ldir();
    }
}

static size_t z80_emit_bank_veneer(u16 target_bank) {
    size_t patch_pc;
    cb_emit8_16(Z80_CALL, z80_bank_call_addr);
    cb_emit8((u8)target_bank);
    patch_pc = cb_pc();
    cb_emit16(0);
    return patch_pc;
}

const Backend be_z80 = {"z80",
                        2,
                        2,
                        4,
                        z80_cur_addr,
                        z80_fn_begin,
                        z80_fn_end,
                        z80_call,
                        z80_tail_call,
                        z80_call_extern,
                        z80_push_w,
                        z80_push_a,
                        z80_push_f,
                        z80_push_i32,
                        z80_push_data,
                        z80_local_op,
                        z80_local_add_imm,
                        z80_stack_op,
                        z80_op,
                        z80_add_imm,
                        z80_cmp_imm,
                        z80_shift_imm,
                        z80_bit_imm,
                        z80_mem_imm,
                        z80_data_mem,
                        z80_local_mem,
                        z80_local_deref,
                        z80_emit_br_fwd,
                        z80_emit_br_back,
                        z80_cmp_br_fwd,
                        z80_cmp_br_back,
                        z80_patch_fwd,
                        z80_emit_jtab,
                        z80_patch_jtab,
                        z80_patch_call,
                        z80_push_fn,
                        z80_patch_fn,
                        z80_icall,
                        NULL,
                        z80_peep_barrier,
                        false,
                        1,
                        z80_emit_helpers,
                        BE_FL_RAW_CODE | BE_FL_LIB_FP,
                        NULL,
                        z80_emit_raw_ret,
                        z80_alloc_rt_bss,
                        z80_emit_bank_veneer,
                        NULL};

#endif /* IR4_TARGET_Z80 */

/* =========================================================================
 * 24-bit Banked Z80 Backend (be_z80_24)
 * ========================================================================= */
#if IR4_TARGET_Z80_24

VEC_OF(SizeVec, size_t);
VEC_OF(ByteVec, u8);

enum { Z24_SLOT_SP = 0, Z24_SLOT_STATIC = 1, Z24_SLOT_BFRAME = 2 };

static SizeVec z24_local_off;
static ByteVec z24_slot_kind;
static size_t z24_static_base = 0;
static u16 z24_mat_unit = 0;
static u8 z24_mat_region = 0;
static size_t z24_mat_base_off = 0;
static int z24_mat_slot = -1;
static u8 z24_sp_addr_taken = 0;

static int z24_is_store_op(IrOp op) {
    return op == OP_I8STORE || op == OP_I16STORE || op == OP_STORE ||
           op == OP_ASTORE || op == OP_FSTORE || op == OP_I32STORE;
}

static u16 rt_mat_addr = 0;
static u16 rt_mat_vp_addr = 0;
static u16 rt_bcopy_addr = 0;
static u16 rt_bframe_addr = 0;

void be_z80_24_configure(const BeZ80_24Config *cfg) {
    if (cfg) {
        z24_cfg = *cfg;
    } else {
        memset(&z24_cfg, 0, sizeof(z24_cfg));
        z24_cfg.max_win_off = 0x7FFF;
    }
    z24_mat_kind = Z24_MAT_NONE;
    rt_mat_addr = 0;
    rt_mat_vp_addr = 0;
    rt_bcopy_addr = 0;
    rt_mul_addr = 0;
    rt_udivmod_addr = 0;
    rt_sdivmod_addr = 0;
    rt_icall_addr = 0;
    rt_bframe_addr = 0;
    rt_scratch_off = 0;
    rt_scratch_inited = 0;
    rt_bstack_off = 0;
    rt_bstack_inited = 0;
}

static void z24_alloc_rt_bss(void) {
    Z80_SET_MODE(1);
    z80_alloc_rt_bss_common();
}

static void z24_emit_mat_call(void) {
    if (z24_cfg.materialize_addr != 0)
        z80_call(z24_cfg.materialize_addr);
    else
        z80_call_helper(HZ80_MAT, 0);
}

static void z24_fn_begin(const char *name, int param_cnt, const LocalVar *locals,
                         int total_locals, Bool is_recursive) {
    int i;
    u16 off = 0;
    size_t static_bytes = 0;
    int can_static = (!is_recursive && ir4_has_opt(IR4_OPT_FAST_FRM));
    (void)name;
    Z80_SET_MODE(1);
    z80_peep_fence();

    if (cb_pc() <= 3) {
        rt_mat_addr = 0;
        rt_mat_vp_addr = 0;
        rt_bcopy_addr = 0;
        rt_mul_addr = 0;
        rt_udivmod_addr = 0;
        rt_sdivmod_addr = 0;
        rt_icall_addr = 0;
        rt_bframe_addr = 0;
    }

    VEC_ENSURE(z24_local_off, total_locals);
    VEC_ENSURE(z24_slot_kind, total_locals);
    z24_static_base = 0;
    z24_sp_addr_taken = 0;
    z80_local_bytes = 0;
    z24_bframe_bytes = 0;
    {
        const LocalVar *lv = locals + param_cnt;
        u8 *sk = z24_slot_kind.data + param_cnt;
        size_t *lo = z24_local_off.data + param_cnt;
        for (i = param_cnt; i < total_locals; i++, lv++, sk++, lo++) {
            if (lv->size > 0) {
                size_t bsz = (lv->size + 1U) & ~(size_t)1U;
                if (can_static) {
                    *sk = Z24_SLOT_STATIC;
                    *lo = static_bytes;
                    static_bytes += bsz;
                } else {
                    if (z24_bframe_bytes + bsz > 0xFFFFUL)
                        ir4_die("Z80_24 recursive ':bytes' frame exceeds 64 KB");
                    *sk = Z24_SLOT_BFRAME;
                    *lo = z24_bframe_bytes;
                    z24_bframe_bytes = (u16)(z24_bframe_bytes + bsz);
                }
            } else {
                u16 sz = (u16)z80_slot_bytes((StackType)lv->type);
                *sk = Z24_SLOT_SP;
                *lo = z80_local_bytes;
                z80_local_bytes += sz;
            }
        }
    }
    if (static_bytes > 0)
        z24_static_base = cb_alloc_data(static_bytes, 2);

    /* Parameters sit above [z80_local_bytes] + [2-byte return addr] */
    off = (u16)(z80_local_bytes + 2);
    {
        const LocalVar *lv = locals + param_cnt;
        u8 *sk = z24_slot_kind.data + param_cnt;
        size_t *lo = z24_local_off.data + param_cnt;
        for (i = param_cnt; i > 0; i--) {
            u8 sz;
            lv--;
            sk--;
            lo--;
            sz = z80_slot_bytes((StackType)lv->type);
            *sk = Z24_SLOT_SP;
            *lo = off;
            off += sz;
        }
    }

    if (z24_bframe_bytes > 0) {
        cb_emit8_16(Z80_LD_BC_NN, z24_bframe_bytes);
        z80_call_helper(HZ80_BFRAME, 0);
    }

    if (z80_local_bytes > 0) {
        u16 words = (u16)(z80_local_bytes / 2);
        if (words <= 8) {
            cb_emit8_16(Z80_LD_HL_NN, 0x0000);
            for (off = 0; off < words; off++)
                cb_emit8(Z80_PUSH_HL);
        } else {
            const LocalVar *lv = locals + param_cnt;
            const size_t *lo = z24_local_off.data + param_cnt;
            cb_emit8_16(Z80_LD_HL_NN, (u16)(0 - z80_local_bytes));
            cb_emit8(Z80_ADD_HL_SP);
            cb_emit8(Z80_LD_SP_HL);
            for (i = param_cnt; i < total_locals; i++, lv++, lo++) {
                if (lv->size == 0) {
                    u8 sz = z80_slot_bytes((StackType)lv->type);
                    cb_emit8_16(Z80_LD_HL_NN, (u16)*lo);
                    cb_emit8(Z80_ADD_HL_SP);
                    z80_zero_hl_bytes(sz);
                }
            }
        }
    }
}

static void z24_push_a(u32 val) { z80_push_i32((i32)(val & 0xFFFFFFUL)); }

static void z24_push_data(size_t offset) {
    cb_emit8(Z80_LD_DE_NN);
    cb_add_data_reloc_bank(cb_pc(), offset);
    cb_emit16(0x0000);
    cb_emit8(Z80_PUSH_DE);
    cb_emit8(Z80_LD_HL_NN);
    cb_add_data_reloc(cb_pc(), offset);
    cb_emit16(0x0000);
    z80_push(Z80_PUSH_HL);
}

static void z24_local_get(int slot, StackType type, int stack_bytes) {
    u16 off = (u16)(z24_local_off.data[slot] + stack_bytes);
    if (z80_slot_bytes(type) == 4) {
        u8 i;
        cb_emit8_16(Z80_LD_HL_NN, (u16)(off + 3));
        cb_emit8(Z80_ADD_HL_SP);
        for (i = 0; i < 2; i++) {
            cb_emit8(Z80_LD_D_MHL);
            cb_emit8(Z80_DEC_HL);
            cb_emit8(Z80_LD_E_MHL);
            if (i == 0) {
                cb_emit8(Z80_DEC_HL);
                cb_emit8(Z80_PUSH_DE);
            } else {
                z80_push(Z80_PUSH_DE);
            }
        }
    } else {
        cb_emit8_16(Z80_LD_HL_NN, off);
        cb_emit8(Z80_ADD_HL_SP);
        cb_emit8(Z80_LD_E_MHL);
        cb_emit8(Z80_INC_HL);
        cb_emit8(Z80_LD_D_MHL);
        z80_push(Z80_PUSH_DE);
    }
}

static void z24_local_set(int slot, StackType type, int stack_bytes) {
    u16 off = (u16)(z24_local_off.data[slot] + stack_bytes);
    if (z24_mat_kind == Z24_MAT_LOCAL && z24_mat_slot == slot)
        z24_mat_kind = Z24_MAT_NONE;
    if (z80_slot_bytes(type) == 4) {
        u8 i;
        z80_peep_barrier();
        cb_emit8_16(Z80_LD_HL_NN, (u16)(off + 4));
        cb_emit8(Z80_ADD_HL_SP);
        for (i = 0; i < 2; i++) {
            cb_emit8(Z80_POP_DE);
            cb_emit8(Z80_LD_MHL_E);
            cb_emit8(Z80_INC_HL);
            cb_emit8(Z80_LD_MHL_D);
            if (i == 0)
                cb_emit8(Z80_INC_HL);
        }
    } else {
        z80_pop(Z80_POP_DE);
        cb_emit8_16(Z80_LD_HL_NN, off);
        cb_emit8(Z80_ADD_HL_SP);
        cb_emit8(Z80_LD_MHL_E);
        cb_emit8(Z80_INC_HL);
        cb_emit8(Z80_LD_MHL_D);
    }
}

static void z24_local_addr(int slot, int stack_bytes) {
    u8 kind = z24_slot_kind.data[slot];
    if (kind == Z24_SLOT_STATIC) {
        z24_push_data(z24_static_base + z24_local_off.data[slot]);
        return;
    }
    if (kind == Z24_SLOT_BFRAME) {
        z80_peep_barrier();
        cb_emit8_16(Z80_LD_BC_NN, (u16)z24_local_off.data[slot]);
        z80_call_helper(HZ80_BFRAME, 3);
        return;
    }
    {
        u16 off = (u16)(z24_local_off.data[slot] + stack_bytes);
        z24_sp_addr_taken = 1;
        cb_emit8_16(Z80_LD_HL_NN, off);
        cb_emit8(Z80_ADD_HL_SP);
        cb_emit8_16(Z80_LD_DE_NN, 0x0000);
        cb_emit8(Z80_PUSH_DE);
        z80_push(Z80_PUSH_HL);
    }
}

static void z24_local_add(int slot, StackType type, int stack_bytes) {
    u16 off = (u16)(z24_local_off.data[slot] + stack_bytes);
    if (z24_mat_kind == Z24_MAT_LOCAL && z24_mat_slot == slot)
        z24_mat_kind = Z24_MAT_NONE;
    z80_pop(Z80_POP_DE);
    if (type == TY_A) {
        cb_emit8(Z80_LD_A_D);
        cb_emit8(Z80_RLA);
        cb_emit8(Z80_SBC_A_A);
        cb_emit8(Z80_LD_C_A);
    }
    cb_emit8_16(Z80_LD_HL_NN, off);
    cb_emit8(Z80_ADD_HL_SP);
    cb_emit8(Z80_LD_A_MHL);
    cb_emit8(Z80_ADD_A_E);
    cb_emit8(Z80_LD_MHL_A);
    cb_emit8(Z80_INC_HL);
    cb_emit8(Z80_LD_A_MHL);
    cb_emit8(Z80_ADC_A_D);
    cb_emit8(Z80_LD_MHL_A);
    if (type == TY_A) {
        cb_emit8(Z80_INC_HL);
        cb_emit8(Z80_LD_A_MHL);
        cb_emit8(Z80_ADC_A_C);
        cb_emit8(Z80_LD_MHL_A);
    }
}

static int z24_local_add_imm(int slot, StackType type, int stack_bytes, i32 imm) {
    i16 d = (i16)imm;
    if (d == 0)
        return 1;
    if ((d > 0 && d <= 255) || (d < 0 && d >= -255)) {
        u16 off = (u16)(z24_local_off.data[slot] + stack_bytes);
        u8 mag = (u8)(d > 0 ? d : -d);
        if (z24_mat_kind == Z24_MAT_LOCAL && z24_mat_slot == slot)
            z24_mat_kind = Z24_MAT_NONE;
        cb_emit8_16(Z80_LD_HL_NN, off);
        cb_emit8(Z80_ADD_HL_SP);
        cb_emit8(Z80_LD_A_MHL);
        cb_emit8_8((d > 0) ? Z80_ADD_A_N : Z80_SUB_N, mag);
        cb_emit8(Z80_LD_MHL_A);
        if (type == TY_A) {
            if (d > 0) {
                cb_emit8_8(Z80_JR_NC, 6);
                cb_emit8(Z80_INC_HL);
                cb_emit8(Z80_INC_MHL);
                cb_emit8_8(Z80_JR_NZ, 2);
                cb_emit8(Z80_INC_HL);
                cb_emit8(Z80_INC_MHL);
            } else {
                cb_emit8_8(Z80_JR_NC, 8);
                cb_emit8(Z80_INC_HL);
                cb_emit8(Z80_LD_A_MHL);
                cb_emit8(Z80_DEC_MHL);
                cb_emit8(Z80_OR_A);
                cb_emit8_8(Z80_JR_NZ, 2);
                cb_emit8(Z80_INC_HL);
                cb_emit8(Z80_DEC_MHL);
            }
        } else {
            cb_emit8(Z80_INC_HL);
            cb_emit8_8(Z80_JR_NC, 1);
            cb_emit8((d > 0) ? Z80_INC_MHL : Z80_DEC_MHL);
        }
        return 1;
    }
    return 0;
}

static void z24_local_op(LocalOp op, int slot, StackType type, int stack_bytes) {
    if (op == LOCAL_GET)
        z24_local_get(slot, type, stack_bytes);
    else if (op == LOCAL_ADDR)
        z24_local_addr(slot, stack_bytes);
    else if (op == LOCAL_ADD)
        z24_local_add(slot, type, stack_bytes);
    else
        z24_local_set(slot, type, stack_bytes);
}

static void z24_pop_and_materialize(i32 off) {
    z80_pop(Z80_POP_HL);
    cb_emit8(Z80_POP_DE);
    if (off >= 0 && off <= (i32)z24_cfg.max_win_off) {
        z24_emit_mat_call();
        if (off >= 1 && off <= 3) {
            i32 k;
            for (k = 0; k < off; k++)
                cb_emit8(Z80_INC_HL);
        } else if (off > 3) {
            cb_emit8_16(Z80_LD_DE_NN, (u16)off);
            cb_emit8(Z80_ADD_HL_DE);
        }
    } else {
        u32 u = (u32)off & 0xFFFFFFUL;
        u8 hi8 = (u8)((u >> 16) & 0xFFU);
        cb_emit8(Z80_LD_A_E);
        cb_emit8_16(Z80_LD_DE_NN, (u16)(u & 0xFFFFU));
        cb_emit8(Z80_ADD_HL_DE);
        cb_emit8_8(Z80_ADC_A_N, hi8);
        cb_emit8(Z80_LD_E_A);
        z24_emit_mat_call();
    }
}

static void z24_emit_data_mat(size_t base_off, u16 delta) {
    if (z24_cfg.page_shift != 0) {
        u16 unit = cb_get_data_target_unit();
        u8 region = cb_get_data_target_region();
        size_t full_off = (base_off == CB_HEAP_START_OFF) ? CB_HEAP_START_OFF
                                                          : (base_off + (size_t)delta);
        if (ir4_get_opt_level() && z24_mat_kind == Z24_MAT_DATA &&
            z24_mat_unit == unit && z24_mat_region == region &&
            base_off != CB_HEAP_START_OFF && z24_mat_base_off != CB_HEAP_START_OFF &&
            full_off >= z24_mat_base_off &&
            (full_off - z24_mat_base_off) <= (size_t)z24_cfg.max_win_off) {
            u16 diff = (u16)(full_off - z24_mat_base_off);
            cb_emit8(Z80_LD_HL_NN);
            cb_add_data_reloc_win16(cb_pc(), z24_cfg.page_shift, z24_cfg.win_base_hi,
                                    z24_mat_base_off);
            cb_emit16(diff);
            return;
        }
        cb_emit8(Z80_LD_A_N);
        cb_add_data_reloc_vpage(cb_pc(), z24_cfg.page_shift, base_off);
        cb_emit8(0x00);
        z80_call_helper(HZ80_MAT_VP, 0);
        cb_emit8(Z80_LD_HL_NN);
        cb_add_data_reloc_win16(cb_pc(), z24_cfg.page_shift, z24_cfg.win_base_hi, base_off);
        cb_emit16(delta);
        if (ir4_get_opt_level() && base_off != CB_HEAP_START_OFF) {
            z24_mat_kind = Z24_MAT_DATA;
            z24_mat_unit = unit;
            z24_mat_region = region;
            z24_mat_base_off = base_off;
        }
        return;
    }
    cb_emit8(Z80_LD_E_N);
    cb_add_data_reloc_bank(cb_pc(), base_off + (size_t)delta);
    cb_emit8(0x00);
    cb_emit8(Z80_LD_HL_NN);
    cb_add_data_reloc(cb_pc(), base_off + (size_t)delta);
    cb_emit16(0x0000);
    z24_emit_mat_call();
}

static int z24_data_mem_rel(IrOp op, size_t base_off, u16 delta) {
    switch (op) {
    case OP_U8FETCH:
    case OP_I8FETCH:
    case OP_FETCH:
    case OP_I16FETCH:
    case OP_U16FETCH:
    case OP_AFETCH:
    case OP_FFETCH:
    case OP_I32FETCH:
        z24_emit_data_mat(base_off, delta);
        z80_emit_deref_hl(op);
        return 1;
    case OP_I8STORE:
    case OP_STORE:
    case OP_I16STORE:
        z80_peep_barrier();
        cb_emit8(Z80_POP_BC);
        z24_emit_data_mat(base_off, delta);
        cb_emit8(Z80_LD_MHL_C);
        if (op != OP_I8STORE) {
            cb_emit8(Z80_INC_HL);
            cb_emit8(Z80_LD_MHL_B);
        }
        return 1;
    case OP_ASTORE:
    case OP_FSTORE:
    case OP_I32STORE:
        z80_peep_barrier();
        z24_emit_data_mat(base_off, delta);
        z80_emit_deref_hl(op);
        return 1;
    default:
        return 0;
    }
}

static int z24_data_mem(IrOp op, size_t data_offset) {
    return z24_data_mem_rel(op, data_offset, 0);
}

static int z24_mem_imm(IrOp op, i32 off) {
    int swapped = (op >= OP_SI8STORE && op <= OP_SFSTORE);
    int is_i32 = (op == OP_I32FETCH || op == OP_I32STORE);
    if ((op < OP_I8FETCH || op > OP_FSTORE) && !swapped && !is_i32)
        return 0;

    if (swapped) {
        if (op == OP_SASTORE) {
            z80_pop(Z80_POP_BC);
            cb_emit8(Z80_POP_DE);
            cb_emit8(Z80_LD_A_E);
            cb_emit8(Z80_EX_AF_AF);
            z24_pop_and_materialize(off);
            cb_emit8(Z80_LD_MHL_C);
            cb_emit8(Z80_INC_HL);
            cb_emit8(Z80_LD_MHL_B);
            cb_emit8(Z80_INC_HL);
            cb_emit8(Z80_EX_AF_AF);
            cb_emit8(Z80_LD_MHL_A);
            return 1;
        }
        if (op == OP_SFSTORE) {
            z80_stack_op(OP_SWAP, TY_A, TY_F);
            z24_pop_and_materialize(off);
            z80_emit_deref_hl(OP_FSTORE);
            return 1;
        }
        z80_peep_barrier();
        cb_emit8(Z80_POP_BC);
        z24_pop_and_materialize(off);
        cb_emit8(Z80_LD_MHL_C);
        if (op != OP_SI8STORE) {
            cb_emit8(Z80_INC_HL);
            cb_emit8(Z80_LD_MHL_B);
        }
        return 1;
    }

    z24_pop_and_materialize(off);
    z80_emit_deref_hl(op);
    return 1;
}

static int z24_local_mem(int slot, i32 off, IrOp op, int stack_bytes) {
    u8 kind = z24_slot_kind.data[slot];
    i32 disp;
    if (kind == Z24_SLOT_STATIC) {
        size_t rel_off;
        if (off < 0)
            return 0;
        rel_off = z24_local_off.data[slot] + (size_t)off;
        if (z24_cfg.page_shift != 0 && rel_off <= (size_t)z24_cfg.max_win_off)
            return z24_data_mem_rel(op, z24_static_base, (u16)rel_off);
        return z24_data_mem(op, z24_static_base + rel_off);
    }
    if (kind != Z24_SLOT_SP)
        return 0;
    disp = (i32)z24_local_off.data[slot] + (i32)stack_bytes + off;
    if (disp < 0 || disp > 0x7FFF)
        return 0;
    if (op < OP_I8FETCH || op > OP_I32STORE)
        return 0;
    if (z24_is_store_op(op) && z24_mat_kind == Z24_MAT_LOCAL)
        z24_mat_kind = Z24_MAT_NONE;
    z80_peep_barrier();
    cb_emit8_16(Z80_LD_HL_NN, (u16)disp);
    cb_emit8(Z80_ADD_HL_SP);
    z80_emit_deref_hl(op);
    return 1;
}

static int z24_local_deref(int slot, i32 off, IrOp op, int stack_bytes) {
    u16 sp_off;
    int in_win;
    if (z24_slot_kind.data[slot] != Z24_SLOT_SP)
        return 0;
    if (op < OP_I8FETCH || op > OP_I32STORE)
        return 0;
    sp_off = (u16)(z24_local_off.data[slot] + stack_bytes);
    in_win = (off >= 0 && off <= (i32)z24_cfg.max_win_off);
    z80_peep_barrier();
    cb_emit8_16(Z80_LD_HL_NN, sp_off);
    cb_emit8(Z80_ADD_HL_SP);
    if (in_win && ir4_get_opt_level() && z24_cfg.page_shift != 0 &&
        z24_mat_kind == Z24_MAT_LOCAL && z24_mat_slot == slot) {
        u8 hi_mask = (u8)((1U << (z24_cfg.page_shift - 8)) - 1U);
        cb_emit8(Z80_LD_E_MHL);
        cb_emit8(Z80_INC_HL);
        cb_emit8(Z80_LD_A_MHL);
        cb_emit8_8(Z80_AND_N, hi_mask);
        cb_emit8_8(Z80_OR_N, z24_cfg.win_base_hi);
        cb_emit8(Z80_LD_H_A);
        cb_emit8(Z80_LD_L_E);
    } else {
        cb_emit8(Z80_LD_E_MHL);
        cb_emit8(Z80_INC_HL);
        cb_emit8(Z80_LD_D_MHL);
        cb_emit8(Z80_INC_HL);
        cb_emit8(Z80_LD_A_MHL);
        cb_emit8(Z80_EX_DE_HL);
        if (in_win) {
            cb_emit8(Z80_LD_E_A);
            z24_emit_mat_call();
            if (ir4_get_opt_level() && z24_cfg.page_shift != 0) {
                z24_mat_kind = Z24_MAT_LOCAL;
                z24_mat_slot = slot;
            }
        } else {
            u32 u = (u32)off & 0xFFFFFFUL;
            u8 hi8 = (u8)((u >> 16) & 0xFFU);
            cb_emit8_16(Z80_LD_DE_NN, (u16)(u & 0xFFFFU));
            cb_emit8(Z80_ADD_HL_DE);
            cb_emit8_8(Z80_ADC_A_N, hi8);
            cb_emit8(Z80_LD_E_A);
            z24_emit_mat_call();
        }
    }
    if (in_win) {
        if (off >= 1 && off <= 3) {
            i32 k;
            for (k = 0; k < off; k++)
                cb_emit8(Z80_INC_HL);
        } else if (off > 3) {
            cb_emit8_16(Z80_LD_DE_NN, (u16)off);
            cb_emit8(Z80_ADD_HL_DE);
        }
    }
    if (z24_sp_addr_taken && z24_is_store_op(op) && z24_mat_kind == Z24_MAT_LOCAL)
        z24_mat_kind = Z24_MAT_NONE;
    z80_emit_deref_hl(op);
    return 1;
}

static void z24_op(IrOp op) {
    switch (op) {
    case OP_AADD:
        z80_pop(Z80_POP_DE);
        cb_emit8(Z80_POP_HL);
        cb_emit8(Z80_POP_BC);
        cb_emit8(Z80_LD_A_D);
        cb_emit8(Z80_RLA);
        cb_emit8(Z80_SBC_A_A);
        cb_emit8(Z80_ADD_HL_DE);
        cb_emit8(Z80_ADC_A_C);
        cb_emit8(Z80_LD_E_A);
        cb_emit8_8(Z80_LD_D_N, 0x00);
        cb_emit8(Z80_PUSH_DE);
        z80_push(Z80_PUSH_HL);
        break;
    case OP_ASUB:
        z80_pop(Z80_POP_DE);
        cb_emit8(Z80_POP_HL);
        cb_emit8(Z80_POP_BC);
        cb_emit8(Z80_LD_A_D);
        cb_emit8(Z80_RLA);
        cb_emit8(Z80_SBC_A_A);
        cb_emit8(Z80_LD_B_A);
        cb_emit8(Z80_OR_A);
        z80_sbc_hl_de();
        cb_emit8(Z80_LD_A_C);
        cb_emit8(Z80_SBC_A_B);
        cb_emit8(Z80_LD_E_A);
        cb_emit8_8(Z80_LD_D_N, 0x00);
        cb_emit8(Z80_PUSH_DE);
        z80_push(Z80_PUSH_HL);
        break;
    case OP_AADD32:
        z80_pop(Z80_POP_BC);
        cb_emit8(Z80_POP_DE);
        cb_emit8(Z80_POP_HL);
        cb_emit8(Z80_ADD_HL_BC);
        cb_emit8(Z80_POP_BC);
        cb_emit8(Z80_LD_A_C);
        cb_emit8(Z80_ADC_A_E);
        cb_emit8(Z80_LD_E_A);
        cb_emit8_8(Z80_LD_D_N, 0x00);
        cb_emit8(Z80_PUSH_DE);
        z80_push(Z80_PUSH_HL);
        break;
    case OP_ADIFF:
        z80_pop(Z80_POP_DE);
        cb_emit8(Z80_POP_BC);
        cb_emit8(Z80_POP_HL);
        cb_emit8(Z80_POP_BC);
        cb_emit8(Z80_OR_A);
        z80_sbc_hl_de();
        z80_push(Z80_PUSH_HL);
        break;
    case OP_AEQ:
        z80_common_op(OP_EQ32);
        break;
    case OP_ANE:
        z80_common_op(OP_NE32);
        break;
    case OP_ALT:
        z80_common_op(OP_ULT32);
        break;
    case OP_AGT:
        z80_common_op(OP_UGT32);
        break;
    case OP_ALE:
        z80_common_op(OP_ULE32);
        break;
    case OP_AGE:
        z80_common_op(OP_UGE32);
        break;
    case OP_U8FETCH:
    case OP_I8FETCH:
    case OP_I8STORE:
    case OP_FETCH:
    case OP_AFETCH:
    case OP_I16FETCH:
    case OP_U16FETCH:
    case OP_STORE:
    case OP_ASTORE:
    case OP_I16STORE:
    case OP_FFETCH:
    case OP_FSTORE:
    case OP_SI8STORE:
    case OP_SI16STORE:
    case OP_SSTORE:
    case OP_SASTORE:
    case OP_SFSTORE:
    case OP_I32FETCH:
    case OP_I32STORE:
        z24_mem_imm(op, 0);
        break;
    case OP_BCOPY:
        z80_peep_barrier();
        if (z24_cfg.bcopy_addr != 0)
            z80_call(z24_cfg.bcopy_addr);
        else
            z80_call_helper(HZ80_BCOPY, 0);
        break;
    case OP_W2A:
        z80_common_op(OP_U2I32);
        break;
    case OP_A2W:
        z80_common_op(OP_I322W);
        break;
    default:
        z80_common_op(op);
        break;
    }
}

static size_t z24_push_fn(size_t target_addr) {
    size_t pc = cb_pc();
    cb_emit8_16(Z80_LD_DE_NN, (u16)((target_addr >> 16) & 0xFFU));
    cb_emit8(Z80_PUSH_DE);
    cb_emit8_16(Z80_LD_HL_NN, (u16)(target_addr & 0xFFFFU));
    z80_push(Z80_PUSH_HL);
    return pc;
}

static void z24_patch_fn(size_t patch_pc, size_t patch_addr, size_t target_addr) {
    (void)patch_addr;
    cb_patch_globally16(patch_pc + 1, (u16)((target_addr >> 16) & 0xFFU));
    cb_patch_globally16(patch_pc + 5, (u16)(target_addr & 0xFFFFU));
}

static void z24_icall(void) {
    z80_pop(Z80_POP_HL);
    cb_emit8(Z80_POP_DE);
    if (z24_cfg.icall_addr != 0)
        z80_call(z24_cfg.icall_addr);
    else
        z80_call_helper(HZ80_ICALL, 0);
}

static void z24_emit_flat_bcopy_helper(void) {
    /* Pure-Z80 flat-64K fallback when no MMU platform configured */
    rt_bcopy_addr = (u16)cb_cur_addr();
    cb_emit8(Z80_POP_HL);   /* ret */
    cb_emit8(Z80_POP_BC);   /* len */
    cb_emit8(Z80_POP_DE);   /* src_lo */
    cb_emit8(Z80_POP_AF);   /* drop src_hi */
    cb_emit8(Z80_EX_SP_HL); /* HL = dst_lo, [SP] = ret */
    cb_emit8(Z80_EX_DE_HL); /* HL = src_lo, DE = dst_lo */
    cb_emit8(Z80_LD_A_B);
    cb_emit8(Z80_OR_C);
    cb_emit8_8(Z80_JR_Z, 2);
    z80_ldir();
    cb_emit8(Z80_POP_HL);   /* ret */
    cb_emit8(Z80_POP_AF);   /* drop dst_hi */
    cb_emit8(Z80_JP_HL);
}

static void z24_emit_helpers(void) {
    Z80_SET_MODE(1);
    if (cb_helper_needed(HZ80_MAT) && cb_helper_addr(HZ80_MAT) == 0) {
        cb_begin_sec(cb_cur_addr());
        rt_mat_addr = (u16)cb_cur_addr();
        cb_emit8(Z80_RET);
        cb_set_helper_addr(HZ80_MAT, rt_mat_addr);
        cb_end_sec();
    }
    if (cb_helper_needed(HZ80_MAT_VP) && cb_helper_addr(HZ80_MAT_VP) == 0) {
        cb_begin_sec(cb_cur_addr());
        rt_mat_vp_addr = (u16)cb_cur_addr();
        cb_emit8(Z80_RET);
        cb_set_helper_addr(HZ80_MAT_VP, rt_mat_vp_addr);
        cb_end_sec();
    }
    if (cb_helper_needed(HZ80_BCOPY) && cb_helper_addr(HZ80_BCOPY) == 0) {
        cb_begin_sec(cb_cur_addr());
        z24_emit_flat_bcopy_helper();
        cb_set_helper_addr(HZ80_BCOPY, rt_bcopy_addr);
        cb_end_sec();
    }
    if (cb_helper_needed(HZ80_MUL) && cb_helper_addr(HZ80_MUL) == 0) {
        cb_begin_sec(cb_cur_addr());
        z80_emit_mul_helper();
        cb_set_helper_addr(HZ80_MUL, rt_mul_addr);
        cb_end_sec();
    }
    if ((cb_helper_needed(HZ80_UDIVMOD) || cb_helper_needed(HZ80_SDIVMOD)) &&
        cb_helper_addr(HZ80_UDIVMOD) == 0) {
        cb_begin_sec(cb_cur_addr());
        z80_emit_udivmod_helper();
        cb_set_helper_addr(HZ80_UDIVMOD, rt_udivmod_addr);
        cb_end_sec();
    }
    if (cb_helper_needed(HZ80_SDIVMOD) && cb_helper_addr(HZ80_SDIVMOD) == 0) {
        cb_begin_sec(cb_cur_addr());
        z80_emit_sdivmod_helper();
        cb_set_helper_addr(HZ80_SDIVMOD, rt_sdivmod_addr);
        cb_end_sec();
    }
    if (cb_helper_needed(HZ80_ICALL) && cb_helper_addr(HZ80_ICALL) == 0) {
        cb_begin_sec(cb_cur_addr());
        rt_icall_addr = (u16)cb_cur_addr();
        cb_set_helper_addr(HZ80_ICALL, rt_icall_addr);
        cb_emit8(Z80_JP_HL);
        cb_end_sec();
    }
    if (cb_helper_needed(HZ80_BFRAME) && cb_helper_addr(HZ80_BFRAME) == 0) {
        size_t p_enter, p_addr, p_leave;
        u16 bsp_addr;
        z24_alloc_rt_bss();
        cb_begin_sec(cb_cur_addr());
        rt_bframe_addr = (u16)cb_cur_addr();
        cb_set_helper_addr(HZ80_BFRAME, rt_bframe_addr);
        cb_emit8(Z80_JP);
        p_enter = cb_pc();
        cb_emit16(0);
        cb_emit8(Z80_JP);
        p_addr = cb_pc();
        cb_emit16(0);
        cb_emit8(Z80_JP);
        p_leave = cb_pc();
        cb_emit16(0);
        bsp_addr = (u16)cb_cur_addr();
        cb_set_data_target(0, CB_DATA_RT_BSS);
        cb_add_data_reloc24(cb_pc(), rt_bstack_off + Z24_BSTACK_BYTES);
        cb_reset_data_target();
        cb_emit24(0);

        /* +0: enter (BC = frame_size): bsp -= BC */
        cb_patch_locally16(p_enter, (u16)cb_cur_addr());
        cb_emit8_16(Z80_LD_HL_MNN, bsp_addr);
        cb_emit8(Z80_OR_A);
        z80_sbc_hl_bc();
        cb_emit8_16(Z80_LD_NN_HL, bsp_addr);
        cb_emit8(Z80_RET_NC);
        cb_emit8_16(Z80_LD_HL_NN, (u16)(bsp_addr + 2));
        cb_emit8(Z80_DEC_MHL);
        cb_emit8(Z80_RET);

        /* +3: addr (BC = slot_off): push 24-bit :a (bsp + BC) */
        cb_patch_locally16(p_addr, (u16)cb_cur_addr());
        cb_emit8(Z80_POP_DE);
        cb_emit8_16(Z80_LD_HL_MNN, bsp_addr);
        cb_emit8(Z80_ADD_HL_BC);
        cb_emit8_16(Z80_LD_A_MNN, (u16)(bsp_addr + 2));
        cb_emit8_8(Z80_ADC_A_N, 0x00);
        cb_emit8(Z80_LD_C_A);
        cb_emit8_8(Z80_LD_B_N, 0x00);
        cb_emit8(Z80_PUSH_BC);
        cb_emit8(Z80_PUSH_HL);
        cb_emit8(Z80_EX_DE_HL);
        cb_emit8(Z80_JP_HL);

        /* +6: leave (BC = frame_size): bsp += BC */
        cb_patch_locally16(p_leave, (u16)cb_cur_addr());
        cb_emit8_16(Z80_LD_HL_MNN, bsp_addr);
        cb_emit8(Z80_ADD_HL_BC);
        cb_emit8_16(Z80_LD_NN_HL, bsp_addr);
        cb_emit8(Z80_RET_NC);
        cb_emit8_16(Z80_LD_HL_NN, (u16)(bsp_addr + 2));
        cb_emit8(Z80_INC_MHL);
        cb_emit8(Z80_RET);
        cb_end_sec();
    }
}

static size_t z24_emit_bank_veneer(u16 target_bank) {
    size_t patch_pc;
    u16 addr = z24_cfg.bank_call_addr ? z24_cfg.bank_call_addr
                                      : (u16)cb_helper_addr(HZ80_BANK_CALL);
    if (addr == 0)
        ir4_die("banked code requires bank_call_addr or __rt_bank_call");
    cb_emit8_16(Z80_CALL, addr);
    cb_emit8((u8)target_bank);
    patch_pc = cb_pc();
    cb_emit16(0);
    return patch_pc;
}

static const char *z24_helper_fn_name(u16 hid) {
    switch (hid) {
    case HZ80_MAT:
        return "__rt_materialize";
    case HZ80_MAT_VP:
        return "__rt_mat_vp";
    case HZ80_BCOPY:
        return "__rt_bcopy";
    case HZ80_ICALL:
        return "__rt_icall";
    case HZ80_BANK_CALL:
        return "__rt_bank_call";
    default:
        return NULL;
    }
}

const Backend be_z80_24 = {"z80_24",
                           2,
                           3,
                           4,
                           z80_cur_addr,
                           z24_fn_begin,
                           z80_fn_end,
                           z80_call,
                           z80_tail_call,
                           z80_call_extern,
                           z80_push_w,
                           z24_push_a,
                           z80_push_f,
                           z80_push_i32,
                           z24_push_data,
                           z24_local_op,
                           z24_local_add_imm,
                           z80_stack_op,
                           z24_op,
                           z80_add_imm,
                           z80_cmp_imm,
                           z80_shift_imm,
                           z80_bit_imm,
                           z24_mem_imm,
                           z24_data_mem,
                           z24_local_mem,
                           z24_local_deref,
                           z80_emit_br_fwd,
                           z80_emit_br_back,
                           z80_cmp_br_fwd,
                           z80_cmp_br_back,
                           z80_patch_fwd,
                           z80_emit_jtab,
                           z80_patch_jtab,
                           z80_patch_call,
                           z24_push_fn,
                           z24_patch_fn,
                           z24_icall,
                           NULL,
                           z80_peep_fence,
                           false,
                           1,
                           z24_emit_helpers,
                           BE_FL_RAW_CODE | BE_FL_AADD32 | BE_FL_LIB_FP | BE_FL_CODE16 |
                               BE_FL_BANK_MAIN,
                           NULL,
                           z80_emit_raw_ret,
                           z24_alloc_rt_bss,
                           z24_emit_bank_veneer,
                           z24_helper_fn_name};

#endif /* IR4_TARGET_Z80_24 */
