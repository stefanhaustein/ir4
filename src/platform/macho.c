/* macho.c - Mach-O MH_OBJECT (.o) writer & cc linker for -t macos (ARM64) */
#include "codebuf.h"
#include "frontend.h"
#include "path.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__APPLE__) || defined(__linux__)
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#define MH_MAGIC_64 0xFEEDFACFUL
#define CPU_TYPE_ARM64 0x0100000CUL
#define MH_OBJECT 1UL
#define LC_SYMTAB 0x02UL
#define LC_SEGMENT_64 0x19UL
#define LC_BUILD_VERSION 0x32UL

#define ARM64_RELOC_UNSIGNED 0U
#define ARM64_RELOC_BRANCH26 2U
#define ARM64_RELOC_PAGE21 3U
#define ARM64_RELOC_PAGEOFF12 4U

typedef struct {
    u32 addr;
    u32 info;
} MachoReloc;

typedef struct {
    u32 strx;
    u8 type;
    u8 sect;
    u16 desc;
    size_t value;
} MachoSym;

static void put_le16(u8 *p, u16 v) {
    p[0] = (u8)(v & 0xFFU);
    p[1] = (u8)((v >> 8) & 0xFFU);
}

static void put_le32(u8 *p, u32 v) {
    p[0] = (u8)(v & 0xFFUL);
    p[1] = (u8)((v >> 8) & 0xFFUL);
    p[2] = (u8)((v >> 16) & 0xFFUL);
    p[3] = (u8)((v >> 24) & 0xFFUL);
}

static void put_le64(u8 *p, size_t v) {
    put_le32(p, (u32)(v & 0xFFFFFFFFUL));
    put_le32(p + 4, (u32)(((v >> 16) >> 16) & 0xFFFFFFFFUL));
}

static u32 make_reloc_info(u32 symnum, int pcrel, u32 len, int is_ext, u32 rtype) {
    return (symnum & 0x00FFFFFFUL) | ((pcrel ? 1UL : 0UL) << 24) | ((len & 3UL) << 25) |
           ((is_ext ? 1UL : 0UL) << 27) | ((rtype & 0xFUL) << 28);
}

static size_t align8(size_t n) { return (n + 7U) & ~(size_t)7U; }

static void *xrealloc(void *ptr, size_t sz) {
    void *p = realloc(ptr, sz);
    if (!p)
        ir4_die("ir4c: out of memory");
    return p;
}

static const char *find_rt_posix(void) {
    static char buf[512];
    const char *exe_dir = path_exe_dir();
    FILE *f;
    if (exe_dir) {
        sprintf(buf, "%s/../lib/arm64/rt_posix.c", exe_dir);
        f = fopen(buf, "rb");
        if (f) {
            fclose(f);
            return buf;
        }
        sprintf(buf, "%s/lib/arm64/rt_posix.c", exe_dir);
        f = fopen(buf, "rb");
        if (f) {
            fclose(f);
            return buf;
        }
    }
    f = fopen("lib/arm64/rt_posix.c", "rb");
    if (f) {
        fclose(f);
        return "lib/arm64/rt_posix.c";
    }
    return NULL;
}

