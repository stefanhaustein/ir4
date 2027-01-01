/* frontend.c - Parser, type-checker, constant folder, and IR builder */
#include "internal.h"
#include "i4o.h"
#include "codebuf.h"

typedef enum { BLOCK_IF = 1, BLOCK_BEGIN = 2 } BlockKind;

VEC_OF(BlkPatchVec, int);

typedef struct {
    BlockKind kind;
    int patch_else;
    int patch_end;
    int loop_addr;
    BlkPatchVec while_patches;
    TypeVec saved_stack;
    TypeVec else_stack;
    Bool has_else;
    Bool saved_unreach;
    Bool if_unreach;
} BlockInfo;

VEC_OF(BlockVec, BlockInfo);

const Backend *be;
const char *platform_name = NULL;
const char *platform_chain[IR4_MAX_PLAT_CHAIN];
int platform_chain_len = 0;
SrcFile cur_src;
IrUnit ir_unit;
const u8 *ir4_type_pool = NULL;
const char *ir4_str_pool = NULL;
const u32 *ir4_ext_pool = NULL;
IrInstr *ir4_ir_pool = NULL;
LocalVar *ir4_local_pool = NULL;
static UnitFnRefVec all_init_fns;
static UnitFnRefVec all_cleanup_fns;

u32 ir_unit_add_str(const char *s) {
    size_t off = ir_unit.str_pool.len;
    size_t len;
    if (!s)
        s = "";
    len = strlen(s) + 1;
    while (len-- > 0)
        VEC_PUSH_L(ir_unit.str_pool, (u8)*s++);
    ir4_str_pool = (const char *)ir_unit.str_pool.data;
    return (u32)off;
}

static u32 ir4_opt_mask = IR4_OPT_ALL;
static int fold_fence = 0;
static char obj_dir_buf[512];
static int obj_rebuild = 0;
static size_t obj_base_addr = 0;
static u32 obj_cfg_hash = 0;

static const char *last_path_sep(const char *p) {
    const char *slash = strrchr(p, '/');
    const char *bslash = strrchr(p, '\\');
    const char *colon = strrchr(p, ':');
    const char *best = (bslash && (!slash || bslash > slash)) ? bslash : slash;
    return (colon && (!best || colon > best)) ? colon : best;
}

void ir4_set_rebuild(int rebuild) { obj_rebuild = rebuild ? 1 : 0; }

void ir4_set_obj_dir(const char *out_path, size_t base_addr, u32 cfg_hash) {
    obj_base_addr = base_addr;
    obj_cfg_hash = cfg_hash;
    if (!out_path) {
        obj_dir_buf[0] = '\0';
        return;
    }
    {
        const char *sep = last_path_sep(out_path);
        size_t len = sep ? (size_t)(sep - out_path + (*sep == ':' ? 1 : 0)) : 0;
        if (len >= sizeof(obj_dir_buf))
            len = sizeof(obj_dir_buf) - 1;
        if (len > 0)
            memcpy(obj_dir_buf, out_path, len);
        obj_dir_buf[len] = '\0';
    }
}

void ir4_set_opt_level(int level) { ir4_opt_mask = level ? IR4_OPT_ALL : 0; }
int ir4_get_opt_level(void) { return ir4_opt_mask != 0; }
void ir4_set_opt_mask(u32 mask) { ir4_opt_mask = mask & IR4_OPT_ALL; }
u32 ir4_get_opt_mask(void) { return ir4_opt_mask; }
int ir4_has_opt(u32 mask) { return (ir4_opt_mask & mask) != 0; }
static LocalVec locals;
static StrVec local_names;
static U8Vec sig_in_buf;
static U8Vec sig_out_buf;
static StrVec sig_in_regs;
static TypeVec cur_outs;
static TypeVec tstack;
static BlockVec blocks;

typedef struct {
    u16 unit_id;
    size_t patch_off;
    const char *sym;
    const char *path;
    u32 line;
} PendingDataReloc;

VEC_OF(PendingDataRelocVec, PendingDataReloc);
static PendingDataRelocVec pending_data_relocs;

typedef struct {
    const char *name;
    const char *be_name;
} KnownTarget;

static const KnownTarget known_targets[] = {
    {"z80", "z80"},       {"z80_24", "z80_24"}, {"ez80", "ez80"},
    {"6502", "6502"},     {"65816", "65816"},   {"arm64", "arm64"},
    {"rv32", "rv32"},     {"m68k", "m68k"},     {"bc32", "bc32"},
    {"cpm", "z80"},       {"zx81", "z80"},      {"spectrum", "z80"},
    {"zxnext", "z80"},    {"zxnext_24", "z80_24"},
    {"msx2", "z80"},      {"msx2_24", "z80_24"},
    {"agon", "ez80"},     {"sim65", "6502"},    {"x16gs", "65816"},
    {"c64", "6502"},      {"x16", "6502"},      {"virt", "rv32"},
    {"obj", "rv32"},      {"jit", "arm64"},     {"web", "bc32"},
    {"amiga", "m68k"},    {"atari", "m68k"}};

#define RAW_TARG_EXACT      0
#define RAW_TARG_ISA_COMPAT 1
#define RAW_TARG_OVERRIDE   2

static int target_in_platform_chain(const char *tok) {
    int i;
    if (!tok)
        return -1;
    for (i = 0; i < platform_chain_len; i++) {
        if (strcmp(platform_chain[i], tok) == 0)
            return i;
    }
    return -1;
}

static void parse_platform_chain(const char *platform) {
    const char *p;
    platform_chain_len = 0;
    platform_name = NULL;
    if (!platform || !platform[0])
        return;
    p = platform;
    while (*p && platform_chain_len < IR4_MAX_PLAT_CHAIN) {
        const char *start = p;
        size_t len = 0;
        while (*p && *p != ',') {
            p++;
            len++;
        }
        if (len > 0)
            platform_chain[platform_chain_len++] = intern_str_n(start, len);
        if (*p == ',')
            p++;
    }
    if (platform_chain_len > 0)
        platform_name = platform_chain[0];
}

static const char *raw_target_be(const char *tok) {
    size_t i;
    if (!tok)
        return NULL;
    for (i = 0; i < sizeof(known_targets) / sizeof(known_targets[0]); i++) {
        if (strcmp(known_targets[i].name, tok) == 0)
            return known_targets[i].be_name;
    }
    return NULL;
}

static int expect_raw_target(const char *kw, const char **targ_out) {
    const char *targ = next_tok();
    const char *targ_be;
    int ci;
    int same_be;
    int mode = -1;
    char msg[160];

    targ_be = raw_target_be(targ);
    if (!targ_be) {
        sprintf(msg, "expected target name after '%s'", kw);
        ir4_die(msg);
    }
    ci = target_in_platform_chain(targ);
    same_be = (strcmp(be->name, targ_be) == 0);
    if (strcmp(be->name, targ) == 0 || (ci >= 0 && same_be)) {
        mode = RAW_TARG_EXACT;
    } else if (strcmp(be->name, "z80_24") == 0 && strcmp(targ_be, "z80") == 0 &&
               (strcmp(targ, "z80") == 0 || ci > 0)) {
        mode = RAW_TARG_ISA_COMPAT;
    } else if (ci > 0 && !same_be) {
        mode = RAW_TARG_OVERRIDE;
    }
    if (mode < 0) {
        if (platform_name) {
            sprintf(msg, "'%s' target '%.32s' does not match active target '%s' (%s)",
                    kw, targ, platform_name, be->name);
        } else {
            sprintf(msg, "'%s' target '%.32s' does not match active target '%s'",
                    kw, targ, be->name);
        }
        ir4_die(msg);
    }
    if (targ_out)
        *targ_out = intern_str(targ);
    return mode;
}

static const char *type_name(StackType t) {
    if (t == TY_W)
        return ":i";
    if (t == TY_A)
        return ":a";
    if (t == TY_F)
        return ":f";
    if (t == TY_I32)
        return ":i32";
    return "?";
}

static int tstack_type_bytes(StackType t) {
    if (t == TY_F)
        return (be->word_bytes == 3) ? 6 : be->float_bytes;
    if (t == TY_A)
        return (be->flags & BE_FL_CODE16) ? 4 : be->addr_bytes;
    if (t == TY_I32)
        return (be->word_bytes == 3) ? 6 : 4;
    return be->word_bytes;
}

static int tstack_bytes(void) {
    int bytes = 0;
    int rem = tstack.len;
    const StackType *p = tstack.data;
    for (; rem > 0; rem--, p++) {
        bytes += tstack_type_bytes(*p);
    }
    return bytes;
}

static void tpush(StackType t) { VEC_PUSH(tstack, t); }

static StackType tpop(void) {
    if (tstack.len == 0)
        ir4_die("type stack underflow");
    return tstack.data[--tstack.len];
}

static void tpop_expect(StackType expected) {
    StackType got = tpop();
    if (got != expected) {
        char buf[128];
        sprintf(buf, "expected %.40s, got %.40s", type_name(expected), type_name(got));
        ir4_die(buf);
    }
}

static void check_return_stack(void) {
    int i;
    if (tstack.len != cur_outs.len)
        ir4_die("return stack depth mismatch");
    for (i = 0; i < cur_outs.len; i++) {
        if (tstack.data[i] != cur_outs.data[i])
            ir4_die("return stack type mismatch");
    }
}

static void stack_copy(TypeVec *dst, const TypeVec *src) {
    VEC_ENSURE(*dst, src->len);
    if (src->len > 0)
        memcpy(dst->data, src->data, (size_t)src->len * sizeof(StackType));
    dst->len = src->len;
}

static int stack_eq(const TypeVec *a, const TypeVec *b) {
    return a->len == b->len &&
           (a->len == 0 || memcmp(a->data, b->data, (size_t)a->len * sizeof(StackType)) == 0);
}

static void free_block(BlockInfo *b) {
    free(b->while_patches.data);
    free(b->saved_stack.data);
    free(b->else_stack.data);
}

static int find_local(const char *name) {
    int i;
    const char *const *p;
    char c0;
    if (!name)
        return -1;
    c0 = name[0];
    p = local_names.data;
    for (i = 0; i < locals.len; i++, p++) {
        const char *ln = *p;
        if (ln && ln[0] == c0 && strcmp(ln, name) == 0)
            return i;
    }
    return -1;
}

typedef struct {
    u16 unit_id;
    u32 idx;
} SymRef;

VEC_OF(SymRefVec, SymRef);
VEC_OF(UnitVec, IrUnit);

static UnitVec units;
static u16 active_unit_id = 0;
static SymHt fn_ht;
static SymHt buf_ht;
static SymHt const_ht;
static SymRefVec fn_refs;
static SymRefVec buf_refs;
static SymRefVec const_refs;

static void refresh_ir4_pools(void) {
    ir4_type_pool = ir_unit.type_pool.data;
    ir4_str_pool = (const char *)ir_unit.str_pool.data;
    ir4_ext_pool = ir_unit.ext_pool.data;
}

static void init_empty_unit(IrUnit *u) {
    memset(u, 0, sizeof(*u));
    VEC_PUSH_L(u->str_pool, 0);
    VEC_PUSH(u->ext_pool, 0);
}

static void ensure_units_vec(void) {
    if (units.len == 0) {
        IrUnit *u0 = VEC_ADD(units);
        *u0 = ir_unit;
        active_unit_id = 0;
    }
}

void frontend_switch_unit(u16 new_uid) {
    ensure_units_vec();
    if (new_uid == active_unit_id)
        return;
    units.data[active_unit_id] = ir_unit;
    while (units.len <= new_uid) {
        IrUnit *nu = VEC_ADD(units);
        init_empty_unit(nu);
    }
    ir_unit = units.data[new_uid];
    active_unit_id = new_uid;
    cb_set_cur_unit(new_uid);
    refresh_ir4_pools();
}

static IrUnit *unit_ptr(u16 uid) {
    return (uid == active_unit_id) ? &ir_unit : &units.data[uid];
}

void frontend_add_unit_dep(u16 parent_uid, u16 dep_uid) {
    IrUnit *pu;
    int i;
    if (parent_uid == dep_uid || dep_uid == 0)
        return;
    ensure_units_vec();
    pu = unit_ptr(parent_uid);
    for (i = 0; i < pu->deps.len; i++) {
        if (pu->deps.data[i] == dep_uid)
            return;
    }
    VEC_PUSH(pu->deps, dep_uid);
}

void frontend_add_unit_src_path(const char *path) {
    u32 off = ir_unit_add_str(path);
    VEC_PUSH(ir_unit.src_paths, off);
}

static int import_fn_sig(u16 src_unit, u32 src_idx) {
    int i;
    IrUnit *su;
    const FnSig *src;
    FnSig *imp;
    int fidx;
    const char *src_strs;
    const u8 *src_types;

    if (src_unit == active_unit_id)
        return (int)src_idx;

    frontend_add_unit_dep(active_unit_id, src_unit);

    for (i = 0; i < ir_unit.fn_sigs.len; i++) {
        const FnSig *s = &ir_unit.fn_sigs.data[i];
        if (FN_FLAG(s, FN_FL_IMPORT) && s->import_unit == src_unit && s->import_idx == src_idx)
            return i;
    }

    fidx = alloc_fn(&imp, NULL);
    su = unit_ptr(src_unit);
    src = &su->fn_sigs.data[src_idx];
    src_strs = (const char *)su->str_pool.data;
    src_types = su->type_pool.data;
    *imp = *src;
    imp->flags |= FN_FL_IMPORT;
    imp->import_unit = src_unit;
    imp->import_idx = src_idx;
    imp->name_off = ir_unit_add_str(src_strs + src->name_off);
    if (src->in_cnt + src->out_cnt > 0) {
        fn_sig_set_types(imp, src_types + src->type_off, src->in_cnt,
                         src_types + src->type_off + src->in_cnt, src->out_cnt);
    } else {
        imp->type_off = 0;
    }
    if (src->ext_off != 0) {
        int k;
        int ext_len = su->ext_pool.len;
        u32 out_r = ((int)src->ext_off < ext_len) ? su->ext_pool.data[src->ext_off] : 0;
        u32 out_off = out_r ? ir_unit_add_str(src_strs + out_r) : 0;
        imp->ext_off = (u32)ir_unit.ext_pool.len;
        VEC_PUSH(ir_unit.ext_pool, out_off);
        for (k = 0; k < src->in_cnt; k++) {
            int idx = (int)src->ext_off + 1 + k;
            u32 in_r = (idx < ext_len) ? su->ext_pool.data[idx] : 0;
            u32 r_off = in_r ? ir_unit_add_str(src_strs + in_r) : 0;
            VEC_PUSH(ir_unit.ext_pool, r_off);
        }
        ir4_ext_pool = ir_unit.ext_pool.data;
    }
    return fidx;
}

static int find_fn_ref(const char *p, SymRef *out) {
    int r = p ? sym_ht_find(&fn_ht, p) : -1;
    if (r < 0)
        return 0;
    if (out)
        *out = fn_refs.data[r];
    return 1;
}

static int find_local_fwd(const char *p) {
    int i;
    const FnSig *s;
    char c0;
    if (!p)
        return -1;
    c0 = p[0];
    s = ir_unit.fn_sigs.data;
    for (i = 0; i < ir_unit.fn_sigs.len; i++, s++) {
        if (!FN_FLAG(s, FN_FL_IMPORT) && !FN_FLAG(s, FN_FL_DEFINED) &&
            !FN_FLAG(s, FN_FL_EXTERN) && s->name_off) {
            const char *nm = (const char *)(ir_unit.str_pool.data + s->name_off);
            if (nm[0] == c0 && strcmp(nm, p) == 0)
                return i;
        }
    }
    return -1;
}

static int find_fn(const char *p) {
    SymRef ref;
    if (find_fn_ref(p, &ref)) {
        if (ref.unit_id == active_unit_id)
            return (int)ref.idx;
        return import_fn_sig(ref.unit_id, ref.idx);
    }
    return find_local_fwd(p);
}

int ir4_find_fn(const char *name) {
    int i;
    if (!name)
        return -1;
    if (fn_ht.len > 0)
        return find_fn(intern_find(name));
    if (units.len > 0) {
        int u, base = 0;
        for (u = 0; u < units.len; u++) {
            const IrUnit *uu = &units.data[u];
            for (i = 0; i < uu->fn_sigs.len; i++) {
                const FnSig *s = &uu->fn_sigs.data[i];
                if (!FN_FLAG(s, FN_FL_IMPORT) && FN_FLAG(s, FN_FL_DEFINED) && s->name_off &&
                    strcmp((const char *)(uu->str_pool.data + s->name_off), name) == 0)
                    return base + i;
            }
            base += uu->fn_sigs.len;
        }
        return -1;
    }
    for (i = 0; i < ir_unit.fn_sigs.len; i++) {
        if (ir_unit.fn_sigs.data[i].name_off &&
            strcmp(FN_NAME(&ir_unit.fn_sigs.data[i]), name) == 0)
            return i;
    }
    return -1;
}

void register_fn_sym(const char *interned_name, int idx) {
    SymRef *r = VEC_ADD(fn_refs);
    r->unit_id = active_unit_id;
    r->idx = (u32)idx;
    sym_ht_put(&fn_ht, interned_name, fn_refs.len - 1);
}

static void register_buf_sym(const char *interned_name, int idx) {
    SymRef *r = VEC_ADD(buf_refs);
    r->unit_id = active_unit_id;
    r->idx = (u32)idx;
    sym_ht_put(&buf_ht, interned_name, buf_refs.len - 1);
}

static const BufferSym *find_buffer_sym(const char *p, u16 *unit_out) {
    int r = p ? sym_ht_find(&buf_ht, p) : -1;
    SymRef ref;
    if (r < 0)
        return NULL;
    ref = buf_refs.data[r];
    if (unit_out) {
        *unit_out = ref.unit_id;
        frontend_add_unit_dep(active_unit_id, ref.unit_id);
    }
    return &unit_ptr(ref.unit_id)->buffers.data[ref.idx];
}

static void register_const_sym(const char *interned_name, int idx) {
    SymRef *r = VEC_ADD(const_refs);
    r->unit_id = active_unit_id;
    r->idx = (u32)idx;
    sym_ht_put(&const_ht, interned_name, const_refs.len - 1);
}

static ConstSym *find_const_sym(const char *p, u16 *unit_out, int *idx_out) {
    int r = p ? sym_ht_find(&const_ht, p) : -1;
    SymRef ref;
    if (r < 0)
        return NULL;
    ref = const_refs.data[r];
    if (unit_out)
        *unit_out = ref.unit_id;
    if (idx_out)
        *idx_out = (int)ref.idx;
    return &unit_ptr(ref.unit_id)->consts.data[ref.idx];
}

static void remove_const(int idx) {
    int i;
    if (idx + 1 < ir_unit.consts.len) {
        memmove(&ir_unit.consts.data[idx], &ir_unit.consts.data[idx + 1],
                (size_t)(ir_unit.consts.len - idx - 1) * sizeof(ConstSym));
    }
    ir_unit.consts.len--;
    sym_ht_clear(&const_ht);
    for (i = 0; i < const_refs.len; i++) {
        SymRef *r = &const_refs.data[i];
        if (r->unit_id == (u16)-1)
            continue;
        if (r->unit_id == active_unit_id) {
            if (r->idx == (u32)idx) {
                r->unit_id = (u16)-1;
                continue;
            }
            if (r->idx > (u32)idx)
                r->idx--;
        }
        {
            const IrUnit *u = unit_ptr(r->unit_id);
            const char *cname = (const char *)u->str_pool.data + u->consts.data[r->idx].name_off;
            sym_ht_put(&const_ht, intern_str(cname), i);
        }
    }
}

static int const_matches_fn(StackType ty, const FnSig *fn) {
    return FN_FLAG(fn, FN_FL_DEFINED) && !FN_FLAG(fn, FN_FL_EXTERN) &&
           fn->in_cnt == 0 && fn->out_cnt == 1 && FN_OUT_TYPE(fn, 0) == ty;
}

static IrVec cur_ir = {NULL, 0, 0};
static FILE *ir_spill_fp = NULL;
static char ir_spill_path[540];
static IrVec spill_ir = {NULL, 0, 0};
static LocalVec spill_locals = {NULL, 0, 0};
static const FnIR *spill_loaded_fn = NULL;
static u32 spill_loaded_ir_off = 0;
static u32 spill_loaded_ir_len = 0;
static u32 spill_loaded_loc_off = 0;
static u16 spill_loaded_loc_len = 0;
static u32 ir_spill_end = 0;
static int ir_spill_at_end = 1;

