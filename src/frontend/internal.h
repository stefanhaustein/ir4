/* internal.h - Internal declarations shared by frontend modules */
#ifndef FRONTEND_INT_H
#define FRONTEND_INT_H

#include "frontend.h"
#include "codebuf.h"

VEC_OF_LARGE(ByteVec, u8);
VEC_OF(U8Vec, u8);
VEC_OF(LocalVec, LocalVar);
VEC_OF(SizeVec, size_t);
VEC_OF(IntVec, int);
VEC_OF(U16Vec, u16);
VEC_OF(FnSigVec, FnSig);

typedef enum {
    IR_FN_END,
    IR_PUSH_W,
    IR_PUSH_A,
    IR_PUSH_F,
    IR_PUSH_I32,
    IR_PUSH_DATA,
    IR_PUSH_HEAP_START,
    IR_LOCAL_OP,
    IR_STACK_OP,
    IR_ALU_OP,
    IR_CALL,
    IR_CALL_EXTERN,
    IR_PUSH_FN,
    IR_ICALL,
    IR_BR_FWD,
    IR_BR_BACK,
    IR_JTAB
} IrKind;

typedef struct {
    u8 kind; /* IrKind */
    u8 data_region;
    u16 data_unit;
    union {
        i32 w;
        u32 a;
        double f;
        size_t offset;
        struct {
            u8 op;   /* LocalOp */
            u8 type; /* StackType */
            u16 stack_bytes;
            int slot;
        } loc;
        struct {
            u8 op; /* StackOp */
            u8 t1; /* StackType */
            u8 t2; /* StackType */
        } stk;
        u8 op; /* IrOp */
        int fn_idx;
        struct {
            u8 cond; /* BranchCond */
            int target;
        } br;
        struct {
            int start;
            int count;
        } jtab;
        struct {
            u8 in_cnt;
            u8 out_cnt;
            u8 out_types[IR4_MAX_OUTS];
        } icall;
    } u;
} IrInstr;

enum { CODE_REL_SELF = 1, CODE_REL_STACK = 2, CODE_REL_DATA = 3, CODE_REL_FN = 4 };

typedef struct {
    size_t ir_off;
    size_t addend;
    u16 target_unit;
    u8 data_region;
    u8 kind; /* CODE_REL_* */
} CodeReloc;

VEC_OF(IrVec, IrInstr);

typedef struct {
    u32 ir_off;
    u32 ir_len;
    u32 loc_off;
    u16 loc_len;
    size_t raw_start;
    size_t raw_len;
    size_t reloc_start;
    size_t reloc_cnt;
    int param_cnt;
    Bool reachable;
    Bool is_code;
} FnIR;

VEC_OF(FnIRVec, FnIR);
VEC_OF(CodeRelocVec, CodeReloc);

typedef struct {
    u32 name_off;
    size_t offset;
    StackType type; /* TY_NONE for :bytes / data buffers; TY_W/TY_A/TY_F for typed globals */
    u8 is_bss;
} BufferSym;

VEC_OF(BufVec, BufferSym);

typedef struct {
    u32 name_off;
    StackType type;
    i32 w_val;
    u32 a_val;
    double f_val;
    u16 req_group;
    u8 req_rank;
    u8 is_default;
} ConstSym;

VEC_OF(ConstVec, ConstSym);

#define FWD_CALL   0
#define FWD_FN_PTR 1
#define FWD_RAW_FN 2

typedef struct {
    u16 target_unit;
    u32 target_fn;
    u32 sec_id;
    size_t call_pc;
    size_t call_addr;
    u8 is_fn_ptr;
} UnitFwdCall;

typedef struct {
    FnSigVec fn_sigs;
    FnIRVec fn_irs;
    IntVec jtab_targets;
    ByteVec raw_code_buf;
    CodeRelocVec code_relocs;
    size_t cleanup_dispatch_idx;
    BufVec buffers;
    ConstVec consts;
    ByteVec type_pool;
    ByteVec str_pool;
    U32Vec ext_pool;
    U16Vec deps;
    U32Vec src_paths;
    CbUnitCode cb;
    size_t fwd_calls_len;
    u32 iface_hash;
} IrUnit;

