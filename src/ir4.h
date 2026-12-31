/* ir4.h - Core IR4 types, limits, and Backend/Platform interfaces
 *
 * Shared contract between the IR4th frontend, code buffer, backends, and
 * platform/output drivers. Each backend implements the Backend vtable; each
 * output mode (--cpm, --sim65, --virt, --obj) implements Platform.
 */
#ifndef IR4_H
#define IR4_H

#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "collections.h"

typedef unsigned char u8;
typedef u8 Bool;
#ifndef true
#define false 0
#define true 1
#endif
typedef signed char i8;
typedef unsigned short u16;
typedef signed short i16;
#if UINT_MAX == 0xFFFFFFFFUL
typedef unsigned int u32;
typedef signed int i32;
#else
typedef unsigned long u32;
typedef signed long i32;
#endif

/* Optional target/platform subsetting: define IR4_TARGETED to enable only
 * explicitly selected platforms/backends (e.g. -DIR4_TARGETED -DIR4_TARGET_X16GS=1). */
#ifndef IR4_TARGETED
#define IR4_TARGET_Z80      1
#define IR4_TARGET_Z80_24   1
#define IR4_TARGET_EZ80     1
#define IR4_TARGET_6502     1
#define IR4_TARGET_65816    1
#define IR4_TARGET_ARM64    1
#define IR4_TARGET_RV32     1
#define IR4_TARGET_M68K     1
#define IR4_TARGET_BC       1
#define IR4_TARGET_CPM      1
#define IR4_TARGET_ZX81     1
#define IR4_TARGET_SPECTRUM 1
#define IR4_TARGET_ZXNEXT    1
#define IR4_TARGET_ZXNEXT_24 1
#define IR4_TARGET_MSX2      1
#define IR4_TARGET_MSX2_24   1
#define IR4_TARGET_AGON     1
#define IR4_TARGET_SIM65    1
#define IR4_TARGET_X16GS    1
#define IR4_TARGET_C64      1
#define IR4_TARGET_X16      1
#define IR4_TARGET_MACOS    1
#define IR4_TARGET_LINUX    1
#define IR4_TARGET_ELF      1
#define IR4_TARGET_VIRT_M68K 1
#define IR4_TARGET_AMIGA     1
#define IR4_TARGET_ATARI     1
#endif

#if (IR4_TARGET_CPM || IR4_TARGET_ZX81 || IR4_TARGET_SPECTRUM || IR4_TARGET_ZXNEXT || IR4_TARGET_MSX2) && !IR4_TARGET_Z80
#define IR4_TARGET_Z80 1
#endif
#if (IR4_TARGET_ZXNEXT_24 || IR4_TARGET_MSX2_24) && !IR4_TARGET_Z80_24
#define IR4_TARGET_Z80_24 1
#endif
#if IR4_TARGET_AGON && !IR4_TARGET_EZ80
#define IR4_TARGET_EZ80 1
#endif
#if (IR4_TARGET_SIM65 || IR4_TARGET_C64 || IR4_TARGET_X16) && !IR4_TARGET_6502
#define IR4_TARGET_6502 1
#endif
#if IR4_TARGET_X16GS && !IR4_TARGET_65816
#define IR4_TARGET_65816 1
#endif
#if (IR4_TARGET_MACOS || IR4_TARGET_LINUX) && !IR4_TARGET_ARM64
#define IR4_TARGET_ARM64 1
#endif
#if IR4_TARGET_ELF && !IR4_TARGET_RV32
#define IR4_TARGET_RV32 1
#endif
#if (IR4_TARGET_VIRT_M68K || IR4_TARGET_AMIGA || IR4_TARGET_ATARI) && !IR4_TARGET_M68K
#define IR4_TARGET_M68K 1
#endif

/* Stack types (v0.3) */
typedef enum { TY_NONE = 0, TY_W, TY_A, TY_F, TY_I32 } StackType;

/* Stack operations */
typedef enum { OP_DUP = 0, OP_DROP, OP_SWAP } StackOp;

/* Local variable operations */
typedef enum { LOCAL_GET = 0, LOCAL_SET, LOCAL_ADDR, LOCAL_ADD } LocalOp;

/* Branch conditions */
typedef enum { BR_JMP = 0, BR_JZ } BranchCond;