static int write_macho_obj(const char *obj_path) {
    FILE *ofp;
    int main_idx = ir4_find_fn("main");
    const FnSig *sig;
    size_t orig_pc = cb_pc();
    size_t entry_pc = orig_pc;
    size_t text_sz;
    size_t data_sz;
    size_t bss_sz;
    u8 *text_buf;
    u8 *data_buf;
    MachoReloc *text_rels = NULL;
    size_t n_text_rels = 0, cap_text_rels = 0;
    MachoReloc *data_rels = NULL;
    size_t n_data_rels = 0, cap_data_rels = 0;
    MachoSym *syms = NULL;
    size_t n_syms = 0, cap_syms = 0;
    char **sym_names = NULL;
    u8 *strtab = NULL;
    size_t str_len = 1, str_cap = 256;
    size_t i;
    u32 hdr_cmds_sz = 32U + 312U + 24U + 24U;
    u32 text_reloff, data_reloff, symoff, stroff;
    i32 diff;
    u32 imm26;

    if (main_idx < 0) {
        fprintf(stderr, "ir4c: -t macos requires a 'main' function\n");
        return 0;
    }
    sig = ir4_fn_sig(main_idx);
    if (sig->in_cnt != 0 || sig->out_cnt > 1) {
        fprintf(stderr, "ir4c: -t macos requires 'main' with 0 inputs and at most 1 output\n");
        return 0;
    }

    text_sz = align8(orig_pc + 36U);
    if (text_sz < 8U)
        text_sz = 8U;
    data_sz = align8(cb_init_data_size());
    if (data_sz < 8U)
        data_sz = 8U;
    bss_sz = align8((cb_data_size() > data_sz ? cb_data_size() - data_sz : 0U) + 1048576U);
    if (bss_sz < 8U)
        bss_sz = 8U;

    text_buf = (u8 *)calloc(1, text_sz);
    data_buf = (u8 *)calloc(1, data_sz);
    strtab = (u8 *)calloc(1, str_cap);
    if (!text_buf || !data_buf || !strtab) {
        free(text_buf);
        free(data_buf);
        free(strtab);
        return 0;
    }
    cb_read_code(text_buf, 0, orig_pc);
    if (cb_init_data_size() > 0)
        memcpy(data_buf, cb_init_data(), cb_init_data_size());

    /* Symbol 0: ___ir4_entry, Symbol 1: ___ir4_data_base */
    cap_syms = 16;
    syms = (MachoSym *)calloc(cap_syms, sizeof(MachoSym));
    sym_names = (char **)calloc(cap_syms, sizeof(char *));
    if (!syms || !sym_names) {
        free(text_buf);
        free(data_buf);
        free(strtab);
        free(syms);
        free(sym_names);
        return 0;
    }

    {
        const char *init_syms[2];
        init_syms[0] = "___ir4_entry";
        init_syms[1] = "___ir4_data_base";
        for (i = 0; i < 2; i++) {
            size_t slen = strlen(init_syms[i]) + 1U;
            if (str_len + slen > str_cap) {
                while (str_len + slen > str_cap)
                    str_cap *= 2U;
                strtab = (u8 *)xrealloc(strtab, str_cap);
            }
            syms[i].strx = (u32)str_len;
            memcpy(strtab + str_len, init_syms[i], slen);
            str_len += slen;
            sym_names[i] = (char *)malloc(slen);
            memcpy(sym_names[i], init_syms[i], slen);
        }
        syms[0].type = 0x0FU; /* N_SECT | N_EXT */
        syms[0].sect = 1U;
        syms[0].value = entry_pc;
        syms[1].type = 0x0EU; /* N_SECT */
        syms[1].sect = 2U;
        syms[1].value = text_sz;
        n_syms = 2U;
    }

    /* Emit C-ABI trampoline ___ir4_entry at entry_pc */
    put_le32(text_buf + entry_pc + 0, 0xA9BF7BFDUL);  /* STP X29, X30, [SP, #-16]! */
    put_le32(text_buf + entry_pc + 4, 0xF81F0FFCUL);  /* STR X28, [SP, #-16]! */
    put_le32(text_buf + entry_pc + 8, 0x9000001CUL);  /* ADRP X28, ___ir4_data_base@PAGE */
    put_le32(text_buf + entry_pc + 12, 0x9100039CUL); /* ADD X28, X28, ___ir4_data_base@PAGEOFF */
    diff = (i32)sig->addr - (i32)(entry_pc + 16U);
    imm26 = ((u32)(diff >> 2)) & 0x03FFFFFFUL;
    put_le32(text_buf + entry_pc + 16, 0x94000000UL | imm26); /* BL main */
    put_le32(text_buf + entry_pc + 20, (sig->out_cnt == 0) ? 0xD2800000UL : 0xD503201FUL);
    put_le32(text_buf + entry_pc + 24, 0xF84107FCUL); /* LDR X28, [SP], #16 */
    put_le32(text_buf + entry_pc + 28, 0xA8C17BFDUL); /* LDP X29, X30, [SP], #16 */
    put_le32(text_buf + entry_pc + 32, 0xD65F03C0UL); /* RET */

    /* Trampoline relocs for ___ir4_data_base (sym 1) */
    cap_text_rels = 16;
    text_rels = (MachoReloc *)malloc(cap_text_rels * sizeof(MachoReloc));
    text_rels[n_text_rels].addr = (u32)(entry_pc + 8U);
    text_rels[n_text_rels].info = make_reloc_info(1U, 1, 2U, 1, ARM64_RELOC_PAGE21);
    n_text_rels++;
    text_rels[n_text_rels].addr = (u32)(entry_pc + 12U);
    text_rels[n_text_rels].info = make_reloc_info(1U, 0, 2U, 1, ARM64_RELOC_PAGEOFF12);
    n_text_rels++;

    /* Rewrite CB_REL_EXTERN slots to BL 0 + 4 NOPs with ARM64_RELOC_BRANCH26 */
    {
        size_t cur = 0;
        const CbReloc *r;
        while ((r = cb_next_reloc(CB_REL_EXTERN, &cur)) != NULL) {
            size_t off = cb_sec_pc(r->sec_id) + r->off;
            const char *raw_name = cb_reloc_ext_name(r);
            size_t rlen = strlen(raw_name);
            char *mname = (char *)malloc(rlen + 2U);
            u32 sym_idx = (u32)n_syms;
            size_t s;
            mname[0] = '_';
            memcpy(mname + 1, raw_name, rlen + 1U);
            for (s = 2; s < n_syms; s++) {
                if (strcmp(sym_names[s], mname) == 0) {
                    sym_idx = (u32)s;
                    break;
                }
            }
            if (sym_idx == (u32)n_syms) {
                size_t slen = rlen + 2U;
                if (n_syms >= cap_syms) {
                    cap_syms *= 2U;
                    syms = (MachoSym *)xrealloc(syms, cap_syms * sizeof(MachoSym));
                    sym_names = (char **)xrealloc(sym_names, cap_syms * sizeof(char *));
                }
                if (str_len + slen > str_cap) {
                    while (str_len + slen > str_cap)
                        str_cap *= 2U;
                    strtab = (u8 *)xrealloc(strtab, str_cap);
                }
                memset(&syms[sym_idx], 0, sizeof(MachoSym));
                syms[sym_idx].strx = (u32)str_len;
                syms[sym_idx].type = 0x01U; /* N_UNDF | N_EXT */
                memcpy(strtab + str_len, mname, slen);
                str_len += slen;
                sym_names[sym_idx] = mname;
                n_syms++;
            } else {
                free(mname);
            }

            put_le32(text_buf + off + 0, 0x94000000UL);
            put_le32(text_buf + off + 4, 0xD503201FUL);
            put_le32(text_buf + off + 8, 0xD503201FUL);
            put_le32(text_buf + off + 12, 0xD503201FUL);
            put_le32(text_buf + off + 16, 0xD503201FUL);

            if (n_text_rels >= cap_text_rels) {
                cap_text_rels *= 2U;
                text_rels = (MachoReloc *)xrealloc(text_rels, cap_text_rels * sizeof(MachoReloc));
            }
            text_rels[n_text_rels].addr = (u32)off;
            text_rels[n_text_rels].info = make_reloc_info(sym_idx, 1, 2U, 1, ARM64_RELOC_BRANCH26);
            n_text_rels++;
        }
    }

    /* Data init relocs */
    {
        size_t dcnt = cb_data_init_reloc_count();
        if (dcnt > 0) {
            cap_data_rels = dcnt;
            data_rels = (MachoReloc *)malloc(cap_data_rels * sizeof(MachoReloc));
        }
        for (i = 0; i < dcnt; i++) {
            size_t patch_off, target_val;
            u8 addr_bytes;
            Bool is_code;
            size_t val;
            u32 sect_ord;
            cb_get_data_init_reloc(i, &patch_off, &target_val, &addr_bytes, &is_code);
            if (addr_bytes != 8U)
                continue;
            if (is_code) {
                val = target_val;
                sect_ord = 1U;
            } else {
                if (target_val == CB_HEAP_START_OFF)
                    target_val = cb_data_size();
                val = text_sz + target_val;
                sect_ord = (target_val < data_sz) ? 2U : 3U;
            }
            put_le64(data_buf + patch_off, val);
            data_rels[n_data_rels].addr = (u32)patch_off;
            data_rels[n_data_rels].info = make_reloc_info(sect_ord, 0, 3U, 0, ARM64_RELOC_UNSIGNED);
            n_data_rels++;
        }
    }

    text_reloff = hdr_cmds_sz + (u32)text_sz + (u32)data_sz;
    data_reloff = text_reloff + (u32)(n_text_rels * 8U);
    symoff = data_reloff + (u32)(n_data_rels * 8U);
    stroff = symoff + (u32)(n_syms * 16U);

    ofp = fopen(obj_path, "wb");
    if (!ofp) {
        free(text_buf);
        free(data_buf);
        free(text_rels);
        free(data_rels);
        for (i = 0; i < n_syms; i++)
            free(sym_names[i]);
        free(sym_names);
        free(syms);
        free(strtab);
        return 0;
    }

    /* mach_header_64 (32 bytes) */
    {
        u8 hdr[32];
        memset(hdr, 0, sizeof(hdr));
        put_le32(hdr + 0, MH_MAGIC_64);
        put_le32(hdr + 4, CPU_TYPE_ARM64);
        put_le32(hdr + 8, 0UL);
        put_le32(hdr + 12, MH_OBJECT);
        put_le32(hdr + 16, 3UL);
        put_le32(hdr + 20, hdr_cmds_sz - 32U);
        put_le32(hdr + 24, 0UL);
        fwrite(hdr, 1, 32, ofp);
    }

    /* LC_SEGMENT_64 (72 bytes) + 3 sections (3 * 80 bytes = 240) */
    {
        u8 seg[72];
        u8 sec[80];
        memset(seg, 0, sizeof(seg));
        put_le32(seg + 0, LC_SEGMENT_64);
        put_le32(seg + 4, 312UL);
        put_le64(seg + 24, 0U);
        put_le64(seg + 32, text_sz + data_sz + bss_sz);
        put_le64(seg + 40, (size_t)hdr_cmds_sz);
        put_le64(seg + 48, text_sz + data_sz);
        put_le32(seg + 56, 7UL);
        put_le32(seg + 60, 7UL);
        put_le32(seg + 64, 3UL);
        fwrite(seg, 1, 72, ofp);

        /* Section 1: __TEXT,__text */
        memset(sec, 0, sizeof(sec));
        memcpy(sec + 0, "__text", 6);
        memcpy(sec + 16, "__TEXT", 6);
        put_le64(sec + 32, 0U);
        put_le64(sec + 40, text_sz);
        put_le32(sec + 48, hdr_cmds_sz);
        put_le32(sec + 52, 2UL);
        put_le32(sec + 56, n_text_rels ? text_reloff : 0UL);
        put_le32(sec + 60, (u32)n_text_rels);
        put_le32(sec + 64, 0x80000400UL);
        fwrite(sec, 1, 80, ofp);

        /* Section 2: __DATA,__data */
        memset(sec, 0, sizeof(sec));
        memcpy(sec + 0, "__data", 6);
        memcpy(sec + 16, "__DATA", 6);
        put_le64(sec + 32, text_sz);
        put_le64(sec + 40, data_sz);
        put_le32(sec + 48, hdr_cmds_sz + (u32)text_sz);
        put_le32(sec + 52, 3UL);
        put_le32(sec + 56, n_data_rels ? data_reloff : 0UL);
        put_le32(sec + 60, (u32)n_data_rels);
        put_le32(sec + 64, 0UL);
        fwrite(sec, 1, 80, ofp);

        /* Section 3: __DATA,__bss */
        memset(sec, 0, sizeof(sec));
        memcpy(sec + 0, "__bss", 5);
        memcpy(sec + 16, "__DATA", 6);
        put_le64(sec + 32, text_sz + data_sz);
        put_le64(sec + 40, bss_sz);
        put_le32(sec + 48, 0UL);
        put_le32(sec + 52, 3UL);
        put_le32(sec + 56, 0UL);
        put_le32(sec + 60, 0UL);
        put_le32(sec + 64, 1UL); /* S_ZEROFILL */
        fwrite(sec, 1, 80, ofp);
    }

    /* LC_SYMTAB (24 bytes) */
    {
        u8 lc[24];
        memset(lc, 0, sizeof(lc));
        put_le32(lc + 0, LC_SYMTAB);
        put_le32(lc + 4, 24UL);
        put_le32(lc + 8, symoff);
        put_le32(lc + 12, (u32)n_syms);
        put_le32(lc + 16, stroff);
        put_le32(lc + 20, (u32)str_len);
        fwrite(lc, 1, 24, ofp);
    }

    /* LC_BUILD_VERSION (24 bytes) */
    {
        u8 bv[24];
        memset(bv, 0, sizeof(bv));
        put_le32(bv + 0, LC_BUILD_VERSION);
        put_le32(bv + 4, 24UL);
        put_le32(bv + 8, 1UL);           /* PLATFORM_MACOS */
        put_le32(bv + 12, 0x000B0000UL); /* 11.0 */
        put_le32(bv + 16, 0x000B0000UL); /* 11.0 */
        fwrite(bv, 1, 24, ofp);
    }

    fwrite(text_buf, 1, text_sz, ofp);
    fwrite(data_buf, 1, data_sz, ofp);

    for (i = 0; i < n_text_rels; i++) {
        u8 rb[8];
        put_le32(rb + 0, text_rels[i].addr);
        put_le32(rb + 4, text_rels[i].info);
        fwrite(rb, 1, 8, ofp);
    }
    for (i = 0; i < n_data_rels; i++) {
        u8 rb[8];
        put_le32(rb + 0, data_rels[i].addr);
        put_le32(rb + 4, data_rels[i].info);
        fwrite(rb, 1, 8, ofp);
    }
    for (i = 0; i < n_syms; i++) {
        u8 sb[16];
        put_le32(sb + 0, syms[i].strx);
        sb[4] = syms[i].type;
        sb[5] = syms[i].sect;
        put_le16(sb + 6, syms[i].desc);
        put_le64(sb + 8, syms[i].value);
        fwrite(sb, 1, 16, ofp);
    }
    fwrite(strtab, 1, str_len, ofp);
    fclose(ofp);

    free(text_buf);
    free(data_buf);
    free(text_rels);
    free(data_rels);
    for (i = 0; i < n_syms; i++)
        free(sym_names[i]);
    free(sym_names);
    free(syms);
    free(strtab);
    return 1;
}