static void ir_spill_close(void) {
    if (ir_spill_fp) {
        fclose(ir_spill_fp);
        ir_spill_fp = NULL;
    }
    if (ir_spill_path[0]) {
        remove(ir_spill_path);
        ir_spill_path[0] = '\0';
    }
    free(spill_ir.data);
    spill_ir.data = NULL;
    spill_ir.len = 0;
    spill_ir.cap = 0;
    free(spill_locals.data);
    spill_locals.data = NULL;
    spill_locals.len = 0;
    spill_locals.cap = 0;
    spill_loaded_fn = NULL;
    ir_spill_end = 0;
    ir_spill_at_end = 1;
}

static void ir_spill_open(void) {
    ir_spill_close();
    if (obj_dir_buf[0]) {
        size_t dlen = strlen(obj_dir_buf);
        const char *join = "";
        if (dlen > 0 && obj_dir_buf[dlen - 1] != '/' && obj_dir_buf[dlen - 1] != '\\' &&
            obj_dir_buf[dlen - 1] != ':') {
            join = "/";
        }
        sprintf(ir_spill_path, "%.500s%s_ir4spil.tmp", obj_dir_buf, join);
    } else {
        strcpy(ir_spill_path, "_ir4spil.tmp");
    }
    ir_spill_fp = fopen(ir_spill_path, "w+b");
    if (!ir_spill_fp)
        ir4_die("cannot open IR spill file");
}

static void load_fn_ir(const FnIR *w) {
    if (!w)
        return;
    if (spill_loaded_fn == w && spill_loaded_ir_off == w->ir_off &&
        spill_loaded_ir_len == w->ir_len && spill_loaded_loc_off == w->loc_off &&
        spill_loaded_loc_len == w->loc_len) {
        return;
    }
    if (w->loc_len > 0) {
        VEC_ENSURE(spill_locals, (int)w->loc_len);
        ir_spill_at_end = 0;
        if (fseek(ir_spill_fp, (long)w->loc_off, SEEK_SET) != 0 ||
            fread(spill_locals.data, sizeof(LocalVar), w->loc_len, ir_spill_fp) != w->loc_len) {
            ir4_die("failed reading IR locals from spill file");
        }
    }
    if (w->ir_len > 0) {
        VEC_ENSURE(spill_ir, (int)w->ir_len);
        ir_spill_at_end = 0;
        if (fseek(ir_spill_fp, (long)w->ir_off, SEEK_SET) != 0 ||
            fread(spill_ir.data, sizeof(IrInstr), w->ir_len, ir_spill_fp) != w->ir_len) {
            ir4_die("failed reading IR from spill file");
        }
    }
    spill_loaded_fn = w;
    spill_loaded_ir_off = w->ir_off;
    spill_loaded_ir_len = w->ir_len;
    spill_loaded_loc_off = w->loc_off;
    spill_loaded_loc_len = w->loc_len;
}

const IrInstr *frontend_fn_ir_ptr(const FnIR *w) {
    load_fn_ir(w);
    return spill_ir.data;
}

const LocalVar *frontend_fn_locals_ptr(const FnIR *w) {
    load_fn_ir(w);
    return spill_locals.data;
}

static void fn_ir_commit(FnIR *w, const IrVec *ir, const LocalVec *locs) {
    if (spill_loaded_fn == w)
        spill_loaded_fn = NULL;
    if ((locs && locs->len > 0) || (ir && ir->len > 0)) {
        if (!ir_spill_at_end) {
            if (fseek(ir_spill_fp, (long)ir_spill_end, SEEK_SET) != 0)
                ir4_die("failed seeking IR spill file");
            ir_spill_at_end = 1;
        }
    }
    if (locs && locs->len > 0) {
        w->loc_off = ir_spill_end;
        w->loc_len = (u16)locs->len;
        if (fwrite(locs->data, sizeof(LocalVar), (size_t)locs->len, ir_spill_fp) !=
            (size_t)locs->len)
            ir4_die("failed writing IR locals to spill file");
        ir_spill_end += (u32)((size_t)locs->len * sizeof(LocalVar));
    } else {
        w->loc_off = 0;
        w->loc_len = 0;
    }
    if (ir && ir->len > 0) {
        w->ir_off = ir_spill_end;
        w->ir_len = (u32)ir->len;
        if (fwrite(ir->data, sizeof(IrInstr), (size_t)ir->len, ir_spill_fp) != (size_t)ir->len)
            ir4_die("failed writing IR to spill file");
        ir_spill_end += (u32)((size_t)ir->len * sizeof(IrInstr));
    } else {
        w->ir_off = 0;
        w->ir_len = 0;
    }
}

static void reset_word_ir(FnIR *w) {
    memset(w, 0, sizeof(FnIR));
}

static void emit_const_fn_body(FnIR *w, const ConstSym *cs) {
    IrInstr *ins;
    reset_word_ir(w);
    cur_ir.len = 0;
    ins = VEC_ADD(cur_ir);
    memset(ins, 0, sizeof(IrInstr));
    ins->kind = (u8)((cs->type == TY_A) ? IR_PUSH_A
                     : (cs->type == TY_I32) ? IR_PUSH_I32
                     : (cs->type == TY_F) ? IR_PUSH_F
                                          : IR_PUSH_W);
    if (cs->type == TY_A)
        ins->u.a = cs->a_val;
    else if (cs->type == TY_F)
        ins->u.f = cs->f_val;
    else
        ins->u.w = cs->w_val;
    ins = VEC_ADD(cur_ir);
    memset(ins, 0, sizeof(IrInstr));
    ins->kind = IR_FN_END;
    fn_ir_commit(w, &cur_ir, NULL);
}

const FnSig *ir4_fn_sig(int idx) {
    if (idx < 0)
        ir4_die("function index out of bounds");
    if (units.len > 0) {
        int u, rem = idx;
        for (u = 0; u < units.len; u++) {
            if (rem < units.data[u].fn_sigs.len)
                return &units.data[u].fn_sigs.data[rem];
            rem -= units.data[u].fn_sigs.len;
        }
        ir4_die("function index out of bounds");
    }
    if (idx >= ir_unit.fn_sigs.len)
        ir4_die("function index out of bounds");
    return &ir_unit.fn_sigs.data[idx];
}

size_t ir4_fn_addr(int idx) {
    return ir4_fn_sig(idx)->addr;
}

void frontend_set_fn_addr(u16 unit_id, u32 fn_idx, size_t addr) {
    FnSig *sig = &units.data[unit_id].fn_sigs.data[fn_idx];
    sig->addr = addr;
    FN_SET_FLAG(sig, FN_FL_HAS_ADDR);
}

typedef struct {
    const char *name;
    IrOp op;
    StackType in1;
    StackType in2;
    StackType out;
} BuiltinDef;

static const BuiltinDef builtins[] = {/* Native word (:i) arithmetic & bitwise */
                                      {"+", OP_ADD, TY_W, TY_W, TY_W},
                                      {"-", OP_SUB, TY_W, TY_W, TY_W},
                                      {"*", OP_MUL, TY_W, TY_W, TY_W},
                                      {"/", OP_DIV, TY_W, TY_W, TY_W},
                                      {"mod", OP_MOD, TY_W, TY_W, TY_W},
                                      {"/mod", OP_DIVMOD, TY_W, TY_W, TY_W},
                                      {"u/", OP_UDIV, TY_W, TY_W, TY_W},
                                      {"umod", OP_UMOD, TY_W, TY_W, TY_W},
                                      {"u/mod", OP_UDIVMOD, TY_W, TY_W, TY_W},
                                      {"and", OP_AND, TY_W, TY_W, TY_W},
                                      {"or", OP_OR, TY_W, TY_W, TY_W},
                                      {"xor", OP_XOR, TY_W, TY_W, TY_W},
                                      {"invert", OP_INVERT, TY_W, TY_NONE, TY_W},
                                      {"<<", OP_LSHIFT, TY_W, TY_W, TY_W},
                                      {">>", OP_ARSHIFT, TY_W, TY_W, TY_W},
                                      {"u>>", OP_RSHIFT, TY_W, TY_W, TY_W},

                                      /* Address (:a) arithmetic & comparisons (unsigned implied) */
                                      {"a+", OP_AADD, TY_W, TY_A, TY_A},
                                      {"a-", OP_ASUB, TY_W, TY_A, TY_A},
                                      {"a32+", OP_AADD32, TY_I32, TY_A, TY_A},
                                      {"adiff", OP_ADIFF, TY_A, TY_A, TY_W},
                                      {"a=", OP_AEQ, TY_A, TY_A, TY_W},
                                      {"a<>", OP_ANE, TY_A, TY_A, TY_W},
                                      {"a<", OP_ALT, TY_A, TY_A, TY_W},
                                      {"a>", OP_AGT, TY_A, TY_A, TY_W},
                                      {"a<=", OP_ALE, TY_A, TY_A, TY_W},
                                      {"a>=", OP_AGE, TY_A, TY_A, TY_W},

                                      /* Floating-point (:f) arithmetic & comparisons */
                                      {"f+", OP_FADD, TY_F, TY_F, TY_F},
                                      {"f-", OP_FSUB, TY_F, TY_F, TY_F},
                                      {"f*", OP_FMUL, TY_F, TY_F, TY_F},
                                      {"f/", OP_FDIV, TY_F, TY_F, TY_F},
                                      {"fnegate", OP_FNEG, TY_F, TY_NONE, TY_F},
                                      {"f=", OP_FEQ, TY_F, TY_F, TY_W},
                                      {"f<>", OP_FNE, TY_F, TY_F, TY_W},
                                      {"f<", OP_FLT, TY_F, TY_F, TY_W},
                                      {"f>", OP_FGT, TY_F, TY_F, TY_W},
                                      {"f<=", OP_FLE, TY_F, TY_F, TY_W},
                                      {"f>=", OP_FGE, TY_F, TY_F, TY_W},

                                      /* 32-bit integer (:i32) arithmetic, bitwise & comparisons */
                                      {"i32+", OP_ADD32, TY_I32, TY_I32, TY_I32},
                                      {"i32-", OP_SUB32, TY_I32, TY_I32, TY_I32},
                                      {"i32*", OP_MUL32, TY_I32, TY_I32, TY_I32},
                                      {"i32/", OP_DIV32, TY_I32, TY_I32, TY_I32},
                                      {"i32mod", OP_MOD32, TY_I32, TY_I32, TY_I32},
                                      {"i32/mod", OP_DIVMOD32, TY_I32, TY_I32, TY_I32},
                                      {"u32/", OP_UDIV32, TY_I32, TY_I32, TY_I32},
                                      {"u32mod", OP_UMOD32, TY_I32, TY_I32, TY_I32},
                                      {"u32/mod", OP_UDIVMOD32, TY_I32, TY_I32, TY_I32},
                                      {"i32and", OP_AND32, TY_I32, TY_I32, TY_I32},
                                      {"i32or", OP_OR32, TY_I32, TY_I32, TY_I32},
                                      {"i32xor", OP_XOR32, TY_I32, TY_I32, TY_I32},
                                      {"i32invert", OP_INV32, TY_I32, TY_NONE, TY_I32},
                                      {"i32<<", OP_SHL32, TY_W, TY_I32, TY_I32},
                                      {"i32>>", OP_ASHR32, TY_W, TY_I32, TY_I32},
                                      {"u32>>", OP_RSHR32, TY_W, TY_I32, TY_I32},
                                      {"i32=", OP_EQ32, TY_I32, TY_I32, TY_W},
                                      {"i32<>", OP_NE32, TY_I32, TY_I32, TY_W},
                                      {"i32<", OP_LT32, TY_I32, TY_I32, TY_W},
                                      {"i32>", OP_GT32, TY_I32, TY_I32, TY_W},
                                      {"i32<=", OP_LE32, TY_I32, TY_I32, TY_W},
                                      {"i32>=", OP_GE32, TY_I32, TY_I32, TY_W},
                                      {"u32<", OP_ULT32, TY_I32, TY_I32, TY_W},
                                      {"u32>", OP_UGT32, TY_I32, TY_I32, TY_W},
                                      {"u32<=", OP_ULE32, TY_I32, TY_I32, TY_W},
                                      {"u32>=", OP_UGE32, TY_I32, TY_I32, TY_W},

                                      /* Native word (:i) comparisons */
                                      {"=", OP_EQ, TY_W, TY_W, TY_W},
                                      {"<>", OP_NE, TY_W, TY_W, TY_W},
                                      {"<", OP_LT, TY_W, TY_W, TY_W},
                                      {">", OP_GT, TY_W, TY_W, TY_W},
                                      {"<=", OP_LE, TY_W, TY_W, TY_W},
                                      {">=", OP_GE, TY_W, TY_W, TY_W},
                                      {"u<", OP_ULT, TY_W, TY_W, TY_W},
                                      {"u>", OP_UGT, TY_W, TY_W, TY_W},
                                      {"u<=", OP_ULE, TY_W, TY_W, TY_W},
                                      {"u>=", OP_UGE, TY_W, TY_W, TY_W},

                                      /* Memory load/store */
                                      {"i8@", OP_I8FETCH, TY_A, TY_NONE, TY_W},
                                      {"u8@", OP_U8FETCH, TY_A, TY_NONE, TY_W},
                                      {"i8!", OP_I8STORE, TY_A, TY_W, TY_NONE},
                                      {"i16@", OP_I16FETCH, TY_A, TY_NONE, TY_W},
                                      {"u16@", OP_U16FETCH, TY_A, TY_NONE, TY_W},
                                      {"i16!", OP_I16STORE, TY_A, TY_W, TY_NONE},
                                      {"@", OP_FETCH, TY_A, TY_NONE, TY_W},
                                      {"!", OP_STORE, TY_A, TY_W, TY_NONE},
                                      {"a@", OP_AFETCH, TY_A, TY_NONE, TY_A},
                                      {"a!", OP_ASTORE, TY_A, TY_A, TY_NONE},
                                      {"f@", OP_FFETCH, TY_A, TY_NONE, TY_F},
                                      {"f!", OP_FSTORE, TY_A, TY_F, TY_NONE},
                                      {"i32@", OP_I32FETCH, TY_A, TY_NONE, TY_I32},
                                      {"i32!", OP_I32STORE, TY_A, TY_I32, TY_NONE},

                                      /* Type conversions */
                                      {"sext", OP_SEXT, TY_W, TY_NONE, TY_W},
                                      {"i>a", OP_W2A, TY_W, TY_NONE, TY_A},
                                      {"a>i", OP_A2W, TY_A, TY_NONE, TY_W},
                                      {"i>f", OP_W2F, TY_W, TY_NONE, TY_F},
                                      {"f>i", OP_F2W, TY_F, TY_NONE, TY_W},
                                      {"i>i32", OP_W2I32, TY_W, TY_NONE, TY_I32},
                                      {"i>u32", OP_U2I32, TY_W, TY_NONE, TY_I32},
                                      {"i32>i", OP_I322W, TY_I32, TY_NONE, TY_W},
                                      {"i32>f", OP_I322F, TY_I32, TY_NONE, TY_F},
                                      {"f>i32", OP_F2I32, TY_F, TY_NONE, TY_I32}};

static IrInstr *emit_build_ir(IrKind kind, IrVec *ir) {
    IrInstr *ins = VEC_ADD(*ir);
    memset(ins, 0, sizeof(IrInstr));
    ins->kind = (u8)kind;
    return ins;
}

static void emit_push_buf_ir(IrVec *ir, const BufferSym *bs, u16 bunit) {
    IrInstr *ins = emit_build_ir(IR_PUSH_DATA, ir);
    ins->data_unit = bunit;
    ins->data_region = bs->is_bss ? CB_DATA_BSS : CB_DATA_INIT;
    ins->u.offset = bs->offset;
}

static i32 sext_word(u32 u, u8 word_bytes) {
    u32 mask = (word_bytes == 2) ? 0xFFFFUL : 0xFFFFFFUL;
    u32 sign = (word_bytes == 2) ? 0x8000UL : 0x800000UL;
    u &= mask;
    return (u & sign) ? (i32)(u | ~mask) : (i32)u;
}

static int try_fold_const_w(IrOp op, i32 a, i32 b, i32 *out) {
    if (be->word_bytes == 2 || be->word_bytes == 3) {
        u32 mask = (be->word_bytes == 2) ? 0xFFFFUL : 0xFFFFFFUL;
        u32 ua = (u32)a & mask;
        u32 ub = (u32)b & mask;
        i32 sa = sext_word(ua, be->word_bytes);
        i32 sb = sext_word(ub, be->word_bytes);
        switch (op) {
        case OP_ADD:
            *out = sext_word(ua + ub, be->word_bytes);
            return 1;
        case OP_SUB:
            *out = sext_word(ua - ub, be->word_bytes);
            return 1;
        case OP_MUL:
            *out = sext_word(ua * ub, be->word_bytes);
            return 1;
        case OP_UDIV:
            if (ub == 0)
                return 0;
            *out = sext_word(ua / ub, be->word_bytes);
            return 1;
        case OP_UMOD:
            if (ub == 0)
                return 0;
            *out = sext_word(ua % ub, be->word_bytes);
            return 1;
        case OP_DIV:
        case OP_MOD: {
            i32 smin = (be->word_bytes == 2) ? -32768L : -8388608L;
            if (sb == 0 || (sa == smin && sb == -1))
                return 0;
            *out = (op == OP_DIV) ? (sa / sb) : (sa % sb);
            return 1;
        }
        case OP_AND:
            *out = sext_word(ua & ub, be->word_bytes);
            return 1;
        case OP_OR:
            *out = sext_word(ua | ub, be->word_bytes);
            return 1;
        case OP_XOR:
            *out = sext_word(ua ^ ub, be->word_bytes);
            return 1;
        case OP_LSHIFT:
            if (ub >= (u32)(be->word_bytes * 8))
                return 0;
            *out = sext_word(ua << ub, be->word_bytes);
            return 1;
        case OP_RSHIFT:
            if (ub >= (u32)(be->word_bytes * 8))
                return 0;
            *out = sext_word(ua >> ub, be->word_bytes);
            return 1;
        case OP_ARSHIFT:
            if (ub >= (u32)(be->word_bytes * 8))
                return 0;
            if (sa >= 0 || ub == 0)
                *out = sext_word(ua >> ub, be->word_bytes);
            else
                *out = sext_word((ua >> ub) | (~0UL << (be->word_bytes * 8 - ub)), be->word_bytes);
            return 1;
        case OP_EQ:
            *out = (sa == sb) ? 1 : 0;
            return 1;
        case OP_NE:
            *out = (sa != sb) ? 1 : 0;
            return 1;
        case OP_LT:
            *out = (sa < sb) ? 1 : 0;
            return 1;
        case OP_GT:
            *out = (sa > sb) ? 1 : 0;
            return 1;
        case OP_LE:
            *out = (sa <= sb) ? 1 : 0;
            return 1;
        case OP_GE:
            *out = (sa >= sb) ? 1 : 0;
            return 1;
        case OP_ULT:
            *out = (ua < ub) ? 1 : 0;
            return 1;
        case OP_UGT:
            *out = (ua > ub) ? 1 : 0;
            return 1;
        case OP_ULE:
            *out = (ua <= ub) ? 1 : 0;
            return 1;
        case OP_UGE:
            *out = (ua >= ub) ? 1 : 0;
            return 1;
        default:
            return 0;
        }
    }
    if (be->word_bytes == 8) {
        if ((op == OP_ADD || op == OP_SUB) &&
            (a < -0x3FFFFFFF || a > 0x3FFFFFFF || b < -0x3FFFFFFF || b > 0x3FFFFFFF)) {
            return 0;
        }
        if ((op == OP_ULT || op == OP_UGT || op == OP_ULE || op == OP_UGE) && (a < 0 || b < 0)) {
            return 0;
        }
    }
    switch (op) {
    case OP_ADD:
        *out = (i32)((u32)a + (u32)b);
        return 1;
    case OP_SUB:
        *out = (i32)((u32)a - (u32)b);
        return 1;
    case OP_AND:
        *out = (i32)((u32)a & (u32)b);
        return 1;
    case OP_OR:
        *out = (i32)((u32)a | (u32)b);
        return 1;
    case OP_XOR:
        *out = (i32)((u32)a ^ (u32)b);
        return 1;
    case OP_MUL:
        if (be->word_bytes == 8)
            return 0;
        *out = (i32)((u32)a * (u32)b);
        return 1;
    case OP_LSHIFT:
        if (be->word_bytes == 8 || (u32)b >= 32)
            return 0;
        *out = (i32)((u32)a << (u32)b);
        return 1;
    case OP_RSHIFT:
        if ((be->word_bytes == 8 && a < 0) || (u32)b >= 32)
            return 0;
        *out = (i32)((u32)a >> (u32)b);
        return 1;
    case OP_ARSHIFT:
        if ((u32)b >= 32)
            return 0;
        if (a >= 0 || (u32)b == 0)
            *out = (i32)((u32)a >> (u32)b);
        else
            *out = (i32)(((u32)a >> (u32)b) | (~0UL << (32 - (u32)b)));
        return 1;
    case OP_EQ:
        *out = (a == b) ? 1 : 0;
        return 1;
    case OP_NE:
        *out = (a != b) ? 1 : 0;
        return 1;
    case OP_LT:
        *out = (a < b) ? 1 : 0;
        return 1;
    case OP_GT:
        *out = (a > b) ? 1 : 0;
        return 1;
    case OP_LE:
        *out = (a <= b) ? 1 : 0;
        return 1;
    case OP_GE:
        *out = (a >= b) ? 1 : 0;
        return 1;
    case OP_ULT:
        *out = ((u32)a < (u32)b) ? 1 : 0;
        return 1;
    case OP_UGT:
        *out = ((u32)a > (u32)b) ? 1 : 0;
        return 1;
    case OP_ULE:
        *out = ((u32)a <= (u32)b) ? 1 : 0;
        return 1;
    case OP_UGE:
        *out = ((u32)a >= (u32)b) ? 1 : 0;
        return 1;
    default:
        return 0;
    }
}

