/* spectrum.c - Sinclair ZX Spectrum 48K (.tap) startup stub & writer for Z80 */
#include "codebuf.h"
#include "frontend.h"
#include "backend/z80.h"

#define SPECTRUM_BASE      0x6000 /* 24576: above 0x4000 screen + 0x5B00 sysvars/BASIC */
#define SPECTRUM_IM2_PAGE  0xFD   /* 0xFD00..0xFE00 vector table (all 0xFE -> JP at 0xFEFE) */
#define SPECTRUM_STACK_TOP 0xFCFE /* below IM2 vector table */
#define SPECTRUM_SAVED_SP  0xFF02 /* saved BASIC SP for clean RET */
#define SPECTRUM_FRAMES    0xFF04 /* 32-bit 50 Hz frame counter */
#define SPECTRUM_ISR_ADDR  0xFF08 /* 25-byte IM2 ISR */

static size_t spec_jp_off = 0;

static void spectrum_begin(size_t base) {
    (void)base;
    /* LD (SPECTRUM_SAVED_SP), SP */
    cb_emit8(0xED);
    cb_emit8(0x73);
    cb_emit16(SPECTRUM_SAVED_SP);
    /* LD SP, SPECTRUM_STACK_TOP */
    cb_emit8(0x31);
    cb_emit16(SPECTRUM_STACK_TOP);
    /* JP entry_addr (patched by spectrum_end) */
    spec_jp_off = cb_pc() + 1;
    cb_emit8_16(Z80_JP, 0x0000);
}

static void spectrum_end(int main_idx) {
    static const u8 isr_code[25] = {
        0xF5,             /* PUSH AF */
        0xE5,             /* PUSH HL */
        0x2A, 0x04, 0xFF, /* LD HL, (0xFF04) */
        0x23,             /* INC HL */
        0x22, 0x04, 0xFF, /* LD (0xFF04), HL */
        0x7C,             /* LD A, H */
        0xB5,             /* OR L */
        0x20, 0x07,       /* JR NZ, +7 */
        0x2A, 0x06, 0xFF, /* LD HL, (0xFF06) */
        0x23,             /* INC HL */
        0x22, 0x06, 0xFF, /* LD (0xFF06), HL */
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
        fprintf(stderr, "-t spectrum requires 'main' with 0 inputs and at most 1 output\n");
        exit(1);
    }

    cb_patch_globally16(spec_jp_off, entry_addr);

    /* DI */
    cb_emit8(0xF3);
    /* Fill 0xFD00..0xFE00 (257 bytes) with 0xFE */
    cb_emit8(0x21);
    cb_emit16((u16)SPECTRUM_IM2_PAGE << 8);
    cb_emit8(0x11);
    cb_emit16((u16)((SPECTRUM_IM2_PAGE << 8) + 1));
    cb_emit8(0x01);
    cb_emit16(0x0100);
    cb_emit8(0x36);
    cb_emit8(0xFE);
    cb_emit8(0xED);
    cb_emit8(0xB0);
    /* Zero 32-bit frame counter at 0xFF04..0xFF07 */
    cb_emit8(0x21);
    cb_emit16(SPECTRUM_FRAMES);
    cb_emit8(0x11);
    cb_emit16(SPECTRUM_FRAMES + 1);
    cb_emit8(0x01);
    cb_emit16(3);
    cb_emit8(0x36);
    cb_emit8(0x00);
    cb_emit8(0xED);
    cb_emit8(0xB0);
    /* Write JP SPECTRUM_ISR_ADDR at 0xFEFE */
    cb_emit8(0x3E);
    cb_emit8(0xC3);
    cb_emit8(0x32);
    cb_emit16(0xFEFE);
    cb_emit8(0x21);
    cb_emit16(SPECTRUM_ISR_ADDR);
    cb_emit8(0x22);
    cb_emit16(0xFEFF);
    /* Copy ISR to SPECTRUM_ISR_ADDR */
    cb_emit8(0x21);
    isr_ref_off = cb_pc();
    cb_emit16(0x0000);
    cb_emit8(0x11);
    cb_emit16(SPECTRUM_ISR_ADDR);
    cb_emit8(0x01);
    cb_emit16((u16)sizeof(isr_code));
    cb_emit8(0xED);
    cb_emit8(0xB0);
    /* LD A, 0xFD; LD I, A; IM 2; EI */
    cb_emit8(0x3E);
    cb_emit8(SPECTRUM_IM2_PAGE);
    cb_emit8(0xED);
    cb_emit8(0x47);
    cb_emit8(0xED);
    cb_emit8(0x5E);
    cb_emit8(0xFB);

    be_z80_emit_zero_bss();
    cb_emit8_16(Z80_CALL, sig->addr);
    if (sig->out_cnt == 1) {
        cb_emit8(0xC1); /* POP BC (return value for RANDOMIZE USR) */
    } else {
        cb_emit8(0x01); /* LD BC, 0 */
        cb_emit16(0x0000);
    }

    /* Restore Spectrum ROM IM1, I=0x3F, IY=0x5C3A, HL'=0x2758, BASIC SP, EI, RET */
    cb_emit8(0xF3);
    cb_emit8(0xD9); /* EXX */
    cb_emit8(0x21);
    cb_emit16(0x2758);
    cb_emit8(0xD9); /* EXX */
    cb_emit8(0x3E);
    cb_emit8(0x3F);
    cb_emit8(0xED);
    cb_emit8(0x47);
    cb_emit8(0xED);
    cb_emit8(0x56);
    cb_emit8(0xFD);
    cb_emit8(0x21);
    cb_emit16(0x5C3A);
    cb_emit8(0xED);
    cb_emit8(0x7B);
    cb_emit16(SPECTRUM_SAVED_SP);
    cb_emit8(0xFB);
    cb_emit8(Z80_RET);

    isr_src_addr = cb_cur_addr();
    cb_patch_globally16(isr_ref_off, isr_src_addr);
    for (i = 0; i < sizeof(isr_code); i++) {
        cb_emit8(isr_code[i]);
    }
}

