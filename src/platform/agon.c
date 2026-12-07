/* agon.c - Agon MOS (eZ80 ADL) executable stub for IR4th */
#include "backend/ez80.h"
#include "codebuf.h"
#include "frontend.h"

size_t be_ez80_rsp_off(void);
size_t be_ez80_rstack_top_off(void);

static size_t agon_base = 0x040000UL;

/* Minimum stack headroom required between end of BSS and initial SP. */
#define AGON_MIN_STACK 0x1000UL

static void agon_begin(size_t base) {
    size_t i;
    agon_base = base;
    /* Reserve JP start (4 bytes) + pad to 0x40 + "MOS" header (5 bytes) */
    cb_emit8(EZ80_JP);
    cb_emit24(0);
    for (i = 4; i < 0x40; i++)
        cb_emit8(0x00);
    cb_emit8('M');
    cb_emit8('O');
    cb_emit8('S');
    cb_emit8(0x00); /* header version 0 */
    cb_emit8(0x01); /* ADL = 1 (24-bit) */
}

static void agon_end(int main_idx) {
    const FnSig *sig = ir4_fn_sig(main_idx);
    u32 entry = (u32)cb_cur_addr();
    u32 top_sp = (agon_base < 0x0B0000UL) ? 0x0B0000UL : 0x0BB000UL;
    size_t rsp_off = be_ez80_rsp_off();
    size_t rtop_off = be_ez80_rstack_top_off();

    if (sig->in_cnt != 0 || sig->out_cnt > 1) {
        ir4_die("--agon requires 'main' with 0 inputs and at most 1 output");
    }

    cb_patch_globally24(1, entry);

    /* Preserve MOS entry HL (cmd tail ptr), IX (argv), BC (C = argc) in header pad 0x37..0x3F */
    cb_emit8(EZ80_LD_NN_HL);
    cb_emit24((u32)(agon_base + 0x37));
    cb_emit8(0xDD);
    cb_emit8(0x22);
    cb_emit24((u32)(agon_base + 0x3A));
    cb_emit8(0xED);
    cb_emit8(0x43);
    cb_emit24((u32)(agon_base + 0x3D));

    /* Preserve MOS IX (sysvars) and IY across program execution */
    cb_emit8(0xDD);
    cb_emit8(0xE5);
    cb_emit8(0xFD);
    cb_emit8(0xE5);

    /* Switch SP out of MOS's ~6 KB 0x0BE250 stack (right above sysvars/FatFS at 0x0BCxxx):
     * to 0x0B0000 for user-space binaries (< 0x0B0000), or 0x0BB000 for 0x0B0000 MOSlets. */
    cb_emit8(EZ80_LD_HL_N24);
    cb_emit24(0);
    cb_emit8(EZ80_ADD_HL_SP);
    cb_emit8(EZ80_LD_NN_HL);
    cb_emit24((u32)(agon_base + 0x34));
    cb_emit8(EZ80_LD_HL_N24);
    cb_emit24(top_sp);
    cb_emit8(EZ80_LD_SP_HL);

    /* Zero BSS segment before setting return stack pointer */
    {
        size_t bss_off;
        size_t bss_sz;
        (void)cb_alloc_data(0, 3);
        bss_off = cb_init_data_size();
        bss_sz = cb_data_size() - bss_off;
        if (bss_sz > 0) {
            cb_emit8(EZ80_LD_HL_N24);
            cb_add_data_reloc24(cb_pc(), bss_off);
            cb_emit24(0);
            cb_emit8_8(0x36, 0x00); /* LD (HL), 0 */
            if (bss_sz > 1) {
                cb_emit8(EZ80_LD_DE_N24);
                cb_add_data_reloc24(cb_pc(), bss_off + 1);
                cb_emit24(0);
                cb_emit8(EZ80_LD_BC_N24);
                cb_emit24((u32)(bss_sz - 1));
                cb_emit8(EZ80_ED);
                cb_emit8(EZ80_ED_LDIR);
            }
        }
    }

    /* Initialize BSS return stack pointer */
    cb_emit8(EZ80_LD_HL_N24);
    cb_add_data_reloc24(cb_pc(), rtop_off);
    cb_emit24(0);
    cb_emit8(EZ80_LD_NN_HL);
    cb_add_data_reloc24(cb_pc(), rsp_off);
    cb_emit24(0);

    cb_emit8(EZ80_CALL);
    cb_emit24((u32)sig->addr);

    if (sig->out_cnt == 1) {
        cb_emit8(EZ80_POP_BC); /* preserve main() return value in BC for test harness */
    } else {
        cb_emit8(EZ80_LD_BC_N24);
        cb_emit24(0);
    }
    {
        u32 exit_addr = (u32)cb_cur_addr();
        cb_patch_globally8(0x30, EZ80_JP);
        cb_patch_globally24(0x31, exit_addr);
    }
    cb_emit8(EZ80_LD_HL_NN);
    cb_emit24((u32)(agon_base + 0x34));
    cb_emit8(EZ80_LD_SP_HL);
    cb_emit8(0xFD);
    cb_emit8(0xE1);
    cb_emit8(0xDD);
    cb_emit8(0xE1);
    cb_emit8(0xC5); /* PUSH BC */
    cb_emit8(0xE1); /* POP HL: MOS exit code */
    cb_emit8(EZ80_RET);

    (void)cb_alloc_data(0, 3);
    {
        size_t bss_end = cb_cur_addr() + cb_data_size();
        if (agon_base >= (size_t)top_sp || bss_end > (size_t)top_sp) {
            char err[128];
            sprintf(err, "Agon binary end 0x%06lX exceeds SP limit 0x%06lX",
                    (unsigned long)bss_end, (unsigned long)top_sp);
            ir4_die(err);
        }
        if ((size_t)top_sp - bss_end < AGON_MIN_STACK) {
            char err[128];
            sprintf(err, "Agon binary end 0x%06lX leaves only %lu bytes for stack below 0x%06lX (need >= %lu)",
                    (unsigned long)bss_end, (unsigned long)((size_t)top_sp - bss_end),
                    (unsigned long)top_sp, (unsigned long)AGON_MIN_STACK);
            ir4_die(err);
        }
    }
}

const Platform plat_ez80_agon = {"--agon", &be_ez80, 0x040000UL, "agon", true,
                                 agon_begin, agon_end, NULL, NULL, "bin"};

#if defined(__EZ80__)
/* Override libagon.a(sbrk.o), which sets ___heaptop == __stack == 0x0B0000
 * with zero stack margin and overwrites the active C stack on OOM. */
char *_sbrkbase;

void *sbrk(size_t incr) {
    char *old_brk = _sbrkbase;
    size_t lim = 0x0AE800UL; /* Reserve 6 KB [0x0AE800..0x0B0000) for C stack */
    if ((size_t)old_brk >= lim || incr > lim - (size_t)old_brk)
        return 0;
    _sbrkbase = old_brk + incr;
    return old_brk;
}
#endif