static IrOp swapped_store_op(IrOp op) {
    switch (op) {
    case OP_I8STORE:
        return OP_SI8STORE;
    case OP_I16STORE:
        return OP_SI16STORE;
    case OP_STORE:
        return OP_SSTORE;
    case OP_ASTORE:
        return OP_SASTORE;
    case OP_FSTORE:
        return OP_SFSTORE;
    default:
        return op;
    }
}

#define BUILTIN_HT_SIZE 512
static short builtin_ht[BUILTIN_HT_SIZE];
static short builtin_next[sizeof(builtins) / sizeof(builtins[0])];
static int builtin_ht_init = 0;

static unsigned int builtin_hash(const char *s) {
    unsigned int h = 5381U;
    while (*s) {
        h = ((h << 5) + h) ^ (unsigned char)*s++;
    }
    return h;
}

static void init_builtin_ht(void) {
    int n = (int)(sizeof(builtins) / sizeof(builtins[0]));
    int i;
    for (i = 0; i < n; i++)
        builtin_next[i] = -1;
    for (i = n; i > 0; i--) {
        int idx = i - 1;
        unsigned int slot = builtin_hash(builtins[idx].name) & (BUILTIN_HT_SIZE - 1);
        while (builtin_ht[slot] != 0 &&
               strcmp(builtins[builtin_ht[slot] - 1].name, builtins[idx].name) != 0) {
            slot = (slot + 1) & (BUILTIN_HT_SIZE - 1);
        }
        builtin_next[idx] = (builtin_ht[slot] != 0) ? (short)(builtin_ht[slot] - 1) : -1;
        builtin_ht[slot] = (short)(idx + 1);
    }
    builtin_ht_init = 1;
}

static int try_peephole_builtin(IrOp op, IrVec *ir) {
    IrInstr *ins;
    if (op == OP_INVERT && ir->len >= fold_fence + 1) {
        IrInstr *p1 = &ir->data[ir->len - 1];
        if (p1->kind == IR_PUSH_W) {
            p1->u.w = ~p1->u.w;
            return 1;
        }
    }
    if ((op == OP_W2A || op == OP_W2I32 || op == OP_U2I32) && ir->len >= fold_fence + 1) {
        IrInstr *p1 = &ir->data[ir->len - 1];
        if (p1->kind == IR_PUSH_W) {
            if (op == OP_W2A) {
                p1->kind = IR_PUSH_A;
                p1->u.a = (u32)p1->u.w;
            } else {
                u32 bits = (u32)p1->u.w;
                if (be->word_bytes == 2) {
                    if (op == OP_U2I32) {
                        if (p1->u.w >= -32768L && p1->u.w <= 65535L)
                            bits &= 0xFFFFUL;
                    } else if (p1->u.w >= -32768L && p1->u.w <= 65535L) {
                        bits &= 0xFFFFUL;
                        if (bits & 0x8000UL)
                            bits |= 0xFFFF0000UL;
                    }
                } else if (be->word_bytes == 3) {
                    if (op == OP_U2I32) {
                        if (p1->u.w >= -8388608L && p1->u.w <= 16777215L)
                            bits &= 0xFFFFFFUL;
                    } else if (p1->u.w >= -8388608L && p1->u.w <= 16777215L) {
                        bits &= 0xFFFFFFUL;
                        if (bits & 0x800000UL)
                            bits |= 0xFF000000UL;
                    }
                }
                p1->kind = IR_PUSH_I32;
                p1->u.w = (i32)bits;
            }
            return 1;
        }
    }
    if (ir->len >= fold_fence + 1) {
        IrOp sop = swapped_store_op(op);
        if (sop != op) {
            IrInstr *p1 = &ir->data[ir->len - 1];
            if (p1->kind == IR_STACK_OP && p1->u.stk.op == OP_SWAP) {
                p1->kind = IR_ALU_OP;
                p1->u.op = (u8)sop;
                return 1;
            }
        }
    }
    if (ir->len >= fold_fence + 2) {
        IrInstr *p1 = &ir->data[ir->len - 2];
        IrInstr *p2 = &ir->data[ir->len - 1];
        i32 folded;
        if (p1->kind == IR_PUSH_W && p2->kind == IR_PUSH_W &&
            try_fold_const_w(op, p1->u.w, p2->u.w, &folded)) {
            p1->u.w = folded;
            ir->len--;
            return 1;
        }
        if (p1->kind == IR_PUSH_DATA && p2->kind == IR_PUSH_W &&
            (op == OP_AADD || op == OP_ASUB)) {
            i32 delta = (op == OP_ASUB) ? (i32)(0UL - (u32)p2->u.w) : p2->u.w;
            if (delta >= 0) {
                if ((u32)delta <= 0xFFFFUL) {
                    p1->u.offset += (size_t)delta;
                    ir->len--;
                    return 1;
                }
            } else {
                size_t mag = (size_t)(0UL - (u32)delta);
                if (mag <= p1->u.offset) {
                    p1->u.offset -= mag;
                    ir->len--;
                    return 1;
                }
            }
        }
    }
    if (ir->len >= fold_fence + 1) {
        IrInstr *p1 = &ir->data[ir->len - 1];
        if (p1->kind == IR_PUSH_W) {
            if ((p1->u.w == 0 &&
                 (op == OP_ADD || op == OP_SUB || op == OP_AADD || op == OP_ASUB || op == OP_OR ||
                  op == OP_XOR || op == OP_LSHIFT || op == OP_RSHIFT || op == OP_ARSHIFT)) ||
                (p1->u.w == -1 && op == OP_AND)) {
                ir->len--;
                return 1;
            }
            if (p1->u.w == 0 && (op == OP_MUL || op == OP_AND)) {
                p1->kind = IR_STACK_OP;
                p1->u.stk.op = OP_DROP;
                p1->u.stk.t1 = TY_W;
                p1->u.stk.t2 = TY_NONE;
                ins = emit_build_ir(IR_PUSH_W, ir);
                ins->u.w = 0;
                return 1;
            }
        }
        if (op == OP_MUL || op == OP_UDIV || op == OP_UMOD || op == OP_MUL32 || op == OP_UDIV32 ||
            op == OP_UMOD32) {
            u8 is32 = (op == OP_MUL32 || op == OP_UDIV32 || op == OP_UMOD32);
            if ((!is32 && p1->kind == IR_PUSH_W) || (is32 && p1->kind == IR_PUSH_I32)) {
                u32 mask = (be->word_bytes == 2)   ? 0xFFFFUL
                           : (be->word_bytes == 3) ? 0xFFFFFFUL
                                                   : 0xFFFFFFFFUL;
                u32 v = (!is32 && be->word_bytes < 4) ? ((u32)p1->u.w & mask) : (u32)p1->u.w;
                if (v == 1 &&
                    (op == OP_MUL || op == OP_UDIV || op == OP_MUL32 || op == OP_UDIV32)) {
                    ir->len--;
                    return 1;
                }
                if (v >= 2 && (v & (v - 1)) == 0 && (is32 || be->word_bytes < 4 || p1->u.w > 0)) {
                    u8 sh = 0;
                    while ((v >> sh) > 1)
                        sh++;
                    if (op == OP_UMOD || op == OP_UMOD32) {
                        p1->u.w = (i32)(v - 1);
                        ins = emit_build_ir(IR_ALU_OP, ir);
                        ins->u.op = is32 ? OP_AND32 : OP_AND;
                        return 1;
                    }
                    p1->kind = IR_PUSH_W;
                    p1->u.w = (i32)sh;
                    ins = emit_build_ir(IR_ALU_OP, ir);
                    ins->u.op = (op == OP_MUL)     ? OP_LSHIFT
                                : (op == OP_UDIV)  ? OP_RSHIFT
                                : (op == OP_MUL32) ? OP_SHL32
                                                   : OP_RSHR32;
                    return 1;
                }
            }
        }
    }
    return 0;
}

static int handle_builtin(const char *tok, IrVec *ir) {
    StackType a, b;
    IrInstr *ins;

    /* Stack manipulation (polymorphic) */
    if (tok[0] == 'd') {
        if (strcmp(tok, "dup") == 0) {
            a = tpop();
            tpush(a);
            tpush(a);
            ins = emit_build_ir(IR_STACK_OP, ir);
            ins->u.stk.op = OP_DUP;
            ins->u.stk.t1 = (StackType)a;
            ins->u.stk.t2 = TY_NONE;
            return 1;
        }
        if (strcmp(tok, "drop") == 0) {
            a = tpop();
            ins = emit_build_ir(IR_STACK_OP, ir);
            ins->u.stk.op = OP_DROP;
            ins->u.stk.t1 = (StackType)a;
            ins->u.stk.t2 = TY_NONE;
            return 1;
        }
    } else if (tok[0] == 's' && strcmp(tok, "swap") == 0) {
        b = tpop();
        a = tpop();
        tpush(b);
        tpush(a);
        ins = emit_build_ir(IR_STACK_OP, ir);
        ins->u.stk.op = OP_SWAP;
        ins->u.stk.t1 = (StackType)b;
        ins->u.stk.t2 = (StackType)a;
        return 1;
    }

    {
        int matched_name = 0;
        unsigned int slot;
        short cur_bi;
        char c0 = tok[0];
        if (!builtin_ht_init)
            init_builtin_ht();
        slot = builtin_hash(tok) & (BUILTIN_HT_SIZE - 1);
        for (;;) {
            short entry = builtin_ht[slot];
            const char *bn;
            if (entry == 0) {
                cur_bi = -1;
                break;
            }
            cur_bi = (short)(entry - 1);
            bn = builtins[cur_bi].name;
            if (bn[0] == c0 && strcmp(bn, tok) == 0)
                break;
            slot = (slot + 1) & (BUILTIN_HT_SIZE - 1);
        }
        for (; cur_bi >= 0; cur_bi = builtin_next[cur_bi]) {
            const BuiltinDef *bd = &builtins[cur_bi];
            IrOp op = bd->op;
            StackType in1 = bd->in1;
            StackType in2 = bd->in2;
            StackType out = bd->out;
            int need;
            if (op == OP_AADD32 && !(be->flags & BE_FL_AADD32))
                continue;
            if ((be->flags & BE_FL_LIB_FP) &&
                (op == OP_FADD || op == OP_FSUB || op == OP_FMUL || op == OP_FDIV ||
                 op == OP_FEQ || op == OP_FNE || op == OP_FLT || op == OP_FGT ||
                 op == OP_FLE || op == OP_FGE ||
                 op == OP_W2F || op == OP_F2W || op == OP_I322F || op == OP_F2I32))
                continue;
            if (be->word_bytes < 4 && !(be->flags & BE_FL_HAS_I32) &&
                (op == OP_MUL32 || op == OP_DIV32 || op == OP_MOD32 || op == OP_DIVMOD32 ||
                 op == OP_UDIV32 || op == OP_UMOD32 || op == OP_UDIVMOD32 || op == OP_SHL32 ||
                 op == OP_ASHR32 || op == OP_RSHR32)) {
                int allow_816_imm = 0;
                if (ir4_has_opt(IR4_OPT_PEEPHOLE) && (be->flags & BE_FL_AADD32) &&
                    (op == OP_SHL32 || op == OP_RSHR32 || op == OP_ASHR32) &&
                    ir->len >= fold_fence + 1 && ir->data[ir->len - 1].kind == IR_PUSH_W) {
                    i32 sh = ir->data[ir->len - 1].u.w;
                    if (sh == 0 || sh == 1 ||
                        (op != OP_ASHR32 && (sh == 2 || sh == 16)))
                        allow_816_imm = 1;
                }
                if (!allow_816_imm)
                    continue;
            }
            matched_name = 1;
            need = (in2 != TY_NONE) ? 2 : 1;
            if (tstack.len < need)
                continue;
            if (tstack.data[tstack.len - 1] != in1)
                continue;
            if (in2 != TY_NONE && tstack.data[tstack.len - 2] != in2)
                continue;

            tstack.len -= need;
            if (out != TY_NONE) {
                tpush(out);
                if (op == OP_DIVMOD || op == OP_UDIVMOD ||
                    op == OP_DIVMOD32 || op == OP_UDIVMOD32)
                    tpush(out);
            }
            if (ir4_has_opt(IR4_OPT_PEEPHOLE) && try_peephole_builtin(op, ir))
                return 1;
            ins = emit_build_ir(IR_ALU_OP, ir);
            ins->u.op = op;
            return 1;
        }
        if (matched_name) {
            char msg[128];
            sprintf(msg, "type mismatch or stack underflow for '%s'", tok);
            ir4_die(msg);
        }
    }

    return 0;
}

typedef struct {
    int src_slot;
    int dst_slot;
    size_t size;
    const char *name;
} BytesParamCopy;

VEC_OF(BytesCopyVec, BytesParamCopy);
static BytesCopyVec cur_bytes_copies;

static void flush_bytes_params(u8 *params_flushed) {
    int k;
    BytesParamCopy *bp;
    if (*params_flushed)
        return;
    *params_flushed = 1;
    bp = cur_bytes_copies.data;
    for (k = cur_bytes_copies.len; k > 0; k--, bp++) {
        int slot = locals.len;
        LocalVar *lv;
        if (slot >= IR4_MAX_LOCALS)
            ir4_die("too many local variables/parameters");
        lv = VEC_ADD(locals);
        VEC_PUSH(local_names, bp->name);
        lv->type = (u8)TY_A;
        lv->slot = (u16)slot;
        lv->size = bp->size;
        bp->dst_slot = slot;
    }
}

void fn_sig_set_types(FnSig *sig, const u8 *ins, int in_cnt, const u8 *outs, int out_cnt) {
    int total, i;
    size_t off;
    int in_alias = 0, out_alias = 0;
    size_t in_off = 0, out_off = 0;
    if (in_cnt > 255 || out_cnt > IR4_MAX_OUTS)
        ir4_die("too many parameters or return values in signature");
    total = in_cnt + out_cnt;
    sig->in_cnt = (u8)in_cnt;
    sig->out_cnt = (u8)out_cnt;
    if (total == 0) {
        sig->type_off = 0;
        return;
    }
    if (ir_unit.type_pool.data && ir_unit.type_pool.len > 0) {
        const u8 *base = ir_unit.type_pool.data;
        const u8 *end = base + ir_unit.type_pool.len;
        if (ins >= base && ins < end) {
            in_alias = 1;
            in_off = (size_t)(ins - base);
        }
        if (outs >= base && outs < end) {
            out_alias = 1;
            out_off = (size_t)(outs - base);
        }
    }
    off = ir_unit.type_pool.len;
    for (i = 0; i < in_cnt; i++) {
        u8 b = in_alias ? ir_unit.type_pool.data[in_off + (size_t)i] : ins[i];
        VEC_PUSH_L(ir_unit.type_pool, b);
    }
    for (i = 0; i < out_cnt; i++) {
        u8 b = out_alias ? ir_unit.type_pool.data[out_off + (size_t)i] : outs[i];
        VEC_PUSH_L(ir_unit.type_pool, b);
    }
    ir4_type_pool = ir_unit.type_pool.data;
    sig->type_off = (u32)off;
}

static void parse_icall_sig(void) {
    const char *tok;
    u8 in_outs = 0;

    sig_in_buf.len = 0;
    sig_out_buf.len = 0;

    while ((tok = next_tok()) != NULL) {
        StackType ty;
        if (strcmp(tok, ")") == 0) {
            if (in_outs && sig_out_buf.len == 0)
                ir4_die("expected return type after '->'");
            return;
        }
        if (tok[0] == '-' && tok[1] == '>' && tok[2] == '\0') {
            if (in_outs)
                ir4_die("duplicate '->' in signature");
            in_outs = 1;
            continue;
        }
        ty = parse_type_tok(tok);
        if (ty == TY_NONE)
            ir4_die("expected type token (:i, :a, :f, :i32) in indirect call signature");
        if (in_outs) {
            VEC_PUSH(sig_out_buf, (u8)ty);
        } else {
            VEC_PUSH(sig_in_buf, (u8)ty);
        }
    }
    ir4_die("unterminated '(' in indirect call");
}

static char *local_dup(const char *s) {
    size_t len = strlen(s);
    char *p = (char *)malloc(len + 1);
    if (!p)
        ir4_die("out of memory");
    memcpy(p, s, len + 1);
    return p;
}

static void free_local_names(void) {
    int i;
    for (i = 0; i < local_names.len; i++) {
        free((void *)local_names.data[i]);
        local_names.data[i] = NULL;
    }
    local_names.len = 0;
}

static void parse_sig_body(FnSig *sig, int *param_cnt_out, int allow_bytes) {
    const char *tok;
    int param_cnt = 0;
    u8 in_outs = 0;
    u8 params_flushed = 0;
    const char *out_reg = "";

    free_local_names();
    locals.len = 0;
    cur_outs.len = 0;
    cur_bytes_copies.len = 0;
    sig_in_buf.len = 0;
    sig_out_buf.len = 0;
    sig_in_regs.len = 0;

    /* Parse inputs -> outputs ) (after '(' has been consumed) */
    while ((tok = next_tok()) != NULL) {
        StackType ty;
        const char *ty_tok;
        if (strcmp(tok, ")") == 0) {
            flush_bytes_params(&params_flushed);
            if (in_outs && sig_out_buf.len == 0)
                ir4_die("expected return type after '->'");
            fn_sig_set_types(sig, sig_in_buf.data, sig_in_buf.len,
                             sig_out_buf.data, sig_out_buf.len);
            if (!allow_bytes && (sig_in_regs.len > 0 || out_reg[0] != '\0')) {
                int k;
                u32 out_off = out_reg[0] ? ir_unit_add_str(out_reg) : 0;
                sig->ext_off = (u32)ir_unit.ext_pool.len;
                VEC_PUSH(ir_unit.ext_pool, out_off);
                for (k = 0; k < sig->in_cnt; k++) {
                    const char *r = (k < sig_in_regs.len) ? sig_in_regs.data[k] : NULL;
                    u32 r_off = (r && r[0]) ? ir_unit_add_str(r) : 0;
                    VEC_PUSH(ir_unit.ext_pool, r_off);
                }
                ir4_ext_pool = ir_unit.ext_pool.data;
            }
            if (param_cnt_out)
                *param_cnt_out = param_cnt;
            return;
        }
        if (tok[0] == '-' && tok[1] == '>' && tok[2] == '\0') {
            if (in_outs)
                ir4_die("duplicate '->' in signature");
            flush_bytes_params(&params_flushed);
            in_outs = 1;
            continue;
        }

        if (in_outs) {
            ty = parse_type_tok(tok);
            if (ty == TY_NONE) {
                if (!allow_bytes && cur_outs.len == 0 && out_reg[0] == '\0') {
                    out_reg = intern_str(tok);
                    tok = next_tok();
                    if (!tok)
                        ir4_die("expected type token (:i, :a, :f) after extern register");
                    ty = parse_type_tok(tok);
                }
                if (ty == TY_NONE)
                    ir4_die("expected type token (:i, :a, :f) in signature");
            }
            if (sig_out_buf.len >= IR4_MAX_OUTS)
                ir4_die("too many return values in signature");
            VEC_PUSH(sig_out_buf, (u8)ty);
            VEC_PUSH(cur_outs, ty);
        } else {
            int slot = locals.len;
            LocalVar *lv;
            char *lname;
            if (parse_type_tok(tok) != TY_NONE) {
                ir4_die("expected identifier before type in signature");
            }
            if (slot >= IR4_MAX_LOCALS)
                ir4_die("too many local variables/parameters");
            lv = VEC_ADD(locals);
            lname = local_dup(tok);
            ty_tok = next_tok();
            if (!ty_tok)
                ir4_die("expected type token (:i, :a, :f) after identifier in signature");
            if (strcmp(ty_tok, ":bytes") == 0) {
                i32 sz = 0;
                char bp_name[32];
                BytesParamCopy *bc;
                ty_tok = next_tok();
                if (!ty_tok || !parse_int(ty_tok, &sz) || sz <= 0 || sz > 0xFFFF) {
                    ir4_die("invalid byte count after ':bytes'");
                }
                if (!allow_bytes)
                    ir4_die("':bytes' not allowed in extern signature");
                bc = VEC_ADD(cur_bytes_copies);
                bc->src_slot = slot;
                bc->size = (size_t)sz;
                bc->name = lname;
                sprintf(bp_name, "__bp%u", (unsigned)param_cnt);
                VEC_PUSH(local_names, local_dup(bp_name));
                lv->type = (u8)TY_A;
                lv->slot = (u16)slot;
                lv->size = 0;
                VEC_PUSH(sig_in_buf, (u8)TY_A);
                param_cnt++;
                continue;
            }
            ty = parse_type_tok(ty_tok);
            if (ty == TY_NONE)
                ir4_die("expected type token (:i, :a, :f) in signature");
            VEC_PUSH(local_names, lname);
            lv->type = (u8)ty;
            lv->slot = (u16)slot;
            lv->size = 0;
            VEC_PUSH(sig_in_buf, (u8)ty);
            if (!allow_bytes)
                VEC_PUSH(sig_in_regs, intern_str(lname));
            param_cnt++;
        }
    }

    ir4_die("unexpected EOF in signature (missing ')')");
}

