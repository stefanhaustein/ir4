/* zxnext.c - Sinclair ZX Spectrum Next (.nex v1.2) startup stub & writer for Z80N */
#include "codebuf.h"
#include "frontend.h"
#include "backend/z80.h"

#define ZXNEXT_BASE      0x8000 /* Bank 2 (0x8000..0xBFFF) + Bank 0 (0xC000..0xDCFF) */
#define ZXNEXT_IM2_PAGE  0xDD   /* 0xDD00..0xDE00 vector table (all 0xDF -> JP at 0xDFDF) */
#define ZXNEXT_IM2_VEC   0xDFDF
#define ZXNEXT_STACK_TOP 0xDCFE /* below IM2 vector table; 0xE000..0xFFFF free for MMU slot 7 */
#define ZXNEXT_FRAMES    0xDF04 /* 32-bit 50 Hz frame counter */
#define ZXNEXT_ISR_ADDR  0xDF08 /* 25-byte IM2 ISR */

static size_t zxnext_jp_off = 0;

static void zxnext_begin(size_t base) {
    (void)base;
    /* LD SP, ZXNEXT_STACK_TOP */
    cb_emit8(0x31);
    cb_emit16(ZXNEXT_STACK_TOP);
    /* JP entry_addr (patched by zxnext_end) */
    zxnext_jp_off = cb_pc() + 1;
    cb_emit8_16(Z80_JP, 0x0000);
}

static void zxnext_end(int main_idx) {
    static const u8 isr_code[25] = {
        0xF5,             /* PUSH AF */
        0xE5,             /* PUSH HL */
        0x2A, 0x04, 0xDF, /* LD HL, (0xDF04) */
        0x23,             /* INC HL */
        0x22, 0x04, 0xDF, /* LD (0xDF04), HL */
        0x7C,             /* LD A, H */
        0xB5,             /* OR L */
        0x20, 0x07,       /* JR NZ, +7 */
        0x2A, 0x06, 0xDF, /* LD HL, (0xDF06) */
        0x23,             /* INC HL */
        0x22, 0x06, 0xDF, /* LD (0xDF06), HL */
        0xE1,             /* POP HL */
        0xF1,             /* POP AF */
        0xFB,             /* EI */
        0xED, 0x4D        /* RETI */
    };
    const FnSig *sig = ir4_fn_sig(main_idx);
    u16 entry_addr = cb_cur_addr();
    size_t isr_ref_off;
    u16 isr_src_addr;
    size_t i;

    if (sig->in_cnt != 0 || sig->out_cnt > 1) {
        fprintf(stderr, "-t zxnext requires 'main' with 0 inputs and at most 1 output\n");
        exit(1);
    }

    cb_patch_globally16(zxnext_jp_off, entry_addr);

    /* DI */
    cb_emit8(0xF3);
    /* Z80N: NEXTREG 0x07, 3 (28 MHz CPU speed) */
    cb_emit8(0xED);
    cb_emit8(0x91);
    cb_emit8(0x07);
    cb_emit8(0x03);
    /* Fill 0xDD00..0xDE00 (257 bytes) with 0xDF */
    cb_emit8(0x21);
    cb_emit16((u16)ZXNEXT_IM2_PAGE << 8);
    cb_emit8(0x11);
    cb_emit16((u16)((ZXNEXT_IM2_PAGE << 8) + 1));
    cb_emit8(0x01);
    cb_emit16(0x0100);
    cb_emit8(0x36);
    cb_emit8(0xDF);
    cb_emit8(0xED);
    cb_emit8(0xB0);
    /* Zero 32-bit frame counter at 0xDF04..0xDF07 */
    cb_emit8(0x21);
    cb_emit16(ZXNEXT_FRAMES);
    cb_emit8(0x11);
    cb_emit16(ZXNEXT_FRAMES + 1);
    cb_emit8(0x01);
    cb_emit16(3);
    cb_emit8(0x36);
    cb_emit8(0x00);
    cb_emit8(0xED);
    cb_emit8(0xB0);
    /* Write JP ZXNEXT_ISR_ADDR at 0xDFDF */
    cb_emit8(0x3E);
    cb_emit8(0xC3);
    cb_emit8(0x32);
    cb_emit16(ZXNEXT_IM2_VEC);
    cb_emit8(0x21);
    cb_emit16(ZXNEXT_ISR_ADDR);
    cb_emit8(0x22);
    cb_emit16(ZXNEXT_IM2_VEC + 1);
    /* Copy ISR to ZXNEXT_ISR_ADDR */
    cb_emit8(0x21);
    isr_ref_off = cb_pc();
    cb_emit16(0x0000);
    cb_emit8(0x11);
    cb_emit16(ZXNEXT_ISR_ADDR);
    cb_emit8(0x01);
    cb_emit16((u16)sizeof(isr_code));
    cb_emit8(0xED);
    cb_emit8(0xB0);
    /* LD A, 0xDD; LD I, A; IM 2; EI */
    cb_emit8(0x3E);
    cb_emit8(ZXNEXT_IM2_PAGE);
    cb_emit8(0xED);
    cb_emit8(0x47);
    cb_emit8(0xED);
    cb_emit8(0x5E);
    cb_emit8(0xFB);

    be_z80_emit_zero_bss();
    cb_emit8_16(Z80_CALL, sig->addr);
    if (sig->out_cnt == 1) {
        cb_emit8(0xC1); /* POP BC (return value) */
    }
    /* Park safely with interrupts enabled so screen remains visible */
    cb_emit8(0xFB); /* EI */
    cb_emit8(0x76); /* HALT */
    cb_emit8(0x18); /* JR -3 */
    cb_emit8(0xFD);

    isr_src_addr = cb_cur_addr();
    cb_patch_globally16(isr_ref_off, isr_src_addr);
    for (i = 0; i < sizeof(isr_code); i++) {
        cb_emit8(isr_code[i]);
    }
}

