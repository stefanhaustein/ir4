/* reg_lower.h - Shared depth-indexed register-stack lowering for RISC backends */
#ifndef REG_LOWER_H
#define REG_LOWER_H

#include "frontend/internal.h"

#define REG_MAX_STK 16
#define REG_MAX_LOC 12

typedef enum {
    RB_GP = 0,
    RB_FP = 1,
    RB_ADDR = 2,
    RB_COUNT = 3
} RegBankId;

typedef struct {
    u8 enabled;
    u8 num_stk_regs;
    const u8 *stk_regs;
    u8 num_loc_regs;
    const u8 *loc_regs;
    u8 scratch[3];
} RegBank;

typedef struct {
    u8 word_bytes;
    RegBank banks[RB_COUNT];

    size_t (*cur_addr)(void);

    void (*fn_begin)(const char *name, const u8 used_loc_regs[RB_COUNT], u32 frame_bytes,
                     size_t param_cnt, const LocalVar *locals, const u8 *loc_is_reg,
                     const u8 *loc_reg, const i32 *loc_off, size_t total_locals);
    void (*fn_end)(const u8 used_loc_regs[RB_COUNT], u32 frame_bytes);

    void (*spill_store)(u8 reg, StackType type, i32 frame_off);
    void (*spill_load)(u8 reg, StackType type, i32 frame_off);
    void (*local_addr)(u8 dst_reg, i32 frame_off);
    void (*sp_adj)(i32 delta);
    void (*store_out_arg)(u8 src_reg, StackType type, u32 sp_off);

    void (*mov_reg)(u8 dst, u8 src, StackType type);
    void (*mov_imm)(u8 dst, i32 val);
    void (*mov_uimm32)(u8 dst, u32 val);
    void (*mov_fconst)(u8 dst, double val);
    void (*load_data_addr)(u8 dst, size_t offset);
    size_t (*load_fn_addr)(u8 dst, size_t target_addr);

    void (*alu_reg)(IrOp op, u8 dst, u8 lhs, u8 rhs);
    int (*alu_imm)(IrOp op, u8 dst, u8 lhs, i32 imm);
    void (*fp_op)(IrOp op, u8 dst, u8 lhs, u8 rhs);

    void (*load_mem)(IrOp op, u8 dst, u8 base, i32 off);
    void (*store_mem)(IrOp op, u8 src, u8 base, i32 off);
    void (*emit_bcopy)(u8 dst, u8 src, u8 len);

    size_t (*br_fwd)(BranchCond cond, u8 reg);
    void (*br_back)(BranchCond cond, u8 reg, size_t target_addr);
    int (*cmp_br_fwd)(IrOp op, int has_imm, i32 imm, u8 lhs, u8 rhs, size_t *patch_off);
    int (*cmp_br_back)(IrOp op, int has_imm, i32 imm, u8 lhs, u8 rhs, size_t target_addr);
    void (*patch_fwd)(size_t patch_off);

    size_t (*emit_jtab)(u8 reg, size_t count);
    void (*patch_jtab)(size_t patch_offset, size_t idx, size_t count, size_t target_addr);

    void (*call)(size_t target_addr);
    void (*icall)(u8 reg);
    void (*call_extern)(const FnSig *sig, const u8 *arg_regs);
    void (*call_code)(const FnSig *sig, const u8 *arg_regs);
    void (*mov_imm_w)(u8 dst, i32 val);
    size_t (*tail_call)(size_t target_addr, const u8 used_loc_regs[RB_COUNT], u32 frame_bytes);
    int (*load_data_mem)(IrOp op, u8 dst, size_t data_offset);
    int (*store_data_mem)(IrOp op, u8 src, size_t data_offset);
    int (*load_local_mem)(IrOp op, u8 dst, i32 frame_off);
    int (*store_local_mem)(IrOp op, u8 src, i32 frame_off);
    void (*load_out_ret)(u8 dst_reg, StackType type, u32 sp_off);
    void (*store_caller_ret)(u8 src_reg, StackType type, u32 slot_idx);
} RegBackend;

typedef struct {
    u32 sec_id;
    size_t call_pc;
    size_t call_addr;
    size_t fn_idx;
    Bool is_fn_ptr;
} RegFwdCall;

VEC_OF(RegFwdCallVec, RegFwdCall);

void reg_lower_fn(const RegBackend *rbe, FnSig *sig, FnIR *w,
                    const FnSigVec *fn_sigs, const FnIRVec *fn_irs,
                    const SizeVec *jtab_targets, size_t heap_start_off,
                    RegFwdCallVec *fwd_calls);

extern const RegBackend reg_be_arm64;
extern const RegBackend reg_be_rv32;
extern const RegBackend reg_be_m68k;
extern const RegBackend reg_be_65816;

#endif /* REG_LOWER_H */
