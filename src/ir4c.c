/* ir4c.c - CLI driver for IR4th */
#include "codebuf.h"
#include "frontend.h"
#include "path.h"
#if IR4_TARGET_BC
#include "backend/bc.h"
#endif
#if IR4_TARGET_65816
#include "backend/65816.h"
#endif
#if IR4_TARGET_Z80_24
#include "backend/z80_24.h"
#endif

static const Platform *const platforms[] = {
#if IR4_TARGET_CPM
    &plat_z80_cpm, &plat_z80_cpm_ovl,
#endif
#if IR4_TARGET_ZX81
    &plat_z80_zx81,
#endif
#if IR4_TARGET_SPECTRUM
    &plat_z80_spectrum,
#endif
#if IR4_TARGET_ZXNEXT
    &plat_z80_zxnext,
#endif
#if IR4_TARGET_ZXNEXT_24
    &plat_z80_24_zxnext,
#endif
#if IR4_TARGET_MSX2
    &plat_z80_msx2,
#endif
#if IR4_TARGET_MSX2_24
    &plat_z80_24_msx2,
#endif
#if IR4_TARGET_AGON
    &plat_ez80_agon,
#endif
#if IR4_TARGET_SIM65
    &plat_6502_sim,
#endif
#if IR4_TARGET_X16GS
    &plat_65816_x16gs,
#endif
#if IR4_TARGET_C64
    &plat_6502_c64,
#endif
#if IR4_TARGET_X16
    &plat_6502_x16,
#endif
#if IR4_TARGET_MACOS
    &plat_arm64_macos,
#endif
#if IR4_TARGET_LINUX
    &plat_arm64_linux,
#endif
#if IR4_TARGET_ELF
    &plat_rv32_virt, &plat_rv32_obj,
#endif
#if IR4_TARGET_VIRT_M68K
    &plat_m68k_virt,
#endif
#if IR4_TARGET_AMIGA
    &plat_m68k_amiga,
#endif
#if IR4_TARGET_ATARI
    &plat_m68k_atari,
#endif
#if IR4_TARGET_BC
#ifdef IR4_HOST_WEB
    &plat_bc32,
#else
    &plat_bc32, &plat_web, &plat_web_js,
#endif
#endif
    NULL};

static void print_usage(void) {
    fprintf(stderr, "Usage: ir4c [-t z80|z80_24|ez80|6502|65816|arm64|macos|linux|rv32|m68k|bc32|web|web-js|cpm|cpm-ovl|zx81|spectrum|zxnext|zxnext_24|msx2|msx2_24|agon|sim65|x16gs|c64|x16|amiga|atari|virt|virt-m68k|obj] "
                    "[-b hex_addr] [-o out.bin] [-I dir] [-O0|-O1|-O<opts>|-O-<opts>] [--platform name] "
                    "[--zp hex_addr] [--stack-zp hex_addr] [--no-stack-zp] [--compact] [--rebuild] [--progress] <input.ir4>\n");
}

static void die_path_err(const char *prefix, const char *path) {
    char buf[300];
    sprintf(buf, "%s %.240s", prefix, path ? path : "");
    ir4_die(buf);
}

static void make_default_out(char *dst, size_t dst_sz, const char *in_path,
                             const Platform *plat, const Backend *be) {
    const char *ext;
    const char *p;
    const char *base_start = in_path;
    const char *dot = NULL;
    size_t stem_len;
    size_t ext_len;
    size_t need;

    if (plat && plat->default_ext) {
        ext = plat->default_ext;
        if (ext[0] == '.')
            ext++;
    } else {
        ext = "bin";
    }
    (void)be;

    for (p = in_path; *p; p++) {
        if (*p == '/' || *p == '\\' || *p == ':') {
            base_start = p + 1;
            dot = NULL;
        } else if (*p == '.' && p > base_start) {
            dot = p;
        }
    }

    stem_len = dot ? (size_t)(dot - in_path) : strlen(in_path);
    ext_len = strlen(ext);
    need = stem_len + (ext_len ? (1 + ext_len) : 0) + 1;
    if (stem_len == 0 || need > dst_sz) {
        if (ext_len)
            sprintf(dst, "out.%s", ext);
        else
            strcpy(dst, "out");
        return;
    }

    memcpy(dst, in_path, stem_len);
    if (ext_len) {
        dst[stem_len] = '.';
        memcpy(dst + stem_len + 1, ext, ext_len + 1);
    } else {
        dst[stem_len] = '\0';
    }

    if (strcmp(dst, in_path) == 0) {
        if (ext_len)
            sprintf(dst, "out.%s", ext);
        else
            strcpy(dst, "out");
    }
}