static int zxnext_write(FILE *fp, size_t base) {
    size_t code_len = cb_pc();
    size_t data_sz = cb_data_size();
    size_t init_sz = cb_init_data_size();
    size_t raw_len = code_len + init_sz;
    u8 hdr[512];
    u8 *bank_buf;
    size_t total_banks;
    size_t b;
    const u8 *init_ptr;

    if (base != ZXNEXT_BASE) {
        ir4_die("zxnext requires base address 0x8000");
    }
    if (base + code_len + data_sz > (size_t)(ZXNEXT_IM2_PAGE << 8)) {
        ir4_die("ZX Spectrum Next program exceeds RAM below 0xDD00");
    }

    total_banks = (raw_len > 16384) ? 2 : 1;

    memset(hdr, 0, sizeof(hdr));
    memcpy(hdr, "NextV1.2", 8);
    hdr[8] = 0;                 /* 768K+ */
    hdr[9] = (u8)total_banks;   /* number of 16K banks */
    hdr[10] = 0;                /* no loading screen */
    hdr[11] = 0;                /* border 0 */
    cb_put_le16(&hdr[12], ZXNEXT_STACK_TOP);
    cb_put_le16(&hdr[14], (u16)base);
    hdr[18 + 2] = 1;            /* Bank 2: 0x8000..0xBFFF */
    if (total_banks > 1) {
        hdr[18 + 0] = 1;        /* Bank 0: 0xC000..0xFFFF */
    }
    hdr[139] = 0;               /* entry bank = 0 (default 5,2,0 mapping) */

    if (fwrite(hdr, 1, sizeof(hdr), fp) != sizeof(hdr)) {
        return 0;
    }

    bank_buf = (u8 *)calloc(total_banks, 16384);
    if (!bank_buf) {
        return 0;
    }
    if (code_len > 0) {
        cb_read_code(bank_buf, 0, code_len);
    }
    init_ptr = cb_init_data();
    if (init_sz > 0 && init_ptr) {
        memcpy(bank_buf + code_len, init_ptr, init_sz);
    }

    /* .nex bank order is 5, 2, 0, 1, ... so Bank 2 (offset 0) precedes Bank 0 (offset 16384) */
    for (b = 0; b < total_banks; b++) {
        if (fwrite(bank_buf + b * 16384, 1, 16384, fp) != 16384) {
            free(bank_buf);
            return 0;
        }
    }
    free(bank_buf);
    return 1;
}

const Platform plat_z80_zxnext = {"--zxnext",   &be_z80,    ZXNEXT_BASE,  "zxnext", 1,
                                  zxnext_begin, zxnext_end, zxnext_write, NULL,     "nex"};
