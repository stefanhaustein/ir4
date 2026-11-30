/* m68k.h - Motorola 68000 definitions and backend helpers */
#ifndef M68K_H
#define M68K_H

#include "ir4.h"

#define M68K_D0 0
#define M68K_D1 1
#define M68K_D2 2
#define M68K_D3 3
#define M68K_D4 4
#define M68K_D5 5
#define M68K_D6 6
#define M68K_D7 7

#define M68K_A0 8
#define M68K_A1 9
#define M68K_A2 10
#define M68K_A3 11
#define M68K_A4 12
#define M68K_A5 13 /* Data segment base pointer */
#define M68K_FP 14 /* A6: Frame pointer */
#define M68K_SP 15 /* A7: Stack pointer */

void be_m68k_set_load_base(u32 base);
u32 be_m68k_get_load_base(void);
void be_m68k_set_hunk(int hunk);

#endif /* M68K_H */