const IrInstr *frontend_fn_ir_ptr(const FnIR *w);
const LocalVar *frontend_fn_locals_ptr(const FnIR *w);

#define FN_IR_PTR(w)     frontend_fn_ir_ptr(w)
#define FN_LOCALS_PTR(w) frontend_fn_locals_ptr(w)
#define BUF_NAME(b)      (ir4_str_pool + (b)->name_off)
#define CONST_NAME(c)    (ir4_str_pool + (c)->name_off)

#define IR4_MAX_TOK 256

typedef struct SrcFile {
    struct SrcFile *prev;
    FILE *fp;
    const char *path;
    u32 line_num;
    u32 hdr_asm_hash;
    u16 req_group;
    u8 req_rank;
    u8 can_reopen;
    u8 buf[512];
    int buf_pos;
    int buf_len;
} SrcFile;

/* Shared compiler state (defined in frontend.c) */
#define IR4_MAX_PLAT_CHAIN 8
extern const Backend *be;
extern const char *platform_name;
extern const char *platform_chain[IR4_MAX_PLAT_CHAIN];
extern int platform_chain_len;
extern IrUnit ir_unit;

int alloc_fn(FnSig **sig_out, FnIR **w_out);
u32 ir_unit_add_str(const char *s);
void fn_sig_set_types(FnSig *sig, const u8 *ins, int in_cnt, const u8 *outs, int out_cnt);
void register_fn_sym(const char *interned_name, int idx);
void frontend_finish_unit(u16 uid);
void frontend_add_unit_dep(u16 parent_uid, u16 dep_uid);
void frontend_add_unit_src_path(const char *path);
void frontend_set_fn_addr(u16 unit_id, u32 fn_idx, size_t addr);
int frontend_try_load_cached_unit(const char *root_path, u16 *uid_out);

/* Lexer & require loader (defined in lexer.c) */
extern SrcFile cur_src;
void frontend_switch_unit(u16 unit_id);
void lex_init(FILE *in, const char *path);
void lex_cleanup(void);
u16 lex_find_seen_group(const char *path);
void lex_mark_seen_file(const char *path, u16 req_group);
u16 lex_alloc_unit_id(void);
u16 lex_get_next_unit_id(void);
void lex_set_next_unit_id(u16 next_uid);
int cur_src_getc(void);
void src_ungetc(int c);
int skip_ws_and_comments(void);
const char *next_tok(void);
const char *next_tok_intern(void);
int lex_tok_len(void);
void lex_begin_code_asm(void);
void lex_feed_code_tok(const char *tok);
void lex_feed_code_hex_byte(u8 b);
int lex_next_hex_byte(u8 *out_byte);
void lex_finish_code_asm(void);
#define REQ_LIB_ONLY  1
#define REQ_PLAT_ONLY 2
#define REQ_OPTIONAL  4
void push_require_ex(const char *name, int flags);
FILE *open_incbin(const char *rel_from, const char *name, const char **resolved_out);
const char *read_require_path(void);
void push_require(const char *name);
void push_include(const char *name);
StackType parse_type_tok(const char *tok);
int parse_int(const char *s, i32 *val);
int parse_addr(const char *s, u32 *val);
int parse_float(const char *s, double *val);

/* DCE & Pass 2 emitter (defined in ir_emit.c) */
typedef struct {
    u16 unit_id;
    u32 fn_idx;
} UnitFnRef;

VEC_OF(UnitFnRefVec, UnitFnRef);

void ir_emit_reset(void);
void emit_unit(u16 uid, const IrUnit *all_units, int num_units, FILE *i4o_fp);
void link_program(IrUnit *all_units, int num_units, int main_idx);

#endif /* FRONTEND_INT_H */
