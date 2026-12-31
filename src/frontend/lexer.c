/* lexer.c - Tokenizer, #line directives, and require resolution */
#include "internal.h"
#include "codebuf.h"
#include "path.h"

typedef struct {
    const char *path;
    u16 req_group;
} SeenFile;

VEC_OF(SeenFileVec, SeenFile);

static u16 next_req_group = 1;
static StrVec extra_lib_roots;
static SeenFileVec seen_files;
static char tok_buf[IR4_MAX_TOK];
static int tok_len = 0;

int lex_tok_len(void) { return tok_len; }

#define IS_SPACE(c) ((unsigned int)(c) <= ' ')

#define ASM_HASH_INIT 5381UL

static int code_asm_active = 0;
static int code_asm_seen = 0;
static int check_asm_hash = 1;
static int last_tok_ended_line = 0;
static u32 code_asm_hash = ASM_HASH_INIT;
static u32 code_tok_hash = ASM_HASH_INIT;

void ir4_set_asm_check(int enable) { check_asm_hash = enable ? 1 : 0; }

static u32 asm_hash_trimmed_line(u32 h, const char *s, int len) {
    int a = 0;
    int b = len;
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r'))
        a++;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r'))
        b--;
    if (b > a)
        h = ir4_hash_bytes(h, s + a, (size_t)(b - a));
    return ir4_hash_u8(h, (u8)'\n');
}

void ir4_add_lib_root(const char *path) {
    if (!path || path[0] == '\0')
        return;
    VEC_PUSH(extra_lib_roots, path);
}

/* Live terminal progress (\r status lines) enabled via --progress. */
static int ir4_progress = 0;
static int status_len = 0;

void ir4_set_progress(int enable) {
    ir4_progress = enable;
}

static const char *short_path(const char *path) {
    const char *p = path;
    const char *last = path;
    if (!path)
        return "";
    while (*p) {
        if (*p == '/' || *p == '\\')
            last = p + 1;
        p++;
    }
    return last;
}

void ir4_status(const char *msg) {
    int n;
    int i;
    if (!ir4_progress)
        return;
    n = (int)strlen(msg) + 2;
    fprintf(stdout, "\r  %s", msg);
    for (i = n; i < status_len; i++)
        fputc(' ', stdout);
    fflush(stdout);
    status_len = n;
}

void ir4_status_file(const char *prefix, const char *path, u32 line_num) {
    char buf[72];
    const char *sp;
    if (!ir4_progress)
        return;
    sp = short_path(path);
    if (line_num > 0)
        sprintf(buf, "%s %.40s:%lu", prefix, sp, (unsigned long)line_num);
    else
        sprintf(buf, "%s %.48s...", prefix, sp);
    ir4_status(buf);
}

void ir4_status_prog(const char *prefix, int done, int total) {
    char buf[72];
    if (!ir4_progress)
        return;
    sprintf(buf, "%s (%d/%d)...", prefix, done, total);
    ir4_status(buf);
}

void ir4_status_clear(void) {
    int i;
    if (status_len > 0) {
        fputc('\r', stdout);
        for (i = 0; i < status_len; i++)
            fputc(' ', stdout);
        fputc('\r', stdout);
        fflush(stdout);
        status_len = 0;
    }
}

static void bump_line(void) {
    cur_src.line_num++;
    if ((cur_src.line_num & 63) == 0)
        ir4_status_file("Parsing", cur_src.path, cur_src.line_num);
}

static void free_src_stack(void) {
    if (cur_src.path != NULL) {
        if (cur_src.fp && cur_src.fp != stdin)
            fclose(cur_src.fp);
        while (cur_src.prev != NULL) {
            SrcFile *sf = cur_src.prev;
            cur_src.prev = sf->prev;
            if (sf->fp && sf->fp != stdin)
                fclose(sf->fp);
            free(sf);
        }
        cur_src.fp = NULL;
        cur_src.path = NULL;
    }
}

static const char *errfile_path = NULL;

void ir4_set_errfile(const char *path) {
    errfile_path = path;
}

void ir4_write_errfile(const char *msg) {
    FILE *ef;
    if (!errfile_path || !errfile_path[0])
        return;
    ef = fopen(errfile_path, "w");
    if (!ef)
        return;
    if (cur_src.path != NULL) {
        fprintf(ef, "*** Error at %s(%lu,1): %s\n", cur_src.path,
                (unsigned long)cur_src.line_num, msg);
    } else {
        fprintf(ef, "*** Error: %s\n", msg);
    }
    fclose(ef);
}

