/* test_codebuf.c - Unit tests for codebuf little-endian & big-endian emission/patching */
#include "codebuf.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void ir4_die(const char *msg) {
    fprintf(stderr, "%s\n", msg);
    exit(1);
}

static void expect_bytes(const char *label, const u8 *got, const u8 *want, size_t n) {
    size_t i;
    if (memcmp(got, want, n) == 0)
        return;
    fprintf(stderr, "FAIL %s:\n  got :", label);
    for (i = 0; i < n; i++)
        fprintf(stderr, " %02X", got[i]);
    fprintf(stderr, "\n  want:");
    for (i = 0; i < n; i++)
        fprintf(stderr, " %02X", want[i]);
    fputc('\n', stderr);
    exit(1);
}

static void test_put_helpers(void) {
    u8 buf[4];
    const u8 be16[2] = {0x12, 0x34};
    const u8 le16[2] = {0x34, 0x12};
    const u8 be32[4] = {0x12, 0x34, 0x56, 0x78};
    const u8 le32[4] = {0x78, 0x56, 0x34, 0x12};

    cb_put_be16(buf, 0x1234U);
    expect_bytes("cb_put_be16", buf, be16, 2);
    cb_put_le16(buf, 0x1234U);
    expect_bytes("cb_put_le16", buf, le16, 2);

    cb_put_be32(buf, 0x12345678UL);
    expect_bytes("cb_put_be32", buf, be32, 4);
    cb_put_le32(buf, 0x12345678UL);
    expect_bytes("cb_put_le32", buf, le32, 4);
}

static void test_big_endian_mode(void) {
    u8 code[16];
    const u8 *data;
    size_t off_loc16, off_loc32, off_rel16, off_rel32, off_heap32;
    size_t off_drel_data, off_drel_code, data_sz;
    u32 heap_addr;

    const u8 want_code[16] = {
        0xAB, 0xCD,             /* cb_emit_be16 patched locally */
        0xDE, 0xAD, 0xBE, 0xEF, /* cb_emit_be32 patched locally */
        0x00, 0x04,             /* reloc16 -> data_base(0x200000) + 4 */
        0x00, 0x20, 0x00, 0x08, /* reloc32 -> data_base(0x200000) + 8 */
        0x00, 0x20, 0x00, 0x2E  /* heap reloc32 -> 0x200000 + 46 (0x2E) */
    };
    const u8 want_data[46] = {
        0x12, 0x34,                                     /* 0..1: u16 */
        0x12, 0x34, 0x56, 0x78,                         /* 2..5: u32 */
        0x12, 0x34,                                     /* 6..7: word(0x1234, 2) */
        0xFF, 0xFE,                                     /* 8..9: word(-2, 2) */
        0x12, 0x34, 0x56, 0x78,                         /* 10..13: word(0x12345678, 4) */
        0xFF, 0xFF, 0xFF, 0xFE,                         /* 14..17: word(-2, 4) */
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFE, /* 18..25: word(-2, 8) */
        0x00, 0x00, 0x00, 0x00, 0x12, 0x34, 0x56, 0x78, /* 26..33: word(0x12345678, 8) */
        0x00, 0x20, 0x00, 0x0A,                         /* 34..37: data init reloc -> 0x20000A */
        0x00, 0x10, 0x00, 0x30,                         /* 38..41: code init reloc -> 0x100030 */
        0xAA, 0xBB, 0xCC, 0xDD                          /* 42..45: trailing 4 bytes */
    };

    cb_reset(0x1000, true);

    off_loc16 = cb_pc();
    cb_emit_be16(0x1122U);
    off_loc32 = cb_pc();
    cb_emit_be32(0x33445566UL);
    cb_patch_locally_be16(off_loc16, 0xABCDU);
    cb_patch_locally_be32(off_loc32, 0xDEADBEEFUL);

    off_rel16 = cb_pc();
    cb_emit_be16(0);
    cb_add_data_reloc(off_rel16, 4);

    off_rel32 = cb_pc();
    cb_emit_be32(0);
    cb_add_data_reloc32(off_rel32, 8);

    off_heap32 = cb_pc();
    cb_emit_be32(0);
    cb_add_data_reloc32(off_heap32, CB_HEAP_START_OFF);

    cb_emit_data_u16(0x1234U);
    cb_emit_data_u32(0x12345678UL);
    cb_emit_data_word(0x1234, 2);
    cb_emit_data_word(-2, 2);
    cb_emit_data_word(0x12345678L, 4);
    cb_emit_data_word(-2, 4);
    cb_emit_data_word(-2, 8);
    cb_emit_data_word(0x12345678L, 8);

    off_drel_data = cb_data_size();
    cb_emit_data_word(0, 4);
    cb_add_data_init_reloc(off_drel_data, 0x0A, 4, false);

    off_drel_code = cb_data_size();
    cb_emit_data_word(0, 4);
    cb_add_data_init_reloc(off_drel_code, 0x30, 4, true);

    cb_emit_data_u32(0xAABBCCDDUL);

    data_sz = cb_data_size();
    if (data_sz != sizeof(want_data)) {
        fprintf(stderr, "FAIL data_sz: got %lu want %lu\n", (unsigned long)data_sz,
                (unsigned long)sizeof(want_data));
        exit(1);
    }

    cb_patch_data_relocs(0x200000UL);
    cb_patch_data_init_relocs_base(0x100000UL, 0x200000UL);

    cb_read_code(code, 0, sizeof(code));
    expect_bytes("be_code", code, want_code, sizeof(want_code));

    data = cb_init_data();
    expect_bytes("be_data", data, want_data, sizeof(want_data));

    heap_addr = (u32)(0x200000UL + data_sz);
    if (heap_addr != 0x20002EUL) {
        fprintf(stderr, "FAIL heap_addr\n");
        exit(1);
    }
}