#ifdef IR4_HOST_X16GS
int main(void) {
    int argc = 1;
    char *argv_buf[2];
    char **argv = argv_buf;
#elif defined(IR4_HOST_AMIGA) || defined(IR4_HOST_ATARI) || defined(IR4_HOST_CPM) || defined(IR4_HOST_ZXNEXT) || defined(IR4_HOST_MSX2) || defined(IR4_HOST_WEB)
extern int sysargc(void);
extern int sysargv(int idx, char *buf, int max);

int main(void) {
    static char *ami_argv[32];
    static char ami_argbuf[512];
    int argc = sysargc();
    char **argv = ami_argv;
#else
int main(int argc, char **argv) {
#endif
#if IR4_TARGET_Z80
    const Backend *be = &be_z80;
    size_t base = 0x0100;
#elif IR4_TARGET_Z80_24
    const Backend *be = &be_z80_24;
    size_t base = 0x0100;
#elif IR4_TARGET_EZ80
    const Backend *be = &be_ez80;
    size_t base = 0x040000UL;
#elif IR4_TARGET_6502
    const Backend *be = &be_6502;
    size_t base = 0x0801;
#elif IR4_TARGET_65816
    const Backend *be = &be_65816;
    size_t base = 0x010000UL;
#elif IR4_TARGET_ARM64
    const Backend *be = &be_arm64;
    size_t base = 0x0000;
#elif IR4_TARGET_RV32
    const Backend *be = &be_rv32;
    size_t base = 0x0000;
#elif IR4_TARGET_M68K
    const Backend *be = &be_m68k;
    size_t base = 0x0000;
#elif IR4_TARGET_BC
    const Backend *be = &be_bc32;
    size_t base = 0x0100;
#else
#error "At least one IR4_TARGET_* backend must be enabled"
#endif
    const Platform *plat = NULL;
    const char *in_path = NULL;
    const char *out_path = NULL;
    static char default_out[256];
    const char *platform = NULL;
    int target_set = 0;
    int base_set = 0;
    int quiet = 0;
    u32 cfg_hash = 5381UL;
    int i;
    int j;
    FILE *in_fp;
    FILE *out_fp = NULL;

#ifdef IR4_HOST_X16GS
    if (argc <= 1) {
        volatile unsigned int ir4a_addr = 0x0500;
        const unsigned char *ir4a = (const unsigned char *)ir4a_addr;
        if (ir4a[0] == 'I' && ir4a[1] == 'R' && ir4a[2] == '4' && ir4a[3] == 'A') {
            static char *ir4a_argv[32];
            int n = (int)ir4a[4];
            const char *p = (const char *)(ir4a + 5);
            int k;
            if (n > 32)
                n = 32;
            for (k = 0; k < n; k++) {
                ir4a_argv[k] = (char *)p;
                p += strlen(p) + 1;
            }
            if (n > 1) {
                argc = n;
                argv = ir4a_argv;
            }
        }
    }
#endif

#ifdef IR4_HOST_X16GS
    argv_buf[0] = "ir4c";
    argv_buf[1] = NULL;
#elif defined(IR4_HOST_AMIGA) || defined(IR4_HOST_ATARI) || defined(IR4_HOST_CPM) || defined(IR4_HOST_ZXNEXT) || defined(IR4_HOST_MSX2) || defined(IR4_HOST_WEB)
    argc = path_collect_sysargv(argc, sysargv, ami_argv, 32, ami_argbuf, (int)sizeof(ami_argbuf));
#endif
    path_set_exe(argc > 0 ? argv[0] : NULL);

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-t") == 0 && i + 1 < argc) {
            i++;
            target_set = 1;
            if (0) {
#if IR4_TARGET_Z80
            } else if (strcmp(argv[i], "z80") == 0) {
                be = &be_z80;
                if (!base_set)
                    base = 0x0100;
#endif
#if IR4_TARGET_Z80_24
            } else if (strcmp(argv[i], "z80_24") == 0) {
                be = &be_z80_24;
                if (!base_set)
                    base = 0x0100;
#endif
#if IR4_TARGET_6502
            } else if (strcmp(argv[i], "6502") == 0) {
                be = &be_6502;
                if (!base_set)
                    base = 0x0801;
#endif
#if IR4_TARGET_65816
            } else if (strcmp(argv[i], "65816") == 0) {
                be = &be_65816;
                if (!base_set)
                    base = 0x010000UL;
#endif
#if IR4_TARGET_ARM64
            } else if (strcmp(argv[i], "arm64") == 0) {
                be = &be_arm64;
                if (!base_set)
                    base = 0x0000;
#endif
#if IR4_TARGET_EZ80
            } else if (strcmp(argv[i], "ez80") == 0) {
                be = &be_ez80;
                if (!base_set)
                    base = 0x040000UL;
#endif
#if IR4_TARGET_RV32
            } else if (strcmp(argv[i], "rv32") == 0) {
                be = &be_rv32;
                if (!base_set)
                    base = 0x0000;
#endif
#if IR4_TARGET_M68K
            } else if (strcmp(argv[i], "m68k") == 0) {
                be = &be_m68k;
                if (!base_set)
                    base = 0x0000;
#endif
            } else {
                const Platform *matched = NULL;
                for (j = 0; platforms[j]; j++) {
                    if (strcmp(argv[i], platforms[j]->flag + 2) == 0) {
                        matched = platforms[j];
                        break;
                    }
                }
                if (!matched) {
                    fprintf(stderr, "Unknown target: %s\n", argv[i]);
                    return 1;
                }
                if (plat != NULL) {
                    fprintf(stderr, "%s and -t %s cannot be combined\n", plat->flag, argv[i]);
                    return 1;
                }
                plat = matched;
                be = plat->be;
                if (!base_set)
                    base = plat->default_base;
                if (!platform && plat->req_platform)
                    platform = plat->req_platform;
            }
        } else if (strcmp(argv[i], "-b") == 0 && i + 1 < argc) {
            i++;
            base = (size_t)strtoul(argv[i], NULL, 0);
            base_set = 1;
        } else if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) {
            i++;
            out_path = argv[i];
        } else if (strcmp(argv[i], "-I") == 0 && i + 1 < argc) {
            i++;
            ir4_add_lib_root(argv[i]);
        } else if (strncmp(argv[i], "-I", 2) == 0 && argv[i][2] != '\0') {
            ir4_add_lib_root(argv[i] + 2);
        } else if (strncmp(argv[i], "-O", 2) == 0) {
            const char *opt_s = argv[i] + 2;
            if (strcmp(opt_s, "0") == 0) {
                ir4_set_opt_mask(0);
            } else if (opt_s[0] == '\0' || strcmp(opt_s, "1") == 0) {
                ir4_set_opt_mask(IR4_OPT_ALL);
            } else {
                int neg = (opt_s[0] == '-');
                const char *p = neg ? (opt_s + 1) : opt_s;
                u32 mask = 0;
                if (*p == '\0') {
                    print_usage();
                    return 1;
                }
                while (*p) {
                    if (*p < 'a' || *p > 'z') {
                        print_usage();
                        return 1;
                    }
                    mask |= IR4_OPT_BIT(*p);
                    p++;
                }
                ir4_set_opt_mask(neg ? (IR4_OPT_ALL & ~mask) : mask);
            }
        } else if (strcmp(argv[i], "--no-asm-check") == 0) {
            ir4_set_asm_check(0);
        } else if (strcmp(argv[i], "--platform") == 0 && i + 1 < argc) {
            i++;
            platform = argv[i];
#if IR4_TARGET_6502
        } else if (strcmp(argv[i], "--zp") == 0 && i + 1 < argc) {
            u8 zp;
            i++;
            zp = (u8)strtoul(argv[i], NULL, 0);
            be_6502_set_zp(zp);
            cfg_hash = ir4_hash_u8(ir4_hash_u8(cfg_hash, 1), zp);
        } else if (strcmp(argv[i], "--stack-zp") == 0 && i + 1 < argc) {
            const char *arg;
            char *colon;
            u8 zp_base;
            u8 zp_init = 0;
            i++;
            arg = argv[i];
            zp_base = (u8)strtoul(arg, &colon, 0);
            if (colon && *colon == ':') {
                zp_init = (u8)strtoul(colon + 1, NULL, 0);
            }
            be_6502_set_stack_zp(zp_base, zp_init);
            cfg_hash = ir4_hash_u8(ir4_hash_u8(ir4_hash_u8(cfg_hash, 2), zp_base), zp_init);
        } else if (strcmp(argv[i], "--no-stack-zp") == 0) {
            be_6502_set_stack_zp(0, 0);
            cfg_hash = ir4_hash_u8(ir4_hash_u8(ir4_hash_u8(cfg_hash, 2), 0), 0);
        } else if (strcmp(argv[i], "--compact") == 0) {
            be_6502_set_compact(1);
#endif
        } else if (strcmp(argv[i], "--rebuild") == 0) {
            ir4_set_rebuild(1);
        } else if (strcmp(argv[i], "--progress") == 0) {
            ir4_set_progress(1);
        } else if (strcmp(argv[i], "--quiet") == 0 || strcmp(argv[i], "-q") == 0) {
            quiet = 1;
        } else if (strcmp(argv[i], "--errfile") == 0 && i + 1 < argc) {
            i++;
            ir4_set_errfile(argv[i]);
        } else if (argv[i][0] == '-') {
            print_usage();
            return 1;
        } else {
            in_path = argv[i];
        }
    }