void ir4_die(const char *msg) {
    ir4_status_clear();
    ir4_write_errfile(msg);
    if (cur_src.path != NULL) {
        fprintf(stderr, "%s:%lu: error: ir4c: %s\n", cur_src.path,
                (unsigned long)cur_src.line_num, msg);
        free_src_stack();
    } else {
        fprintf(stderr, "error: ir4c: %s\n", msg);
    }
    cb_cleanup();
    exit(1);
}

void lex_init(FILE *in, const char *path) {
    const char *root_path = intern_str((path != NULL) ? path : "<stdin>");

    free_src_stack();
    cur_src.prev = NULL;
    cur_src.fp = in;
    cur_src.path = root_path;
    cur_src.line_num = 1;
    cur_src.hdr_asm_hash = ASM_HASH_INIT;
    cur_src.req_group = 0;
    cur_src.req_rank = 0;
    cur_src.can_reopen = 0;
    cur_src.buf_pos = 2;
    cur_src.buf_len = 2;
    next_req_group = 1;
    code_asm_active = 0;
    code_asm_seen = 0;
    last_tok_ended_line = 0;

    seen_files.len = 0;
    {
        SeenFile sf;
        sf.path = root_path;
        sf.req_group = 0;
        VEC_PUSH(seen_files, sf);
    }
    ir4_status_file("Parsing", root_path, 0);
}

void lex_cleanup(void) {
    free_src_stack();
    free(seen_files.data);
    seen_files.data = NULL;
    seen_files.len = 0;
    seen_files.cap = 0;
}

StackType parse_type_tok(const char *tok) {
    if (*tok != ':')
        return TY_NONE;
    if (strcmp(tok, ":i") == 0)
        return TY_W;
    if (strcmp(tok, ":a") == 0)
        return TY_A;
    if (strcmp(tok, ":f") == 0)
        return TY_F;
    if (strcmp(tok, ":i32") == 0)
        return TY_I32;
    return TY_NONE;
}

int cur_src_getc(void) {
    if (cur_src.buf_pos >= cur_src.buf_len) {
        int n;
        if (!cur_src.fp) {
            if (!cur_src.can_reopen)
                return EOF;
            cur_src.fp = fopen(cur_src.path, "r");
            if (!cur_src.fp)
                ir4_die("cannot open required file");
            cur_src.can_reopen = 0;
        }
        n = (int)fread(cur_src.buf + 2, 1, sizeof(cur_src.buf) - 2, cur_src.fp);
        cur_src.buf_pos = 2;
        cur_src.buf_len = 2 + n;
        if (n < (int)(sizeof(cur_src.buf) - 2)) {
            if (cur_src.fp != stdin)
                fclose(cur_src.fp);
            cur_src.fp = NULL;
        }
        if (n == 0)
            return EOF;
    }
    return cur_src.buf[cur_src.buf_pos++];
}

void src_ungetc(int c) {
    if (c != EOF)
        cur_src.buf[--cur_src.buf_pos] = (u8)c;
}

static void skip_to_eol(void) {
    int c;
    while (cur_src.buf_pos < cur_src.buf_len) {
        if (cur_src.buf[cur_src.buf_pos++] == '\n') {
            bump_line();
            return;
        }
    }
    while ((c = cur_src_getc()) != EOF && c != '\n')
        ;
    if (c == '\n')
        bump_line();
}

