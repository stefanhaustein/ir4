/* z80n.c - Z80N 24-Bit Banked Machine-Code Backend for IR4th (ZX Spectrum Next)
 *
 * Calling & Register Convention:
 *   - word_bytes = 2 (:i = 16-bit), addr_bytes = 3 (:a = 24-bit virtual address),
 *     float_bytes = 4 (:f = IEEE-754 binary32)
 *   - Hardware SP lives in pinned MMU3 ($53 = $6000..$7FFF, virtual vpage 3 = 0x006000..0x007FFF):
 *       :i occupies 2 bytes on SP; :a, :i32, :f occupy 4 bytes on SP ([lo16, hi16]; :a has D=0)
 *       In memory (a@, a!, var :a, data &), :a occupies 3 bytes ([b0, b1, b2]).
 *   - All locals & parameters live on hardware SP in pinned $53 (zero MMU traffic).
 *   - 24-bit :a dereferences materialize (vpage, vpage+1) via $7C00 into MMU4..5 ($8000..$BFFF).
 */
#include "codebuf.h"
#include "backend/z80n.h"

VEC_OF(U16Vec, u16);

static U16Vec z80n_local_off;
static u16 z80n_local_bytes = 0;
static size_t z80n_last_push_pc = 0;
static u8 z80n_last_push_op = 0;
static u16 z80n_bank_call_addr = 0;
static u16 z80n_icall_tramp_addr = 0;

static u16 rt_mat_addr = 0;
static u16 rt_bcopy_addr = 0;
static u16 rt_mul_addr = 0;
static u16 rt_udivmod_addr = 0;
static u16 rt_sdivmod_addr = 0;
static u16 rt_icall_addr = 0;

void be_z80n_set_trampoline(u16 bank_call_addr, u16 icall_addr) {
    z80n_bank_call_addr = bank_call_addr;
    z80n_icall_tramp_addr = icall_addr;
    rt_mat_addr = 0;
    rt_bcopy_addr = 0;
    rt_mul_addr = 0;
    rt_udivmod_addr = 0;
    rt_sdivmod_addr = 0;
    rt_icall_addr = 0;
}

static u8 z80n_slot_bytes(StackType t) {
    if (t == TY_A || t == TY_F || t == TY_I32)
        return 4;
    return 2;
}

static void z80n_emit_jp(u8 op, u16 addr) {
    cb_add_sec_reloc(2, cb_pc() + 1, addr);
    cb_emit8_16(op, addr);
}

static void z80n_patch_jp(size_t patch_offset, u16 addr) {
    cb_patch_locally16(patch_offset, addr);
    cb_add_sec_reloc(2, patch_offset, addr);
}

static void z80n_peep_barrier(void) { z80n_last_push_op = 0; }

static void z80n_push(u8 op) {
    cb_emit8(op);
    if (ir4_get_opt_level()) {
        z80n_last_push_op = op;
        z80n_last_push_pc = cb_pc();
    }
}

static void z80n_pop(u8 op) {
    if (z80n_last_push_op != 0 && cb_pc() == z80n_last_push_pc) {
        if ((op == Z80_POP_HL && z80n_last_push_op == Z80_PUSH_HL) ||
            (op == Z80_POP_DE && z80n_last_push_op == Z80_PUSH_DE)) {
            cb_rewind(1);
            z80n_last_push_op = 0;
            return;
        }
        if (op == Z80_POP_DE && z80n_last_push_op == Z80_PUSH_HL) {
            cb_rewind(1);
            cb_emit8(Z80_LD_D_H);
            cb_emit8(Z80_LD_E_L);
            z80n_last_push_op = 0;
            return;
        }
        if (op == Z80_POP_HL && z80n_last_push_op == Z80_PUSH_DE) {
            cb_rewind(1);
            cb_emit8(Z80_LD_H_D);
            cb_emit8(Z80_LD_L_E);
            z80n_last_push_op = 0;
            return;
        }
    }
    z80n_last_push_op = 0;
    cb_emit8(op);
}

static void z80n_sbc_hl_bc(void) { cb_emit8_8(0xED, 0x42); }
static void z80n_sbc_hl_de(void) { cb_emit8_8(0xED, 0x52); }
static void z80n_adc_hl_de(void) { cb_emit8_8(0xED, 0x5A); }
static void z80n_adc_hl_hl(void) { cb_emit8_8(0xED, 0x6A); }
static void z80n_ldir(void) { cb_emit8_8(0xED, 0xB0); }

static void z80n_rl_b(void) { cb_emit8_8(0xCB, 0x10); }
static void z80n_rl_d(void) { cb_emit8_8(0xCB, 0x12); }
static void z80n_rl_e(void) { cb_emit8_8(0xCB, 0x13); }
static void z80n_rr_e(void) { cb_emit8_8(0xCB, 0x1B); }
static void z80n_rr_h(void) { cb_emit8_8(0xCB, 0x1C); }
static void z80n_rr_l(void) { cb_emit8_8(0xCB, 0x1D); }
static void z80n_sla_c(void) { cb_emit8_8(0xCB, 0x21); }
static void z80n_sra_d(void) { cb_emit8_8(0xCB, 0x2A); }
static void z80n_sra_h(void) { cb_emit8_8(0xCB, 0x2C); }
static void z80n_srl_d(void) { cb_emit8_8(0xCB, 0x3A); }
static void z80n_srl_h(void) { cb_emit8_8(0xCB, 0x3C); }

static void z80n_zero_hl_bytes(u8 nbytes) {
    u8 k;
    for (k = 0; k < nbytes; k++) {
        cb_emit8_8(Z80_LD_MHL_N, 0x00);
        if (k + 1 < nbytes)
            cb_emit8(Z80_INC_HL);
    }
}

static void z80n_neg_hl(void) {
    cb_emit8(Z80_XOR_A);
    cb_emit8(Z80_SUB_L);
    cb_emit8(Z80_LD_L_A);
    cb_emit8(Z80_SBC_A_A);
    cb_emit8(Z80_SUB_H);
    cb_emit8(Z80_LD_H_A);
}

static void z80n_neg_de(void) {
    cb_emit8(Z80_XOR_A);
    cb_emit8(Z80_SUB_E);
    cb_emit8(Z80_LD_E_A);
    cb_emit8(Z80_SBC_A_A);
    cb_emit8(Z80_SUB_D);
    cb_emit8(Z80_LD_D_A);
}

enum {
    HZ80N_MAT = 0,
    HZ80N_BCOPY,
    HZ80N_MUL,
    HZ80N_UDIVMOD,
    HZ80N_SDIVMOD,
    HZ80N_ICALL
};

static size_t z80n_cur_addr(void) { return cb_cur_addr(); }

static void z80n_call(size_t target_addr) {
    cb_emit8_16(Z80_CALL, (u16)target_addr);
}

static void z80n_call_helper(u16 hid, u16 entry_off) {
    cb_add_helper_reloc(hid, entry_off, cb_pc(), cb_cur_addr());
    z80n_call(0);
}

static void z80n_fn_begin(const char *name, int param_cnt, const LocalVar *locals,
                          int total_locals, Bool is_recursive) {
    int i;
    u16 off = 0;
    (void)name;
    (void)is_recursive;
    z80n_peep_barrier();

    if (cb_pc() <= 3) {
        rt_mat_addr = 0;
        rt_bcopy_addr = 0;
        rt_mul_addr = 0;
        rt_udivmod_addr = 0;
        rt_sdivmod_addr = 0;
        rt_icall_addr = 0;
    }

    VEC_ENSURE(z80n_local_off, (size_t)total_locals);
    z80n_local_bytes = 0;
    for (i = param_cnt; i < total_locals; i++) {
        u16 sz = (locals[i].size > 0) ? (u16)((locals[i].size + 1) & ~1)
                                      : (u16)z80n_slot_bytes((StackType)locals[i].type);
        z80n_local_off.data[i] = z80n_local_bytes;
        z80n_local_bytes += sz;
    }

    /* Parameters sit above [z80n_local_bytes] + [2-byte return addr] */
    off = (u16)(z80n_local_bytes + 2);
    for (i = param_cnt; i > 0; i--) {
        int idx = i - 1;
        u8 sz = z80n_slot_bytes((StackType)locals[idx].type);
        z80n_local_off.data[idx] = off;
        off += sz;
    }

    if (z80n_local_bytes > 0) {
        u16 words = (u16)(z80n_local_bytes / 2);
        if (words <= 8) {
            cb_emit8_16(Z80_LD_HL_NN, 0x0000);
            for (off = 0; off < words; off++)
                cb_emit8(Z80_PUSH_HL);
        } else {
            cb_emit8_16(Z80_LD_HL_NN, (u16)(0 - z80n_local_bytes));
            cb_emit8(Z80_ADD_HL_SP);
            cb_emit8(Z80_LD_SP_HL);
            for (i = param_cnt; i < total_locals; i++) {
                if (locals[i].size == 0) {
                    u8 sz = z80n_slot_bytes((StackType)locals[i].type);
                    cb_emit8_16(Z80_LD_HL_NN, z80n_local_off.data[i]);
                    cb_emit8(Z80_ADD_HL_SP);
                    z80n_zero_hl_bytes(sz);
                }
            }
        }
    }
}

