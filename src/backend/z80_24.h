/* z80_24.h - Platform-neutral Z80 24-bit pointer (16x24) backend configuration */
#ifndef BE_Z80_24_H
#define BE_Z80_24_H

#include "backend/z80.h"

typedef struct {
    u16 bank_call_addr;   /* 6-byte veneer trampoline (CALL bank_call; .db bank; .dw addr) */
    u16 icall_addr;       /* 24-bit indirect call trampoline (E = bank, HL = addr16) */
    u16 materialize_addr; /* E:HL (24-bit vaddr) -> HL (16-bit window ptr); preserves BC */
    u16 bcopy_addr;       /* OP_BCOPY helper ([SP+2]=len, [SP+4..7]=src, [SP+8..11]=dst) */
    u16 ret_scratch_addr; /* 10-byte pinned scratch for >8-byte multi-value returns */
    u16 max_win_off;      /* Max inline post-materialize offset (e.g. 8188 Next, 16380 MSX2) */
    u8 has_z80n_mul;      /* 1 = emit Z80N MUL D, E (0xED 0x30); 0 = standard Z80 shift-add */
    u8 page_shift;        /* Optional: log2(vpage size), e.g. 13 for Next 8 KB pages (0 = off) */
    u8 win_base_hi;       /* High byte of data window base, e.g. 0x80 for $8000 */
} BeZ80_24Config;

void be_z80_24_configure(const BeZ80_24Config *cfg);

#endif /* BE_Z80_24_H */