int skip_ws_and_comments(void) {
    for (;;) {
        int c;
        if (cur_src.path == NULL)
            return EOF;
        while (cur_src.buf_pos < cur_src.buf_len) {
            unsigned int b = cur_src.buf[cur_src.buf_pos];
            if (b > ' ') {
                if (b == '\\')
                    break;
                cur_src.buf_pos++;
                return (int)b;
            }
            cur_src.buf_pos++;
            if (b == '\n')
                bump_line();
        }
        c = cur_src_getc();
        if (c == EOF) {
            if (cur_src.prev != NULL) {
                SrcFile *saved = cur_src.prev;
                u16 finished_uid = cur_src.req_group;
                if (cur_src.fp && cur_src.fp != stdin)
                    fclose(cur_src.fp);
                cur_src = *saved;
                free(saved);
                frontend_switch_unit(cur_src.req_group);
                if (finished_uid != cur_src.req_group)
                    frontend_finish_unit(finished_uid);
                ir4_status_file("Parsing", cur_src.path, cur_src.line_num);
                continue;
            }
            return EOF;
        }
        if (c == '\n') {
            bump_line();
            continue;
        }
        if (IS_SPACE(c))
            continue;
        if (c == '\\') {
            int c2 = cur_src_getc();
            if (c2 == '\\') {
                int c3 = cur_src_getc();
                if (c3 == EOF || IS_SPACE(c3)) {
                    char ln[256];
                    int n = 0;
                    if (c3 != EOF && c3 != '\n') {
                        while ((c = cur_src_getc()) != EOF && c != '\n') {
                            if (n >= (int)sizeof(ln))
                                ir4_die("asm comment exceeds 256 bytes");
                            ln[n++] = (char)c;
                        }
                        if (c == '\n')
                            bump_line();
                    } else if (c3 == '\n') {
                        bump_line();
                    }
                    if (code_asm_active) {
                        code_asm_seen = 1;
                        code_asm_hash = asm_hash_trimmed_line(code_asm_hash, ln, n);
                    } else {
                        cur_src.hdr_asm_hash =
                            asm_hash_trimmed_line(cur_src.hdr_asm_hash, ln, n);
                    }
                    continue;
                }
                ir4_die("expected whitespace after '\\\\'");
            }
            if (c2 == EOF || IS_SPACE(c2)) {
                if (c2 == '\n') {
                    bump_line();
                } else if (c2 != EOF) {
                    skip_to_eol();
                }
                continue;
            }
            src_ungetc(c2);
        }
        return c;
    }
}

static const char *read_quoted_intern(const char *err_unterm) {
    int c = cur_src_getc();
    int n = 0;
    while (c != EOF && c != '\n' && c != '"') {
        if (n >= IR4_MAX_TOK - 1)
            ir4_die("quoted string exceeds maximum token length");
        tok_buf[n++] = (char)c;
        c = cur_src_getc();
    }
    if (c != '"')
        ir4_die(err_unterm);
    tok_buf[n] = '\0';
    return intern_str_n(tok_buf, n);
}

static void parse_line_directive(int last_c) {
    int c = last_c;
    u32 new_line = 0;
    int has_digits = 0;

    if (c == '\n' || c == EOF)
        ir4_die("expected line number after '#line'");
    while (c == ' ' || c == '\t')
        c = cur_src_getc();
    while (c >= '0' && c <= '9') {
        new_line = new_line * 10 + (u32)(c - '0');
        has_digits = 1;
        c = cur_src_getc();
    }
    if (!has_digits || new_line == 0)
        ir4_die("invalid line number in '#line'");
    while (c == ' ' || c == '\t')
        c = cur_src_getc();
    if (c == '"') {
        cur_src.path = read_quoted_intern("unterminated filename in '#line'");
        c = cur_src_getc();
    }
    if (c != EOF && c != '\n')
        skip_to_eol();
    cur_src.line_num = new_line;
}

const char *next_tok(void) {
    for (;;) {
        int c = skip_ws_and_comments();
        int n;
        if (c == EOF) {
            tok_len = 0;
            return NULL;
        }

        tok_buf[0] = (char)c;
        n = 1;
        while (cur_src.buf_pos < cur_src.buf_len) {
            unsigned int b = cur_src.buf[cur_src.buf_pos];
            if (b <= ' ')
                break;
            if (n >= IR4_MAX_TOK - 1)
                ir4_die("token exceeds maximum length (255 bytes)");
            tok_buf[n++] = (char)b;
            cur_src.buf_pos++;
        }
        c = cur_src_getc();
        while (c != EOF && !IS_SPACE(c)) {
            if (n >= IR4_MAX_TOK - 1)
                ir4_die("token exceeds maximum length (255 bytes)");
            tok_buf[n++] = (char)c;
            c = cur_src_getc();
        }
        tok_buf[n] = '\0';
        tok_len = n;
        if (n == 5 && tok_buf[0] == '#' && memcmp(tok_buf, "#line", 5) == 0) {
            parse_line_directive(c);
            continue;
        }
        last_tok_ended_line = (c == '\n' || c == EOF) ? 1 : 0;
        if (c == '\n')
            bump_line();
        return tok_buf;
    }
}