static void z80n_fn_end(const FnSig *sig, const LocalVar *locals, int total_locals) {
    size_t i;
    u16 param_bytes = 0;
    u16 out_bytes = 0;
    u8 out_words;
    u8 extra_words = 0;
    (void)locals;
    (void)total_locals;

    for (i = 0; i < sig->in_cnt; i++)
        param_bytes += z80n_slot_bytes(FN_IN_TYPE(sig, i));
    for (i = 0; i < sig->out_cnt; i++)
        out_bytes += z80n_slot_bytes(FN_OUT_TYPE(sig, i));
    out_words = (u8)(out_bytes / 2);
    if (out_words > 8)
        ir4_die("Z80N return values exceed 16 bytes");

    if (out_words >= 1)
        z80n_pop(Z80_POP_DE);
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
            cb_emit8_16(Z80_LD_NN_HL, (u16)(ZXN24_RET_SCRATCH + k * 2));
        }
    }

    if (z80n_local_bytes > 0 && z80n_local_bytes <= 8) {
        u16 words = (u16)(z80n_local_bytes / 2);
        u16 k;
        for (k = 0; k < words; k++)
            cb_emit8(Z80_POP_AF);
    } else if (z80n_local_bytes > 8) {
        cb_emit8_16(Z80_LD_HL_NN, z80n_local_bytes);
        cb_emit8(Z80_ADD_HL_SP);
        cb_emit8(Z80_LD_SP_HL);
    }

    if (param_bytes == 0 && out_words == 0) {
        cb_emit8(Z80_RET);
        return;
    }

    cb_emit8(Z80_POP_HL); /* Return address */
    for (i = 0; i < (size_t)(param_bytes / 2); i++)
        cb_emit8(Z80_POP_AF);

    if (extra_words > 0) {
        u8 k;
        cb_emit8_16(Z80_LD_NN_HL, (u16)(ZXN24_RET_SCRATCH + 8));
        for (k = extra_words; k > 0; k--) {
            cb_emit8_16(Z80_LD_HL_MNN, (u16)(ZXN24_RET_SCRATCH + (k - 1) * 2));
            cb_emit8(Z80_PUSH_HL);
        }
        cb_emit8_16(Z80_LD_HL_MNN, (u16)(ZXN24_RET_SCRATCH + 8));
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

static int z80n_tail_call(size_t target_addr, const FnSig *sig, const FnSig *callee,
                          const LocalVar *locals, int total_locals) {
    (void)locals;
    (void)total_locals;
    if (cb_is_banked() && callee != sig)
        return 0;
    if (sig->in_cnt != 0 || callee->in_cnt != 0 || sig->out_cnt != callee->out_cnt ||
        z80n_local_bytes > 0)
        return 0;
    z80n_peep_barrier();
    cb_emit8_16(Z80_JP, (u16)target_addr);
    return 1;
}

static void z80n_call_extern(const FnSig *sig) {
    u8 used_bc = 0;
    u8 used_de = 0;
    u8 used_hl = 0;
    size_t i;

    if (!FN_FLAG(sig, FN_FL_HAS_ADDR))
        ir4_die("Z80N extern requires a fixed address");
    if (sig->out_cnt > 1)
        ir4_die("Z80N extern supports at most 1 return value");

    z80n_peep_barrier();
    for (i = sig->in_cnt; i > 0; i--) {
        const char *r = FN_EXT_IN_REG(sig, i - 1);
        int is_a = (FN_IN_TYPE(sig, i - 1) == TY_A);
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
                ir4_die("Z80N extern: no free register pair for A");
        } else {
            ir4_die("unknown Z80N extern register");
        }
        if (is_a)
            cb_emit8(Z80_POP_AF);
    }

    z80n_call(sig->addr);

    if (sig->out_cnt == 1) {
        const char *r = FN_EXT_OUT_REG(sig);
        int is_a = (FN_OUT_TYPE(sig, 0) == TY_A);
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
            ir4_die("unknown Z80N extern return register");
        }
        if (is_a) {
            cb_emit8_16(Z80_LD_DE_NN, 0x0000);
            cb_emit8(Z80_PUSH_DE);
        }
        z80n_push(Z80_PUSH_HL);
    }
}

static void z80n_push_w(i32 val) {
    cb_emit8_16(Z80_LD_HL_NN, (u16)val);
    z80n_push(Z80_PUSH_HL);
}

static void z80n_push_i32(i32 val) {
    u32 u = (u32)val;
    cb_emit8_16(Z80_LD_HL_NN, (u16)((u >> 16) & 0xFFFFU));
    cb_emit8(Z80_PUSH_HL);
    cb_emit8_16(Z80_LD_HL_NN, (u16)(u & 0xFFFFU));
    z80n_push(Z80_PUSH_HL);
}

static void z80n_push_a(u32 val) {
    z80n_push_i32((i32)(val & 0xFFFFFFUL));
}

static void z80n_push_f(double val) {
    float f = (float)val;
    u32 bits;
    memcpy(&bits, &f, 4);
    z80n_push_i32((i32)bits);
}

static void z80n_push_data(size_t offset) {
    cb_emit8(Z80_LD_DE_NN);
    cb_add_data_reloc_bank(cb_pc(), offset);
    cb_emit16(0x0000);
    cb_emit8(Z80_PUSH_DE);
    cb_emit8(Z80_LD_HL_NN);
    cb_add_data_reloc(cb_pc(), offset);
    cb_emit16(0x0000);
    z80n_push(Z80_PUSH_HL);
}

static void z80n_local_get(size_t slot, StackType type, u16 stack_bytes) {
    u16 off = (u16)(z80n_local_off.data[slot] + stack_bytes);
    if (z80n_slot_bytes(type) == 4) {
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
                z80n_push(Z80_PUSH_DE);
            }
        }
    } else {
        cb_emit8_16(Z80_LD_HL_NN, off);
        cb_emit8(Z80_ADD_HL_SP);
        cb_emit8(Z80_LD_E_MHL);
        cb_emit8(Z80_INC_HL);
        cb_emit8(Z80_LD_D_MHL);
        z80n_push(Z80_PUSH_DE);
    }
}

static void z80n_local_set(size_t slot, StackType type, u16 stack_bytes) {
    u16 off = (u16)(z80n_local_off.data[slot] + stack_bytes);
    if (z80n_slot_bytes(type) == 4) {
        u8 i;
        z80n_peep_barrier();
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
        z80n_pop(Z80_POP_DE);
        cb_emit8_16(Z80_LD_HL_NN, off);
        cb_emit8(Z80_ADD_HL_SP);
        cb_emit8(Z80_LD_MHL_E);
        cb_emit8(Z80_INC_HL);
        cb_emit8(Z80_LD_MHL_D);
    }
}

static void z80n_local_addr(size_t slot, u16 stack_bytes) {
    u16 off = (u16)(z80n_local_off.data[slot] + stack_bytes);
    cb_emit8_16(Z80_LD_HL_NN, off);
    cb_emit8(Z80_ADD_HL_SP);
    cb_emit8_16(Z80_LD_DE_NN, 0x0000);
    cb_emit8(Z80_PUSH_DE);
    z80n_push(Z80_PUSH_HL);
}

static void z80n_local_add(size_t slot, StackType type, u16 stack_bytes) {
    u16 off = (u16)(z80n_local_off.data[slot] + stack_bytes);
    z80n_pop(Z80_POP_DE);
    if (type == TY_A) {
        cb_emit8(Z80_LD_A_D);
        cb_emit8(Z80_RLA);
        cb_emit8(Z80_SBC_A_A);
        cb_emit8(0x4F); /* LD C, A */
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
        cb_emit8(0x89); /* ADC A, C */
        cb_emit8(Z80_LD_MHL_A);
    }
}