/* Unified IR operations (ALU, comparison, memory, conversion) */
typedef enum {
    OP_ADD = 0,
    OP_SUB,
    OP_MUL,
    OP_DIV,
    OP_MOD,
    OP_UDIV,
    OP_UMOD,
    OP_DIVMOD,
    OP_UDIVMOD,
    OP_AND,
    OP_OR,
    OP_XOR,
    OP_INVERT,
    OP_LSHIFT,
    OP_ARSHIFT,
    OP_RSHIFT,
    OP_AADD,
    OP_ASUB,
    OP_AADD32,
    OP_ADIFF,
    OP_FADD,
    OP_FSUB,
    OP_FMUL,
    OP_FDIV,
    OP_FNEG,
    OP_ADD32,
    OP_SUB32,
    OP_MUL32,
    OP_DIV32,
    OP_MOD32,
    OP_UDIV32,
    OP_UMOD32,
    OP_DIVMOD32,
    OP_UDIVMOD32,
    OP_AND32,
    OP_OR32,
    OP_XOR32,
    OP_INV32,
    OP_SHL32,
    OP_ASHR32,
    OP_RSHR32,

    OP_EQ,
    OP_NE,
    OP_LT,
    OP_GT,
    OP_LE,
    OP_GE,
    OP_ULT,
    OP_UGT,
    OP_ULE,
    OP_UGE,
    OP_AEQ,
    OP_ANE,
    OP_ALT,
    OP_AGT,
    OP_ALE,
    OP_AGE,
    OP_FEQ,
    OP_FNE,
    OP_FLT,
    OP_FGT,
    OP_FLE,
    OP_FGE,
    OP_EQ32,
    OP_NE32,
    OP_LT32,
    OP_GT32,
    OP_LE32,
    OP_GE32,
    OP_ULT32,
    OP_UGT32,
    OP_ULE32,
    OP_UGE32,

    OP_I8FETCH,
    OP_U8FETCH,
    OP_I8STORE,
    OP_I16FETCH,
    OP_U16FETCH,
    OP_I16STORE,
    OP_FETCH,
    OP_STORE,
    OP_AFETCH,
    OP_ASTORE,
    OP_FFETCH,
    OP_FSTORE,
    OP_I32FETCH,
    OP_I32STORE,

    OP_SI8STORE,
    OP_SI16STORE,
    OP_SSTORE,
    OP_SASTORE,
    OP_SFSTORE,
    OP_BCOPY,

    OP_SEXT,
    OP_W2A,
    OP_A2W,
    OP_W2F,
    OP_F2W,
    OP_W2I32,
    OP_U2I32,
    OP_I322W,
    OP_I322F,
    OP_F2I32
} IrOp;

typedef struct {
    u8 type; /* StackType */
    u16 slot;
    size_t size;
} LocalVar;

#define FN_FL_EXTERN     0x0001
#define FN_FL_DEFINED    0x0002
#define FN_FL_DEFAULT    0x0004
#define FN_FL_HOT        0x0008
#define FN_FL_HAS_ADDR   0x0010
#define FN_FL_RECURSIVE  0x0020
#define FN_FL_ADDR_TAKEN 0x0040
#define FN_FL_IMPORT     0x0080
#define FN_FL_IS_CODE    0x0100
#define FN_FL_DOES_ICALL 0x0200
#define FN_FL_INIT       0x0400
#define FN_FL_CLEANUP    0x0800
#define FN_FL_PINNED     0x1000

VEC_OF(TypeVec, StackType);
VEC_OF(StrVec, const char *);
VEC_OF(U32Vec, u32);

typedef struct {
    u32 name_off;
    size_t addr;
    u32 sec_id;
    u32 type_off;
    u32 ext_off;
    u16 flags;
    u8 req_rank;
    u16 req_group;
    u16 bank;
    u16 import_unit;
    u32 import_idx;
    u8 in_cnt;
    u8 out_cnt;
} FnSig;

extern const u8 *ir4_type_pool;
extern const char *ir4_str_pool;
extern const u32 *ir4_ext_pool;

#define FN_NAME(s)          (ir4_str_pool + (s)->name_off)
#define FN_HAS_EXT(s)       ((s)->ext_off != 0)
#define FN_EXT_OUT_REG(s)   ((s)->ext_off ? (ir4_str_pool + ir4_ext_pool[(s)->ext_off]) : "")
#define FN_EXT_IN_REG(s, i) ((s)->ext_off ? (ir4_str_pool + ir4_ext_pool[(s)->ext_off + 1 + (i)]) : "")

#define FN_FLAG(s, f)      ((((unsigned int)(s)->flags) & (unsigned int)(f)) != 0)
#define FN_SET_FLAG(s, f)  ((s)->flags |= (u16)(f))
#define FN_CLR_FLAG(s, f)  ((s)->flags &= (u16)~(f))