static void compile_body(IrVec *ir);

static void emit_bytes_param_copies(IrVec *ir) {
    int k;
    for (k = 0; k < cur_bytes_copies.len; k++) {
        IrInstr *ins;
        int src = cur_bytes_copies.data[k].src_slot;
        int dst = cur_bytes_copies.data[k].dst_slot;
        size_t sz = cur_bytes_copies.data[k].size;

        ins = emit_build_ir(IR_LOCAL_OP, ir);
        ins->u.loc.op = LOCAL_ADDR;
        ins->u.loc.slot = dst;
        ins->u.loc.type = TY_A;
        ins->u.loc.stack_bytes = 0;

        ins = emit_build_ir(IR_LOCAL_OP, ir);
        ins->u.loc.op = LOCAL_GET;
        ins->u.loc.slot = src;
        ins->u.loc.type = TY_A;
        ins->u.loc.stack_bytes = (u16)tstack_type_bytes(TY_A);

        ins = emit_build_ir(IR_PUSH_W, ir);
        ins->u.w = (i32)sz;

        ins = emit_build_ir(IR_ALU_OP, ir);
        ins->u.op = OP_BCOPY;
        fold_fence = ir->len;
    }
}

static Bool sigs_match(const FnSig *a, const FnSig *b) {
    if (a->in_cnt != b->in_cnt || a->out_cnt != b->out_cnt)
        return 0;
    if (a->in_cnt + a->out_cnt == 0)
        return 1;
    return memcmp(FN_TYPES_PTR(a), FN_TYPES_PTR(b), a->in_cnt + a->out_cnt) == 0;
}

int alloc_fn(FnSig **sig_out, FnIR **w_out) {
    int idx = ir_unit.fn_sigs.len;
    FnSig sig_init;
    FnIR w_init;
    memset(&sig_init, 0, sizeof(sig_init));
    sig_init.sec_id = CB_NO_SEC;
    memset(&w_init, 0, sizeof(w_init));
    VEC_PUSH(ir_unit.fn_sigs, sig_init);
    VEC_PUSH(ir_unit.fn_irs, w_init);
    if (sig_out)
        *sig_out = &ir_unit.fn_sigs.data[idx];
    if (w_out)
        *w_out = &ir_unit.fn_irs.data[idx];
    return idx;
}

static void compile_fn(int is_default, int is_hot, int is_pinned) {
    const char *tok;
    const char *name;
    FnSig *sig;
    FnIR *w;
    FnIR discard_w;
    int discard_body = 0;
    int fidx;
    int existing;
    int param_cnt = 0;
    u16 cur_grp = cur_src.req_group;
    u8 cur_rank = cur_src.req_rank;

    name = next_tok_intern();
    if (!name)
        ir4_die("expected word name after 'fn'");
    tok = next_tok();
    if (!tok || strcmp(tok, "(") != 0)
        ir4_die("expected '(' after word name");

    existing = find_fn(name);
    if (existing >= 0) {
        FnSig fn_sig;
        FnSig *ex = &ir_unit.fn_sigs.data[existing];
        if (FN_FLAG(ex, FN_FL_IMPORT) || FN_FLAG(ex, FN_FL_EXTERN)) {
            ir4_die("duplicate function definition");
        }
        if (FN_FLAG(ex, FN_FL_DEFINED)) {
            if (ex->req_group != cur_grp) {
                ir4_die("duplicate function definition");
            }
            if (cur_rank == ex->req_rank) {
                if (is_default && FN_FLAG(ex, FN_FL_DEFAULT)) {
                    ir4_die("duplicate 'default' function definition");
                }
                if (!is_default && !FN_FLAG(ex, FN_FL_DEFAULT)) {
                    ir4_die("duplicate function definition");
                }
            }
        }
        fidx = existing;
        memset(&fn_sig, 0, sizeof(FnSig));
        fn_sig.name_off = ex->name_off;
        tstack.len = 0;
        blocks.len = 0;
        parse_sig_body(&fn_sig, &param_cnt, 1);
        if (!sigs_match(&fn_sig, ex)) {
            ir4_die(FN_FLAG(ex, FN_FL_DEFINED)
                        ? "override signature does not match 'default' declaration"
                        : "function signature does not match 'fwd' declaration");
        }
        if ((is_default && FN_FLAG(ex, FN_FL_DEFINED) && cur_rank == ex->req_rank) ||
            (FN_FLAG(ex, FN_FL_DEFINED) && cur_rank > ex->req_rank)) {
            /* Already overridden by a more-specific file in this require group. */
            discard_body = 1;
            memset(&discard_w, 0, sizeof(FnIR));
            w = &discard_w;
        } else {
            int was_defined = FN_FLAG(ex, FN_FL_DEFINED);
            u16 keep_flags = (u16)(ex->flags & FN_FL_ADDR_TAKEN);
            *ex = fn_sig;
            FN_SET_FLAG(ex, (u16)(FN_FL_DEFINED | keep_flags));
            if (!was_defined)
                register_fn_sym(name, fidx);
            if (is_default) FN_SET_FLAG(ex, FN_FL_DEFAULT);
            if (is_hot) FN_SET_FLAG(ex, FN_FL_HOT);
            if (is_pinned) FN_SET_FLAG(ex, FN_FL_PINNED);
            ex->req_group = cur_grp;
            ex->req_rank = cur_rank;
            sig = ex;
            w = &ir_unit.fn_irs.data[fidx];
            reset_word_ir(w);
        }
    } else {
        u16 ex_c_unit = 0;
        int ex_const = 0;
        const ConstSym *cs = find_const_sym(name, &ex_c_unit, &ex_const);
        FnSig fn_sig;
        if (cs) {
            memset(&fn_sig, 0, sizeof(FnSig));
            fn_sig.name_off = cs->name_off;
            tstack.len = 0;
            blocks.len = 0;
            parse_sig_body(&fn_sig, &param_cnt, 1);
            if (ex_c_unit != active_unit_id || cs->req_group != cur_grp)
                ir4_die("function name conflicts with existing constant");
            if (fn_sig.in_cnt != 0 || fn_sig.out_cnt != 1 ||
                FN_OUT_TYPE(&fn_sig, 0) != cs->type) {
                ir4_die("override signature does not match 'default' declaration");
            }
            if (cur_rank == cs->req_rank) {
                if (is_default && cs->is_default)
                    ir4_die("duplicate 'default' declaration");
                if (!is_default && !cs->is_default)
                    ir4_die("duplicate function definition");
            }
            if ((is_default && cur_rank == cs->req_rank) || (cur_rank > cs->req_rank)) {
                discard_body = 1;
                memset(&discard_w, 0, sizeof(FnIR));
                w = &discard_w;
            } else {
                remove_const(ex_const);
                fidx = alloc_fn(&sig, &w);
                *sig = fn_sig;
                FN_SET_FLAG(sig, FN_FL_DEFINED);
                if (is_default) FN_SET_FLAG(sig, FN_FL_DEFAULT);
                if (is_hot) FN_SET_FLAG(sig, FN_FL_HOT);
                if (is_pinned) FN_SET_FLAG(sig, FN_FL_PINNED);
                sig->req_group = cur_grp;
                sig->req_rank = cur_rank;
                register_fn_sym(intern_str(name), fidx);
            }
        } else {
            const char *iname = intern_str(name);
            fidx = alloc_fn(&sig, &w);
            sig->name_off = ir_unit_add_str(iname);
            FN_SET_FLAG(sig, FN_FL_DEFINED);
            if (is_default) FN_SET_FLAG(sig, FN_FL_DEFAULT);
            if (is_hot) FN_SET_FLAG(sig, FN_FL_HOT);
            if (is_pinned) FN_SET_FLAG(sig, FN_FL_PINNED);
            sig->req_group = cur_grp;
            sig->req_rank = cur_rank;
            register_fn_sym(iname, fidx);
            tstack.len = 0;
            blocks.len = 0;
            parse_sig_body(sig, &param_cnt, 1);
        }
    }

    cur_ir.len = 0;
    emit_bytes_param_copies(&cur_ir);
    compile_body(&cur_ir);
    if (!discard_body) {
        w = &ir_unit.fn_irs.data[fidx];
        w->param_cnt = (int)param_cnt;
        fn_ir_commit(w, &cur_ir, &locals);
    } else {
        reset_word_ir(&discard_w);
    }
}

static void raw_emit_u8(size_t *out_len, u8 b) {
    VEC_PUSH_L(ir_unit.raw_code_buf, b);
    (*out_len)++;
}

/* If tok has an attached ':suffix' (not starting with ':'), split into num_buf and *out_suffix. */
static int split_typed_lit(const char *tok, char *num_buf, const char **out_suffix) {
    const char *colon;
    size_t nlen;
    if (!tok || tok[0] == ':')
        return 0;
    colon = strchr(tok, ':');
    if (!colon || colon == tok || colon[1] == '\0')
        return 0;
    nlen = (size_t)(colon - tok);
    if (nlen >= IR4_MAX_TOK)
        return 0;
    memcpy(num_buf, tok, nlen);
    num_buf[nlen] = '\0';
    *out_suffix = colon;
    return 1;
}

static void parse_raw_code_body(size_t *out_start, size_t *out_len, size_t *out_reloc_start,
                                size_t *out_reloc_cnt, int raw_mode,
                                const char *raw_targ, const char *fn_name, int discard_body) {
    const char *tok;
    i32 num_val;
    char num_buf[IR4_MAX_TOK];
    const char *suf;

    *out_start = ir_unit.raw_code_buf.len;
    *out_len = 0;
    *out_reloc_start = ir_unit.code_relocs.len;
    *out_reloc_cnt = 0;
    lex_begin_code_asm();

    for (;;) {
        int ch = skip_ws_and_comments();
        if (ch == EOF)
            break;
        if (ch == '$') {
            int c2 = cur_src_getc();
            if (c2 == '"') {
                u8 hb;
                while (lex_next_hex_byte(&hb)) {
                    lex_feed_code_hex_byte(hb);
                    raw_emit_u8(out_len, hb);
                }
                continue;
            }
            src_ungetc(c2);
        }
        src_ungetc(ch);
        tok = next_tok();
        if (!tok)
            break;
        if (tok[0] == 'e' && tok[1] == 'n' && tok[2] == 'd' && tok[3] == '\0') {
            lex_finish_code_asm();
            return;
        }
        lex_feed_code_tok(tok);
        if (strcmp(tok, "&") == 0) {
            CodeReloc *rel;
            const char *sym;
            const BufferSym *bs;
            u16 bunit = 0;
            u8 b;
            u8 raw_ab = (be->flags & BE_FL_CODE16) ? 2 : be->addr_bytes;
            if (!discard_body && be->addr_bytes != 2 && be->addr_bytes != 3)
                ir4_die("'&' in raw code is only supported on 16-bit and 24-bit targets");
            tok = next_tok();
            if (!tok)
                ir4_die("expected identifier after '&' in raw code");
            lex_feed_code_tok(tok);
            if (discard_body)
                continue;
            sym = intern_find_n(tok, lex_tok_len());
            bs = find_buffer_sym(sym, &bunit);
            if (bs) {
                if (raw_mode == RAW_TARG_ISA_COMPAT) {
                    char msg[220];
                    sprintf(msg,
                            "'code %.24s' word '%.48s' on %.24s (%s) cannot reference 'var' or 'data' with '&' (missing '%.24s' override)",
                            raw_targ ? raw_targ : "z80", fn_name ? fn_name : "",
                            platform_name ? platform_name : be->name, be->name,
                            platform_name ? platform_name : be->name);
                    ir4_die(msg);
                }
                if (be->flags & BE_FL_CODE16)
                    ir4_die("24-bit 'var' or 'data' cannot be addressed with 16-bit '&' in raw code");
                rel = VEC_ADD(ir_unit.code_relocs);
                rel->ir_off = *out_len;
                rel->addend = bs->offset;
                rel->target_unit = bunit;
                rel->data_region = bs->is_bss ? CB_DATA_BSS : CB_DATA_INIT;
                rel->kind = CODE_REL_DATA;
            } else {
                int fidx_ref = find_fn(sym);
                FnSig *fs;
                if (fidx_ref < 0)
                    ir4_die("expected 'var', 'data', or function identifier after '&' in raw code");
                fs = &ir_unit.fn_sigs.data[fidx_ref];
                if (FN_FLAG(fs, FN_FL_EXTERN) && !FN_FLAG(fs, FN_FL_HAS_ADDR))
                    ir4_die("cannot reference unaddressed 'extern' function in raw code");
                rel = VEC_ADD(ir_unit.code_relocs);
                rel->ir_off = *out_len;
                rel->addend = (size_t)fidx_ref;
                rel->target_unit = 0;
                rel->data_region = 0;
                rel->kind = CODE_REL_FN;
            }
            (*out_reloc_cnt)++;
            for (b = 0; b < raw_ab; b++) {
                raw_emit_u8(out_len, 0x00);
            }
        } else if (split_typed_lit(tok, num_buf, &suf) && parse_int(num_buf, &num_val)) {
            if (strcmp(suf, ":i8") == 0) {
                if (num_val < -128 || num_val > 255)
                    ir4_die(":i8 value out of range");
                raw_emit_u8(out_len, (u8)(num_val & 0xFF));
            } else if (strcmp(suf, ":i16") == 0) {
                u16 v;
                if (num_val < -32768 || num_val > 65535)
                    ir4_die(":i16 value out of range");
                v = (u16)(num_val & 0xFFFF);
                raw_emit_u8(out_len, (u8)(v & 0xFF));
                raw_emit_u8(out_len, (u8)((v >> 8) & 0xFF));
            } else if (strcmp(suf, ":i32") == 0) {
                u32 v = (u32)num_val;
                raw_emit_u8(out_len, (u8)(v & 0xFF));
                raw_emit_u8(out_len, (u8)((v >> 8) & 0xFF));
                raw_emit_u8(out_len, (u8)((v >> 16) & 0xFF));
                raw_emit_u8(out_len, (u8)((v >> 24) & 0xFF));
            } else if (strcmp(suf, ":ar") == 0 || strcmp(suf, ":as") == 0) {
                CodeReloc *rel;
                if (num_val < 0 || num_val > 0xFFFF)
                    ir4_die("relocation offset out of range");
                if (discard_body)
                    continue;
                rel = VEC_ADD(ir_unit.code_relocs);
                rel->ir_off = *out_len;
                rel->addend = (size_t)num_val;
                rel->kind = (strcmp(suf, ":ar") == 0) ? CODE_REL_SELF : CODE_REL_STACK;
                if (rel->kind == CODE_REL_STACK && !be->stack_data_off) {
                    ir4_die("':as' is only supported on targets with a RAM data stack");
                }
                (*out_reloc_cnt)++;
                raw_emit_u8(out_len, 0x00);
                raw_emit_u8(out_len, 0x00);
            } else {
                ir4_die("invalid width suffix in raw code");
            }
        } else {
            ir4_die("unexpected token in raw code");
        }
    }
    ir4_die("unexpected EOF in raw code (missing 'end')");
}

static void compile_code(int is_hot, int is_pinned) {
    const char *tok;
    const char *name;
    FnSig *sig;
    FnIR *w;
    FnSig discard_sig;
    FnIR discard_w;
    int discard_body = 0;
    int fidx;

    int existing;
    int raw_mode;
    const char *raw_targ = NULL;
    u16 cur_grp = cur_src.req_group;
    u8 cur_rank = cur_src.req_rank;

    raw_mode = expect_raw_target("code", &raw_targ);
    name = next_tok_intern();
    if (!name)
        ir4_die("expected word name after 'code'");
    if (find_const_sym(name, NULL, NULL))
        ir4_die("code word conflicts with existing constant");
    existing = find_fn(name);
    if (existing >= 0) {
        FnSig code_sig;
        FnSig *ex = &ir_unit.fn_sigs.data[existing];
        int was_defined = FN_FLAG(ex, FN_FL_DEFINED);
        u16 keep_flags = (u16)(ex->flags & FN_FL_ADDR_TAKEN);
        if (was_defined && !FN_FLAG(ex, FN_FL_IMPORT) && !FN_FLAG(ex, FN_FL_EXTERN) &&
            ex->req_group == cur_grp && cur_rank > ex->req_rank) {
            discard_body = 1;
        } else if (FN_FLAG(ex, FN_FL_IMPORT) || FN_FLAG(ex, FN_FL_EXTERN) ||
                   (was_defined && (!FN_FLAG(ex, FN_FL_DEFAULT) || ex->req_group != cur_grp))) {
            ir4_die("duplicate function definition");
        }
        tok = next_tok();
        if (!tok || strcmp(tok, "(") != 0)
            ir4_die("expected '(' after 'code' name");
        fidx = existing;
        memset(&code_sig, 0, sizeof(FnSig));
        code_sig.name_off = ex->name_off;
        parse_sig_body(&code_sig, NULL, 0);
        if (!sigs_match(&code_sig, ex)) {
            ir4_die(was_defined ? "override signature does not match 'default' declaration"
                                : "function signature does not match 'fwd' declaration");
        }
        if (discard_body) {
            discard_sig = code_sig;
            memset(&discard_w, 0, sizeof(FnIR));
            sig = &discard_sig;
            w = &discard_w;
        } else {
            *ex = code_sig;
            FN_SET_FLAG(ex, (u16)(FN_FL_DEFINED | keep_flags));
            if (!was_defined)
                register_fn_sym(name, fidx);
            FN_CLR_FLAG(ex, FN_FL_DEFAULT);
            if (is_hot) FN_SET_FLAG(ex, FN_FL_HOT);
            if (is_pinned) FN_SET_FLAG(ex, FN_FL_PINNED);
            ex->req_group = cur_grp;
            ex->req_rank = cur_rank;
            sig = ex;
            w = &ir_unit.fn_irs.data[fidx];
            reset_word_ir(w);
        }
    } else {
        tok = next_tok();
        if (!tok || strcmp(tok, "(") != 0)
            ir4_die("expected '(' after 'code' name");
        fidx = alloc_fn(&sig, &w);
        sig->name_off = ir_unit_add_str(name);
        FN_SET_FLAG(sig, FN_FL_DEFINED);
        if (is_hot) FN_SET_FLAG(sig, FN_FL_HOT);
        if (is_pinned) FN_SET_FLAG(sig, FN_FL_PINNED);
        register_fn_sym(name, fidx);
        sig->req_group = cur_grp;
        sig->req_rank = cur_rank;
        parse_sig_body(sig, NULL, 0);
    }

    if (discard_body) {
        size_t saved_raw = ir_unit.raw_code_buf.len;
        int saved_rel = ir_unit.code_relocs.len;
        parse_raw_code_body(&w->raw_start, &w->raw_len, &w->reloc_start, &w->reloc_cnt,
                            raw_mode, raw_targ, name, 1);
        ir_unit.raw_code_buf.len = saved_raw;
        ir_unit.code_relocs.len = saved_rel;
        return;
    }

    if (raw_mode == RAW_TARG_OVERRIDE) {
        char msg[220];
        sprintf(msg,
                "'code %.24s' word '%.48s' is incompatible with %.24s (%s) (missing '%.24s' override)",
                raw_targ ? raw_targ : "", name,
                platform_name ? platform_name : be->name, be->name,
                platform_name ? platform_name : be->name);
        ir4_die(msg);
    }

    if (raw_mode == RAW_TARG_ISA_COMPAT) {
        int i;
        char msg[220];
        for (i = 0; i < sig->in_cnt; i++) {
            if (FN_IN_TYPE(sig, i) == TY_A) {
                sprintf(msg,
                        "'code %.24s' word '%.48s' on %.24s (%s) cannot use ':a' in signature (missing '%.24s' override)",
                        raw_targ ? raw_targ : "z80", name,
                        platform_name ? platform_name : be->name, be->name,
                        platform_name ? platform_name : be->name);
                ir4_die(msg);
            }
        }
        for (i = 0; i < sig->out_cnt; i++) {
            if (FN_OUT_TYPE(sig, i) == TY_A) {
                sprintf(msg,
                        "'code %.24s' word '%.48s' on %.24s (%s) cannot use ':a' in signature (missing '%.24s' override)",
                        raw_targ ? raw_targ : "z80", name,
                        platform_name ? platform_name : be->name, be->name,
                        platform_name ? platform_name : be->name);
                ir4_die(msg);
            }
        }
    }

    w->is_code = 1;
    parse_raw_code_body(&w->raw_start, &w->raw_len, &w->reloc_start, &w->reloc_cnt,
                        raw_mode, raw_targ, name, 0);
}