void lex_begin_code_asm(void) {
    code_asm_active = 1;
    code_asm_seen = 0;
    code_asm_hash = (cur_src.path != NULL) ? cur_src.hdr_asm_hash : ASM_HASH_INIT;
    code_tok_hash = ASM_HASH_INIT;
}

void lex_feed_code_tok(const char *tok) {
    code_tok_hash = ir4_hash_bytes(code_tok_hash, tok, strlen(tok));
    code_tok_hash = ir4_hash_u8(code_tok_hash, (u8)'\n');
}

void lex_feed_code_hex_byte(u8 b) {
    static const char hex[] = "0123456789ABCDEF";
    char buf[4];
    buf[0] = '$';
    buf[1] = hex[(b >> 4) & 0xFU];
    buf[2] = hex[b & 0xFU];
    buf[3] = '\0';
    lex_feed_code_tok(buf);
}

static int lex_hex_digit(int c) {
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F')
        return 10 + (c - 'A');
    return -1;
}

int lex_next_hex_byte(u8 *out_byte) {
    int c, c2, hi, lo;
    for (;;) {
        c = cur_src_getc();
        if (c == ' ' || c == '\t' || c == '\r')
            continue;
        break;
    }
    if (c == '"')
        return 0;
    if (c == EOF || c == '\n')
        ir4_die("unterminated hex string literal");
    hi = lex_hex_digit(c);
    if (hi < 0)
        ir4_die("invalid hex digit in hex string literal");
    c2 = cur_src_getc();
    lo = lex_hex_digit(c2);
    if (lo < 0) {
        if (c2 == EOF || c2 == '\n')
            ir4_die("unterminated hex string literal");
        if (c2 == '"' || c2 == ' ' || c2 == '\t' || c2 == '\r')
            ir4_die("odd number of hex digits in hex string literal");
        ir4_die("invalid hex digit in hex string literal");
    }
    *out_byte = (u8)((hi << 4) | lo);
    return 1;
}

void lex_finish_code_asm(void) {
    u32 mix = code_asm_hash ^ ((code_tok_hash << 1) | (code_tok_hash >> 31));
    u16 expected = (u16)((mix ^ (mix >> 16)) & 0xFFFFUL);
    int has_tag = 0;
    u16 got = 0;

    code_asm_active = 0;
    if (cur_src.path != NULL && !last_tok_ended_line) {
        int c = cur_src_getc();
        while (c == ' ' || c == '\t' || c == '\r')
            c = cur_src_getc();
        if (c == '\\') {
            int c2 = cur_src_getc();
            if (c2 == '\\') {
                int k;
                c = cur_src_getc();
                if (c != ' ' && c != '\t')
                    ir4_die("expected hex hash after 'end \\\\'");
                while (c == ' ' || c == '\t')
                    c = cur_src_getc();
                for (k = 0; k < 4; k++) {
                    int d = -1;
                    if (c >= '0' && c <= '9')
                        d = c - '0';
                    else if (c >= 'a' && c <= 'f')
                        d = c - 'a' + 10;
                    else if (c >= 'A' && c <= 'F')
                        d = c - 'A' + 10;
                    else
                        ir4_die("expected 4-digit hex hash after 'end \\\\'");
                    got = (u16)((got << 4) | (u16)d);
                    c = cur_src_getc();
                }
                while (c == ' ' || c == '\t' || c == '\r')
                    c = cur_src_getc();
                if (c != '\n' && c != EOF)
                    ir4_die("unexpected trailing characters after 'end \\\\' hash");
                if (c == '\n')
                    bump_line();
                has_tag = 1;
            } else if (c2 == EOF || IS_SPACE(c2)) {
                if (c2 == '\n') {
                    bump_line();
                } else if (c2 != EOF) {
                    skip_to_eol();
                }
            } else {
                ir4_die("unexpected token after 'end'");
            }
        } else if (c == '\n') {
            bump_line();
        } else if (c != EOF) {
            src_ungetc(c);
        }
    }

    if (check_asm_hash) {
        if (code_asm_seen) {
            if (!has_tag || got != expected)
                ir4_die("missing or stale '\\\\' assembly hash on 'end' (run make)");
        } else if (has_tag) {
            ir4_die("unexpected 'end \\\\' hash on code block without '\\\\' assembly");
        }
    }
}