static u8 xor_bytes(u8 init, const u8 *buf, size_t n) {
    size_t i;
    for (i = 0; i < n; i++) {
        init ^= buf[i];
    }
    return init;
}

static int write_tap_block(FILE *fp, u8 flag, const u8 *payload, size_t len) {
    u8 hdr[3];
    u8 chk = xor_bytes(flag, payload, len);
    cb_put_le16(hdr, (u16)(len + 2));
    hdr[2] = flag;
    if (fwrite(hdr, 1, 3, fp) != 3) {
        return 0;
    }
    if (len > 0 && fwrite(payload, 1, len, fp) != len) {
        return 0;
    }
    return fputc(chk, fp) != EOF;
}

static size_t emit_basic_int(u8 *dst, u16 val) {
    char num[8];
    int n = sprintf(num, "%u", (unsigned)val);
    memcpy(dst, num, (size_t)n);
    dst[n] = 0x0E; /* Spectrum embedded 5-byte number marker */
    dst[n + 1] = 0x00;
    dst[n + 2] = 0x00;
    cb_put_le16(&dst[n + 3], val);
    dst[n + 5] = 0x00;
    return (size_t)(n + 6);
}

static int spectrum_write(FILE *fp, size_t base) {
    size_t code_len = cb_pc();
    size_t data_sz = cb_data_size();
    size_t init_sz = cb_init_data_size();
    size_t raw_len = code_len + init_sz;
    u8 basic_buf[64];
    u8 tap_hdr[17];
    u8 blk_hdr[3];
    u8 chk_buf[512];
    const u8 *init_ptr;
    size_t bpos = 4;
    size_t line_len;
    size_t off;
    u8 chk;

    if (base + code_len + data_sz > (size_t)(SPECTRUM_IM2_PAGE << 8)) {
        ir4_die("Spectrum program exceeds 48K RAM below 0xFD00");
    }

    /* BASIC line 10: CLEAR (base-1):LOAD ""CODE :RANDOMIZE USR base */
    basic_buf[0] = 0x00;
    basic_buf[1] = 0x0A; /* line 10 (big-endian) */
    basic_buf[bpos++] = 0xFD; /* CLEAR */
    bpos += emit_basic_int(&basic_buf[bpos], (u16)(base - 1));
    basic_buf[bpos++] = 0x3A; /* : */
    basic_buf[bpos++] = 0xEF; /* LOAD */
    basic_buf[bpos++] = 0x22; /* " */
    basic_buf[bpos++] = 0x22; /* " */
    basic_buf[bpos++] = 0xAF; /* CODE */
    basic_buf[bpos++] = 0x3A; /* : */
    basic_buf[bpos++] = 0xF9; /* RANDOMIZE */
    basic_buf[bpos++] = 0xC0; /* USR */
    bpos += emit_basic_int(&basic_buf[bpos], (u16)base);
    basic_buf[bpos++] = 0x0D; /* NL */
    line_len = bpos - 4;
    cb_put_le16(&basic_buf[2], (u16)line_len);

    /* 1. BASIC header */
    tap_hdr[0] = 0x00; /* Program */
    memcpy(&tap_hdr[1], "IR4TH     ", 10);
    cb_put_le16(&tap_hdr[11], (u16)bpos);
    cb_put_le16(&tap_hdr[13], 10); /* autostart line 10 */
    cb_put_le16(&tap_hdr[15], (u16)bpos);
    if (!write_tap_block(fp, 0x00, tap_hdr, sizeof(tap_hdr))) {
        return 0;
    }

    /* 2. BASIC data */
    if (!write_tap_block(fp, 0xFF, basic_buf, bpos)) {
        return 0;
    }

    /* 3. CODE header */
    tap_hdr[0] = 0x03; /* Bytes */
    memcpy(&tap_hdr[1], "code      ", 10);
    cb_put_le16(&tap_hdr[11], (u16)raw_len);
    cb_put_le16(&tap_hdr[13], (u16)base);
    cb_put_le16(&tap_hdr[15], 0x8000);
    if (!write_tap_block(fp, 0x00, tap_hdr, sizeof(tap_hdr))) {
        return 0;
    }

    /* 4. CODE data */
    chk = 0xFF;
    for (off = 0; off < code_len; off += sizeof(chk_buf)) {
        size_t chunk = code_len - off;
        if (chunk > sizeof(chk_buf)) {
            chunk = sizeof(chk_buf);
        }
        cb_read_code(chk_buf, off, chunk);
        chk = xor_bytes(chk, chk_buf, chunk);
    }
    init_ptr = cb_init_data();
    if (init_sz > 0 && init_ptr) {
        chk = xor_bytes(chk, init_ptr, init_sz);
    }
    cb_put_le16(blk_hdr, (u16)(raw_len + 2));
    blk_hdr[2] = 0xFF;
    if (fwrite(blk_hdr, 1, 3, fp) != 3 || !cb_write_raw(fp, 1) || fputc(chk, fp) == EOF) {
        return 0;
    }
    return 1;
}

const Platform plat_z80_spectrum = {"--spectrum",     &be_z80,       SPECTRUM_BASE, "spectrum", 1,
                                    spectrum_begin, spectrum_end, spectrum_write, NULL,      "tap"};