static void compile_lifecycle_fn(const char *prefix, u16 flag, UnitFnRefVec *list) {
    FnSig *sig;
    FnIR *w;
    int fidx;
    char name[32];

    fidx = alloc_fn(&sig, &w);
    sprintf(name, "%s_%u_%u", prefix, (unsigned)active_unit_id, (unsigned)fidx);
    sig->name_off = ir_unit_add_str(name);
    FN_SET_FLAG(sig, FN_FL_DEFINED | flag);
    register_fn_sym(intern_str(name), fidx);
    {
        UnitFnRef *r = VEC_ADD(*list);
        r->unit_id = active_unit_id;
        r->fn_idx = (u32)fidx;
    }

    tstack.len = 0;
    blocks.len = 0;
    cur_outs.len = 0;
    free_local_names();
    locals.len = 0;
    cur_ir.len = 0;
    compile_body(&cur_ir);
    w = &ir_unit.fn_irs.data[fidx];
    fn_ir_commit(w, &cur_ir, &locals);
}

typedef struct {
    const char *name;
    int target_ir;
    Bool defined;
} LabelInfo;

typedef struct {
    int ir_idx;
    int label_idx;
} LabelRef;

VEC_OF(LabelVec, LabelInfo);
VEC_OF(LabelRefVec, LabelRef);

static IrOp global_fetch_op(StackType ty) {
    if (ty == TY_A)
        return OP_AFETCH;
    if (ty == TY_F)
        return OP_FFETCH;
    if (ty == TY_I32)
        return OP_I32FETCH;
    return OP_FETCH;
}

static IrOp global_store_op(StackType ty) {
    if (ty == TY_A)
        return OP_ASTORE;
    if (ty == TY_F)
        return OP_FSTORE;
    if (ty == TY_I32)
        return OP_I32STORE;
    return OP_STORE;
}

static size_t global_type_bytes(StackType ty) {
    if (ty == TY_A)
        return be->addr_bytes;
    if (ty == TY_F)
        return be->float_bytes;
    if (ty == TY_I32)
        return 4;
    return be->word_bytes;
}

static int find_or_add_label(LabelVec *labels, const char *name) {
    int i;
    LabelInfo *li = labels->data;
    char c0 = name[0];
    for (i = 0; i < labels->len; i++, li++) {
        if (li->name[0] == c0 && strcmp(li->name, name) == 0)
            return i;
    }
    li = VEC_ADD(*labels);
    li->name = local_dup(name);
    li->target_ir = 0;
    li->defined = 0;
    return labels->len - 1;
}

static void emit_label_br(IrVec *ir, LabelVec *labels, LabelRefVec *refs, int lidx,
                          BranchCond cond) {
    IrInstr *ins;
    if (labels->data[lidx].defined) {
        ins = emit_build_ir(IR_BR_BACK, ir);
        ins->u.br.cond = (u8)cond;
        ins->u.br.target = labels->data[lidx].target_ir;
    } else {
        LabelRef *ref = VEC_ADD(*refs);
        ref->ir_idx = ir->len;
        ref->label_idx = lidx;
        ins = emit_build_ir(IR_BR_FWD, ir);
        ins->u.br.cond = (u8)cond;
    }
    fold_fence = ir->len;
}

/* Parse a local 'var <name> :<type>' declaration and return its local slot. */
static int parse_local_var(int allow_bytes) {
    const char *vname, *vtype;
    StackType ty;
    int slot;
    LocalVar *lv;
    vname = next_tok();
    if (!vname)
        ir4_die("expected local variable name after 'var'");
    if (parse_type_tok(vname) != TY_NONE)
        ir4_die("expected identifier after 'var'");
    if (find_local(vname) >= 0)
        ir4_die("duplicate local variable name");
    slot = locals.len;
    if (slot >= IR4_MAX_LOCALS)
        ir4_die("too many local variables/parameters");
    lv = VEC_ADD(locals);
    VEC_PUSH(local_names, local_dup(vname));
    vtype = next_tok();
    if (!vtype)
        ir4_die("expected type after local 'var' name");
    lv->slot = (u16)slot;
    if (strcmp(vtype, ":bytes") == 0) {
        i32 sz = 0;
        if (!allow_bytes)
            ir4_die("cannot assign to ':bytes' local");
        vtype = next_tok();
        if (!vtype || !parse_int(vtype, &sz) || sz <= 0 || sz > 0xFFFF)
            ir4_die("invalid byte count after ':bytes'");
        lv->type = (u8)TY_A;
        lv->size = (size_t)sz;
    } else {
        ty = parse_type_tok(vtype);
        if (ty == TY_NONE)
            ir4_die("expected type token (:i, :i32, :a, :f, :bytes) after 'var'");
        lv->type = (u8)ty;
        lv->size = 0;
    }
    return (int)slot;
}

static int handle_var_op(const char *tok, IrVec *ir) {
    IrInstr *ins;
    const char *sym;
    int idx;

    if (tok[0] == '&' && tok[1] == '\0') {
        tok = next_tok();
        if (!tok)
            ir4_die("expected identifier after '&'");
        idx = find_local(tok);
        if (idx >= 0) {
            LocalVar *lv = &locals.data[idx];
            if (lv->size > 0)
                ir4_die("':bytes' local is already an address");
            ins = emit_build_ir(IR_LOCAL_OP, ir);
            ins->u.loc.op = LOCAL_ADDR;
            ins->u.loc.slot = lv->slot;
            ins->u.loc.type = lv->type;
            ins->u.loc.stack_bytes = (u16)tstack_bytes();
            tpush(TY_A);
            return 1;
        }
        sym = intern_find_n(tok, lex_tok_len());
        {
            u16 bunit = 0;
            const BufferSym *bs = find_buffer_sym(sym, &bunit);
            if (bs) {
                if (bs->type == TY_NONE)
                    ir4_die("':bytes' or 'data' symbol is already an address");
                emit_push_buf_ir(ir, bs, bunit);
                tpush(TY_A);
                return 1;
            }
        }
        if (find_const_sym(sym, NULL, NULL))
            ir4_die("cannot take address of 'const'");
        idx = find_fn(sym);
        if (idx >= 0) {
            FnSig *fs = &ir_unit.fn_sigs.data[idx];
            if (FN_FLAG(fs, FN_FL_EXTERN))
                ir4_die("cannot take address of 'extern' function");
            ins = emit_build_ir(IR_PUSH_FN, ir);
            ins->u.fn_idx = (size_t)idx;
            FN_SET_FLAG(fs, FN_FL_ADDR_TAKEN);
            if (FN_FLAG(fs, FN_FL_IMPORT))
                FN_SET_FLAG(&unit_ptr(fs->import_unit)->fn_sigs.data[fs->import_idx], FN_FL_ADDR_TAKEN);
            tpush(TY_A);
            return 1;
        }
        ir4_die("unknown variable or function in '&'");
    }

    if (tok[0] == '+' && tok[1] == '-' && tok[2] == '>' && tok[3] == '\0') {
        tok = next_tok();
        if (!tok)
            ir4_die("expected identifier after '+->'");
        idx = find_local(tok);
        if (idx >= 0) {
            LocalVar *lv = &locals.data[idx];
            StackType dt = (lv->type == TY_A) ? TY_W : lv->type;
            if (lv->size > 0)
                ir4_die("cannot '+->' to ':bytes' local");
            tpop_expect(dt);
            if (lv->type == TY_W || lv->type == TY_A) {
                ins = emit_build_ir(IR_LOCAL_OP, ir);
                ins->u.loc.op = LOCAL_ADD;
                ins->u.loc.slot = lv->slot;
                ins->u.loc.type = lv->type;
                ins->u.loc.stack_bytes = (u16)tstack_bytes();
            } else {
                ins = emit_build_ir(IR_LOCAL_OP, ir);
                ins->u.loc.op = LOCAL_GET;
                ins->u.loc.slot = lv->slot;
                ins->u.loc.type = lv->type;
                ins->u.loc.stack_bytes = (u16)(tstack_bytes() + tstack_type_bytes(lv->type));
                if (lv->type == TY_F && (be->flags & BE_FL_LIB_FP)) {
                    int fadd_idx = find_fn(intern_find("f+"));
                    if (fadd_idx < 0)
                        ir4_die("missing 'f+' definition for BE_FL_LIB_FP target");
                    ins = emit_build_ir(IR_CALL, ir);
                    ins->u.fn_idx = (size_t)fadd_idx;
                } else {
                    ins = emit_build_ir(IR_ALU_OP, ir);
                    ins->u.op = (lv->type == TY_F) ? OP_FADD : OP_ADD32;
                }
                ins = emit_build_ir(IR_LOCAL_OP, ir);
                ins->u.loc.op = LOCAL_SET;
                ins->u.loc.slot = lv->slot;
                ins->u.loc.type = lv->type;
                ins->u.loc.stack_bytes = (u16)tstack_bytes();
            }
            return 1;
        }
        sym = intern_find_n(tok, lex_tok_len());
        {
            u16 bunit = 0;
            const BufferSym *bs = find_buffer_sym(sym, &bunit);
            StackType dt;
            if (!bs)
                ir4_die("unknown variable in '+->'");
            if (bs->type == TY_NONE)
                ir4_die("cannot '+->' to ':bytes' or 'data' symbol");
            dt = (bs->type == TY_A) ? TY_W : bs->type;
            tpop_expect(dt);
            emit_push_buf_ir(ir, bs, bunit);
            ins = emit_build_ir(IR_STACK_OP, ir);
            ins->u.stk.op = OP_SWAP;
            ins->u.stk.t1 = TY_A;
            ins->u.stk.t2 = dt;
            emit_push_buf_ir(ir, bs, bunit);
            ins = emit_build_ir(IR_ALU_OP, ir);
            ins->u.op = global_fetch_op(bs->type);
            if (bs->type == TY_A) {
                ins = emit_build_ir(IR_STACK_OP, ir);
                ins->u.stk.op = OP_SWAP;
                ins->u.stk.t1 = TY_A;
                ins->u.stk.t2 = TY_W;
            }
            if (bs->type == TY_F && (be->flags & BE_FL_LIB_FP)) {
                int fadd_idx = find_fn(intern_find("f+"));
                if (fadd_idx < 0)
                    ir4_die("missing 'f+' definition for BE_FL_LIB_FP target");
                ins = emit_build_ir(IR_CALL, ir);
                ins->u.fn_idx = (size_t)fadd_idx;
            } else {
                ins = emit_build_ir(IR_ALU_OP, ir);
                ins->u.op = (bs->type == TY_F) ? OP_FADD :
                            (bs->type == TY_I32) ? OP_ADD32 :
                            (bs->type == TY_A) ? OP_AADD : OP_ADD;
            }
            ins = emit_build_ir(IR_STACK_OP, ir);
            ins->u.stk.op = OP_SWAP;
            ins->u.stk.t1 = bs->type;
            ins->u.stk.t2 = TY_A;
            ins = emit_build_ir(IR_ALU_OP, ir);
            ins->u.op = global_store_op(bs->type);
        }
        return 1;
    }

    if (tok[0] == '-' && tok[1] == '>' && tok[2] == '\0') {
        tok = next_tok();
        if (!tok)
            ir4_die("expected identifier after '->'");
        if (tok[0] == 'v' && tok[1] == 'a' && tok[2] == 'r' && tok[3] == '\0') {
            sym = NULL;
            idx = parse_local_var(0);
        } else {
            idx = find_local(tok);
            sym = (idx < 0) ? intern_find_n(tok, lex_tok_len()) : NULL;
        }
        if (idx >= 0) {
            LocalVar *lv = &locals.data[idx];
            if (lv->size > 0)
                ir4_die("cannot assign to ':bytes' local");
            tpop_expect(lv->type);
            if (ir4_has_opt(IR4_OPT_PEEPHOLE) && (lv->type == TY_W || lv->type == TY_A) &&
                ir->len >= fold_fence + 3) {
                IrInstr *p0 = &ir->data[ir->len - 3];
                IrInstr *p1 = &ir->data[ir->len - 2];
                IrInstr *p2 = &ir->data[ir->len - 1];
                if (p0->kind == IR_LOCAL_OP && p0->u.loc.op == LOCAL_GET &&
                    (int)p0->u.loc.slot == lv->slot && p1->kind == IR_PUSH_W &&
                    p2->kind == IR_ALU_OP &&
                    (p2->u.op == OP_ADD || p2->u.op == OP_SUB ||
                     p2->u.op == OP_AADD || p2->u.op == OP_ASUB)) {
                    i32 delta = (p2->u.op == OP_SUB || p2->u.op == OP_ASUB)
                                    ? (i32)(0 - (u32)p1->u.w)
                                    : p1->u.w;
                    p0->kind = IR_PUSH_W;
                    p0->u.w = delta;
                    p1->kind = IR_LOCAL_OP;
                    p1->u.loc.op = LOCAL_ADD;
                    p1->u.loc.slot = lv->slot;
                    p1->u.loc.type = (u8)lv->type;
                    p1->u.loc.stack_bytes = (u16)tstack_bytes();
                    ir->len--;
                    return 1;
                }
            }
            ins = emit_build_ir(IR_LOCAL_OP, ir);
            ins->u.loc.op = LOCAL_SET;
            ins->u.loc.slot = lv->slot;
            ins->u.loc.type = lv->type;
            ins->u.loc.stack_bytes = (u16)tstack_bytes();
            return 1;
        }
        sym = intern_find_n(tok, lex_tok_len());
        {
            u16 bunit = 0;
            const BufferSym *bs = find_buffer_sym(sym, &bunit);
            if (!bs)
                ir4_die("unknown variable in '->'");
            if (bs->type == TY_NONE)
                ir4_die("cannot assign to ':bytes' or 'data' symbol");
            tpop_expect(bs->type);
            emit_push_buf_ir(ir, bs, bunit);
            ins = emit_build_ir(IR_ALU_OP, ir);
            ins->u.op = global_store_op(bs->type);
        }
        return 1;
    }

    return 0;
}

static int handle_control_flow(const char *tok, IrVec *ir, Bool *unreachable,
                               LabelVec *labels, LabelRefVec *label_refs) {
    IrInstr *ins;

    switch (tok[0]) {
    case 'r':
        if (strcmp(tok, "return") == 0) {
            if (!*unreachable) {
                check_return_stack();
                emit_build_ir(IR_FN_END, ir);
                *unreachable = 1;
            }
            return 1;
        }
        if (strcmp(tok, "repeat") == 0) {
            BlockInfo *b;
            int k;
            if (blocks.len == 0 || blocks.data[blocks.len - 1].kind != BLOCK_BEGIN)
                ir4_die("'repeat' without 'begin'");
            b = &blocks.data[--blocks.len];
            if (!*unreachable && !stack_eq(&tstack, &b->saved_stack))
                ir4_die("loop body must leave stack even at 'repeat'");
            ins = emit_build_ir(IR_BR_BACK, ir);
            ins->u.br.cond = BR_JMP;
            ins->u.br.target = b->loop_addr;
            {
                const int *wp = b->while_patches.data;
                for (k = b->while_patches.len; k > 0; k--, wp++)
                    ir->data[*wp].u.br.target = ir->len;
            }
            if (b->while_patches.len > 0) {
                stack_copy(&tstack, &b->saved_stack);
                *unreachable = 0;
            }
            free_block(b);
            fold_fence = ir->len;
            return 1;
        }
        return 0;
    case 'i':
        if (tok[1] == 'f' && tok[2] == '\0') {
            BlockInfo b_init;
            BlockInfo *b;
            tpop_expect(TY_W);
            memset(&b_init, 0, sizeof(b_init));
            VEC_PUSH(blocks, b_init);
            b = &blocks.data[blocks.len - 1];
            b->kind = BLOCK_IF;
            b->has_else = 0;
            b->saved_unreach = *unreachable;
            b->if_unreach = 0;
            stack_copy(&b->saved_stack, &tstack);
            b->patch_else = ir->len;
            ins = emit_build_ir(IR_BR_FWD, ir);
            ins->u.br.cond = BR_JZ;
            return 1;
        }
        return 0;
    case 'e':
        if (strcmp(tok, "else") == 0) {
            BlockInfo *b;
            if (blocks.len == 0 || blocks.data[blocks.len - 1].kind != BLOCK_IF)
                ir4_die("'else' without 'if'");
            b = &blocks.data[blocks.len - 1];
            if (b->has_else)
                ir4_die("duplicate 'else'");
            b->has_else = 1;
            b->if_unreach = *unreachable;
            stack_copy(&b->else_stack, &tstack);
            stack_copy(&tstack, &b->saved_stack);
            *unreachable = b->saved_unreach;
            b->patch_end = ir->len;
            ins = emit_build_ir(IR_BR_FWD, ir);
            ins->u.br.cond = BR_JMP;
            ir->data[b->patch_else].u.br.target = ir->len;
            fold_fence = ir->len;
            return 1;
        }
        return 0;
    case 't':
        if (strcmp(tok, "then") == 0) {
            BlockInfo *b;
            if (blocks.len == 0 || blocks.data[blocks.len - 1].kind != BLOCK_IF)
                ir4_die("'then' without 'if'");
            b = &blocks.data[--blocks.len];
            if (!b->has_else) {
                if (!*unreachable && !stack_eq(&tstack, &b->saved_stack))
                    ir4_die("unbalanced stack in 'if ... then'");
                stack_copy(&tstack, &b->saved_stack);
                *unreachable = b->saved_unreach;
                ir->data[b->patch_else].u.br.target = ir->len;
            } else {
                if (!b->if_unreach && !*unreachable) {
                    if (!stack_eq(&tstack, &b->else_stack))
                        ir4_die("branch stack mismatch between 'if' and 'else'");
                } else if (!b->if_unreach && *unreachable) {
                    stack_copy(&tstack, &b->else_stack);
                    *unreachable = 0;
                }
                ir->data[b->patch_end].u.br.target = ir->len;
            }
            free_block(b);
            fold_fence = ir->len;
            return 1;
        }
        return 0;
    case 'b':
        if (strcmp(tok, "begin") == 0) {
            BlockInfo b_init;
            BlockInfo *b;
            memset(&b_init, 0, sizeof(b_init));
            VEC_PUSH(blocks, b_init);
            b = &blocks.data[blocks.len - 1];
            b->kind = BLOCK_BEGIN;
            b->loop_addr = ir->len;
            fold_fence = ir->len;
            stack_copy(&b->saved_stack, &tstack);
            return 1;
        }
        return 0;
    case 'w':
        if (strcmp(tok, "while") == 0) {
            BlockInfo *b;
            if (blocks.len == 0 || blocks.data[blocks.len - 1].kind != BLOCK_BEGIN)
                ir4_die("'while' without 'begin'");
            b = &blocks.data[blocks.len - 1];
            tpop_expect(TY_W);
            if (!stack_eq(&tstack, &b->saved_stack))
                ir4_die("unbalanced stack at 'while'");
            VEC_PUSH(b->while_patches, ir->len);
            ins = emit_build_ir(IR_BR_FWD, ir);
            ins->u.br.cond = BR_JZ;
            return 1;
        }
        return 0;
    case ':':
        if (tok[1] == ':' && tok[2] == '\0') {
            int lidx;
            if (blocks.len != 0)
                ir4_die("'::' inside control block");
            tok = next_tok();
            if (!tok)
                ir4_die("expected label name after '::'");
            if (!*unreachable && tstack.len != 0)
                ir4_die("stack must be empty at '::'");
            tstack.len = 0;
            *unreachable = 0;
            lidx = find_or_add_label(labels, tok);
            {
                LabelInfo *li = &labels->data[lidx];
                if (li->defined)
                    ir4_die("duplicate label");
                li->defined = 1;
                li->target_ir = ir->len;
            }
            fold_fence = ir->len;
            return 1;
        }
        return 0;
    case 'j':
        if (tok[1] == 'm' && tok[2] == 'p' && tok[3] == '\0') {
            int lidx;
            tok = next_tok();
            if (!tok)
                ir4_die("expected label name after 'jmp'");
            if (!*unreachable && tstack.len != 0)
                ir4_die("stack must be empty at 'jmp'");
            lidx = find_or_add_label(labels, tok);
            if (!*unreachable) {
                emit_label_br(ir, labels, label_refs, lidx, BR_JMP);
                *unreachable = 1;
            }
            return 1;
        }
        if (tok[1] == 'z' && tok[2] == '\0') {
            int lidx;
            tok = next_tok();
            if (!tok)
                ir4_die("expected label name after 'jz'");
            tpop_expect(TY_W);
            if (!*unreachable && tstack.len != 0)
                ir4_die("stack must be empty after condition at 'jz'");
            lidx = find_or_add_label(labels, tok);
            if (!*unreachable) {
                emit_label_br(ir, labels, label_refs, lidx, BR_JZ);
            }
            return 1;
        }
        if (strcmp(tok, "jtab") == 0) {
            int start = ir_unit.jtab_targets.len;
            int count = 0;
            tpop_expect(TY_W);
            if (!*unreachable && tstack.len != 0)
                ir4_die("stack must be empty after index at 'jtab'");
            for (;;) {
                tok = next_tok();
                if (!tok)
                    ir4_die("unexpected EOF in 'jtab' (missing 'end')");
                if (tok[0] == 'e' && tok[1] == 'n' && tok[2] == 'd' && tok[3] == '\0')
                    break;
                if (!*unreachable) {
                    int lidx = find_or_add_label(labels, tok);
                    VEC_PUSH(ir_unit.jtab_targets, lidx);
                }
                count++;
            }
            if (count == 0)
                ir4_die("empty 'jtab'");
            if (!*unreachable) {
                ins = emit_build_ir(IR_JTAB, ir);
                ins->u.jtab.start = start;
                ins->u.jtab.count = count;
                *unreachable = 1;
            }
            return 1;
        }
        return 0;
    default:
        return 0;
    }
}