const char *next_tok_intern(void) {
    return next_tok() ? intern_str_n(tok_buf, tok_len) : NULL;
}

static int lex_is_seen_file(const char *path, u16 *grp_out) {
    int i;
    const char *p = intern_find(path);
    if (!p)
        return 0;
    for (i = 0; i < seen_files.len; i++) {
        if (seen_files.data[i].path == p) {
            if (grp_out)
                *grp_out = seen_files.data[i].req_group;
            return 1;
        }
    }
    return 0;
}

static FILE *try_open_require(const char *path, int *already_seen, u16 *seen_group) {
    u16 grp = 0;
    *already_seen = 0;
    *seen_group = 0;
    if (lex_is_seen_file(path, &grp)) {
        *already_seen = 1;
        *seen_group = grp;
        return NULL;
    }
    return fopen(path, "r");
}

u16 lex_find_seen_group(const char *path) {
    u16 grp = 0;
    return lex_is_seen_file(path, &grp) ? grp : 0;
}

void lex_mark_seen_file(const char *path, u16 req_group) {
    SeenFile sf;
    sf.path = intern_str(path);
    sf.req_group = req_group;
    VEC_PUSH(seen_files, sf);
}

u16 lex_alloc_unit_id(void) { return next_req_group++; }
u16 lex_get_next_unit_id(void) { return next_req_group; }
void lex_set_next_unit_id(u16 next_uid) { next_req_group = next_uid; }

static void push_src_file(FILE *fp, const char *path, u16 req_group, u8 req_rank) {
    const char *ipath = intern_str(path);
    SrcFile *saved = (SrcFile *)malloc(sizeof(SrcFile));
    SeenFile sf;
    if (!saved)
        ir4_die("out of memory");
    *saved = cur_src;
    sf.path = ipath;
    sf.req_group = req_group;
    VEC_PUSH(seen_files, sf);
    cur_src.prev = saved;
    cur_src.fp = fp;
    cur_src.path = ipath;
    cur_src.line_num = 1;
    cur_src.hdr_asm_hash = ASM_HASH_INIT;
    cur_src.req_group = req_group;
    cur_src.req_rank = req_rank;
    cur_src.can_reopen = (fp == NULL) ? 1 : 0;
    cur_src.buf_pos = 2;
    cur_src.buf_len = 2;
}

static void probe_require_cands(const char *base_dir, int use_resolve, const char *const *cands,
                                int n_cands, FILE **found_fp0, const char **found_paths,
                                u8 *found_ranks, int *found_cnt, u16 *seen_group, int *seen_cnt) {
    int c;
    for (c = 0; c < n_cands; c++) {
        const char *path = use_resolve ? path_resolve(base_dir, cands[c])
                                       : path_join(base_dir, cands[c]);
        int seen = 0;
        u16 sg = 0;
        FILE *fp = try_open_require(path, &seen, &sg);
        if (seen) {
            if (sg != 0)
                *seen_group = sg;
            (*seen_cnt)++;
        } else if (fp) {
            if (*found_cnt == 0)
                *found_fp0 = fp;
            else
                fclose(fp);
            found_paths[*found_cnt] = path;
            found_ranks[*found_cnt] = (u8)c;
            (*found_cnt)++;
        }
    }
}

static void collect_lib_roots(StrVec *roots) {
    const char *exe_dir = path_exe_dir();
    int r;
    roots->data = NULL;
    roots->len = 0;
    roots->cap = 0;
    for (r = 0; r < extra_lib_roots.len; r++) {
        VEC_PUSH(*roots, extra_lib_roots.data[r]);
    }
    if (exe_dir != NULL) {
        VEC_PUSH(*roots, path_join(exe_dir, "../lib"));
        VEC_PUSH(*roots, path_join(exe_dir, "lib"));
    }
    VEC_PUSH(*roots, "lib");
}