#if defined(IR4_HOST_X16GS) || defined(IR4_HOST_ZXNEXT) || defined(IR4_HOST_MSX2) || defined(IR4_HOST_WEB)
    if (!plat && !target_set && platforms[0] != NULL) {
        plat = platforms[0];
        be = plat->be;
        if (!base_set)
            base = plat->default_base;
        if (!platform && plat->req_platform)
            platform = plat->req_platform;
    }
#endif
#ifdef IR4_HOST_WEB
    if (!platform)
        platform = "web";
#endif

    if (plat) {
        if (!target_set) {
            be = plat->be;
        } else if (be != plat->be) {
            fprintf(stderr, "%s requires -t %s\n", plat->flag, plat->be->name);
            return 1;
        }
        if (!base_set) {
            base = plat->default_base;
        }
    }

    if (!in_path) {
#if defined(IR4_HOST_X16GS) || defined(IR4_HOST_ZXNEXT) || defined(IR4_HOST_MSX2)
        static char in_buf[128];
        static char out_buf[128];
        size_t len;
        printf("Input (.ir4): ");
        fflush(stdout);
        if (!fgets(in_buf, sizeof(in_buf), stdin))
            return 1;
        len = strlen(in_buf);
        while (len > 0 && (in_buf[len - 1] == '\n' || in_buf[len - 1] == '\r'))
            in_buf[--len] = '\0';
        if (len == 0)
            return 1;
        in_path = in_buf;
        if (!out_path) {
            make_default_out(default_out, sizeof(default_out), in_path, plat, be);
            out_path = default_out;
        }
        printf("Output [%s]: ", out_path);
        fflush(stdout);
        if (fgets(out_buf, sizeof(out_buf), stdin)) {
            len = strlen(out_buf);
            while (len > 0 && (out_buf[len - 1] == '\n' || out_buf[len - 1] == '\r'))
                out_buf[--len] = '\0';
            if (len > 0)
                out_path = out_buf;
        }
#else
        print_usage();
        return 1;
#endif
    }

    if (!out_path) {
        make_default_out(default_out, sizeof(default_out), in_path, plat, be);
        out_path = default_out;
    }

    in_fp = fopen(in_path, "r");
    if (!in_fp) {
        die_path_err("cannot open input", in_path);
    }

    cb_reset(base, be->big_endian);