static void resolve_word_labels(IrVec *ir, LabelVec *labels, LabelRefVec *label_refs,
                                int jtab_start) {
    int r;
    const LabelRef *lr = label_refs->data;
    int *jt;
    LabelInfo *li;

    for (r = label_refs->len; r > 0; r--, lr++) {
        const LabelInfo *lbl = &labels->data[lr->label_idx];
        if (!lbl->defined)
            ir4_die("undefined label");
        ir->data[lr->ir_idx].u.br.target = lbl->target_ir;
    }
    jt = ir_unit.jtab_targets.data + jtab_start;
    for (r = ir_unit.jtab_targets.len - jtab_start; r > 0; r--, jt++) {
        const LabelInfo *lbl = &labels->data[*jt];
        if (!lbl->defined)
            ir4_die("undefined label");
        *jt = lbl->target_ir;
    }
    li = labels->data;
    for (r = labels->len; r > 0; r--, li++)
        free((void *)li->name);
    free(labels->data);
    free(label_refs->data);
}

static void compile_body(IrVec *ir) {
    const char *tok;
    IrInstr *ins;
    Bool unreachable = false;
    i32 num_val;
    LabelVec labels;
    LabelRefVec label_refs;
    int jtab_start = ir_unit.jtab_targets.len;

    labels.data = NULL;
    labels.len = 0;
    labels.cap = 0;
    label_refs.data = NULL;
    label_refs.len = 0;
    label_refs.cap = 0;

    fold_fence = ir->len;

    while ((tok = next_tok()) != NULL) {
        int idx;

        if (tok[0] == 'e' && tok[1] == 'n' && tok[2] == 'd' && tok[3] == '\0') {
            if (blocks.len != 0)
                ir4_die("unclosed control block at 'end'");
            resolve_word_labels(ir, &labels, &label_refs, jtab_start);
            if (!unreachable) {
                check_return_stack();
                emit_build_ir(IR_FN_END, ir);
            }
            free_local_names();
            return;
        }

        if (tok[0] == 'v' && tok[1] == 'a' && tok[2] == 'r' && tok[3] == '\0') {
            parse_local_var(1);
            continue;
        }

        if (handle_control_flow(tok, ir, &unreachable, &labels, &label_refs))
            continue;

        /* Typed literal (<num>:i, <num>:i32, <num>:a, <num>:f) */
        {
            char num_buf[IR4_MAX_TOK];
            const char *suf = NULL;
            if (split_typed_lit(tok, num_buf, &suf)) {
                StackType lty = parse_type_tok(suf);
                if (lty == TY_NONE)
                    ir4_die("unknown literal type suffix");
                if (lty == TY_F) {
                    double fv;
                    if (!parse_float(num_buf, &fv)) {
                        if (!parse_int(num_buf, &num_val))
                            ir4_die("expected numeric literal before ':f'");
                        fv = (num_buf[0] == '-') ? (double)num_val : (double)(u32)num_val;
                    }
                    tpush(TY_F);
                    ins = emit_build_ir(IR_PUSH_F, ir);
                    ins->u.f = fv;
                    continue;
                }
                if (lty == TY_A) {
                    u32 av;
                    if (!parse_addr(num_buf, &av))
                        ir4_die("expected unsigned address literal before ':a'");
                    if (be->addr_bytes == 2 && av > 0xFFFFUL)
                        ir4_die(":a literal out of 16-bit range");
                    if (be->addr_bytes == 3 && av > 0xFFFFFFUL)
                        ir4_die(":a literal out of 24-bit range");
                    tpush(TY_A);
                    ins = emit_build_ir(IR_PUSH_A, ir);
                    ins->u.a = av;
                    continue;
                }
                if (!parse_int(num_buf, &num_val))
                    ir4_die("expected integer literal before type suffix");
                if (lty == TY_W) {
                    if (be->word_bytes == 2 && (num_val < -32768L || num_val > 65535L))
                        ir4_die(":i literal out of 16-bit range");
                    if (be->word_bytes == 3 && (num_val < -8388608L || num_val > 16777215L))
                        ir4_die(":i literal out of 24-bit range");
                    tpush(TY_W);
                    ins = emit_build_ir(IR_PUSH_W, ir);
                    ins->u.w = num_val;
                } else {
                    tpush(TY_I32);
                    ins = emit_build_ir(IR_PUSH_I32, ir);
                    ins->u.w = num_val;
                }
                continue;
            }
        }

        /* Bare integer literal defaults to :i, bare float literal defaults to :f */
        if (parse_int(tok, &num_val)) {
            tpush(TY_W);
            ins = emit_build_ir(IR_PUSH_W, ir);
            ins->u.w = num_val;
            continue;
        }
        {
            double fval;
            if (parse_float(tok, &fval)) {
                tpush(TY_F);
                ins = emit_build_ir(IR_PUSH_F, ir);
                ins->u.f = fval;
                continue;
            }
        }

        if (handle_var_op(tok, ir))
            continue;

        if (tok[0] == '(' && tok[1] == '\0') {
            int k;
            parse_icall_sig();
            tpop_expect(TY_A);
            for (k = sig_in_buf.len; k > 0; k--) {
                tpop_expect((StackType)sig_in_buf.data[k - 1]);
            }
            for (k = 0; k < sig_out_buf.len; k++) {
                tpush((StackType)sig_out_buf.data[k]);
            }
            if (sig_in_buf.len > 255 || sig_out_buf.len > IR4_MAX_OUTS)
                ir4_die("too many arguments or return values in indirect call");
            {
                IrInstr *ins = emit_build_ir(IR_ICALL, ir);
                ins->u.icall.in_cnt = (u8)sig_in_buf.len;
                ins->u.icall.out_cnt = (u8)sig_out_buf.len;
                for (k = 0; k < sig_out_buf.len; k++)
                    ins->u.icall.out_types[k] = sig_out_buf.data[k];
            }
            continue;
        }

        if (handle_builtin(tok, ir))
            continue;

        if (strcmp(tok, "__heap_start") == 0) {
            emit_build_ir(IR_PUSH_HEAP_START, ir);
            tpush(TY_A);
            continue;
        }
        if (strcmp(tok, "__bank_base") == 0) {
            ins = emit_build_ir(IR_PUSH_A, ir);
            ins->u.a = cb_is_banked() ? (u32)cb_bank_base() : 0;
            tpush(TY_A);
            continue;
        }

        {
            /* Local variable read (or ':bytes' local base address) */
            idx = find_local(tok);
            if (idx >= 0) {
                LocalVar *lv = &locals.data[idx];
                ins = emit_build_ir(IR_LOCAL_OP, ir);
                ins->u.loc.op = (lv->size > 0) ? LOCAL_ADDR : LOCAL_GET;
                ins->u.loc.slot = lv->slot;
                ins->u.loc.type = lv->type;
                ins->u.loc.stack_bytes = (u16)tstack_bytes();
                tpush((lv->size > 0) ? TY_A : lv->type);
                continue;
            }
        }
        {
            const char *sym = intern_find_n(tok, lex_tok_len());
            if (sym) {
                /* Buffer address or typed global read */
                {
                    u16 bunit = 0;
                    const BufferSym *bs = find_buffer_sym(sym, &bunit);
                    if (bs) {
                        if (bs->type == TY_NONE) {
                            tpush(TY_A);
                            emit_push_buf_ir(ir, bs, bunit);
                        } else {
                            tpush(bs->type);
                            emit_push_buf_ir(ir, bs, bunit);
                            ins = emit_build_ir(IR_ALU_OP, ir);
                            ins->u.op = global_fetch_op(bs->type);
                        }
                        continue;
                    }
                }

                {
                    u16 cunit = 0;
                    const ConstSym *cs = find_const_sym(sym, &cunit, NULL);
                    if (cs) {
                        frontend_add_unit_dep(active_unit_id, cunit);
                        tpush(cs->type);
                        if (cs->type == TY_W) {
                            ins = emit_build_ir(IR_PUSH_W, ir);
                            ins->u.w = cs->w_val;
                        } else if (cs->type == TY_A) {
                            ins = emit_build_ir(IR_PUSH_A, ir);
                            ins->u.a = cs->a_val;
                        } else if (cs->type == TY_I32) {
                            ins = emit_build_ir(IR_PUSH_I32, ir);
                            ins->u.w = cs->w_val;
                        } else {
                            ins = emit_build_ir(IR_PUSH_F, ir);
                            ins->u.f = cs->f_val;
                        }
                        continue;
                    }
                }

                idx = find_fn(sym);
                if (idx >= 0) {
                    FnSig *callee = &ir_unit.fn_sigs.data[idx];
                    size_t i;
                    for (i = callee->in_cnt; i > 0; i--) {
                        tpop_expect(FN_IN_TYPE(callee, i - 1));
                    }
                    for (i = 0; i < callee->out_cnt; i++) {
                        tpush(FN_OUT_TYPE(callee, i));
                    }
                    if (FN_FLAG(callee, FN_FL_EXTERN)) {
                        ins = emit_build_ir(IR_CALL_EXTERN, ir);
                    } else {
                        ins = emit_build_ir(IR_CALL, ir);
                    }
                    ins->u.fn_idx = (size_t)idx;
                    continue;
                }
            }
        }

        {
            char buf[256];
            sprintf(buf, "unknown word '%.200s'", tok);
            ir4_die(buf);
        }
    }

    ir4_die("unexpected EOF inside word definition (missing 'end')");
}

static void flush_vals_word(i32 val) {
    if (be->word_bytes == 2 && (val < -32768 || val > 65535)) {
        ir4_die(":i value out of range");
    }
    if (be->word_bytes == 3 && (val < -8388608L || val > 16777215L)) {
        ir4_die(":i value out of range");
    }
    cb_emit_data_word(val, be->word_bytes);
}

static void emit_vals_string(void) {
    for (;;) {
        int c = cur_src_getc();
        if (c == EOF || c == '\n')
            ir4_die("unterminated string literal in 'data'");
        if (c == '"')
            return;
        if (c == '\\') {
            c = cur_src_getc();
            if (c == EOF || c == '\n')
                ir4_die("unterminated escape in string literal");
            switch (c) {
            case 'n':
                c = '\n';
                break;
            case 'r':
                c = '\r';
                break;
            case 't':
                c = '\t';
                break;
            case '0':
                c = '\0';
                break;
            case '\\':
                c = '\\';
                break;
            case '"':
                c = '"';
                break;
            default:
                ir4_die("unknown escape sequence in string literal");
            }
        }
        cb_emit_data_u8((u8)c);
    }
}

static void emit_incbin(void) {
    char path_buf[256];
    u8 buf[256];
    size_t len = 0;
    const char *resolved = NULL;
    FILE *fp;
    int c = skip_ws_and_comments();

    if (c != '"')
        ir4_die("expected quoted path after 'incbin'");
    for (;;) {
        c = cur_src_getc();
        if (c == EOF || c == '\n')
            ir4_die("unterminated path after 'incbin'");
        if (c == '"')
            break;
        if (len + 1 >= sizeof(path_buf))
            ir4_die("incbin path too long");
        path_buf[len++] = (char)c;
    }
    path_buf[len] = '\0';

    fp = open_incbin(cur_src.path, path_buf, &resolved);
    if (!fp) {
        char err[300];
        sprintf(err, "cannot open incbin file: %.200s", path_buf);
        ir4_die(err);
    }
    frontend_add_unit_src_path(resolved);
    for (;;) {
        size_t n = fread(buf, 1, sizeof(buf), fp);
        size_t i;
        for (i = 0; i < n; i++)
            cb_emit_data_u8(buf[i]);
        if (n < sizeof(buf))
            break;
    }
    if (ferror(fp)) {
        fclose(fp);
        ir4_die("read error in 'incbin'");
    }
    fclose(fp);
}

static void compile_data(void) {
    const char *tok;
    const char *name;
    i32 num_val;
    char num_buf[IR4_MAX_TOK];
    const char *suf;
    int ch;

    BufferSym bs;
    name = next_tok_intern();
    if (!name) {
        ir4_die("expected name after 'data'");
    }
    if (find_buffer_sym(name, NULL)) {
        ir4_die("duplicate global/data name");
    }
    bs.name_off = ir_unit_add_str(name);
    bs.offset = cb_align_init_data(be->word_bytes);
    bs.type = TY_NONE;
    bs.is_bss = 0;
    VEC_PUSH(ir_unit.buffers, bs);
    register_buf_sym(name, ir_unit.buffers.len - 1);

    while ((ch = skip_ws_and_comments()) != EOF) {
        if (ch == '"') {
            emit_vals_string();
            continue;
        }
        if (ch == '$') {
            int c2 = cur_src_getc();
            if (c2 == '"') {
                u8 hb;
                while (lex_next_hex_byte(&hb))
                    cb_emit_data_u8(hb);
                continue;
            }
            src_ungetc(c2);
        }
        src_ungetc(ch);
        tok = next_tok();
        if (!tok)
            break;
        if (tok[0] == 'e' && tok[1] == 'n' && tok[2] == 'd' && tok[3] == '\0') {
            return;
        } else if (strcmp(tok, "align") == 0) {
            (void)cb_align_init_data(be->word_bytes);
        } else if (strcmp(tok, "incbin") == 0) {
            emit_incbin();
        } else if (strcmp(tok, "&") == 0) {
            const char *sym;
            int idx;
            size_t patch_off;
            tok = next_tok();
            if (!tok)
                ir4_die("expected identifier after '&' in 'data'");
            sym = intern_find_n(tok, lex_tok_len());
            patch_off = cb_unit_init_data_size();
            {
                u16 bunit = 0;
                const BufferSym *bs = find_buffer_sym(sym, &bunit);
                if (bs) {
                    cb_emit_data_word(0, be->addr_bytes);
                    cb_add_data_init_reloc_ex(patch_off, bs->offset, bunit,
                                              bs->is_bss ? CB_DATA_BSS : CB_DATA_INIT,
                                              be->addr_bytes, false);
                } else {
                    FnSig *fs;
                    if (find_const_sym(sym, NULL, NULL))
                        ir4_die("cannot take address of 'const'");
                    idx = find_fn(sym);
                    if (idx < 0) {
                        PendingDataReloc *pr;
                        cb_emit_data_word(0, be->addr_bytes);
                        pr = VEC_ADD(pending_data_relocs);
                        pr->unit_id = active_unit_id;
                        pr->patch_off = patch_off;
                        pr->sym = intern_str_n(tok, lex_tok_len());
                        pr->path = cur_src.path ? intern_str(cur_src.path) : NULL;
                        pr->line = cur_src.line_num;
                    } else {
                        fs = &ir_unit.fn_sigs.data[idx];
                        if (FN_FLAG(fs, FN_FL_EXTERN))
                            ir4_die("cannot take address of 'extern' function in 'data'");
                        cb_emit_data_word(0, be->addr_bytes);
                        cb_add_data_init_reloc_ex(patch_off, (size_t)idx, active_unit_id,
                                                  CB_DATA_INIT, be->addr_bytes, true);
                        FN_SET_FLAG(fs, FN_FL_ADDR_TAKEN);
                        if (FN_FLAG(fs, FN_FL_IMPORT))
                            FN_SET_FLAG(&unit_ptr(fs->import_unit)->fn_sigs.data[fs->import_idx],
                                        FN_FL_ADDR_TAKEN);
                    }
                }
            }
        } else if (split_typed_lit(tok, num_buf, &suf) && parse_int(num_buf, &num_val)) {
            if (strcmp(suf, ":i8") == 0) {
                if (num_val < -128 || num_val > 255)
                    ir4_die(":i8 value out of range");
                cb_emit_data_u8((u8)(num_val & 0xFF));
            } else if (strcmp(suf, ":i16") == 0) {
                if (num_val < -32768 || num_val > 65535)
                    ir4_die(":i16 value out of range");
                cb_emit_data_u16((u16)(num_val & 0xFFFF));
            } else if (strcmp(suf, ":i32") == 0) {
                cb_emit_data_u32((u32)num_val);
            } else if (strcmp(suf, ":i") == 0) {
                flush_vals_word(num_val);
            } else {
                ir4_die("invalid width suffix in 'data'");
            }
        } else if (parse_int(tok, &num_val)) {
            flush_vals_word(num_val);
        } else {
            ir4_die("unexpected token in 'data'");
        }
    }
    ir4_die("unexpected EOF in 'data' (missing 'end')");
}