static void test_little_endian_reset_and_spill_patch(void) {
    FILE *fp = tmpfile();
    u8 code[6];
    const u8 *data;
    size_t off_g16, off_g32, off_drel;
    const u8 want_code[6] = {0x34, 0x12, 0x78, 0x56, 0x34, 0x12};
    const u8 want_data[18] = {
        0x34, 0x12,                                     /* u16 */
        0x78, 0x56, 0x34, 0x12,                         /* u32 */
        0xFE, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, /* word(-2, 8) */
        0x0A, 0x00, 0x20, 0x00                          /* data init reloc -> 0x0020000A */
    };

    if (!fp)
        ir4_die("tmpfile failed");

    cb_reset(0x0100, false);
    cb_set_spill_file(fp);

    off_g16 = cb_pc();
    cb_emit_be16(0);
    off_g32 = cb_pc();
    cb_emit_be32(0);

    cb_flush();
    cb_patch_globally_be16(off_g16, 0x3412U);
    cb_patch_globally_be32(off_g32, 0x78563412UL);

    cb_emit_data_u16(0x1234U);
    cb_emit_data_u32(0x12345678UL);
    cb_emit_data_word(-2, 8);
    off_drel = cb_data_size();
    cb_emit_data_word(0, 4);
    cb_add_data_init_reloc(off_drel, 0x0A, 4, false);
    cb_patch_data_init_relocs_base(0x100000UL, 0x200000UL);

    cb_read_code(code, 0, sizeof(code));
    expect_bytes("le_spill_code", code, want_code, sizeof(want_code));

    data = cb_init_data();
    expect_bytes("le_data_after_be", data, want_data, sizeof(want_data));

    cb_cleanup();
    fclose(fp);
}

static void test_code_align(void) {
    u8 code[8];
    const u8 want[8] = {0x11, 0x00, 0x22, 0x90, 0x33, 0x00, 0x00, 0x00};

    cb_reset(0x1000, false);
    cb_emit8(0x11);
    cb_align(1, 0xAA); /* no-op */
    cb_align(2, 0x00); /* pads 1 byte -> pc 2 */
    cb_align(2, 0xBB); /* already aligned -> no-op */
    cb_emit8(0x22);    /* pc 3 */
    cb_align(4, 0x90); /* pads 1 byte -> pc 4 */
    cb_emit8(0x33);    /* pc 5 */
    cb_align(4, 0x00); /* pads 3 bytes -> pc 8 */

    if (cb_pc() != 8) {
        fprintf(stderr, "FAIL test_code_align pc=%lu\n", (unsigned long)cb_pc());
        exit(1);
    }
    cb_read_code(code, 0, sizeof(code));
    expect_bytes("cb_align", code, want, sizeof(want));
}

static void test_code_relocs(void) {
    size_t cur = 0;
    const CbReloc *r;

    cb_reset(0, true);
    cb_add_code_reloc32(0x10, 0);
    cb_add_code_reloc32(0x24, 1);
    if (cb_reloc_count(CB_REL_CODE) != 2) {
        fprintf(stderr, "FAIL code_reloc_count=%lu\n",
                (unsigned long)cb_reloc_count(CB_REL_CODE));
        exit(1);
    }
    r = cb_next_reloc(CB_REL_CODE, &cur);
    if (!r || cb_sec_pc(r->sec_id) + r->off != 0x10 || r->u.code.target_hunk != 0) {
        fprintf(stderr, "FAIL code_reloc[0]\n");
        exit(1);
    }
    r = cb_next_reloc(CB_REL_CODE, &cur);
    if (!r || cb_sec_pc(r->sec_id) + r->off != 0x24 || r->u.code.target_hunk != 1) {
        fprintf(stderr, "FAIL code_reloc[1]\n");
        exit(1);
    }
    cb_reset(0, false);
    if (cb_reloc_count(CB_REL_CODE) != 0) {
        fprintf(stderr, "FAIL code_reloc reset\n");
        exit(1);
    }
}

int main(void) {
    test_put_helpers();
    test_big_endian_mode();
    test_little_endian_reset_and_spill_patch();
    test_code_align();
    test_code_relocs();
    printf("OK: test_codebuf\n");
    return 0;
}
