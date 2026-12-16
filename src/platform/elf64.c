/* elf64.c - ELF64 ET_REL (.o) writer & cc linker for -t linux (ARM64) */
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

#define EM_AARCH64 183U
#define ET_REL 1U

#define SHT_NULL 0UL
#define SHT_PROGBITS 1UL
#define SHT_SYMTAB 2UL
#define SHT_STRTAB 3UL
#define SHT_RELA 4UL
#define SHT_NOBITS 8UL

#define SHF_WRITE 0x1UL
#define SHF_ALLOC 0x2UL
#define SHF_EXECINSTR 0x4UL
#define SHF_INFO_LINK 0x40UL

#define R_AARCH64_ABS64 257UL
#define R_AARCH64_ADR_PREL_PG_HI21 275UL
#define R_AARCH64_ADD_ABS_LO12_NC 277UL
#define R_AARCH64_CALL26 283UL

typedef struct {
    size_t offset;
    u32 sym;
    u32 type;
    size_t addend;
} Elf64Rela;

typedef struct {
    u32 name;
    u8 info;
    u8 other;
    u16 shndx;
    size_t value;
    size_t size;
} Elf64Sym;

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

static size_t align8(size_t n) { return (n + 7U) & ~(size_t)7U; }

static void *xrealloc(void *ptr, size_t sz) {
    void *p = realloc(ptr, sz);
    if (!p)
        ir4_die("ir4c: out of memory");
    return p;
}

#if defined(__linux__) && defined(__aarch64__)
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
#endif