static void compile_const(int is_default) {
    const char *name;
    const char *val_tok;
    const char *ty_tok;
    StackType ty;
    i32 iv = 0;
    u32 av = 0;
    double fv = 0.0;
    u16 cur_grp = cur_src.req_group;
    u8 cur_rank = cur_src.req_rank;
    int ex_fn;
    u16 ex_c_unit = 0;
    int ex_idx = 0;
    ConstSym *ex_cs;
    ConstSym cs;

    char val_buf[IR4_MAX_TOK];

    name = next_tok_intern();
    if (!name)
        ir4_die("expected constant name after 'const'");
    if (find_buffer_sym(name, NULL))
        ir4_die("constant name conflicts with existing global");

    val_tok = next_tok();
    if (!val_tok)
        ir4_die("expected literal value after constant name");
    if (!split_typed_lit(val_tok, val_buf, &ty_tok))
        ir4_die("expected type suffix (:i, :i32, :a, :f) on constant value");
    ty = parse_type_tok(ty_tok);
    if (ty == TY_NONE)
        ir4_die("expected type suffix (:i, :i32, :a, :f) on constant value");
    val_tok = val_buf;

    memset(&cs, 0, sizeof(ConstSym));
    cs.type = ty;
    cs.req_group = cur_grp;
    cs.req_rank = cur_rank;
    cs.is_default = (u8)is_default;

    if (ty == TY_W) {
        if (!parse_int(val_tok, &iv))
            ir4_die("expected integer literal for ':i' constant");
        if (be->word_bytes == 2 && (iv < -32768 || iv > 65535))
            ir4_die(":i constant out of 16-bit range");
        if (be->word_bytes == 3 && (iv < -8388608L || iv > 16777215L))
            ir4_die(":i constant out of 24-bit range");
        cs.w_val = iv;
    } else if (ty == TY_I32) {
        if (!parse_int(val_tok, &iv))
            ir4_die("expected integer literal for ':i32' constant");
        cs.w_val = iv;
    } else if (ty == TY_A) {
        if (!parse_addr(val_tok, &av))
            ir4_die("expected unsigned address literal for ':a' constant");
        if (be->addr_bytes == 2 && av > 0xFFFFUL)
            ir4_die(":a constant out of 16-bit range");
        if (be->addr_bytes == 3 && av > 0xFFFFFFUL)
            ir4_die(":a constant out of 24-bit range");
        cs.a_val = av;
    } else {
        if (parse_float(val_tok, &fv)) {
            cs.f_val = fv;
        } else if (parse_int(val_tok, &iv)) {
            cs.f_val = (double)iv;
        } else {
            ir4_die("expected float or integer literal for ':f' constant");
        }
    }

    ex_fn = find_fn(name);
    if (ex_fn >= 0) {
        FnSig *fn = &ir_unit.fn_sigs.data[ex_fn];
        if (FN_FLAG(fn, FN_FL_IMPORT) || !FN_FLAG(fn, FN_FL_DEFINED) ||
            FN_FLAG(fn, FN_FL_EXTERN) || fn->req_group != cur_grp)
            ir4_die("constant name conflicts with existing function");
        if (!const_matches_fn(ty, fn))
            ir4_die("override type does not match 'default' declaration");
        if (cur_rank == fn->req_rank) {
            if (is_default && FN_FLAG(fn, FN_FL_DEFAULT))
                ir4_die("duplicate 'default' declaration");
            if (!is_default && !FN_FLAG(fn, FN_FL_DEFAULT))
                ir4_die("duplicate constant definition");
        }
        if ((is_default && cur_rank == fn->req_rank) || (cur_rank > fn->req_rank))
            return;
        emit_const_fn_body(&ir_unit.fn_irs.data[ex_fn], &cs);
        if (is_default)
            FN_SET_FLAG(fn, FN_FL_DEFAULT);
        else
            FN_CLR_FLAG(fn, FN_FL_DEFAULT);
        FN_SET_FLAG(fn, FN_FL_HOT);
        fn->req_rank = cur_rank;
    }

    ex_cs = find_const_sym(name, &ex_c_unit, &ex_idx);
    if (ex_cs) {
        ConstSym *ex = ex_cs;
        if (ex_c_unit != active_unit_id || ex->req_group != cur_grp)
            ir4_die("duplicate constant definition");
        if (cur_rank == ex->req_rank) {
            if (is_default && ex->is_default)
                ir4_die("duplicate 'default' constant definition");
            if (!is_default && !ex->is_default)
                ir4_die("duplicate constant definition");
        }
        if (ex->type != ty)
            ir4_die("override type does not match 'default' constant");
        if ((is_default && cur_rank == ex->req_rank) || (cur_rank > ex->req_rank))
            return;
        cs.name_off = ex->name_off;
        *ex = cs;
        return;
    }

    cs.name_off = ir_unit_add_str(name);
    VEC_PUSH(ir_unit.consts, cs);
    register_const_sym(name, ir_unit.consts.len - 1);
}

static void add_builtin_const(const char *name, i32 val) {
    ConstSym cs;
    memset(&cs, 0, sizeof(ConstSym));
    cs.name_off = ir_unit_add_str(name);
    cs.type = TY_W;
    cs.w_val = val;
    VEC_PUSH(ir_unit.consts, cs);
    register_const_sym(intern_str(name), ir_unit.consts.len - 1);
}

static void init_frontend(FILE *in, const char *path, const Backend *target_be,
                          const char *platform) {
    int i;
    all_init_fns.len = 0;
    all_cleanup_fns.len = 0;
    pending_data_relocs.len = 0;
    lex_init(in, path);

    be = target_be;
    parse_platform_chain(platform);
    ir_unit.fn_sigs.len = 0;
    ir_unit.fn_irs.len = 0;
    ir_unit.buffers.len = 0;
    ir_unit.consts.len = 0;
    ir_unit.jtab_targets.len = 0;
    ir_spill_open();
    ir_unit.type_pool.len = 0;
    ir4_type_pool = ir_unit.type_pool.data;
    ir_unit.str_pool.len = 0;
    ir_unit_add_str("");
    ir_unit.ext_pool.len = 0;
    VEC_PUSH(ir_unit.ext_pool, 0);
    ir4_ext_pool = ir_unit.ext_pool.data;
    ir_unit.deps.len = 0;
    ir_unit.src_paths.len = 0;
    if (path)
        frontend_add_unit_src_path(path);
    sym_ht_clear(&fn_ht);
    sym_ht_clear(&buf_ht);
    sym_ht_clear(&const_ht);
    fn_refs.len = 0;
    buf_refs.len = 0;
    const_refs.len = 0;
    if (units.len > 0) {
        cb_free_unit_code(&units.data[0].cb);
        units.data[0].fwd_calls_len = 0;
    } else {
        cb_free_unit_code(&ir_unit.cb);
    }
    memset(&ir_unit.cb, 0, sizeof(ir_unit.cb));
    ir_unit.fwd_calls_len = 0;
    for (i = 1; i < units.len; i++) {
        i4o_free_unit(&units.data[i]);
    }
    units.len = 0;
    active_unit_id = 0;
    cb_set_cur_unit(0);
    add_builtin_const("size_i", (i32)be->word_bytes);
    add_builtin_const("size_a", (i32)be->addr_bytes);
    add_builtin_const("size_f", (i32)be->float_bytes);
    {
        size_t ti;
        for (ti = 0; ti < sizeof(known_targets) / sizeof(known_targets[0]); ti++) {
            const char *t = known_targets[ti].name;
            char cname[32];
            int active = (strcmp(be->name, t) == 0) || (target_in_platform_chain(t) >= 0);
            strcpy(cname, "target_");
            strcat(cname, t);
            {
                i32 cval = active ? 1 : 0;
                add_builtin_const(cname, cval);
            }
        }
    }
    ir_unit.raw_code_buf.len = 0;
    ir_unit.code_relocs.len = 0;
    ir_emit_reset();
    {
        FnSig *csig;
        int cidx = alloc_fn(&csig, NULL);
        ir_unit.cleanup_dispatch_idx = (size_t)cidx;
        csig->name_off = ir_unit_add_str("__cleanup");
        FN_SET_FLAG(csig, FN_FL_DEFINED);
        register_fn_sym(intern_str("__cleanup"), cidx);
    }

    if (be->flags & BE_FL_LIB_FP) {
        push_require_ex("fp32.ir4", REQ_LIB_ONLY);
    }
    if (be->word_bytes < 4 && !(be->flags & BE_FL_HAS_I32)) {
        push_require_ex("i32.ir4", REQ_LIB_ONLY);
    }
    push_require_ex("rt.ir4", REQ_LIB_ONLY | REQ_PLAT_ONLY | REQ_OPTIONAL);
}

static void parse_toplevel(void) {
    const char *tok;
    i32 num_val;

    while ((tok = next_tok()) != NULL) {
        if (strcmp(tok, "fn") == 0) {
            compile_fn(0, 0, 0);
        } else if (strcmp(tok, "const") == 0) {
            compile_const(0);
        } else if (strcmp(tok, "default") == 0 || tok[0] == '@') {
            int is_default = 0;
            int is_hot = 0;
            int is_pinned = 0;
            for (;;) {
                if (strcmp(tok, "default") == 0) {
                    if (is_default)
                        ir4_die("duplicate 'default' modifier");
                    is_default = 1;
                } else if (tok[0] == '@') {
                    const char *key = tok + 1;
                    const char *eq = strchr(key, '=');
                    size_t klen = eq ? (size_t)(eq - key) : strlen(key);
                    const char *val = eq ? (eq + 1) : NULL;
                    char msg[128];
                    if (klen == 0 || (eq && val[0] == '\0')) {
                        sprintf(msg, "invalid annotation '%.64s'", tok);
                        ir4_die(msg);
                    }
                    if (klen == 3 && memcmp(key, "hot", 3) == 0) {
                        if (val)
                            ir4_die("annotation '@hot' does not take a value");
                        if (is_hot)
                            ir4_die("duplicate '@hot' annotation");
                        is_hot = 1;
                    } else if (klen == 6 && memcmp(key, "pinned", 6) == 0) {
                        if (val)
                            ir4_die("annotation '@pinned' does not take a value");
                        if (is_pinned)
                            ir4_die("duplicate '@pinned' annotation");
                        is_pinned = 1;
                    } else {
                        sprintf(msg, "unknown annotation '%.64s'", tok);
                        ir4_die(msg);
                    }
                } else {
                    break;
                }
                tok = next_tok();
                if (!tok)
                    break;
            }
            if (tok && strcmp(tok, "code") == 0) {
                if (is_default)
                    ir4_die("'default' is not supported on 'code'");
                compile_code(is_hot, is_pinned);
            } else if (tok && strcmp(tok, "const") == 0) {
                if (is_hot)
                    ir4_die("'@hot' is not supported on 'const'");
                if (is_pinned)
                    ir4_die("'@pinned' is not supported on 'const'");
                compile_const(is_default);
            } else {
                if (!tok || strcmp(tok, "fn") != 0) {
                    ir4_die("expected 'fn', 'const', or 'code' after declaration modifier");
                }
                compile_fn(is_default, is_hot, is_pinned);
            }
        } else if (strcmp(tok, "code") == 0) {
            compile_code(0, 0);
        } else if (strcmp(tok, "init") == 0) {
            compile_lifecycle_fn("__init", FN_FL_INIT, &all_init_fns);
        } else if (strcmp(tok, "cleanup") == 0) {
            compile_lifecycle_fn("__cleanup", FN_FL_CLEANUP, &all_cleanup_fns);
        } else if (strcmp(tok, "fwd") == 0) {
            FnSig *sig;
            int existing;
            const char *name = next_tok_intern();
            if (!name)
                ir4_die("expected word name after 'fwd'");
            if (find_const_sym(name, NULL, NULL))
                ir4_die("forward declaration conflicts with existing constant");
            existing = find_fn(name);
            if (existing >= 0) {
                FnSig tmp_sig;
                size_t tp_mark = ir_unit.type_pool.len;
                memset(&tmp_sig, 0, sizeof(FnSig));
                tok = next_tok();
                if (!tok || strcmp(tok, "(") != 0)
                    ir4_die("expected '(' after 'fwd' name");
                parse_sig_body(&tmp_sig, NULL, 0);
                if (!sigs_match(&ir_unit.fn_sigs.data[existing], &tmp_sig))
                    ir4_die("duplicate 'fwd' declaration");
                ir_unit.type_pool.len = tp_mark;
            } else {
                (void)alloc_fn(&sig, NULL);
                sig->name_off = ir_unit_add_str(name);
                tok = next_tok();
                if (!tok || strcmp(tok, "(") != 0)
                    ir4_die("expected '(' after 'fwd' name");
                parse_sig_body(sig, NULL, 0);
            }
        } else if (strcmp(tok, "extern") == 0) {
            FnSig ex_sig;
            const char *name;
            int existing;
            u16 cur_grp = cur_src.req_group;
            u8 cur_rank = cur_src.req_rank;
            name = next_tok_intern();
            if (!name)
                ir4_die("expected word name after 'extern'");
            if (find_const_sym(name, NULL, NULL))
                ir4_die("extern conflicts with existing constant");
            memset(&ex_sig, 0, sizeof(FnSig));
            FN_SET_FLAG(&ex_sig, FN_FL_EXTERN | FN_FL_DEFINED);
            ex_sig.req_group = cur_grp;
            ex_sig.req_rank = cur_rank;
            tok = next_tok();
            if (!tok)
                ir4_die("expected address or '(' after extern name");
            if (tok[0] == '(' && tok[1] == '\0') {
                FN_CLR_FLAG(&ex_sig, FN_FL_HAS_ADDR);
            } else if (parse_int(tok, &num_val)) {
                if (num_val < 0 || num_val > 0xFFFF)
                    ir4_die("invalid extern address");
                ex_sig.addr = (u16)num_val;
                FN_SET_FLAG(&ex_sig, FN_FL_HAS_ADDR);
                tok = next_tok();
                if (!tok || strcmp(tok, "(") != 0) {
                    ir4_die("expected '(' after extern address");
                }
            } else {
                ir4_die("expected address or '(' after extern name");
            }
            parse_sig_body(&ex_sig, NULL, 0);
            if (ex_sig.out_cnt > 1)
                ir4_die("extern supports at most 1 return value");
            existing = find_fn(name);
            if (existing >= 0) {
                FnSig *ex = &ir_unit.fn_sigs.data[existing];
                if (FN_FLAG(ex, FN_FL_IMPORT)) {
                    ir4_die("duplicate function definition");
                }
                if (!FN_FLAG(ex, FN_FL_DEFINED)) {
                    if (!sigs_match(&ex_sig, ex))
                        ir4_die("extern signature does not match 'fwd' declaration");
                    ex_sig.name_off = ex->name_off;
                    *ex = ex_sig;
                    register_fn_sym(name, existing);
                } else if (cur_grp != 0 && ex->req_group == cur_grp && cur_rank != ex->req_rank) {
                    if (!sigs_match(&ex_sig, ex))
                        ir4_die("override extern signature does not match");
                    if (cur_rank <= ex->req_rank) {
                        ex_sig.name_off = ex->name_off;
                        *ex = ex_sig;
                    }
                } else {
                    ir4_die("duplicate function definition");
                }
            } else {
                FnSig *sig;
                int fidx = alloc_fn(&sig, NULL);
                *sig = ex_sig;
                sig->name_off = ir_unit_add_str(name);
                register_fn_sym(name, fidx);
            }
        } else if (strcmp(tok, "require") == 0) {
            push_require(read_require_path());
        } else if (strcmp(tok, "include") == 0) {
            push_include(read_require_path());
        } else if (strcmp(tok, "data") == 0) {
            compile_data();
        } else if (strcmp(tok, "var") == 0) {
            const char *name = next_tok_intern();
            StackType ty;
            BufferSym bs;
            if (!name) {
                ir4_die("expected var name after 'var'");
            }
            if (find_buffer_sym(name, NULL)) {
                ir4_die("duplicate global/data name");
            }
            bs.name_off = ir_unit_add_str(name);
            tok = next_tok();
            if (!tok) {
                ir4_die("expected type (:i, :a, :f) or ':bytes' after var name");
            }
            if (strcmp(tok, ":bytes") == 0) {
                long max_bytes = (be->addr_bytes <= 2) ? 0xFFFFL : 0xFFFFFFL;
                tok = next_tok();
                if (!tok || !parse_int(tok, &num_val) || num_val <= 0 || num_val > max_bytes) {
                    ir4_die("invalid byte count after ':bytes'");
                }
                bs.offset = cb_alloc_bss((size_t)num_val, be->word_bytes);
                bs.type = TY_NONE;
                bs.is_bss = 1;
            } else {
                size_t sz;
                ty = parse_type_tok(tok);
                if (ty == TY_NONE) {
                    ir4_die("expected ':i', ':a', ':f', or ':bytes' after var name");
                }
                sz = global_type_bytes(ty);
                bs.offset = cb_alloc_bss(sz, (u8)sz);
                bs.type = ty;
                bs.is_bss = 1;
            }
            VEC_PUSH(ir_unit.buffers, bs);
            register_buf_sym(name, ir_unit.buffers.len - 1);
        } else {
            ir4_die("expected top-level 'fn', 'var', 'data', 'extern', or 'require'");
        }
    }
}

static void purge_pass1_tables(void) {
    sym_ht_free(&const_ht);
    sym_ht_free(&buf_ht);
    free(const_refs.data);
    const_refs.data = NULL;
    const_refs.len = 0;
    const_refs.cap = 0;
    free(buf_refs.data);
    buf_refs.data = NULL;
    buf_refs.len = 0;
    buf_refs.cap = 0;

    free_local_names();
    free(local_names.data);
    local_names.data = NULL;
    local_names.cap = 0;
    free(locals.data);
    locals.data = NULL;
    locals.len = 0;
    locals.cap = 0;

    free(cur_ir.data);
    cur_ir.data = NULL;
    cur_ir.len = 0;
    cur_ir.cap = 0;

    free(sig_in_buf.data);
    sig_in_buf.data = NULL;
    sig_in_buf.len = 0;
    sig_in_buf.cap = 0;
    free(sig_out_buf.data);
    sig_out_buf.data = NULL;
    sig_out_buf.len = 0;
    sig_out_buf.cap = 0;
    free(sig_in_regs.data);
    sig_in_regs.data = NULL;
    sig_in_regs.len = 0;
    sig_in_regs.cap = 0;
    free(cur_outs.data);
    cur_outs.data = NULL;
    cur_outs.len = 0;
    cur_outs.cap = 0;
    free(tstack.data);
    tstack.data = NULL;
    tstack.len = 0;
    tstack.cap = 0;
    free(blocks.data);
    blocks.data = NULL;
    blocks.len = 0;
    blocks.cap = 0;
    free(cur_bytes_copies.data);
    cur_bytes_copies.data = NULL;
    cur_bytes_copies.len = 0;
    cur_bytes_copies.cap = 0;
    free(pending_data_relocs.data);
    pending_data_relocs.data = NULL;
    pending_data_relocs.len = 0;
    pending_data_relocs.cap = 0;

    lex_cleanup();
}

static int i4o_path_in_use(u16 uid, const char *path) {
    int i;
    for (i = 0; i < units.len; i++) {
        if (i != (int)uid && units.data[i].cb.code_path &&
            strcmp(units.data[i].cb.code_path, path) == 0) {
            return 1;
        }
    }
    return 0;
}

static int ext4_eq_ci(const char *p, const char *ext4) {
    int i;
    for (i = 0; i < 4; i++) {
        unsigned char a = (unsigned char)p[i];
        unsigned char b = (unsigned char)ext4[i];
        if (a >= 'A' && a <= 'Z')
            a = (unsigned char)(a + ('a' - 'A'));
        if (a != b)
            return 0;
    }
    return 1;
}

static void build_unit_i4o_path(const char *root_path, int suffix_uid, char *out) {
    char stem[128];
    const char *base, *sep;
    size_t slen, i;
    if (!root_path || !root_path[0])
        root_path = "unit";
    sep = last_path_sep(root_path);
    base = sep ? (sep + 1) : root_path;
    slen = strlen(base);
    if (slen > 4 && (ext4_eq_ci(base + slen - 4, ".ir4") ||
                     ext4_eq_ci(base + slen - 4, ".i4g")))
        slen -= 4;
    if (slen == 0) {
        base = "unit";
        slen = 4;
    }
    if (slen >= sizeof(stem))
        slen = sizeof(stem) - 1;
    for (i = 0; i < slen; i++)
        stem[i] = (base[i] == '.') ? '_' : base[i];
    stem[slen] = '\0';

    {
        size_t dlen = strlen(obj_dir_buf);
        const char *join = "";
        if (dlen > 0 && obj_dir_buf[dlen - 1] != '/' && obj_dir_buf[dlen - 1] != '\\' &&
            obj_dir_buf[dlen - 1] != ':') {
            join = "/";
        }
        if (suffix_uid >= 0) {
            if (dlen > 0)
                sprintf(out, "%.500s%s%.110s_%u.i4o", obj_dir_buf, join, stem,
                        (unsigned)suffix_uid);
            else
                sprintf(out, "%.110s_%u.i4o", stem, (unsigned)suffix_uid);
        } else {
            if (dlen > 0)
                sprintf(out, "%.500s%s%.120s.i4o", obj_dir_buf, join, stem);
            else
                sprintf(out, "%.120s.i4o", stem);
        }
    }
}

static void init_i4o_header(I4oHeader *hdr, u32 code_len, u16 self_uid) {
    u32 opt = ir4_get_opt_mask();
    u32 h = obj_cfg_hash;
    h = ir4_hash_u8(h, (u8)(opt & 0xFFU));
    h = ir4_hash_u8(h, (u8)((opt >> 8) & 0xFFU));
    h = ir4_hash_u8(h, (u8)((opt >> 16) & 0xFFU));
    h = ir4_hash_u8(h, (u8)((opt >> 24) & 0xFFU));
    hdr->flags = h;
    hdr->base_addr = (u32)obj_base_addr;
    hdr->code_len = code_len;
    hdr->self_uid = self_uid;
    hdr->target_name = be ? be->name : "";
    hdr->platform_name = platform_name ? platform_name : "";
}

static char cur_i4o_path[640];