static int z80n_local_add_imm(int slot, StackType type, size_t stack_bytes, i32 imm) {
    i16 d = (i16)imm;
    if (d == 0)
        return 1;
    if ((d > 0 && d <= 255) || (d < 0 && d >= -255)) {
        u16 off = (u16)(z80n_local_off.data[slot] + stack_bytes);
        u8 mag = (u8)(d > 0 ? d : -d);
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

static void z80n_local_op(LocalOp op, int slot, StackType type, size_t stack_bytes) {
    if (op == LOCAL_GET)
        z80n_local_get((size_t)slot, type, (u16)stack_bytes);
    else if (op == LOCAL_ADDR)
        z80n_local_addr((size_t)slot, (u16)stack_bytes);
    else if (op == LOCAL_ADD)
        z80n_local_add((size_t)slot, type, (u16)stack_bytes);
    else
        z80n_local_set((size_t)slot, type, (u16)stack_bytes);
}

static void z80n_stack_op(StackOp op, StackType t1, StackType t2) {
    u8 is4_1 = (z80n_slot_bytes(t1) == 4);
    u8 is4_2 = (z80n_slot_bytes(t2) == 4);
    switch (op) {
    case OP_DUP:
        if (is4_1) {
            z80n_pop(Z80_POP_DE);
            cb_emit8(Z80_POP_BC);
            cb_emit8(Z80_PUSH_BC);
            cb_emit8(Z80_PUSH_DE);
            cb_emit8(Z80_PUSH_BC);
            z80n_push(Z80_PUSH_DE);
        } else {
            z80n_pop(Z80_POP_HL);
            cb_emit8(Z80_PUSH_HL);
            z80n_push(Z80_PUSH_HL);
        }
        break;
    case OP_DROP:
        z80n_pop(Z80_POP_HL);
        if (is4_1)
            cb_emit8(Z80_POP_HL);
        break;
    case OP_SWAP:
        if (!is4_1 && !is4_2) {
            z80n_pop(Z80_POP_HL);
            cb_emit8(Z80_EX_SP_HL);
            z80n_push(Z80_PUSH_HL);
        } else if (is4_1 && !is4_2) {
            z80n_pop(Z80_POP_DE);
            cb_emit8(Z80_POP_BC);
            cb_emit8(Z80_POP_HL);
            cb_emit8(Z80_PUSH_BC);
            cb_emit8(Z80_PUSH_DE);
            z80n_push(Z80_PUSH_HL);
        } else if (!is4_1 && is4_2) {
            z80n_pop(Z80_POP_HL);
            cb_emit8(Z80_POP_DE);
            cb_emit8(Z80_POP_BC);
            cb_emit8(Z80_PUSH_HL);
            cb_emit8(Z80_PUSH_BC);
            z80n_push(Z80_PUSH_DE);
        } else {
            z80n_pop(Z80_POP_DE);
            cb_emit8(Z80_POP_HL);
            cb_emit8(Z80_POP_BC);
            cb_emit8(Z80_EX_SP_HL);
            cb_emit8(Z80_PUSH_DE);
            cb_emit8(Z80_PUSH_HL);
            z80n_push(Z80_PUSH_BC);
        }
        break;
    default:
        ir4_die("unimplemented Z80N stack op");
    }
}

static void z80n_alu_hl_de(u8 op_e, u8 op_d) {
    cb_emit8(Z80_LD_A_L);
    cb_emit8(op_e);
    cb_emit8(Z80_LD_L_A);
    cb_emit8(Z80_LD_A_H);
    cb_emit8(op_d);
    cb_emit8(Z80_LD_H_A);
}

static void z80n_sub32_hl_bc_de(void) {
    cb_emit8(Z80_OR_A);
    z80n_sbc_hl_bc();
    cb_emit8(Z80_EX_SP_HL);
    z80n_sbc_hl_de();
    cb_emit8(Z80_POP_DE);
}

static void z80n_emit_signed_cmp_result(u8 invert) {
    u16 a0 = (u16)cb_cur_addr();
    u8 cc = invert ? Z80_JP_P : Z80_JP_M;
    z80n_emit_jp(Z80_JP_PE, (u16)(a0 + 11));
    z80n_emit_jp(cc, (u16)(a0 + 14));
    cb_emit8_16(Z80_LD_HL_NN, 0x0000);
    cb_emit8_8(Z80_JR, 0x06);
    z80n_emit_jp(cc, (u16)(a0 + 6));
    cb_emit8_16(Z80_LD_HL_NN, 0xFFFF);
}

static void z80n_int_alu(IrOp op) {
    z80n_pop(Z80_POP_DE); /* rhs */
    cb_emit8(Z80_POP_HL); /* lhs */

    switch (op) {
    case OP_ADD:
        cb_emit8(Z80_ADD_HL_DE);
        break;
    case OP_SUB:
        cb_emit8(Z80_OR_A);
        z80n_sbc_hl_de();
        break;
    case OP_MUL:
        z80n_call_helper(HZ80N_MUL, 0);
        break;
    case OP_DIV:
        z80n_call_helper(HZ80N_SDIVMOD, 0);
        break;
    case OP_MOD:
        z80n_call_helper(HZ80N_SDIVMOD, 0);
        cb_emit8(Z80_EX_DE_HL);
        break;
    case OP_UDIV:
        z80n_call_helper(HZ80N_UDIVMOD, 0);
        break;
    case OP_UMOD:
        z80n_call_helper(HZ80N_UDIVMOD, 0);
        cb_emit8(Z80_EX_DE_HL);
        break;
    case OP_DIVMOD:
        z80n_call_helper(HZ80N_SDIVMOD, 0);
        cb_emit8(Z80_PUSH_DE);
        break;
    case OP_UDIVMOD:
        z80n_call_helper(HZ80N_UDIVMOD, 0);
        cb_emit8(Z80_PUSH_DE);
        break;
    case OP_AND:
        z80n_alu_hl_de(Z80_AND_E, Z80_AND_D);
        break;
    case OP_OR:
        z80n_alu_hl_de(Z80_OR_E, Z80_OR_D);
        break;
    case OP_XOR:
        z80n_alu_hl_de(Z80_XOR_E, Z80_XOR_D);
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
        z80n_srl_h();
        z80n_rr_l();
        cb_emit8_8(Z80_DJNZ, (u8)-6);
        break;
    case OP_ARSHIFT:
        cb_emit8(Z80_LD_B_E);
        cb_emit8(Z80_INC_B);
        cb_emit8_8(Z80_JR, 4);
        z80n_sra_h();
        z80n_rr_l();
        cb_emit8_8(Z80_DJNZ, (u8)-6);
        break;
    default:
        ir4_die("unimplemented Z80N ALU op");
    }
    z80n_push(Z80_PUSH_HL);
}

static void z80n_int_cmp16(IrOp op) {
    if (op == OP_GT || op == OP_LE || op == OP_UGT || op == OP_ULE) {
        z80n_pop(Z80_POP_HL);
        cb_emit8(Z80_POP_DE);
    } else {
        z80n_pop(Z80_POP_DE);
        cb_emit8(Z80_POP_HL);
    }

    cb_emit8(Z80_OR_A);
    z80n_sbc_hl_de();

    switch (op) {
    case OP_EQ:
        cb_emit8_16(Z80_LD_HL_NN, 0xFFFF);
        cb_emit8_8(Z80_JR_Z, 3);
        cb_emit8_16(Z80_LD_HL_NN, 0x0000);
        break;
    case OP_NE:
        cb_emit8_16(Z80_LD_HL_NN, 0xFFFF);
        cb_emit8_8(Z80_JR_NZ, 3);
        cb_emit8_16(Z80_LD_HL_NN, 0x0000);
        break;
    case OP_ULT:
    case OP_UGT:
        cb_emit8_16(Z80_LD_HL_NN, 0xFFFF);
        cb_emit8_8(Z80_JR_C, 3);
        cb_emit8_16(Z80_LD_HL_NN, 0x0000);
        break;
    case OP_UGE:
    case OP_ULE:
        cb_emit8_16(Z80_LD_HL_NN, 0xFFFF);
        cb_emit8_8(Z80_JR_NC, 3);
        cb_emit8_16(Z80_LD_HL_NN, 0x0000);
        break;
    case OP_LT:
    case OP_GT:
        z80n_emit_signed_cmp_result(0);
        break;
    case OP_GE:
    case OP_LE:
        z80n_emit_signed_cmp_result(1);
        break;
    default:
        ir4_die("unimplemented Z80N 16-bit cmp");
    }
    z80n_push(Z80_PUSH_HL);
}

/* Materialize HL-pointed value load/store (assumes HL already points to target byte) */
static void z80n_emit_deref_hl(IrOp op) {
    switch (op) {
    case OP_U8FETCH:
        cb_emit8(Z80_LD_L_MHL);
        cb_emit8_8(Z80_LD_H_N, 0x00);
        z80n_push(Z80_PUSH_HL);
        break;
    case OP_I8FETCH:
        cb_emit8(Z80_LD_L_MHL);
        cb_emit8(Z80_LD_A_L);
        cb_emit8(Z80_RLA);
        cb_emit8(Z80_SBC_A_A);
        cb_emit8(Z80_LD_H_A);
        z80n_push(Z80_PUSH_HL);
        break;
    case OP_I8STORE:
        cb_emit8(Z80_POP_DE);
        cb_emit8(Z80_LD_MHL_E);
        break;
    case OP_FETCH:
    case OP_I16FETCH:
    case OP_U16FETCH:
        cb_emit8(Z80_LD_E_MHL);
        cb_emit8(Z80_INC_HL);
        cb_emit8(Z80_LD_D_MHL);
        cb_emit8(Z80_EX_DE_HL);
        z80n_push(Z80_PUSH_HL);
        break;
    case OP_STORE:
    case OP_I16STORE:
        cb_emit8(Z80_POP_DE);
        cb_emit8(Z80_LD_MHL_E);
        cb_emit8(Z80_INC_HL);
        cb_emit8(Z80_LD_MHL_D);
        break;
    case OP_AFETCH:
        cb_emit8(Z80_LD_E_MHL);
        cb_emit8(Z80_INC_HL);
        cb_emit8(Z80_LD_D_MHL);
        cb_emit8(Z80_INC_HL);
        cb_emit8(Z80_LD_C_MHL);
        cb_emit8_8(Z80_LD_B_N, 0x00);
        cb_emit8(Z80_PUSH_BC);
        z80n_push(Z80_PUSH_DE);
        break;
    case OP_ASTORE:
        cb_emit8(Z80_POP_DE);
        cb_emit8(Z80_LD_MHL_E);
        cb_emit8(Z80_INC_HL);
        cb_emit8(Z80_LD_MHL_D);
        cb_emit8(Z80_INC_HL);
        cb_emit8(Z80_POP_DE);
        cb_emit8(Z80_LD_MHL_E);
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
        z80n_push(Z80_PUSH_DE);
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
        ir4_die("unexpected Z80N deref op");
    }
}

/* Pop 24-bit :a into E:HL, add signed `off`, materialize into HL ($8000..$BFFE); preserves BC! */
static void z80n_pop_and_materialize(i32 off) {
    z80n_pop(Z80_POP_HL);
    cb_emit8(Z80_POP_DE);
    if (off >= 0 && off <= 8188) {
        z80n_call_helper(HZ80N_MAT, 0);
        if (off >= 1 && off <= 3) {
            i32 k;
            for (k = 0; k < off; k++)
                cb_emit8(Z80_INC_HL);
        } else if (off > 3) {
            cb_emit8_16(Z80_LD_DE_NN, (u16)off);
            cb_emit8(Z80_ADD_HL_DE);
        }
    } else {
        /* Add 24-bit signed offset to E:HL before materializing (preserving BC) */
        u32 u = (u32)off & 0xFFFFFFUL;
        u8 hi8 = (u8)((u >> 16) & 0xFFU);
        cb_emit8(Z80_LD_A_E);
        cb_emit8_16(Z80_LD_DE_NN, (u16)(u & 0xFFFFU));
        cb_emit8(Z80_ADD_HL_DE);
        cb_emit8_8(0xCE, hi8); /* ADC A, hi8 */
        cb_emit8(Z80_LD_E_A);
        z80n_call_helper(HZ80N_MAT, 0);
    }
}

static int z80n_data_mem(IrOp op, size_t data_offset) {
    switch (op) {
    case OP_U8FETCH:
    case OP_I8FETCH:
    case OP_FETCH:
    case OP_I16FETCH:
    case OP_U16FETCH:
    case OP_AFETCH:
    case OP_FFETCH:
    case OP_I32FETCH:
        cb_emit8(Z80_LD_E_N);
        cb_add_data_reloc_bank(cb_pc(), data_offset);
        cb_emit8(0x00);
        cb_emit8(Z80_LD_HL_NN);
        cb_add_data_reloc(cb_pc(), data_offset);
        cb_emit16(0x0000);
        z80n_call_helper(HZ80N_MAT, 0);
        z80n_emit_deref_hl(op);
        return 1;
    case OP_I8STORE:
    case OP_STORE:
    case OP_I16STORE:
        /* Pop 2-byte value into BC (preserved by __zxn_materialize!) */
        z80n_peep_barrier();
        cb_emit8(Z80_POP_BC);
        cb_emit8(Z80_LD_E_N);
        cb_add_data_reloc_bank(cb_pc(), data_offset);
        cb_emit8(0x00);
        cb_emit8(Z80_LD_HL_NN);
        cb_add_data_reloc(cb_pc(), data_offset);
        cb_emit16(0x0000);
        z80n_call_helper(HZ80N_MAT, 0);
        cb_emit8(Z80_LD_MHL_C);
        if (op != OP_I8STORE) {
            cb_emit8(Z80_INC_HL);
            cb_emit8(Z80_LD_MHL_B);
        }
        return 1;
    case OP_ASTORE:
    case OP_FSTORE:
    case OP_I32STORE:
        z80n_peep_barrier();
        cb_emit8(Z80_LD_E_N);
        cb_add_data_reloc_bank(cb_pc(), data_offset);
        cb_emit8(0x00);
        cb_emit8(Z80_LD_HL_NN);
        cb_add_data_reloc(cb_pc(), data_offset);
        cb_emit16(0x0000);
        z80n_call_helper(HZ80N_MAT, 0);
        z80n_emit_deref_hl(op);
        return 1;
    default:
        return 0;
    }
}

static int z80n_mem_imm(IrOp op, i32 off) {
    int swapped = (op >= OP_SI8STORE && op <= OP_SFSTORE);
    int is_i32 = (op == OP_I32FETCH || op == OP_I32STORE);
    if ((op < OP_I8FETCH || op > OP_FSTORE) && !swapped && !is_i32)
        return 0;

    if (swapped) {
        if (op == OP_SASTORE) {
            z80n_stack_op(OP_SWAP, TY_A, TY_A);
            z80n_pop_and_materialize(off);
            z80n_emit_deref_hl(OP_ASTORE);
            return 1;
        }
        if (op == OP_SFSTORE) {
            z80n_stack_op(OP_SWAP, TY_A, TY_F);
            z80n_pop_and_materialize(off);
            z80n_emit_deref_hl(OP_FSTORE);
            return 1;
        }
        /* 1- or 2-byte value on top of 4-byte :a address; BC is preserved by materialize */
        z80n_peep_barrier();
        cb_emit8(Z80_POP_BC);
        z80n_pop_and_materialize(off);
        cb_emit8(Z80_LD_MHL_C);
        if (op != OP_SI8STORE) {
            cb_emit8(Z80_INC_HL);
            cb_emit8(Z80_LD_MHL_B);
        }
        return 1;
    }

    z80n_pop_and_materialize(off);
    z80n_emit_deref_hl(op);
    return 1;
}

static int z80n_local_mem(int slot, i32 off, IrOp op, size_t stack_bytes) {
    i32 disp = (i32)z80n_local_off.data[slot] + (i32)stack_bytes + off;
    if (disp < 0 || disp > 0x7FFF)
        return 0;
    if (op < OP_I8FETCH || op > OP_I32STORE)
        return 0;
    z80n_peep_barrier();
    cb_emit8_16(Z80_LD_HL_NN, (u16)disp);
    cb_emit8(Z80_ADD_HL_SP);
    z80n_emit_deref_hl(op);
    return 1;
}

static void z80n_op(IrOp op) {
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
        z80n_int_alu(op);
        break;
    case OP_AADD:
        /* ( ptr :a off :i -- :a ): sign-extend 16-bit off to 24 bits */
        z80n_pop(Z80_POP_DE); /* DE = off16 */
        cb_emit8(Z80_POP_HL); /* HL = ptr_lo16 */
        cb_emit8(Z80_POP_BC); /* C  = ptr_b2 */
        cb_emit8(Z80_LD_A_D);
        cb_emit8(Z80_RLA);
        cb_emit8(Z80_SBC_A_A);
        cb_emit8(Z80_ADD_HL_DE);
        cb_emit8(0x89); /* ADC A, C */
        cb_emit8(Z80_LD_E_A);
        cb_emit8_8(0x16, 0x00); /* LD D, 0 */
        cb_emit8(Z80_PUSH_DE);
        z80n_push(Z80_PUSH_HL);
        break;
    case OP_ASUB:
        /* ( ptr :a off :i -- :a ): subtract sign-extended 16-bit off */
        z80n_pop(Z80_POP_DE); /* DE = off16 */
        cb_emit8(Z80_POP_HL); /* HL = ptr_lo16 */
        cb_emit8(Z80_POP_BC); /* C  = ptr_b2 */
        cb_emit8(Z80_LD_A_D);
        cb_emit8(Z80_RLA);
        cb_emit8(Z80_SBC_A_A);
        cb_emit8(0x47); /* LD B, A (sext) */
        cb_emit8(Z80_OR_A);
        z80n_sbc_hl_de();
        cb_emit8(Z80_LD_A_C);
        cb_emit8(0x98); /* SBC A, B */
        cb_emit8(Z80_LD_E_A);
        cb_emit8_8(0x16, 0x00); /* LD D, 0 */
        cb_emit8(Z80_PUSH_DE);
        z80n_push(Z80_PUSH_HL);
        break;
    case OP_AADD32:
        /* ( ptr :a off :i32 -- :a ) */
        z80n_pop(Z80_POP_BC); /* BC = off_lo16 */
        cb_emit8(Z80_POP_DE); /* E  = off_b2 */
        cb_emit8(Z80_POP_HL); /* HL = ptr_lo16 */
        cb_emit8(Z80_ADD_HL_BC);
        cb_emit8(Z80_POP_BC); /* C  = ptr_b2 */
        cb_emit8(Z80_LD_A_C);
        cb_emit8(0x8B); /* ADC A, E */
        cb_emit8(Z80_LD_E_A);
        cb_emit8_8(0x16, 0x00); /* LD D, 0 */
        cb_emit8(Z80_PUSH_DE);
        z80n_push(Z80_PUSH_HL);
        break;
    case OP_ADIFF:
        /* ( lhs :a rhs :a -- :i ): low 16-bit difference */
        z80n_pop(Z80_POP_DE); /* rhs_lo16 */
        cb_emit8(Z80_POP_BC); /* rhs_hi */
        cb_emit8(Z80_POP_HL); /* lhs_lo16 */
        cb_emit8(Z80_POP_BC); /* lhs_hi */
        cb_emit8(Z80_OR_A);
        z80n_sbc_hl_de();
        z80n_push(Z80_PUSH_HL);
        break;
    case OP_INVERT:
        z80n_pop(Z80_POP_HL);
        cb_emit8(Z80_LD_A_L);
        cb_emit8(Z80_CPL);
        cb_emit8(Z80_LD_L_A);
        cb_emit8(Z80_LD_A_H);
        cb_emit8(Z80_CPL);
        cb_emit8(Z80_LD_H_A);
        z80n_push(Z80_PUSH_HL);
        break;
    case OP_FNEG:
        z80n_pop(Z80_POP_HL);
        cb_emit8(Z80_POP_DE);
        cb_emit8(Z80_LD_A_D);
        cb_emit8_8(Z80_XOR_N, 0x80);
        cb_emit8(Z80_LD_D_A);
        cb_emit8(Z80_PUSH_DE);
        z80n_push(Z80_PUSH_HL);
        break;
    case OP_FADD:
    case OP_FSUB:
    case OP_FMUL:
    case OP_FDIV:
    case OP_FEQ:
    case OP_FNE:
    case OP_FLT:
    case OP_FGT:
    case OP_W2F:
    case OP_F2W:
    case OP_I322F:
    case OP_F2I32:
        ir4_die("Z80N float ops handled by lib/fp32.ir4");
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
        z80n_int_cmp16(op);
        break;
    case OP_AEQ:
        z80n_op(OP_EQ32);
        break;
    case OP_ANE:
        z80n_op(OP_NE32);
        break;
    case OP_ALT:
        z80n_op(OP_ULT32);
        break;
    case OP_AGT:
        z80n_op(OP_UGT32);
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
        z80n_mem_imm(op, 0);
        break;
    case OP_BCOPY:
        z80n_peep_barrier();
        z80n_call_helper(HZ80N_BCOPY, 0);
        break;
    case OP_SEXT:
        z80n_pop(Z80_POP_HL);
        cb_emit8(Z80_LD_A_L);
        cb_emit8(Z80_RLA);
        cb_emit8(Z80_SBC_A_A);
        cb_emit8(Z80_LD_H_A);
        z80n_push(Z80_PUSH_HL);
        break;
    case OP_W2A:
    case OP_U2I32:
        z80n_pop(Z80_POP_DE);
        cb_emit8_16(Z80_LD_HL_NN, 0x0000);
        cb_emit8(Z80_PUSH_HL);
        z80n_push(Z80_PUSH_DE);
        break;
    case OP_A2W:
    case OP_I322W:
        z80n_pop(Z80_POP_DE);
        cb_emit8(Z80_POP_HL);
        z80n_push(Z80_PUSH_DE);
        break;
    case OP_W2I32:
        z80n_pop(Z80_POP_DE);
        cb_emit8(Z80_LD_A_D);
        cb_emit8(Z80_RLA);
        cb_emit8(Z80_SBC_A_A);
        cb_emit8(Z80_LD_H_A);
        cb_emit8(Z80_LD_L_A);
        cb_emit8(Z80_PUSH_HL);
        z80n_push(Z80_PUSH_DE);
        break;
    case OP_INV32:
        z80n_pop(Z80_POP_DE);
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
        z80n_push(Z80_PUSH_DE);
        break;
    case OP_ADD32:
        z80n_pop(Z80_POP_BC);
        cb_emit8(Z80_POP_DE);
        cb_emit8(Z80_POP_HL);
        cb_emit8(Z80_ADD_HL_BC);
        cb_emit8(Z80_EX_SP_HL);
        z80n_adc_hl_de();
        cb_emit8(Z80_POP_DE);
        cb_emit8(Z80_PUSH_HL);
        z80n_push(Z80_PUSH_DE);
        break;
    case OP_SUB32:
        z80n_pop(Z80_POP_BC);
        cb_emit8(Z80_POP_DE);
        cb_emit8(Z80_POP_HL);
        z80n_sub32_hl_bc_de();
        cb_emit8(Z80_PUSH_HL);
        z80n_push(Z80_PUSH_DE);
        break;
    case OP_AND32:
    case OP_OR32:
    case OP_XOR32: {
        u8 lo_c = (op == OP_AND32) ? Z80_AND_C : (op == OP_OR32) ? Z80_OR_C : Z80_XOR_C;
        u8 lo_b = (op == OP_AND32) ? Z80_AND_B : (op == OP_OR32) ? Z80_OR_B : Z80_XOR_B;
        u8 hi_e = (op == OP_AND32) ? Z80_AND_E : (op == OP_OR32) ? Z80_OR_E : Z80_XOR_E;
        u8 hi_d = (op == OP_AND32) ? Z80_AND_D : (op == OP_OR32) ? Z80_OR_D : Z80_XOR_D;
        z80n_pop(Z80_POP_BC);
        cb_emit8(Z80_POP_DE);
        cb_emit8(Z80_POP_HL);
        z80n_alu_hl_de(lo_c, lo_b);
        cb_emit8(Z80_EX_SP_HL);
        z80n_alu_hl_de(hi_e, hi_d);
        cb_emit8(Z80_POP_DE);
        cb_emit8(Z80_PUSH_HL);
        z80n_push(Z80_PUSH_DE);
        break;
    }
    case OP_EQ32:
    case OP_NE32:
        z80n_pop(Z80_POP_BC);
        cb_emit8(Z80_POP_DE);
        cb_emit8(Z80_POP_HL);
        z80n_sub32_hl_bc_de();
        cb_emit8(Z80_LD_A_H);
        cb_emit8(Z80_OR_L);
        cb_emit8(Z80_OR_D);
        cb_emit8(Z80_OR_E);
        cb_emit8_8(op == OP_EQ32 ? Z80_JR_Z : Z80_JR_NZ, 0x05);
        cb_emit8_16(Z80_LD_HL_NN, 0x0000);
        cb_emit8_8(Z80_JR, 0x03);
        cb_emit8_16(Z80_LD_HL_NN, 0xFFFF);
        z80n_push(Z80_PUSH_HL);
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
            z80n_stack_op(OP_SWAP, TY_I32, TY_I32);
        z80n_pop(Z80_POP_BC);
        cb_emit8(Z80_POP_DE);
        cb_emit8(Z80_POP_HL);
        z80n_sub32_hl_bc_de();
        if (is_signed) {
            z80n_emit_signed_cmp_result(invert);
        } else {
            cb_emit8_8(invert ? Z80_JR_NC : Z80_JR_C, 0x05);
            cb_emit8_16(Z80_LD_HL_NN, 0x0000);
            cb_emit8_8(Z80_JR, 0x03);
            cb_emit8_16(Z80_LD_HL_NN, 0xFFFF);
        }
        z80n_push(Z80_PUSH_HL);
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
        ir4_die("Z80N i32 mul/div/shift handled by lib/i32.ir4");
    }
}

static size_t z80n_emit_br_fwd(BranchCond cond) {
    size_t patch_pos;
    if (cond == BR_JZ) {
        z80n_pop(Z80_POP_HL);
        cb_emit8(Z80_LD_A_H);
        cb_emit8(Z80_OR_L);
        cb_emit8(Z80_JP_Z);
    } else {
        cb_emit8(Z80_JP);
    }
    patch_pos = cb_pc();
    cb_emit16(0x0000);
    return patch_pos;
}

static void z80n_emit_br_back(BranchCond cond, size_t target_addr) {
    if (cond == BR_JZ) {
        z80n_pop(Z80_POP_HL);
        cb_emit8(Z80_LD_A_H);
        cb_emit8(Z80_OR_L);
        z80n_emit_jp(Z80_JP_Z, (u16)target_addr);
    } else {
        z80n_emit_jp(Z80_JP, (u16)target_addr);
    }
}

static int z80n_cmp_br_emit(IrOp op, int has_imm, i32 imm, int is_fwd, size_t target_addr,
                            size_t *patch_offset) {
    u8 swap_ops;
    u8 jcc = 0;

    /* Only fuse 16-bit :i comparisons here; 24-bit :a uses 4-byte stack slots */
    if (op < OP_EQ || op > OP_UGE)
        return 0;

    if (has_imm && imm == 0 && (op == OP_EQ || op == OP_NE)) {
        z80n_pop(Z80_POP_HL);
        cb_emit8(Z80_LD_A_H);
        cb_emit8(Z80_OR_L);
        jcc = (op == OP_EQ) ? Z80_JP_NZ : Z80_JP_Z;
        if (is_fwd) {
            cb_emit8(jcc);
            *patch_offset = cb_pc();
            cb_emit16(0x0000);
        } else {
            z80n_emit_jp(jcc, (u16)target_addr);
        }
        return 1;
    }

    swap_ops = (op == OP_GT || op == OP_LE || op == OP_UGT || op == OP_ULE);
    if (has_imm) {
        if (swap_ops) {
            z80n_pop(Z80_POP_DE);
            cb_emit8_16(Z80_LD_HL_NN, (u16)imm);
        } else {
            z80n_pop(Z80_POP_HL);
            cb_emit8_16(Z80_LD_DE_NN, (u16)imm);
        }
    } else {
        if (swap_ops) {
            z80n_pop(Z80_POP_HL);
            cb_emit8(Z80_POP_DE);
        } else {
            z80n_pop(Z80_POP_DE);
            cb_emit8(Z80_POP_HL);
        }
    }

    cb_emit8(Z80_OR_A);
    z80n_sbc_hl_de();

    switch (op) {
    case OP_EQ:
        jcc = Z80_JP_NZ;
        break;
    case OP_NE:
        jcc = Z80_JP_Z;
        break;
    case OP_ULT:
    case OP_UGT:
        jcc = Z80_JP_NC;
        break;
    case OP_UGE:
    case OP_ULE:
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
            z80n_emit_jp(Z80_JP_PE, (u16)(a0 + 8));
            z80n_emit_jp(skip_noov, (u16)(a0 + 14));
            cb_emit8_8(Z80_JR, 3);
            z80n_emit_jp(skip_ov, (u16)(a0 + 14));
            cb_emit8(Z80_JP);
            *patch_offset = cb_pc();
            cb_emit16(0x0000);
        } else {
            u8 j_noov = is_lt ? Z80_JP_P : Z80_JP_M;
            u8 j_ov = is_lt ? Z80_JP_M : Z80_JP_P;
            z80n_emit_jp(Z80_JP_PE, (u16)(a0 + 8));
            z80n_emit_jp(j_noov, (u16)target_addr);
            cb_emit8_8(Z80_JR, 3);
            z80n_emit_jp(j_ov, (u16)target_addr);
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
        z80n_emit_jp(jcc, (u16)target_addr);
    }
    return 1;
}

static int z80n_cmp_br_fwd(IrOp op, int has_imm, i32 imm, size_t *patch_offset) {
    return z80n_cmp_br_emit(op, has_imm, imm, 1, 0, patch_offset);
}

static int z80n_cmp_br_back(IrOp op, int has_imm, i32 imm, size_t target_addr) {
    return z80n_cmp_br_emit(op, has_imm, imm, 0, target_addr, NULL);
}

static size_t z80n_emit_jtab(size_t count) {
    size_t tbl_addr_pc, tbl_off, k;
    u16 tbl_addr;
    z80n_pop(Z80_POP_HL);
    cb_emit8(Z80_ADD_HL_HL);
    tbl_addr = (u16)(cb_cur_addr() + 9);
    tbl_addr_pc = cb_pc() + 1;
    cb_emit8_16(Z80_LD_DE_NN, tbl_addr);
    cb_add_sec_reloc(2, tbl_addr_pc, tbl_addr);
    cb_emit8(Z80_ADD_HL_DE);
    cb_emit8(0x5E); /* LD E, (HL) */
    cb_emit8(Z80_INC_HL);
    cb_emit8(0x56); /* LD D, (HL) */
    cb_emit8(Z80_EX_DE_HL);
    cb_emit8(Z80_JP_HL);
    tbl_off = cb_pc();
    for (k = 0; k < count; k++)
        cb_emit16(0x0000);
    return tbl_off;
}

static void z80n_patch_jtab(size_t patch_offset, size_t idx, size_t count, size_t target_addr) {
    (void)count;
    cb_patch_locally16(patch_offset + idx * 2, (u16)target_addr);
    cb_add_sec_reloc(2, patch_offset + idx * 2, target_addr);
}

static void z80n_patch_fwd(size_t patch_offset) {
    z80n_peep_barrier();
    z80n_patch_jp(patch_offset, (u16)cb_cur_addr());
}

static int z80n_add_imm(int is_addr, i32 imm) {
    if (imm == 0)
        return 1;
    if (is_addr) {
        u16 lo16 = (u16)((u32)imm & 0xFFFFU);
        z80n_pop(Z80_POP_HL);
        cb_emit8(Z80_POP_DE); /* D = 0, E = ptr_b2 */
        cb_emit8_16(Z80_LD_BC_NN, lo16);
        cb_emit8(Z80_ADD_HL_BC);
        if (imm > 0) {
            cb_emit8_8(Z80_JR_NC, 1);
            cb_emit8(0x1C); /* INC E */
        } else {
            cb_emit8_8(Z80_JR_C, 1);
            cb_emit8(0x1D); /* DEC E */
        }
        cb_emit8(Z80_PUSH_DE);
        z80n_push(Z80_PUSH_HL);
        return 1;
    }
    {
        i16 d = (i16)imm;
        if (d == 0)
            return 1;
        z80n_pop(Z80_POP_HL);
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
        z80n_push(Z80_PUSH_HL);
        return 1;
    }
}

static int z80n_shift_imm(IrOp op, u8 count) {
    u8 k;
    if (count == 0)
        return 1;
    if (op == OP_SHL32) {
        if (count == 1 || count == 2) {
            z80n_pop(Z80_POP_HL);
            cb_emit8(Z80_POP_DE);
            for (k = 0; k < count; k++) {
                cb_emit8(Z80_ADD_HL_HL);
                z80n_rl_e();
                z80n_rl_d();
            }
            cb_emit8(Z80_PUSH_DE);
            z80n_push(Z80_PUSH_HL);
            return 1;
        }
        if (count == 16) {
            z80n_pop(Z80_POP_HL);
            cb_emit8(Z80_POP_DE);
            cb_emit8_16(Z80_LD_DE_NN, 0x0000);
            cb_emit8(Z80_PUSH_HL);
            z80n_push(Z80_PUSH_DE);
            return 1;
        }
        return 0;
    }
    if (op == OP_RSHR32) {
        if (count == 1 || count == 2) {
            z80n_pop(Z80_POP_HL);
            cb_emit8(Z80_POP_DE);
            for (k = 0; k < count; k++) {
                z80n_srl_d();
                z80n_rr_e();
                z80n_rr_h();
                z80n_rr_l();
            }
            cb_emit8(Z80_PUSH_DE);
            z80n_push(Z80_PUSH_HL);
            return 1;
        }
        if (count == 16) {
            z80n_pop(Z80_POP_HL);
            cb_emit8(Z80_POP_DE);
            cb_emit8_16(Z80_LD_HL_NN, 0x0000);
            cb_emit8(Z80_PUSH_HL);
            z80n_push(Z80_PUSH_DE);
            return 1;
        }
        return 0;
    }
    if (op == OP_ASHR32) {
        if (count == 1) {
            z80n_pop(Z80_POP_HL);
            cb_emit8(Z80_POP_DE);
            z80n_sra_d();
            z80n_rr_e();
            z80n_rr_h();
            z80n_rr_l();
            cb_emit8(Z80_PUSH_DE);
            z80n_push(Z80_PUSH_HL);
            return 1;
        }
        return 0;
    }
    if (op != OP_LSHIFT && op != OP_RSHIFT && op != OP_ARSHIFT)
        return 0;
    if (count >= 8) {
        if ((u8)(count - 8) > 4)
            return 0;
        z80n_pop(Z80_POP_HL);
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
        z80n_pop(Z80_POP_HL);
    }
    for (k = 0; k < count; k++) {
        if (op == OP_LSHIFT) {
            cb_emit8(Z80_ADD_HL_HL);
        } else if (op == OP_RSHIFT) {
            z80n_srl_h();
            z80n_rr_l();
        } else {
            z80n_sra_h();
            z80n_rr_l();
        }
    }
    z80n_push(Z80_PUSH_HL);
    return 1;
}

static int z80n_bit_imm(IrOp op, i32 imm) {
    u16 v = (u16)imm;
    u8 lo = (u8)(v & 0xFF);
    u8 hi = (u8)(v >> 8);
    if (op != OP_AND && op != OP_OR && op != OP_XOR)
        return 0;
    z80n_pop(Z80_POP_HL);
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
    z80n_push(Z80_PUSH_HL);
    return 1;
}

static void z80n_patch_call(size_t call_pc, size_t call_addr, size_t target_addr) {
    (void)call_addr;
    cb_patch_globally16(call_pc + 1, (u16)target_addr);
}

static size_t z80n_push_fn(size_t target_addr) {
    size_t pc = cb_pc();
    cb_emit8_16(Z80_LD_DE_NN, (u16)((target_addr >> 16) & 0xFFU));
    cb_emit8(Z80_PUSH_DE);
    cb_emit8_16(Z80_LD_HL_NN, (u16)(target_addr & 0xFFFFU));
    z80n_push(Z80_PUSH_HL);
    return pc;
}

static void z80n_patch_fn(size_t patch_pc, size_t patch_addr, size_t target_addr) {
    (void)patch_addr;
    cb_patch_globally16(patch_pc + 1, (u16)((target_addr >> 16) & 0xFFU));
    cb_patch_globally16(patch_pc + 5, (u16)(target_addr & 0xFFFFU));
}

static void z80n_icall(void) {
    z80n_pop(Z80_POP_HL);
    cb_emit8(Z80_POP_DE);
    if (z80n_icall_tramp_addr != 0)
        z80n_call(z80n_icall_tramp_addr);
    else
        z80n_call_helper(HZ80N_ICALL, 0);
}

/* --- Runtime Helpers (emitted in Bank 0 = pinned $53) --- */

static void z80n_emit_mat_helper(void) {
    rt_mat_addr = (u16)cb_cur_addr();
    /* Input: E:HL = 24-bit virtual address. Output: HL = $8000 | (addr & $1FFF). Preserves BC. */
    cb_emit8(Z80_LD_A_H);
    cb_emit8(0x07); /* RLCA */
    z80n_rl_e();
    cb_emit8(0x07); /* RLCA */
    z80n_rl_e();
    cb_emit8(0x07); /* RLCA */
    cb_emit8(Z80_LD_A_E);
    cb_emit8(Z80_RLA);
    cb_emit8(Z80_LD_D_A); /* D = vpage */
    cb_emit8(Z80_LD_A_H);
    cb_emit8_8(Z80_AND_N, 0x1F);
    cb_emit8_8(Z80_OR_N, 0x80);
    cb_emit8(Z80_LD_H_A);
    cb_emit8_16(Z80_LD_A_MNN, ZXN24_CUR_VPAGE);
    cb_emit8(0xBA); /* CP D */
    cb_emit8(0xC8); /* RET Z */
    cb_emit8(Z80_LD_A_D);
    cb_emit8_16(Z80_LD_NN_A, ZXN24_CUR_VPAGE);
    cb_emit8(Z80_EX_DE_HL);
    cb_emit8(Z80_LD_L_A);
    cb_emit8_8(Z80_LD_H_N, ZXN24_VPAGE_PAGE);
    cb_emit8(Z80_LD_A_MHL);
    cb_emit8_8_8(0xED, 0x92, 0x54); /* NEXTREG 0x54, A */
    cb_emit8(Z80_INC_L);
    cb_emit8(Z80_LD_A_MHL);
    cb_emit8_8_8(0xED, 0x92, 0x55); /* NEXTREG 0x55, A */
    cb_emit8(Z80_EX_DE_HL);
    cb_emit8(Z80_RET);
}

static void z80n_emit_bcopy_helper(void) {
    size_t p_zero_exit, loop_pc, p_chunk_ok;
    rt_bcopy_addr = (u16)cb_cur_addr();

    /* Stack: [ret:2][rem:2][src_lo:2, src_hi:2][dst_lo:2, dst_hi:2] */
    cb_emit8_16(Z80_LD_HL_NN, 2);
    cb_emit8(Z80_ADD_HL_SP);
    cb_emit8(Z80_LD_C_MHL);
    cb_emit8(Z80_INC_HL);
    cb_emit8(Z80_LD_B_MHL);
    cb_emit8(Z80_LD_A_B);
    cb_emit8(Z80_OR_C);
    cb_emit8(Z80_JR_Z);
    p_zero_exit = cb_pc();
    cb_emit8(0);

    loop_pc = cb_pc();
    /* BC = min(rem, 0x2000) */
    cb_emit8(Z80_LD_A_B);
    cb_emit8_8(Z80_CP_N, 0x20);
    cb_emit8(Z80_JR_C);
    p_chunk_ok = cb_pc();
    cb_emit8(0);
    cb_emit8_16(Z80_LD_BC_NN, 0x2000);
    cb_patch_locally8(p_chunk_ok, (u8)(cb_pc() - (p_chunk_ok + 1)));

    /* [SP+2..3] -= BC */
    cb_emit8_16(Z80_LD_HL_NN, 2);
    cb_emit8(Z80_ADD_HL_SP);
    cb_emit8(Z80_LD_E_MHL);
    cb_emit8(Z80_INC_HL);
    cb_emit8(Z80_LD_D_MHL);
    cb_emit8(Z80_EX_DE_HL);
    cb_emit8(Z80_OR_A);
    z80n_sbc_hl_bc();
    cb_emit8(Z80_EX_DE_HL);
    cb_emit8(Z80_LD_MHL_D);
    cb_emit8(Z80_DEC_HL);
    cb_emit8(Z80_LD_MHL_E);

    /* Read src [SP+4..6], advance by BC, map into $8000..$BFFF */
    cb_emit8(Z80_INC_HL);
    cb_emit8(Z80_INC_HL);
    cb_emit8(Z80_LD_E_MHL);
    cb_emit8(Z80_LD_A_E);
    cb_emit8(0x81); /* ADD A, C */
    cb_emit8(Z80_LD_MHL_A);
    cb_emit8(Z80_INC_HL);
    cb_emit8(Z80_LD_D_MHL);
    cb_emit8(Z80_LD_A_D);
    cb_emit8(0x88); /* ADC A, B */
    cb_emit8(Z80_LD_MHL_A);
    cb_emit8(Z80_INC_HL);
    cb_emit8(Z80_LD_A_MHL);
    cb_emit8(Z80_PUSH_AF);
    cb_emit8_8(0xCE, 0x00); /* ADC A, 0 */
    cb_emit8(Z80_LD_MHL_A);
    cb_emit8(Z80_POP_AF);
    cb_emit8(Z80_PUSH_BC);
    cb_emit8(Z80_EX_DE_HL);
    cb_emit8(Z80_LD_E_A);
    z80n_call(rt_mat_addr);
    cb_emit8(Z80_POP_BC);
    cb_emit8(Z80_PUSH_HL); /* save $8xxx src_ptr; shifts dst to [SP+10..12] */

    /* Read dst [SP+10..12], advance by BC, map into $C000..$FFFF */
    cb_emit8_16(Z80_LD_HL_NN, 10);
    cb_emit8(Z80_ADD_HL_SP);
    cb_emit8(Z80_LD_E_MHL);
    cb_emit8(Z80_LD_A_E);
    cb_emit8(0x81); /* ADD A, C */
    cb_emit8(Z80_LD_MHL_A);
    cb_emit8(Z80_INC_HL);
    cb_emit8(Z80_LD_D_MHL);
    cb_emit8(Z80_LD_A_D);
    cb_emit8(0x88); /* ADC A, B */
    cb_emit8(Z80_LD_MHL_A);
    cb_emit8(Z80_INC_HL);
    cb_emit8(Z80_LD_A_MHL);
    cb_emit8(Z80_PUSH_AF);
    cb_emit8_8(0xCE, 0x00); /* ADC A, 0 */
    cb_emit8(Z80_LD_MHL_A);
    cb_emit8(Z80_POP_AF);

    cb_emit8(Z80_EX_DE_HL);
    cb_emit8(Z80_LD_E_A);
    cb_emit8(Z80_LD_A_H);
    cb_emit8(0x07); /* RLCA */
    z80n_rl_e();
    cb_emit8(0x07); /* RLCA */
    z80n_rl_e();
    cb_emit8(0x07); /* RLCA */
    cb_emit8(Z80_LD_A_E);
    cb_emit8(Z80_RLA);
    cb_emit8(Z80_LD_D_A);
    cb_emit8(Z80_LD_A_H);
    cb_emit8_8(Z80_AND_N, 0x1F);
    cb_emit8_8(Z80_OR_N, 0xC0);
    cb_emit8(Z80_LD_H_A);
    cb_emit8(Z80_LD_A_D);
    cb_emit8(Z80_EX_DE_HL); /* DE = $Cxxx dst_ptr */
    cb_emit8(Z80_LD_L_A);
    cb_emit8_8(Z80_LD_H_N, ZXN24_VPAGE_PAGE);
    cb_emit8(Z80_LD_A_MHL);
    cb_emit8_8_8(0xED, 0x92, 0x56); /* NEXTREG 0x56, A */
    cb_emit8(Z80_INC_L);
    cb_emit8(Z80_LD_A_MHL);
    cb_emit8_8_8(0xED, 0x92, 0x57); /* NEXTREG 0x57, A */

    cb_emit8(Z80_POP_HL); /* HL = $8xxx src_ptr */
    z80n_ldir();

    cb_emit8_16(Z80_LD_HL_NN, 2);
    cb_emit8(Z80_ADD_HL_SP);
    cb_emit8(Z80_LD_C_MHL);
    cb_emit8(Z80_INC_HL);
    cb_emit8(Z80_LD_B_MHL);
    cb_emit8(Z80_LD_A_B);
    cb_emit8(Z80_OR_C);
    cb_emit8_8(Z80_JR_NZ, (u8)(loop_pc - (cb_pc() + 2)));

    /* Restore code window MMU6..7 */
    cb_emit8_16(Z80_LD_A_MNN, ZXN24_CUR_P0);
    cb_emit8_8_8(0xED, 0x92, 0x56);
    cb_emit8_16(Z80_LD_A_MNN, ZXN24_CUR_P1);
    cb_emit8_8_8(0xED, 0x92, 0x57);

    cb_patch_locally8(p_zero_exit, (u8)(cb_pc() - (p_zero_exit + 1)));
    cb_emit8(Z80_POP_DE); /* ret_addr */
    cb_emit8_16(Z80_LD_HL_NN, 10);
    cb_emit8(Z80_ADD_HL_SP);
    cb_emit8(Z80_LD_SP_HL);
    cb_emit8(Z80_EX_DE_HL);
    cb_emit8(Z80_JP_HL);
}

static void z80n_emit_mul_helper(void) {
    /* Z80N hardware MUL D, E (0xED 0x30): HL = HL * DE (16-bit, 86 T-states) */
    rt_mul_addr = (u16)cb_cur_addr();
    cb_emit8(Z80_LD_B_H);
    cb_emit8(Z80_LD_C_L);
    cb_emit8(Z80_LD_H_D);
    cb_emit8(Z80_LD_L_E);
    cb_emit8(0x50); /* LD D, B */
    cb_emit8_8(0xED, 0x30); /* MUL D, E -> H1 * E2 */
    cb_emit8(Z80_LD_A_E);
    cb_emit8(Z80_LD_D_H);
    cb_emit8(0x59); /* LD E, C */
    cb_emit8_8(0xED, 0x30); /* MUL D, E -> D2 * L1 */
    cb_emit8(Z80_ADD_A_E);
    cb_emit8(0x55); /* LD D, L */
    cb_emit8(0x59); /* LD E, C */
    cb_emit8_8(0xED, 0x30); /* MUL D, E -> E2 * L1 */
    cb_emit8(0x82); /* ADD A, D */
    cb_emit8(Z80_LD_H_A);
    cb_emit8(Z80_LD_L_E);
    cb_emit8(Z80_RET);
}

static void z80n_emit_udivmod_helper(void) {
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
    z80n_sla_c();
    z80n_rl_b();
    z80n_adc_hl_hl();
    cb_emit8(Z80_OR_A);
    z80n_sbc_hl_de();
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

static void z80n_emit_sdivmod_helper(void) {
    rt_sdivmod_addr = (u16)cb_cur_addr();
    cb_emit8(Z80_LD_A_H);
    cb_emit8(Z80_XOR_D);
    cb_emit8(Z80_PUSH_AF);
    cb_emit8(Z80_LD_A_H);
    cb_emit8(Z80_PUSH_AF);
    cb_emit8(Z80_OR_A);
    z80n_emit_jp(Z80_JP_P, (u16)(cb_cur_addr() + 9));
    z80n_neg_hl();
    cb_emit8(Z80_LD_A_D);
    cb_emit8(Z80_OR_A);
    z80n_emit_jp(Z80_JP_P, (u16)(cb_cur_addr() + 9));
    z80n_neg_de();
    z80n_call(rt_udivmod_addr);
    cb_emit8(Z80_POP_AF);
    cb_emit8(Z80_OR_A);
    z80n_emit_jp(Z80_JP_P, (u16)(cb_cur_addr() + 9));
    z80n_neg_de();
    cb_emit8(Z80_POP_AF);
    cb_emit8(Z80_OR_A);
    z80n_emit_jp(Z80_JP_P, (u16)(cb_cur_addr() + 9));
    z80n_neg_hl();
    cb_emit8(Z80_RET);
}

static void z80n_emit_helpers(void) {
    if ((cb_helper_needed(HZ80N_MAT) || cb_helper_needed(HZ80N_BCOPY)) &&
        cb_helper_addr(HZ80N_MAT) == 0) {
        cb_begin_sec(cb_cur_addr());
        z80n_emit_mat_helper();
        cb_set_helper_addr(HZ80N_MAT, rt_mat_addr);
        cb_end_sec();
    }
    if (cb_helper_needed(HZ80N_BCOPY) && cb_helper_addr(HZ80N_BCOPY) == 0) {
        cb_begin_sec(cb_cur_addr());
        z80n_emit_bcopy_helper();
        cb_set_helper_addr(HZ80N_BCOPY, rt_bcopy_addr);
        cb_end_sec();
    }
    if (cb_helper_needed(HZ80N_MUL) && cb_helper_addr(HZ80N_MUL) == 0) {
        cb_begin_sec(cb_cur_addr());
        z80n_emit_mul_helper();
        cb_set_helper_addr(HZ80N_MUL, rt_mul_addr);
        cb_end_sec();
    }
    if ((cb_helper_needed(HZ80N_UDIVMOD) || cb_helper_needed(HZ80N_SDIVMOD)) &&
        cb_helper_addr(HZ80N_UDIVMOD) == 0) {
        cb_begin_sec(cb_cur_addr());
        z80n_emit_udivmod_helper();
        cb_set_helper_addr(HZ80N_UDIVMOD, rt_udivmod_addr);
        cb_end_sec();
    }
    if (cb_helper_needed(HZ80N_SDIVMOD) && cb_helper_addr(HZ80N_SDIVMOD) == 0) {
        cb_begin_sec(cb_cur_addr());
        z80n_emit_sdivmod_helper();
        cb_set_helper_addr(HZ80N_SDIVMOD, rt_sdivmod_addr);
        cb_end_sec();
    }
    if (cb_helper_needed(HZ80N_ICALL) && cb_helper_addr(HZ80N_ICALL) == 0) {
        cb_begin_sec(cb_cur_addr());
        rt_icall_addr = (u16)cb_cur_addr();
        cb_set_helper_addr(HZ80N_ICALL, rt_icall_addr);
        cb_emit8(Z80_JP_HL);
        cb_end_sec();
    }
}

static void z80n_emit_raw_ret(void) { cb_emit8(Z80_RET); }

static size_t z80n_emit_bank_veneer(u16 target_bank) {
    size_t patch_pc;
    cb_emit8_16(Z80_CALL, z80n_bank_call_addr);
    cb_emit8((u8)target_bank);
    patch_pc = cb_pc();
    cb_emit16(0);
    return patch_pc;
}

const Backend be_z80n = {"z80n",
                         2,
                         3,
                         4,
                         z80n_cur_addr,
                         z80n_fn_begin,
                         z80n_fn_end,
                         z80n_call,
                         z80n_tail_call,
                         z80n_call_extern,
                         z80n_push_w,
                         z80n_push_a,
                         z80n_push_f,
                         z80n_push_i32,
                         z80n_push_data,
                         z80n_local_op,
                         z80n_local_add_imm,
                         z80n_stack_op,
                         z80n_op,
                         z80n_add_imm,
                         NULL,
                         z80n_shift_imm,
                         z80n_bit_imm,
                         z80n_mem_imm,
                         z80n_data_mem,
                         z80n_local_mem,
                         NULL,
                         z80n_emit_br_fwd,
                         z80n_emit_br_back,
                         z80n_cmp_br_fwd,
                         z80n_cmp_br_back,
                         z80n_patch_fwd,
                         z80n_emit_jtab,
                         z80n_patch_jtab,
                         z80n_patch_call,
                         z80n_push_fn,
                         z80n_patch_fn,
                         z80n_icall,
                         NULL,
                         z80n_peep_barrier,
                         false,
                         1,
                         z80n_emit_helpers,
                         BE_FL_RAW_CODE | BE_FL_AADD32 | BE_FL_LIB_FP | BE_FL_CODE16 |
                             BE_FL_BANK_MAIN,
                         NULL,
                         z80n_emit_raw_ret,
                         NULL,
                         z80n_emit_bank_veneer};