void push_require_ex(const char *name, int flags) {
    int lib_only = (flags & REQ_LIB_ONLY) != 0;
    int plat_only = (flags & REQ_PLAT_ONLY) != 0;
    int optional = (flags & REQ_OPTIONAL) != 0;
    const char *cands[IR4_MAX_PLAT_CHAIN + 2];
    int n_cands = 0;
    FILE *found_fp0 = NULL;
    const char *found_paths[IR4_MAX_PLAT_CHAIN + 2];
    u8 found_ranks[IR4_MAX_PLAT_CHAIN + 2];
    int found_cnt = 0;
    u16 seen_group = 0;
    int seen_cnt = 0;
    int pi;

    if (plat_only) {
        for (pi = 0; pi < platform_chain_len; pi++) {
            if (strcmp(platform_chain[pi], be->name) != 0)
                cands[n_cands++] = path_join(platform_chain[pi], name);
        }
        if (n_cands == 0)
            return;
    } else {
        if (name[0] != '/') {
            for (pi = 0; pi < platform_chain_len; pi++) {
                if (strcmp(platform_chain[pi], be->name) != 0)
                    cands[n_cands++] = path_join(platform_chain[pi], name);
            }
            cands[n_cands++] = path_join(be->name, name);
        }
        cands[n_cands++] = intern_str(name);
    }

    if (!lib_only && cur_src.req_group == 0) {
        probe_require_cands(cur_src.path, 1, cands, n_cands, &found_fp0, found_paths, found_ranks,
                            &found_cnt, &seen_group, &seen_cnt);
    }

    if (found_cnt == 0 && seen_cnt == 0 && name[0] != '/') {
        StrVec roots;
        int r;
        collect_lib_roots(&roots);
        for (r = 0; r < roots.len && found_cnt == 0 && seen_cnt == 0; r++) {
            probe_require_cands(roots.data[r], 0, cands, n_cands, &found_fp0, found_paths,
                                found_ranks, &found_cnt, &seen_group, &seen_cnt);
        }
        free(roots.data);
    }

    if (!lib_only && found_cnt == 0 && seen_cnt == 0 && cur_src.req_group != 0) {
        probe_require_cands(cur_src.path, 1, cands, n_cands, &found_fp0, found_paths, found_ranks,
                            &found_cnt, &seen_group, &seen_cnt);
    }

    if (found_cnt > 0) {
        u16 parent_uid = cur_src.req_group;
        u16 grp;
        int i;
        if (frontend_try_load_cached_unit(found_paths[0], &grp)) {
            fclose(found_fp0);
            frontend_add_unit_dep(parent_uid, grp);
            return;
        }
        grp = next_req_group++;
        /* Push least-specific first so most-specific is parsed first on LIFO stack. */
        for (i = found_cnt - 1; i >= 0; i--) {
            push_src_file((i == 0) ? found_fp0 : NULL, found_paths[i], grp, found_ranks[i]);
        }
        frontend_add_unit_dep(parent_uid, grp);
        frontend_switch_unit(cur_src.req_group);
        for (i = 0; i < found_cnt; i++) {
            frontend_add_unit_src_path(found_paths[i]);
        }
        ir4_status_file("Parsing", cur_src.path, 0);
        return;
    }
    if (seen_cnt > 0) {
        if (seen_group != 0)
            frontend_add_unit_dep(cur_src.req_group, seen_group);
        return;
    }
    if (optional)
        return;

    {
        char buf[300];
        sprintf(buf, "cannot open required file '%.240s'", name);
        ir4_die(buf);
    }
}

const char *read_require_path(void) {
    int c = skip_ws_and_comments();

    if (c != '"')
        ir4_die("expected quoted filename after 'require'");
    return read_quoted_intern("unterminated filename in 'require'");
}

void push_require(const char *name) { push_require_ex(name, 0); }

void push_include(const char *name) {
    const char *path;
    FILE *fp = NULL;
    char buf[300];

    path = (name[0] != '/') ? path_resolve(cur_src.path, name) : intern_str(name);
    if (lex_is_seen_file(path, NULL)) {
        sprintf(buf, "file already included or required: '%.240s'", name);
        ir4_die(buf);
    }
    fp = fopen(path, "r");

    if (!fp && name[0] != '/') {
        StrVec roots;
        int r;
        collect_lib_roots(&roots);
        for (r = 0; r < roots.len && !fp; r++) {
            const char *cand = path_join(roots.data[r], name);
            if (lex_is_seen_file(cand, NULL)) {
                free(roots.data);
                sprintf(buf, "file already included or required: '%.240s'", name);
                ir4_die(buf);
            }
            fp = fopen(cand, "r");
            if (fp)
                path = cand;
        }
        free(roots.data);
    }

    if (!fp) {
        sprintf(buf, "cannot open included file '%.240s'", name);
        ir4_die(buf);
    }

    push_src_file(fp, path, cur_src.req_group, cur_src.req_rank);
    frontend_add_unit_src_path(path);
    ir4_status_file("Parsing", cur_src.path, 0);
}