static int copy_file_to_fp(const char *src_path, FILE *dst_fp) {
    FILE *sfp = fopen(src_path, "rb");
    u8 buf[4096];
    size_t n;
    if (!sfp)
        return 0;
    while ((n = fread(buf, 1, sizeof(buf), sfp)) > 0) {
        if (fwrite(buf, 1, n, dst_fp) != n) {
            fclose(sfp);
            return 0;
        }
    }
    fclose(sfp);
    return 1;
}

static int macos_write(FILE *fp, size_t base) {
    char tmp_obj[128];
    char tmp_exe[128];
    int ok = 0;
    (void)base;
#if defined(__APPLE__) && defined(__aarch64__)
    {
        const char *rt_path = find_rt_posix();
        pid_t pid;
        int status = 0;
        unsigned long p = (unsigned long)getpid();
        if (!rt_path) {
            fprintf(stderr, "ir4c: cannot find lib/arm64/rt_posix.c\n");
            return 0;
        }
        sprintf(tmp_obj, "/tmp/ir4c_%lu.o", p);
        sprintf(tmp_exe, "/tmp/ir4c_%lu.out", p);
        if (!write_macho_obj(tmp_obj)) {
            remove(tmp_obj);
            return 0;
        }
        pid = fork();
        if (pid == 0) {
            char *args[7];
            args[0] = "cc";
            args[1] = "-O2";
            args[2] = tmp_obj;
            args[3] = (char *)rt_path;
            args[4] = "-o";
            args[5] = tmp_exe;
            args[6] = NULL;
            execvp("cc", args);
            _exit(127);
        }
        if (pid > 0 && waitpid(pid, &status, 0) == pid && WIFEXITED(status) &&
            WEXITSTATUS(status) == 0) {
            ok = copy_file_to_fp(tmp_exe, fp);
            if (ok) {
                fflush(fp);
                fchmod(fileno(fp), 0755);
            }
        } else {
            fprintf(stderr, "ir4c: cc link failed for -t macos\n");
        }
        remove(tmp_obj);
        remove(tmp_exe);
        return ok;
    }
#else
    sprintf(tmp_obj, "/tmp/ir4c_macho_%lu.o", (unsigned long)(size_t)fp);
    if (!write_macho_obj(tmp_obj)) {
        remove(tmp_obj);
        return 0;
    }
    ok = copy_file_to_fp(tmp_obj, fp);
    remove(tmp_obj);
    return ok;
#endif
}

const Platform plat_arm64_macos = {"--macos", &be_arm64, 0x0000,    "macos", 1,
                                   NULL,      NULL,      macos_write, NULL,    ""};