#define FN_TYPES_PTR(s)    (ir4_type_pool + (s)->type_off)
#define FN_IN_TYPE(s, i)   ((StackType)ir4_type_pool[(s)->type_off + (i)])
#define FN_OUT_TYPE(s, i)  ((StackType)ir4_type_pool[(s)->type_off + (s)->in_cnt + (i)])

/* Backend code-generation interface implemented by each target (be_*.c). */
typedef struct {
    const char *name;
    u8 word_bytes;
    u8 addr_bytes;
    u8 float_bytes;

    size_t (*cur_addr)(void);
    void (*fn_begin)(const char *name, int param_cnt, const LocalVar *locals,
                     int total_locals, Bool is_recursive);
    void (*fn_end)(const FnSig *sig, const LocalVar *locals, int total_locals);
    void (*call)(size_t target_addr);
    int (*tail_call)(size_t target_addr, const FnSig *sig, const FnSig *callee,
                     const LocalVar *locals, int total_locals);
    void (*call_extern)(const FnSig *sig);

    void (*push_w)(i32 val);
    void (*push_a)(u32 val);
    void (*push_f)(double val);
    void (*push_i32)(i32 val);
    void (*push_data)(size_t data_offset);
    void (*local_op)(LocalOp op, int slot, StackType type, int stack_bytes);
    int (*local_add_imm)(int slot, StackType type, int stack_bytes, i32 imm);

    void (*stack_op)(StackOp op, StackType t1, StackType t2);
    void (*op)(IrOp op);
    int (*add_imm)(int is_addr, i32 imm);
    int (*cmp_imm)(IrOp op, i32 imm);
    int (*shift_imm)(IrOp op, u8 count);
    int (*bit_imm)(IrOp op, i32 imm);
    int (*mem_imm)(IrOp op, i32 off);
    int (*data_mem)(IrOp op, size_t data_offset);
    int (*local_mem)(int slot, i32 off, IrOp op, int stack_bytes);
    int (*local_deref)(int slot, i32 off, IrOp op, int stack_bytes);

    size_t (*emit_br_fwd)(BranchCond cond);
    void (*emit_br_back)(BranchCond cond, size_t target_addr);
    int (*cmp_br_fwd)(IrOp op, int has_imm, i32 imm, size_t *patch_offset);
    int (*cmp_br_back)(IrOp op, int has_imm, i32 imm, size_t target_addr);
    void (*patch_fwd)(size_t patch_offset);
    size_t (*emit_jtab)(int count);
    void (*patch_jtab)(size_t patch_offset, int idx, int count, size_t target_addr);
    void (*patch_call)(size_t call_pc, size_t call_addr, size_t target_addr);
    size_t (*push_fn)(size_t target_addr);
    void (*patch_fn)(size_t patch_pc, size_t patch_addr, size_t target_addr);
    void (*icall)(void);
    size_t (*stack_data_off)(void);
    void (*peep_fence)(void);
    Bool big_endian;
    u8 code_align; /* Required code alignment in bytes; base_addr must be a multiple. */
    void (*emit_helpers)(void);
    u16 flags;
    const void *reg_be;
    void (*emit_raw_ret)(void);
    void (*alloc_rt_bss)(void);
    size_t (*emit_bank_veneer)(u16 target_bank);
    const char *(*helper_fn_name)(u16 hid);
} Backend;

#define BE_FL_HAS_I32     (1U << 0) /* Native 32-bit int ops even if word_bytes < 4 */
#define BE_FL_RAW_CODE    (1U << 1) /* Supports raw 'code' blocks and hot-code inlining */
#define BE_FL_AADD32      (1U << 2) /* Supports OP_AADD32 and 32-bit shift-imm peephole */
#define BE_FL_BANK_64K    (1U << 3) /* Sections cannot cross 64 KB bank boundaries */
#define BE_FL_RELAX_65816 (1U << 4) /* Uses 65816 branch-relaxation retry loop */
#define BE_FL_LIB_FP      (1U << 5) /* Routes float arithmetic/cmp/conv to fp32.ir4 */
#define BE_FL_CODE16      (1U << 6) /* 16-bit CPU PC & raw-code operands with 24-bit :a */
#define BE_FL_BANK_MAIN   (1U << 7) /* Allows 'main' to be placed in banked code clusters */

/* Maximum number of return values in a function or indirect call signature. */
#define IR4_MAX_OUTS 4

/* Maximum number of locals per function (including parameters and :bytes copies). */
#define IR4_MAX_LOCALS 128