FILE *open_incbin(const char *rel_from, const char *name, const char **resolved_out) {
    FILE *fp = NULL;
    const char *path = NULL;
    int r;

    if (rel_from != NULL && name[0] != '/') {
        path = path_resolve(rel_from, name);
        fp = fopen(path, "rb");
    }
    if (!fp) {
        path = intern_str(name);
        fp = fopen(path, "rb");
    }
    for (r = 0; !fp && r < extra_lib_roots.len && name[0] != '/'; r++) {
        path = path_join(extra_lib_roots.data[r], name);
        fp = fopen(path, "rb");
    }
    if (fp && resolved_out)
        *resolved_out = path;
    return fp;
}

static int parse_u32_digits(const char *p, unsigned int base, u32 *out) {
    u32 uv = 0;

    if (*p == '\0')
        return 0;

    if (base == 16) {
        while (*p != '\0') {
            unsigned char c = (unsigned char)*p++;
            u32 d;
            if ((unsigned int)(c - '0') <= 9U)
                d = (u32)(c - '0');
            else if ((unsigned int)(c - 'a') <= 5U)
                d = (u32)(c - 'a' + 10);
            else if ((unsigned int)(c - 'A') <= 5U)
                d = (u32)(c - 'A' + 10);
            else
                return 0;
            if (uv > 0x0FFFFFFFUL)
                return 0;
            uv = (uv << 4) | d;
        }
    } else if (base == 2) {
        while (*p != '\0') {
            unsigned char c = (unsigned char)*p++;
            if (c != '0' && c != '1')
                return 0;
            if (uv > 0x7FFFFFFFUL)
                return 0;
            uv = (uv << 1) | (u32)(c - '0');
        }
    } else if (base == 8) {
        while (*p != '\0') {
            unsigned char c = (unsigned char)*p++;
            if ((unsigned int)(c - '0') > 7U)
                return 0;
            if (uv > 0x1FFFFFFFUL)
                return 0;
            uv = (uv << 3) | (u32)(c - '0');
        }
    } else {
        while (*p != '\0') {
            unsigned char c = (unsigned char)*p++;
            u32 d;
            if ((unsigned int)(c - '0') > 9U)
                return 0;
            d = (u32)(c - '0');
            if (uv > 429496729UL || (uv == 429496729UL && d > 5U))
                return 0;
            uv = (((uv << 2) + uv) << 1) + d;
        }
    }

    *out = uv;
    return 1;
}

static int parse_u32_prefixed(const char *p, u32 *out) {
    unsigned int base = 10;

    if (*p == '$') {
        base = 16;
        p++;
    } else if (*p == '%') {
        base = 2;
        p++;
    }
    return parse_u32_digits(p, base, out);
}

int parse_int(const char *s, i32 *val) {
    int neg = 0;
    u32 uv;

    if (!s)
        return 0;
    if (*s == '-' || *s == '+') {
        neg = (*s == '-');
        s++;
    }
    if (!parse_u32_prefixed(s, &uv))
        return 0;
    *val = neg ? (i32)(0UL - (unsigned long)uv) : (i32)uv;
    return 1;
}

int parse_addr(const char *s, u32 *val) {
    if (!s || *s == '-')
        return 0;
    if (*s == '+')
        s++;
    return parse_u32_prefixed(s, val);
}

int parse_float(const char *s, double *val) {
    char *endp;
    const char *p = s;

    if (*p == '-' || *p == '+')
        p++;
    if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X'))
        return 0;
    if (!isdigit((unsigned char)*p) && *p != '.')
        return 0;
    if (*p == '.' && !isdigit((unsigned char)p[1]))
        return 0;
    if (strchr(p, '.') == NULL && strchr(p, 'e') == NULL && strchr(p, 'E') == NULL) {
        return 0;
    }

    *val = strtod(s, &endp);
    return (*endp == '\0');
}