static void begin_unit_i4o(u16 uid, I4oWriter *w, I4oHeader *hdr) {
    const char *root_path = "unit";
    size_t i;
    int suffix = (int)uid;
    I4oSrcStat *stats = NULL;
    I4oDep *deps = NULL;
    size_t nstats = ir_unit.src_paths.len;
    size_t ndeps = ir_unit.deps.len;
    I4oStatus st;

    if (nstats > 0)
        root_path = (const char *)(ir_unit.str_pool.data + ir_unit.src_paths.data[0]);
    build_unit_i4o_path(root_path, -1, cur_i4o_path);
    while (i4o_path_in_use(uid, cur_i4o_path)) {
        build_unit_i4o_path(root_path, suffix, cur_i4o_path);
        suffix++;
    }

    if (nstats > 0) {
        I4oSrcStat *st_p;
        const u32 *sp_off;
        stats = (I4oSrcStat *)calloc(nstats, sizeof(I4oSrcStat));
        if (!stats)
            ir4_die("out of memory");
        st_p = stats;
        sp_off = ir_unit.src_paths.data;
        for (i = nstats; i > 0; i--, st_p++, sp_off++) {
            const char *sp = (const char *)(ir_unit.str_pool.data + *sp_off);
            st_p->path = sp;
            if (i4o_stat_file(sp, &st_p->file_size, &st_p->mtime_lo, &st_p->mtime_hi) != 0) {
                st_p->file_size = 0;
                st_p->mtime_lo = 0;
                st_p->mtime_hi = 0;
            }
        }
    }
    if (ndeps > 0) {
        I4oDep *dp;
        const u16 *du_p;
        deps = (I4oDep *)calloc(ndeps, sizeof(I4oDep));
        if (!deps) {
            free(stats);
            ir4_die("out of memory");
        }
        dp = deps;
        du_p = ir_unit.deps.data;
        for (i = ndeps; i > 0; i--, dp++, du_p++) {
            u16 duid = *du_p;
            const IrUnit *du = unit_ptr(duid);
            dp->saved_uid = duid;
            dp->iface_hash = du->iface_hash;
            dp->path = (du->src_paths.len > 0)
                           ? (char *)(du->str_pool.data + du->src_paths.data[0])
                           : (char *)"";
        }
    }

    init_i4o_header(hdr, 0, uid);
    st = i4o_begin_write(w, cur_i4o_path, hdr, &ir_unit, stats, nstats, deps, ndeps);
    free(deps);
    free(stats);
    if (st != I4O_OK)
        ir4_die("cannot open .i4o output file");
}

static void finish_unit_i4o(I4oWriter *w, I4oHeader *hdr) {
    size_t plen;
    hdr->code_len = (u32)ir_unit.cb.code_len;
    ir_unit.iface_hash = i4o_compute_iface_hash(&ir_unit);
    if (i4o_end_write(w, hdr, &ir_unit) != I4O_OK)
        ir4_die("failed writing .i4o output file");

    plen = strlen(cur_i4o_path) + 1;
    ir_unit.cb.code_path = (char *)malloc(plen);
    if (!ir_unit.cb.code_path)
        ir4_die("out of memory");
    memcpy(ir_unit.cb.code_path, cur_i4o_path, plen);
    ir_unit.cb.code_file_off = w->code_off;
    ir_unit.cb.data_file_off = w->data_off;
    ir_unit.cb.secs_file_off = w->secs_off;
    free(ir_unit.cb.code);
    ir_unit.cb.code = NULL;
    free(ir_unit.cb.relocs);
    ir_unit.cb.relocs = NULL;
    free(ir_unit.cb.ext_names);
    ir_unit.cb.ext_names = NULL;
    free(ir_unit.cb.init_data);
    ir_unit.cb.init_data = NULL;
    free(ir_unit.cb.data_init_relocs);
    ir_unit.cb.data_init_relocs = NULL;
    free(ir_unit.cb.secs);
    ir_unit.cb.secs = NULL;
}

static void remap_loaded_unit(IrUnit *u, const u16 *remap, size_t remap_len) {
    size_t rem;
    int irem;
    {
        u16 *dp = u->deps.data;
        for (irem = u->deps.len; irem > 0; irem--, dp++) {
            if (*dp < remap_len)
                *dp = remap[*dp];
        }
    }
    {
        FnSig *s = u->fn_sigs.data;
        for (irem = u->fn_sigs.len; irem > 0; irem--, s++) {
            if (FN_FLAG(s, FN_FL_IMPORT) && s->import_unit < remap_len)
                s->import_unit = remap[s->import_unit];
        }
    }
    if ((u->cb.relocs_len > 0 || u->fwd_calls_len > 0 || u->cb.data_init_relocs_len > 0) &&
        !u->cb.unit_remap) {
        u->cb.unit_remap = (u16 *)malloc(remap_len * sizeof(u16));
        if (!u->cb.unit_remap)
            ir4_die("out of memory");
        memcpy(u->cb.unit_remap, remap, remap_len * sizeof(u16));
        u->cb.unit_remap_len = remap_len;
    }
    if (u->cb.relocs) {
        CbReloc *r = u->cb.relocs;
        for (rem = u->cb.relocs_len; rem > 0; rem--, r++) {
            if (r->kind == CB_REL_DATA && r->u.data.target_unit < remap_len)
                r->u.data.target_unit = remap[r->u.data.target_unit];
        }
    }
    if (u->cb.data_init_relocs) {
        CbDataInitReloc *dr = u->cb.data_init_relocs;
        for (rem = u->cb.data_init_relocs_len; rem > 0; rem--, dr++) {
            if (dr->target_unit < remap_len)
                dr->target_unit = remap[dr->target_unit];
        }
    }
}

static void register_loaded_unit_syms(u16 uid, const IrUnit *u) {
    u16 saved_active = active_unit_id;
    int i;
    const FnSig *s;
    const BufferSym *b;
    const ConstSym *c;
    ensure_units_vec();
    units.data[saved_active] = ir_unit;
    active_unit_id = uid;
    s = u->fn_sigs.data;
    for (i = 0; i < u->fn_sigs.len; i++, s++) {
        const char *nm;
        if (FN_FLAG(s, FN_FL_INIT)) {
            UnitFnRef *r = VEC_ADD(all_init_fns);
            r->unit_id = uid;
            r->fn_idx = (u32)i;
        }
        if (FN_FLAG(s, FN_FL_CLEANUP)) {
            UnitFnRef *r = VEC_ADD(all_cleanup_fns);
            r->unit_id = uid;
            r->fn_idx = (u32)i;
        }
        if (FN_FLAG(s, FN_FL_IMPORT) || !FN_FLAG(s, FN_FL_DEFINED) || !s->name_off)
            continue;
        nm = intern_str((const char *)(u->str_pool.data + s->name_off));
        if (FN_FLAG(s, FN_FL_DEFAULT)) {
            int prev = sym_ht_find(&fn_ht, nm);
            if (prev >= 0) {
                SymRef pr = fn_refs.data[prev];
                const FnSig *ps = &unit_ptr(pr.unit_id)->fn_sigs.data[pr.idx];
                if (!FN_FLAG(ps, FN_FL_DEFAULT))
                    continue;
            }
        }
        register_fn_sym(nm, i);
    }
    b = u->buffers.data;
    for (i = 0; i < u->buffers.len; i++, b++) {
        if (b->name_off) {
            const char *nm = intern_str((const char *)(u->str_pool.data + b->name_off));
            register_buf_sym(nm, i);
        }
    }
    c = u->consts.data;
    for (i = 0; i < u->consts.len; i++, c++) {
        if (c->name_off) {
            const char *nm = intern_str((const char *)(u->str_pool.data + c->name_off));
            if (c->is_default) {
                const ConstSym *prev = find_const_sym(nm, NULL, NULL);
                if (prev && !prev->is_default)
                    continue;
            }
            register_const_sym(nm, i);
        }
    }
    active_unit_id = saved_active;
}

typedef struct {
    u16 uid;
    IrUnit ir;
} StagedUnit;

VEC_OF(StagedVec, StagedUnit);

static int find_staged_unit(const StagedVec *staged, const char *path, u16 *uid_out,
                            u32 *hash_out) {
    int i, j;
    const StagedUnit *su;
    if (!path)
        return 0;
    su = staged->data;
    for (i = staged->len; i > 0; i--, su++) {
        const IrUnit *u = &su->ir;
        const u32 *sp_off = u->src_paths.data;
        for (j = u->src_paths.len; j > 0; j--, sp_off++) {
            const char *sp = (const char *)(u->str_pool.data + *sp_off);
            if (strcmp(sp, path) == 0) {
                *uid_out = su->uid;
                *hash_out = u->iface_hash;
                return 1;
            }
        }
    }
    return 0;
}

static int stage_cached_unit_depth(const char *root_path, u16 *uid_out, u32 *hash_out,
                                   StagedVec *staged, U16Vec *post_order, int depth) {
    char i4o_path[640];
    I4oHeader expected;
    IrUnit loaded;
    long code_off = -1;
    u16 saved_uid = 0, new_uid, max_uid;
    I4oDep *deps = NULL;
    size_t ndeps = 0, plen;
    int i, st_idx;
    u16 *remap = NULL;
    int need_remap = 0;

    if (obj_rebuild || !root_path || depth > 64)
        return 0;

    build_unit_i4o_path(root_path, -1, i4o_path);
    init_i4o_header(&expected, 0, 0);

    if (i4o_read(i4o_path, &expected, root_path, 1, &loaded, &code_off, &saved_uid, &deps,
                 &ndeps) != I4O_OK ||
        loaded.iface_hash == 0) {
        i4o_free_deps(deps, ndeps);
        i4o_free_unit(&loaded);
        return 0;
    }

    max_uid = saved_uid;
    {
        const I4oDep *dp = deps;
        for (i = (int)ndeps; i > 0; i--, dp++) {
            if (dp->saved_uid > max_uid)
                max_uid = dp->saved_uid;
        }
    }
    remap = (u16 *)calloc((size_t)max_uid + 1, sizeof(u16));
    if (!remap) {
        i4o_free_deps(deps, ndeps);
        i4o_free_unit(&loaded);
        return 0;
    }

    plen = strlen(i4o_path) + 1;
    loaded.cb.code_path = (char *)malloc(plen);
    if (!loaded.cb.code_path) {
        free(remap);
        i4o_free_deps(deps, ndeps);
        i4o_free_unit(&loaded);
        return 0;
    }
    memcpy(loaded.cb.code_path, i4o_path, plen);
    loaded.cb.code_file_off = code_off;

    /* Reserve pre-order UID before recursing into dependencies so cached loads
     * assign the exact same unit IDs as a fresh parse from source. */
    new_uid = lex_alloc_unit_id();
    st_idx = staged->len;
    {
        StagedUnit *su = VEC_ADD(*staged);
        su->uid = new_uid;
        su->ir = loaded;
    }

    {
        const I4oDep *dp = deps;
        for (i = (int)ndeps; i > 0; i--, dp++) {
            u16 cur_dep = 0;
            u32 cur_hash = 0;
            if (dp->saved_uid == 0 || dp->iface_hash == 0) {
                free(remap);
                i4o_free_deps(deps, ndeps);
                return 0;
            }
            cur_dep = lex_find_seen_group(dp->path);
            if (cur_dep != 0) {
                cur_hash = unit_ptr(cur_dep)->iface_hash;
            } else if (!find_staged_unit(staged, dp->path, &cur_dep, &cur_hash)) {
                if (!stage_cached_unit_depth(dp->path, &cur_dep, &cur_hash, staged, post_order,
                                             depth + 1)) {
                    free(remap);
                    i4o_free_deps(deps, ndeps);
                    return 0;
                }
            }
            if (cur_hash != dp->iface_hash) {
                free(remap);
                i4o_free_deps(deps, ndeps);
                return 0;
            }
            remap[dp->saved_uid] = cur_dep;
            if (cur_dep != dp->saved_uid)
                need_remap = 1;
        }
    }

    if (new_uid != saved_uid)
        need_remap = 1;
    remap[saved_uid] = new_uid;
    if (need_remap)
        remap_loaded_unit(&staged->data[st_idx].ir, remap, (size_t)max_uid + 1);
    free(remap);
    i4o_free_deps(deps, ndeps);

    VEC_PUSH(*post_order, (u16)st_idx);
    if (uid_out)
        *uid_out = new_uid;
    if (hash_out)
        *hash_out = staged->data[st_idx].ir.iface_hash;
    return 1;
}

int frontend_try_load_cached_unit(const char *root_path, u16 *uid_out) {
    StagedVec staged;
    U16Vec post_order;
    u16 saved_next_uid = lex_get_next_unit_id();
    u16 out_uid = 0;
    u32 out_hash = 0;
    size_t i, j;

    staged.data = NULL;
    staged.len = 0;
    staged.cap = 0;
    post_order.data = NULL;
    post_order.len = 0;
    post_order.cap = 0;

    if (!stage_cached_unit_depth(root_path, &out_uid, &out_hash, &staged, &post_order, 0)) {
        StagedUnit *su = staged.data;
        for (i = staged.len; i > 0; i--, su++)
            i4o_free_unit(&su->ir);
        free(staged.data);
        free(post_order.data);
        lex_set_next_unit_id(saved_next_uid);
        return 0;
    }

    ensure_units_vec();
    {
        const StagedUnit *su = staged.data;
        for (i = staged.len; i > 0; i--, su++) {
            u16 uid = su->uid;
            IrUnit *dst_u;
            const u32 *sp_off;
            while (units.len <= (int)uid) {
                IrUnit *nu = VEC_ADD(units);
                memset(nu, 0, sizeof(*nu));
            }
            dst_u = &units.data[uid];
            *dst_u = su->ir;
            sp_off = dst_u->src_paths.data;
            for (j = dst_u->src_paths.len; j > 0; j--, sp_off++) {
                const char *sp = (const char *)(dst_u->str_pool.data + *sp_off);
                lex_mark_seen_file(sp, uid);
            }
        }
    }
    {
        const u16 *po = post_order.data;
        for (i = post_order.len; i > 0; i--, po++) {
            u16 uid = staged.data[*po].uid;
            register_loaded_unit_syms(uid, &units.data[uid]);
        }
    }

    free(staged.data);
    free(post_order.data);
    if (uid_out)
        *uid_out = out_uid;
    return 1;
}

static void resolve_pending_data_relocs(u16 uid) {
    int i, keep = 0;
    const char *saved_path;
    u32 saved_line;
    if (pending_data_relocs.len == 0)
        return;
    saved_path = cur_src.path;
    saved_line = cur_src.line_num;
    for (i = 0; i < pending_data_relocs.len; i++) {
        PendingDataReloc e = pending_data_relocs.data[i];
        u16 bunit = 0;
        const BufferSym *bs;
        if (e.unit_id != uid) {
            pending_data_relocs.data[keep++] = e;
            continue;
        }
        cur_src.path = e.path;
        cur_src.line_num = e.line;
        bs = find_buffer_sym(e.sym, &bunit);
        if (bs) {
            cb_add_data_init_reloc_ex(e.patch_off, bs->offset, bunit,
                                      bs->is_bss ? CB_DATA_BSS : CB_DATA_INIT,
                                      be->addr_bytes, false);
        } else {
            int idx;
            FnSig *fs;
            if (find_const_sym(e.sym, NULL, NULL))
                ir4_die("cannot take address of 'const'");
            idx = find_fn(e.sym);
            if (idx < 0)
                ir4_die("unknown variable or function in '&' inside 'data'");
            fs = &ir_unit.fn_sigs.data[idx];
            if (FN_FLAG(fs, FN_FL_EXTERN))
                ir4_die("cannot take address of 'extern' function in 'data'");
            cb_add_data_init_reloc_ex(e.patch_off, (size_t)idx, active_unit_id,
                                      CB_DATA_INIT, be->addr_bytes, true);
            FN_SET_FLAG(fs, FN_FL_ADDR_TAKEN);
            if (FN_FLAG(fs, FN_FL_IMPORT))
                FN_SET_FLAG(&unit_ptr(fs->import_unit)->fn_sigs.data[fs->import_idx],
                            FN_FL_ADDR_TAKEN);
        }
    }
    pending_data_relocs.len = keep;
    cur_src.path = saved_path;
    cur_src.line_num = saved_line;
}

void frontend_finish_unit(u16 uid) {
    u16 saved_uid = active_unit_id;
    IrUnit *u;
    I4oWriter i4o_w;
    I4oHeader i4o_hdr;
    ensure_units_vec();
    if (units.len == 1 && active_unit_id == 0)
        saved_uid = 0;
    units.data[saved_uid] = ir_unit;
    ir_unit = units.data[uid];
    active_unit_id = uid;
    cb_set_cur_unit(uid);
    refresh_ir4_pools();

    resolve_pending_data_relocs(uid);

    begin_unit_i4o(uid, &i4o_w, &i4o_hdr);
    emit_unit(uid, units.data, units.len, i4o_w.fp);
    finish_unit_i4o(&i4o_w, &i4o_hdr);

    u = &ir_unit;
    free(u->fn_irs.data);
    u->fn_irs.data = NULL;
    u->fn_irs.len = 0;
    u->fn_irs.cap = 0;
    free(u->jtab_targets.data);
    u->jtab_targets.data = NULL;
    u->jtab_targets.len = 0;
    u->jtab_targets.cap = 0;
    free(u->raw_code_buf.data);
    u->raw_code_buf.data = NULL;
    u->raw_code_buf.len = 0;
    u->raw_code_buf.cap = 0;
    free(u->code_relocs.data);
    u->code_relocs.data = NULL;
    u->code_relocs.len = 0;
    u->code_relocs.cap = 0;

    units.data[uid] = ir_unit;
    ir_unit = units.data[saved_uid];
    active_unit_id = saved_uid;
    cb_set_cur_unit(saved_uid);
    refresh_ir4_pools();
}

static int finalize_unit0_entry(void) {
    int main_idx = find_fn(intern_find("main"));
    int k;

    /* Synthesize `__cleanup` dispatcher body in unit 0 */
    cur_ir.len = 0;
    for (k = all_cleanup_fns.len; k > 0; k--) {
        UnitFnRef ref = all_cleanup_fns.data[k - 1];
        int fn_idx = (ref.unit_id == 0) ? (int)ref.fn_idx
                                        : import_fn_sig(ref.unit_id, ref.fn_idx);
        IrInstr *cins = emit_build_ir(IR_CALL, &cur_ir);
        cins->u.fn_idx = fn_idx;
    }
    emit_build_ir(IR_FN_END, &cur_ir);
    fn_ir_commit(&ir_unit.fn_irs.data[ir_unit.cleanup_dispatch_idx], &cur_ir, NULL);

    if (main_idx >= 0 && (all_init_fns.len > 0 || all_cleanup_fns.len > 0)) {
        int wrap_idx;
        FnSig *wsig;
        FnIR *ww;
        IrInstr *ins;
        ir_unit.fn_sigs.data[main_idx].name_off = ir_unit_add_str("__main_body");
        register_fn_sym(intern_str("__main_body"), main_idx);
        wrap_idx = alloc_fn(&wsig, &ww);
        wsig->name_off = ir_unit_add_str("main");
        FN_SET_FLAG(wsig, FN_FL_DEFINED);
        register_fn_sym(intern_str("main"), wrap_idx);
        {
            FnSig *msig = &ir_unit.fn_sigs.data[main_idx];
            fn_sig_set_types(wsig, msig->in_cnt ? FN_TYPES_PTR(msig) : NULL, msig->in_cnt,
                             msig->out_cnt ? (FN_TYPES_PTR(msig) + msig->in_cnt) : NULL,
                             msig->out_cnt);
        }
        cur_ir.len = 0;
        for (k = 0; k < all_init_fns.len; k++) {
            UnitFnRef ref = all_init_fns.data[k];
            int fn_idx = (ref.unit_id == 0) ? (int)ref.fn_idx
                                            : import_fn_sig(ref.unit_id, ref.fn_idx);
            ins = emit_build_ir(IR_CALL, &cur_ir);
            ins->u.fn_idx = fn_idx;
        }
        ins = emit_build_ir(IR_CALL, &cur_ir);
        ins->u.fn_idx = main_idx;
        if (all_cleanup_fns.len > 0) {
            ins = emit_build_ir(IR_CALL, &cur_ir);
            ins->u.fn_idx = (int)ir_unit.cleanup_dispatch_idx;
        }
        emit_build_ir(IR_FN_END, &cur_ir);
        fn_ir_commit(&ir_unit.fn_irs.data[wrap_idx], &cur_ir, NULL);
        main_idx = wrap_idx;
    }
    return main_idx;
}

void ir4_compile_stream(FILE *in, const char *path, const Backend *target_be,
                        const char *platform) {
    int main_idx;
    cb_save_prefix();
    init_frontend(in, path, target_be, platform);
    parse_toplevel();
    resolve_pending_data_relocs(0);
    main_idx = finalize_unit0_entry();
    purge_pass1_tables();
    sym_ht_free(&fn_ht);
    free(fn_refs.data);
    fn_refs.data = NULL;
    fn_refs.len = 0;
    fn_refs.cap = 0;
    if (units.len == 0) {
        IrUnit *u0 = VEC_ADD(units);
        *u0 = ir_unit;
        active_unit_id = 0;
    }
    intern_drop_table();
    frontend_finish_unit(0);
    ir_spill_close();
    link_program(units.data, units.len, main_idx);
    memset(&ir_unit.cb, 0, sizeof(ir_unit.cb));
    ir_unit.fwd_calls_len = 0;
}
