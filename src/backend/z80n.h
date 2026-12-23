/* z80n.h - Shared Z80N / ZX Spectrum Next 24-bit runtime layout & constants */
#ifndef BE_Z80N_H
#define BE_Z80N_H

#include "backend/z80.h"

/* Fixed pinned-RAM layout in MMU3 ($53 = $6000..$7FFF, Physical Page 11 = Bank 5 hi) */
#define ZXN24_BASE         0x6000U
#define ZXN24_STACK_TOP    0x7AFEU /* Hardware SP grows downward from $7AFE */
#define ZXN24_ESX_BUF      0x7B00U /* 256-byte pinned ESXDOS bounce buffer ($7B00..$7BFF) */
#define ZXN24_VPAGE_PAGE   0x7CU   /* Page-aligned vpage_to_phys[256] ($7C00..$7CFF) */
#define ZXN24_VPAGE_TBL    0x7C00U
#define ZXN24_IM2_PAGE     0x7DU   /* 257-byte IM2 vector table ($7D00..$7E00, all 0x7F) */
#define ZXN24_CUR_VPAGE    0x7E02U /* u8: active vpage in MMU4..5 ($8000..$BFFF), 0xFF = none */
#define ZXN24_CUR_BANK     0x7E03U /* u8: active IR4 code bank in MMU6..7 ($C000..$FFFF) */
#define ZXN24_FRAMES       0x7E04U /* u32: 50 Hz monotonic frame counter */
#define ZXN24_HEAP_END     0x7E08U /* u32: 24-bit dynamic __heap_end */
#define ZXN24_CUR_P0       0x7E0CU /* u8: active physical 8 KB page in MMU6 ($56) */
#define ZXN24_CUR_P1       0x7E0DU /* u8: active physical 8 KB page in MMU7 ($57) */
#define ZXN24_RET_SCRATCH  0x7E10U /* 10-byte scratch for >8-byte multi-value fn returns */
#define ZXN24_ARG_MAILBOX  0x7E1AU /* 230-byte "IR4A" command-line argument mailbox */
#define ZXN24_IM2_VEC      0x7F7FU /* JP ZXN24_ISR_ADDR */
#define ZXN24_ISR_ADDR     0x7F84U /* 25-byte IM2 50 Hz ISR */

#define ZXN24_WIN_DATA     0x8000U /* MMU4..5 16 KB Data Window ($8000..$BFFF) */
#define ZXN24_WIN_CODE     0xC000U /* MMU6..7 16 KB Code Window ($C000..$FFFF) */
#define ZXN24_WIN_SIZE     16384U
#define ZXN24_DATA_VBASE   0x008000UL /* Virtual 24-bit data/BSS/heap base (vpage 4+) */

#endif /* BE_Z80N_H */