#if IR4_TARGET_Z80
    be_z80_set_trampoline(0);
    be_z80_set_z80n(0);
#endif
#if IR4_TARGET_Z80_24
    be_z80_24_configure(NULL);
#endif
    if (!(plat && plat->write)) {
        out_fp = fopen(out_path, "w+b");
        if (!out_fp) {
            if (in_fp != stdin)
                fclose(in_fp);
            die_path_err("cannot open output", out_path);
        }
        cb_set_spill_file(out_fp);
    }
#if IR4_TARGET_ELF
    be_rv32_set_obj(plat == &plat_rv32_obj);
#endif
    if (plat && plat->begin) {
        plat->begin(base);
    }
    if (plat && plat->flag)
        cfg_hash = ir4_hash_bytes(cfg_hash, plat->flag, strlen(plat->flag));
#if IR4_TARGET_6502
    if (be == &be_6502)
        cfg_hash = ir4_hash_u8(ir4_hash_u8(cfg_hash, 3), (u8)be_6502_get_compact());
#endif
    ir4_set_obj_dir(out_path, base, cfg_hash);
    ir4_compile_stream(in_fp, in_path, be, platform);
    /* lexer.c closes sf->fp on EOF to conserve file handles on 8-slot targets */

    if (plat && plat->end) {
        int main_idx = ir4_find_fn("main");
        if (plat->needs_main && main_idx < 0) {
            ir4_status_clear();
            fprintf(stderr, "%s requires a 'main' function\n", plat->flag);
            if (out_fp)
                fclose(out_fp);
            cb_cleanup();
            return 1;
        }
        plat->end(main_idx);
    }

    /* Place data segment right after code on 16/24-bit targets */