static int write_elf64_obj(FILE *ofp) {
    int main_idx = ir4_find_fn("main");
    const FnSig *sig;
    size_t orig_pc = cb_pc();
    size_t entry_pc = orig_pc;
    size_t text_sz, data_sz, bss_sz;
    u8 *text_buf;
    u8 *data_buf;
    Elf64Rela *text_rels = NULL;
    size_t n_text_rels = 0, cap_text_rels = 0;
    Elf64Rela *data_rels = NULL;
    size_t n_data_rels = 0, cap_data_rels = 0;
    Elf64Sym *syms = NULL;
    size_t n_syms = 0, cap_syms = 0;
    char **sym_names = NULL;
    u8 *strtab = NULL;
    size_t str_len = 1, str_cap = 256;
    size_t i;
    i32 diff;
    u32 imm26;

    static const char shstrtab[] =
        "\0.text\0.data\0.bss\0.rela.text\0.rela.data\0.symtab\0.strtab\0.shstrtab";
    size_t shstr_sz = sizeof(shstrtab);
    size_t off_text, off_data, off_rtext, off_rdata, off_sym, off_str, off_shstr, off_shdr;

    if (main_idx < 0) {
        fprintf(stderr, "ir4c: -t linux requires a 'main' function\n");
        return 0;
    }
    sig = ir4_fn_sig(main_idx);
    if (sig->in_cnt != 0 || sig->out_cnt > 1) {
        fprintf(stderr, "ir4c: -t linux requires 'main' with 0 inputs and at most 1 output\n");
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

    /* Symbols:
     * 0: STN_UNDEF
     * 1: .text section (LOCAL)
     * 2: .data section (LOCAL)
     * 3: .bss section (LOCAL)
     * 4: __ir4_entry (GLOBAL FUNC, sh_info = 4)
     * 5+: externs (GLOBAL NOTYPE)
     */
    cap_syms = 16;
    syms = (Elf64Sym *)calloc(cap_syms, sizeof(Elf64Sym));
    sym_names = (char **)calloc(cap_syms, sizeof(char *));
    if (!syms || !sym_names) {
        free(text_buf);
        free(data_buf);
        free(strtab);
        free(syms);
        free(sym_names);
        return 0;
    }

    syms[1].info = 0x03U; /* STB_LOCAL | STT_SECTION */
    syms[1].shndx = 1U;
    syms[2].info = 0x03U;
    syms[2].shndx = 2U;
    syms[3].info = 0x03U;
    syms[3].shndx = 3U;

    {
        const char *ename = "__ir4_entry";
        size_t slen = strlen(ename) + 1U;
        syms[4].name = (u32)str_len;
        syms[4].info = 0x12U; /* STB_GLOBAL | STT_FUNC */
        syms[4].shndx = 1U;
        syms[4].value = entry_pc;
        syms[4].size = 36U;
        memcpy(strtab + str_len, ename, slen);
        str_len += slen;
        sym_names[4] = (char *)malloc(slen);
        memcpy(sym_names[4], ename, slen);
        n_syms = 5U;
    }

    /* Emit C-ABI trampoline __ir4_entry at entry_pc */
    put_le32(text_buf + entry_pc + 0, 0xA9BF7BFDUL);  /* STP X29, X30, [SP, #-16]! */
    put_le32(text_buf + entry_pc + 4, 0xF81F0FFCUL);  /* STR X28, [SP, #-16]! */
    put_le32(text_buf + entry_pc + 8, 0x9000001CUL);  /* ADRP X28, .data */
    put_le32(text_buf + entry_pc + 12, 0x9100039CUL); /* ADD X28, X28, :lo12:.data */
    diff = (i32)sig->addr - (i32)(entry_pc + 16U);
    imm26 = ((u32)(diff >> 2)) & 0x03FFFFFFUL;
    put_le32(text_buf + entry_pc + 16, 0x94000000UL | imm26); /* BL main */
    put_le32(text_buf + entry_pc + 20, (sig->out_cnt == 0) ? 0xD2800000UL : 0xD503201FUL);
    put_le32(text_buf + entry_pc + 24, 0xF84107FCUL); /* LDR X28, [SP], #16 */
    put_le32(text_buf + entry_pc + 28, 0xA8C17BFDUL); /* LDP X29, X30, [SP], #16 */
    put_le32(text_buf + entry_pc + 32, 0xD65F03C0UL); /* RET */

    cap_text_rels = 16;
    text_rels = (Elf64Rela *)malloc(cap_text_rels * sizeof(Elf64Rela));
    text_rels[n_text_rels].offset = entry_pc + 8U;
    text_rels[n_text_rels].sym = 2U; /* .data */
    text_rels[n_text_rels].type = (u32)R_AARCH64_ADR_PREL_PG_HI21;
    text_rels[n_text_rels].addend = 0U;
    n_text_rels++;
    text_rels[n_text_rels].offset = entry_pc + 12U;
    text_rels[n_text_rels].sym = 2U; /* .data */
    text_rels[n_text_rels].type = (u32)R_AARCH64_ADD_ABS_LO12_NC;
    text_rels[n_text_rels].addend = 0U;
    n_text_rels++;

    /* Rewrite CB_REL_EXTERN slots to BL 0 + 4 NOPs with R_AARCH64_CALL26 */
    {
        size_t cur = 0;
        const CbReloc *r;
        while ((r = cb_next_reloc(CB_REL_EXTERN, &cur)) != NULL) {
            size_t off = cb_sec_pc(r->sec_id) + r->off;
            const char *ename = cb_reloc_ext_name(r);
            u32 sym_idx = (u32)n_syms;
            size_t s;
            for (s = 5; s < n_syms; s++) {
                if (strcmp(sym_names[s], ename) == 0) {
                    sym_idx = (u32)s;
                    break;
                }
            }
            if (sym_idx == (u32)n_syms) {
                size_t slen = strlen(ename) + 1U;
                if (n_syms >= cap_syms) {
                    cap_syms *= 2U;
                    syms = (Elf64Sym *)xrealloc(syms, cap_syms * sizeof(Elf64Sym));
                    sym_names = (char **)xrealloc(sym_names, cap_syms * sizeof(char *));
                }
                if (str_len + slen > str_cap) {
                    while (str_len + slen > str_cap)
                        str_cap *= 2U;
                    strtab = (u8 *)xrealloc(strtab, str_cap);
                }
                memset(&syms[sym_idx], 0, sizeof(Elf64Sym));
                syms[sym_idx].name = (u32)str_len;
                syms[sym_idx].info = 0x10U; /* STB_GLOBAL | STT_NOTYPE */
                memcpy(strtab + str_len, ename, slen);
                str_len += slen;
                sym_names[sym_idx] = (char *)malloc(slen);
                memcpy(sym_names[sym_idx], ename, slen);
                n_syms++;
            }

            put_le32(text_buf + off + 0, 0x94000000UL);
            put_le32(text_buf + off + 4, 0xD503201FUL);
            put_le32(text_buf + off + 8, 0xD503201FUL);
            put_le32(text_buf + off + 12, 0xD503201FUL);
            put_le32(text_buf + off + 16, 0xD503201FUL);

            if (n_text_rels >= cap_text_rels) {
                cap_text_rels *= 2U;
                text_rels = (Elf64Rela *)xrealloc(text_rels, cap_text_rels * sizeof(Elf64Rela));
            }
            text_rels[n_text_rels].offset = off;
            text_rels[n_text_rels].sym = sym_idx;
            text_rels[n_text_rels].type = (u32)R_AARCH64_CALL26;
            text_rels[n_text_rels].addend = 0U;
            n_text_rels++;
        }
    }

    /* Data init relocs */
    {
        size_t dcnt = cb_data_init_reloc_count();
        if (dcnt > 0) {
            cap_data_rels = dcnt;
            data_rels = (Elf64Rela *)malloc(cap_data_rels * sizeof(Elf64Rela));
        }
        for (i = 0; i < dcnt; i++) {
            size_t patch_off, target_val;
            u8 addr_bytes;
            Bool is_code;
            cb_get_data_init_reloc(i, &patch_off, &target_val, &addr_bytes, &is_code);
            if (addr_bytes != 8U)
                continue;
            put_le64(data_buf + patch_off, 0U);
            data_rels[n_data_rels].offset = patch_off;
            data_rels[n_data_rels].type = (u32)R_AARCH64_ABS64;
            if (is_code) {
                data_rels[n_data_rels].sym = 1U;
                data_rels[n_data_rels].addend = target_val;
            } else {
                if (target_val == CB_HEAP_START_OFF)
                    target_val = cb_data_size();
                if (target_val < data_sz) {
                    data_rels[n_data_rels].sym = 2U;
                    data_rels[n_data_rels].addend = target_val;
                } else {
                    data_rels[n_data_rels].sym = 3U;
                    data_rels[n_data_rels].addend = target_val - data_sz;
                }
            }
            n_data_rels++;
        }
    }

    off_text = 64U;
    off_data = off_text + text_sz;
    off_rtext = off_data + data_sz;
    off_rdata = off_rtext + n_text_rels * 24U;
    off_sym = off_rdata + n_data_rels * 24U;
    off_str = off_sym + n_syms * 24U;
    off_shstr = off_str + str_len;
    off_shdr = align8(off_shstr + shstr_sz);

    /* Elf64_Ehdr (64 bytes) */
    {
        u8 eh[64];
        memset(eh, 0, sizeof(eh));
        eh[0] = 0x7FU;
        eh[1] = 'E';
        eh[2] = 'L';
        eh[3] = 'F';
        eh[4] = 2U; /* ELFCLASS64 */
        eh[5] = 1U; /* ELFDATA2LSB */
        eh[6] = 1U; /* EV_CURRENT */
        put_le16(eh + 16, ET_REL);
        put_le16(eh + 18, EM_AARCH64);
        put_le32(eh + 20, 1UL);
        put_le64(eh + 40, off_shdr);
        put_le16(eh + 52, 64U);
        put_le16(eh + 58, 64U);
        put_le16(eh + 60, 9U);
        put_le16(eh + 62, 8U);
        fwrite(eh, 1, 64, ofp);
    }

    fwrite(text_buf, 1, text_sz, ofp);
    fwrite(data_buf, 1, data_sz, ofp);

    for (i = 0; i < n_text_rels; i++) {
        u8 rb[24];
        put_le64(rb + 0, text_rels[i].offset);
        put_le32(rb + 8, text_rels[i].type);
        put_le32(rb + 12, text_rels[i].sym);
        put_le64(rb + 16, text_rels[i].addend);
        fwrite(rb, 1, 24, ofp);
    }
    for (i = 0; i < n_data_rels; i++) {
        u8 rb[24];
        put_le64(rb + 0, data_rels[i].offset);
        put_le32(rb + 8, data_rels[i].type);
        put_le32(rb + 12, data_rels[i].sym);
        put_le64(rb + 16, data_rels[i].addend);
        fwrite(rb, 1, 24, ofp);
    }
    for (i = 0; i < n_syms; i++) {
        u8 sb[24];
        put_le32(sb + 0, syms[i].name);
        sb[4] = syms[i].info;
        sb[5] = syms[i].other;
        put_le16(sb + 6, syms[i].shndx);
        put_le64(sb + 8, syms[i].value);
        put_le64(sb + 16, syms[i].size);
        fwrite(sb, 1, 24, ofp);
    }
    fwrite(strtab, 1, str_len, ofp);
    fwrite(shstrtab, 1, shstr_sz, ofp);
    for (i = off_shstr + shstr_sz; i < off_shdr; i++)
        fputc(0, ofp);

    /* 9 section headers (64 bytes each) */
    {
        u8 sh[64];
        /* 0: NULL */
        memset(sh, 0, 64);
        fwrite(sh, 1, 64, ofp);
        /* 1: .text */
        memset(sh, 0, 64);
        put_le32(sh + 0, 1UL);
        put_le32(sh + 4, SHT_PROGBITS);
        put_le64(sh + 8, SHF_ALLOC | SHF_EXECINSTR);
        put_le64(sh + 24, off_text);
        put_le64(sh + 32, text_sz);
        put_le64(sh + 48, 4U);
        fwrite(sh, 1, 64, ofp);
        /* 2: .data */
        memset(sh, 0, 64);
        put_le32(sh + 0, 7UL);
        put_le32(sh + 4, SHT_PROGBITS);
        put_le64(sh + 8, SHF_WRITE | SHF_ALLOC);
        put_le64(sh + 24, off_data);
        put_le64(sh + 32, data_sz);
        put_le64(sh + 48, 8U);
        fwrite(sh, 1, 64, ofp);
        /* 3: .bss */
        memset(sh, 0, 64);
        put_le32(sh + 0, 13UL);
        put_le32(sh + 4, SHT_NOBITS);
        put_le64(sh + 8, SHF_WRITE | SHF_ALLOC);
        put_le64(sh + 24, off_data + data_sz);
        put_le64(sh + 32, bss_sz);
        put_le64(sh + 48, 8U);
        fwrite(sh, 1, 64, ofp);
        /* 4: .rela.text */
        memset(sh, 0, 64);
        put_le32(sh + 0, 18UL);
        put_le32(sh + 4, SHT_RELA);
        put_le64(sh + 8, SHF_INFO_LINK);
        put_le64(sh + 24, off_rtext);
        put_le64(sh + 32, n_text_rels * 24U);
        put_le32(sh + 40, 6UL);
        put_le32(sh + 44, 1UL);
        put_le64(sh + 48, 8U);
        put_le64(sh + 56, 24U);
        fwrite(sh, 1, 64, ofp);
        /* 5: .rela.data */
        memset(sh, 0, 64);
        put_le32(sh + 0, 29UL);
        put_le32(sh + 4, SHT_RELA);
        put_le64(sh + 8, SHF_INFO_LINK);
        put_le64(sh + 24, off_rdata);
        put_le64(sh + 32, n_data_rels * 24U);
        put_le32(sh + 40, 6UL);
        put_le32(sh + 44, 2UL);
        put_le64(sh + 48, 8U);
        put_le64(sh + 56, 24U);
        fwrite(sh, 1, 64, ofp);
        /* 6: .symtab */
        memset(sh, 0, 64);
        put_le32(sh + 0, 40UL);
        put_le32(sh + 4, SHT_SYMTAB);
        put_le64(sh + 24, off_sym);
        put_le64(sh + 32, n_syms * 24U);
        put_le32(sh + 40, 7UL);
        put_le32(sh + 44, 4UL); /* first global symbol index */
        put_le64(sh + 48, 8U);
        put_le64(sh + 56, 24U);
        fwrite(sh, 1, 64, ofp);
        /* 7: .strtab */
        memset(sh, 0, 64);
        put_le32(sh + 0, 48UL);
        put_le32(sh + 4, SHT_STRTAB);
        put_le64(sh + 24, off_str);
        put_le64(sh + 32, str_len);
        put_le64(sh + 48, 1U);
        fwrite(sh, 1, 64, ofp);
        /* 8: .shstrtab */
        memset(sh, 0, 64);
        put_le32(sh + 0, 56UL);
        put_le32(sh + 4, SHT_STRTAB);
        put_le64(sh + 24, off_shstr);
        put_le64(sh + 32, shstr_sz);
        put_le64(sh + 48, 1U);
        fwrite(sh, 1, 64, ofp);
    }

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

#if defined(__linux__) && defined(__aarch64__)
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
#endif

static int linux_write(FILE *fp, size_t base) {
    (void)base;
#if defined(__linux__) && defined(__aarch64__)
    {
        char tmp_obj[128];
        char tmp_exe[128];
        const char *rt_path = find_rt_posix();
        FILE *ofp;
        pid_t pid;
        int status = 0;
        int ok = 0;
        unsigned long p = (unsigned long)getpid();
        if (!rt_path) {
            fprintf(stderr, "ir4c: cannot find lib/arm64/rt_posix.c\n");
            return 0;
        }
        sprintf(tmp_obj, "/tmp/ir4c_%lu.o", p);
        sprintf(tmp_exe, "/tmp/ir4c_%lu.out", p);
        ofp = fopen(tmp_obj, "wb");
        if (!ofp || !write_elf64_obj(ofp)) {
            if (ofp)
                fclose(ofp);
            remove(tmp_obj);
            return 0;
        }
        fclose(ofp);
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
            fprintf(stderr, "ir4c: cc link failed for -t linux\n");
        }
        remove(tmp_obj);
        remove(tmp_exe);
        return ok;
    }
#else
    return write_elf64_obj(fp);
#endif
}

const Platform plat_arm64_linux = {"--linux", &be_arm64, 0x0000,    "linux", 1,
                                   NULL,      NULL,      linux_write, NULL,    ""};