/* Error reporting & optional live progress (enabled by --progress; lexer.c) */
void ir4_set_errfile(const char *path);
void ir4_write_errfile(const char *msg);
void ir4_die(const char *msg);
void ir4_set_progress(int enable);
void ir4_status(const char *msg);
void ir4_status_file(const char *prefix, const char *path, u32 line_num);
void ir4_status_prog(const char *prefix, int done, int total);
void ir4_status_clear(void);

/* Optimization control (implemented in frontend/frontend.c) */
#define IR4_OPT_BIT(c)     ((u32)1 << ((c) - 'a'))
#define IR4_OPT_ALL        ((u32)0x03FFFFFFUL)

#define IR4_OPT_CMP_BR     IR4_OPT_BIT('b')
#define IR4_OPT_CODE_INL   IR4_OPT_BIT('c')
#define IR4_OPT_DATA_MEM   IR4_OPT_BIT('d')
#define IR4_OPT_SHORT_BR   IR4_OPT_BIT('f')
#define IR4_OPT_ALU_IMM    IR4_OPT_BIT('i')
#define IR4_OPT_LOCAL_MEM  IR4_OPT_BIT('l')
#define IR4_OPT_PEEPHOLE   IR4_OPT_BIT('p')
#define IR4_OPT_LOC_REGS   IR4_OPT_BIT('r')
#define IR4_OPT_FAST_FRM   IR4_OPT_BIT('s')
#define IR4_OPT_TAIL_CALL  IR4_OPT_BIT('t')

void ir4_set_opt_level(int level);
int ir4_get_opt_level(void);
void ir4_set_opt_mask(u32 mask);
u32 ir4_get_opt_mask(void);
int ir4_has_opt(u32 mask);
void ir4_set_asm_check(int enable);

/* Platform / output-format hooks (startup stub, epilogue, file writer, runner). */
typedef struct {
    const char *flag;
    const Backend *be;
    size_t default_base;
    const char *req_platform;
    Bool needs_main;
    void (*begin)(size_t base);
    void (*end)(int main_idx);
    int (*write)(FILE *fp, size_t base);
    const char *default_ext;
} Platform;

extern const Backend be_z80;
extern const Backend be_z80_24;
extern const Backend be_ez80;
extern const Backend be_6502;
extern const Backend be_65816;
extern const Backend be_arm64;
extern const Backend be_rv32;
extern const Backend be_m68k;

extern const Platform plat_z80_cpm;
extern const Platform plat_z80_cpm_ovl;
#if IR4_TARGET_Z80
void cpm_ovl_set_out_path(const char *path);
#endif
extern const Platform plat_z80_zx81;
extern const Platform plat_z80_spectrum;
extern const Platform plat_z80_zxnext;
extern const Platform plat_z80_24_zxnext;
extern const Platform plat_z80_msx2;
extern const Platform plat_z80_24_msx2;
#if IR4_TARGET_MSX2 || IR4_TARGET_MSX2_24
void msx2_set_out_path(const char *path);
#endif
extern const Platform plat_ez80_agon;
extern const Platform plat_6502_sim;
extern const Platform plat_65816_x16gs;
#if IR4_TARGET_X16GS
void x16gs_set_out_path(const char *path);
#endif
extern const Platform plat_6502_c64;
extern const Platform plat_6502_x16;
#if IR4_TARGET_X16
void x16_set_out_path(const char *path);
#endif
extern const Platform plat_arm64_macos;
extern const Platform plat_arm64_linux;
extern const Platform plat_rv32_virt;
extern const Platform plat_rv32_obj;
extern const Platform plat_m68k_virt;
extern const Platform plat_m68k_amiga;
extern const Platform plat_m68k_atari;

void be_6502_set_zp(u8 zp);
void be_6502_set_default_zp(u8 zp);
void be_6502_set_stack_zp(u8 base, u8 init_x);
u8 be_6502_stack_zp_base(void);
size_t be_6502_stack_data_off(void);
void be_6502_set_compact(int compact);
int be_6502_get_compact(void);
size_t be_ez80_rsp_off(void);
void be_6502_peep_fence(void);
void be_6502_set_trampoline(u16 bank_call_addr);
void be_6502_ensure_helpers(int need_mul, int need_div, int need_icall, int need_fp);
void be_z80_set_trampoline(u16 bank_call_addr);
void be_z80_set_z80n(int enable);
void be_z80_ensure_helpers(int need_mul, int need_div, int need_icall, int need_fp);
void be_rv32_set_obj(int obj);
u32 ir4_hash_u8(u32 h, u8 b);
u32 ir4_hash_bytes(u32 h, const void *buf, size_t n);

#endif /* IR4_H */