#if IR4_TARGET_ARM64
    if (be != &be_arm64)
#endif
#if IR4_TARGET_RV32
    if (be != &be_rv32)
#endif
#if IR4_TARGET_M68K
    if (be != &be_m68k)
#endif
    {
        size_t data_addr;
        if (be->code_align > 1) {
            u8 join_align = (be->word_bytes > be->code_align) ? be->word_bytes : be->code_align;
            cb_align(join_align, 0);
        }
        (void)cb_alloc_data(0, be->word_bytes);
        data_addr = cb_data_base() ? cb_data_base()
                                   : (cb_is_banked() ? (cb_get_bank(0).base + cb_get_bank(0).len)
                                                     : cb_cur_addr());
        cb_patch_data_relocs(data_addr);
    }

    ir4_status_file("Writing", out_path, 0);
    if (!out_fp) {
        out_fp = fopen(out_path, "wb");
        if (!out_fp) {
            die_path_err("cannot open output", out_path);
        }
    }

    if (plat && plat->write) {
#if IR4_TARGET_X16GS
        x16gs_set_out_path(out_path);
#endif
#if IR4_TARGET_X16
        x16_set_out_path(out_path);
#endif
#if IR4_TARGET_CPM
        cpm_ovl_set_out_path(out_path);
#endif
#if IR4_TARGET_MSX2 || IR4_TARGET_MSX2_24
        msx2_set_out_path(out_path);
#endif
        if (!plat->write(out_fp, base)) {
            fclose(out_fp);
            die_path_err("write failed:", out_path);
        }
    } else {
        int pad_align = 1;
#if IR4_TARGET_ARM64
        pad_align = (be != &be_arm64);
#endif
        if (!cb_write_raw(out_fp, pad_align)) {
            fclose(out_fp);
            die_path_err("write failed:", out_path);
        }
    }
    if (fflush(out_fp) != 0) {
        fclose(out_fp);
        die_path_err("write failed:", out_path);
    }
    ir4_status_clear();

    if (!quiet) {
        printf("Compiled %s -> %s (target: %s, base: 0x%04lX, size: %lu bytes)\n", in_path, out_path,
               be->name, (unsigned long)base, (unsigned long)cb_pc());
    }

    fclose(out_fp);
    cb_cleanup();
    return 0;
}
