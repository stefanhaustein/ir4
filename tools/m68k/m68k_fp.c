/* m68k_fp.c - Minimal IEEE-754 binary32 wrapper for M68000 soft-float.
 * Compiled with -m68000 -msoft-float -Os -nostdlib -lgcc into src/backend/m68k_fp.h.
 */
__asm__(
    ".section .text.entry, \"ax\", @progbits\n"
    ".globl _fp_table\n"
    "_fp_table:\n"
    "    bra.w fp_add\n"
    "    bra.w fp_sub\n"
    "    bra.w fp_mul\n"
    "    bra.w fp_div\n"
    "    bra.w fp_neg\n"
    "    bra.w fp_cmp\n"
    "    bra.w fp_itof\n"
    "    bra.w fp_ftoi\n"
);

float fp_add(float a, float b) { return a + b; }
float fp_sub(float a, float b) { return a - b; }
float fp_mul(float a, float b) { return a * b; }
float fp_div(float a, float b) { return a / b; }
float fp_neg(float a)          { return -a; }

int fp_cmp(float a, float b) {
    if (a < b) return -1;
    if (a > b) return 1;
    if (a == b) return 0;
    return 2;
}

float fp_itof(int w) { return (float)w; }
int   fp_ftoi(float a) { return (int)a; }
