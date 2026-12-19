# End-to-End Example: Fibonacci

This walkthrough shows how IR4(th) lowers a small recursive function from clean, frontend-emitted IR4(th) down to native machine code for two contrasting CPUs: Z80 (8-bit, 16-bit native word, stack-oriented lowering) and Motorola 68000 (32-bit, 32-bit native word, register-stack lowering via reg_lower).

## 1. High-Level Source

Suppose your language frontend is compiling a small recursive Fibonacci program (shown here in Pascal; the same lowering applies to C or any other imperative frontend):

```pascal
program FibDemo;

function Fib(n: Integer): Integer;
begin
  if n < 2 then
    Fib := n
  else
    Fib := Fib(n - 1) + Fib(n - 2);
end;

begin
  WriteLn(Fib(10));
end.
```

## 2. Target IR4(th)

A clean frontend emits the following target-independent IR4(th) (save as fib.ir4):

```forth
require "stdio.ir4"

fn fib ( n :i -> :i )
  n 2 < if n return then
  n 1 - fib n 2 - fib +
end

fn main ( -> :i )
  10 fib typei cr
  0
end
```

Compile the same fib.ir4 directly to both CP/M (Z80) and AmigaOS (m68k):

```sh
./build/ir4c -t cpm   -o fib.com fib.ir4
./build/ir4c -t amiga -o fib     fib.ir4
```

This produces two complete runnable executables (printing `55`):

- fib.com (CP/M, Z80): 692 bytes total, including startup, decimal formatting, and BDOS console output
- fib (AmigaOS HUNK, m68k): 2,044 bytes total (1,564-byte code hunk), including dos.library startup and output

Key points in this IR4(th) representation:

- :i is the target-native signed integer width (16-bit on Z80, 32-bit on m68k), so the exact same fib.ir4 compiles unchanged for both CPUs.
- `n 2 < if` lets both backends fuse the comparison directly with the conditional branch.
- `n 1 - fib n 2 - fib +` leaves the first recursive result on the evaluation stack while computing the second call.
- `require "stdio.ir4"` resolves along the platform fallback chain (`lib/cpm/` or `lib/amiga/` → `lib/`), and reachability dead-code elimination keeps only the helpers actually called (`typei`, `cr`, and console output).

## 3. Z80 Machine Code (CP/M, 16-bit :i)

Disassembly of fib (78 bytes) and main (21 bytes) inside fib.com (load address `0x0100`):

```asm
; fib (0x02c4..0x0311, 78 bytes)
02c4: 21 02 00    LD HL, 0x0002     ; load parameter n from caller stack slot
02c7: 39          ADD HL, SP
02c8: 5e          LD E, (HL)
02c9: 23          INC HL
02ca: 56          LD D, (HL)
02cb: 62          LD H, D
02cc: 6b          LD L, E
02cd: 11 02 00    LD DE, 0x0002     ; fused n 2 < if (signed 16-bit compare)
02d0: b7          OR A
02d1: ed 52       SBC HL, DE
02d3: ea db 02    JP PE, 0x02db
02d6: fa e1 02    JP M, 0x02e1      ; n < 2 -> base case
02d9: 18 03       JR 0x02de
02db: f2 e1 02    JP P, 0x02e1      ; n < 2 (with overflow) -> base case
02de: c3 ec 02    JP 0x02ec         ; else -> recursive case

; base case: n return
02e1: 21 02 00    LD HL, 0x0002     ; load n into DE
02e4: 39          ADD HL, SP
02e5: 5e          LD E, (HL)
02e6: 23          INC HL
02e7: 56          LD D, (HL)
02e8: e1          POP HL            ; pop return address
02e9: f1          POP AF            ; discard parameter n
02ea: d5          PUSH DE           ; push return value
02eb: e9          JP (HL)           ; return

; recursive case: n 1 - fib n 2 - fib +
02ec: 21 02 00    LD HL, 0x0002     ; load n
02ef: 39          ADD HL, SP
02f0: 5e          LD E, (HL)
02f1: 23          INC HL
02f2: 56          LD D, (HL)
02f3: 62          LD H, D
02f4: 6b          LD L, E
02f5: 2b          DEC HL            ; n - 1
02f6: e5          PUSH HL
02f7: cd c4 02    CALL 0x02c4       ; leaves fib(n - 1) on stack

02fa: 21 04 00    LD HL, 0x0004     ; load n (SP shifted by +2 for fib(n - 1))
02fd: 39          ADD HL, SP
02fe: 5e          LD E, (HL)
02ff: 23          INC HL
0300: 56          LD D, (HL)
0301: 62          LD H, D
0302: 6b          LD L, E
0303: 2b          DEC HL            ; n - 2
0304: 2b          DEC HL
0305: e5          PUSH HL
0306: cd c4 02    CALL 0x02c4       ; leaves fib(n - 2) on stack

0309: d1          POP DE            ; +
030a: e1          POP HL
030b: 19          ADD HL, DE
030c: 54          LD D, H
030d: 5d          LD E, L
030e: e1          POP HL            ; pop return address
030f: f1          POP AF            ; discard parameter n
0310: d5          PUSH DE           ; push return value
0311: e9          JP (HL)           ; return

; main (0x0312..0x0326, 21 bytes)
0312: 21 0a 00    LD HL, 0x000a     ; 10 fib
0315: e5          PUSH HL
0316: cd c4 02    CALL 0x02c4
0319: cd 7c 02    CALL 0x027c       ; typei
031c: cd b1 01    CALL 0x01b1       ; cr
031f: 21 00 00    LD HL, 0x0000     ; return 0
0322: 54          LD D, H
0323: 5d          LD E, L
0324: e1          POP HL
0325: d5          PUSH DE
0326: e9          JP (HL)
```

Key Z80 backend behaviors visible here:

- Stack-based calling convention: arguments are pushed on the hardware stack and the callee cleans them, pushing its return value before `JP (HL)`.
- Immediate lowering folds `1 -` to `DEC HL` and `2 -` to `DEC HL; DEC HL`.
- The evaluation stack maps directly onto the Z80 stack, so `fib(n - 1)` stays on the stack naturally while `fib(n - 2)` runs (the second parameter offset adjusts from `0x0002` to `0x0004`), followed by `POP DE; POP HL; ADD HL, DE`.

## 4. Motorola 68000 Machine Code (AmigaOS, 32-bit :i)

Disassembly of fib (70 bytes, 21 instructions) and main (24 bytes, 6 instructions) extracted from the Amiga HUNK code section with `m68k-elf-objdump -D -b binary -m m68k:68000`:

```asm
; fib (0x0558..0x059d, 70 bytes)
 558: 4e56 fff0      linkw %fp,#-16          ; spill slot + saved d7
 55c: 2d47 fff0      movel %d7,%fp@(-16)
 560: 2e00           movel %d0,%d7           ; parameter n in d7
 562: 7a02           moveq #2,%d5            ; fused n 2 < if
 564: be85           cmpl %d5,%d7
 566: 6c00 000c      bgew 0x574              ; n >= 2 -> recursive case

; base case: n return
 56a: 2007           movel %d7,%d0           ; return n in d0
 56c: 2e2e fff0      movel %fp@(-16),%d7
 570: 4e5e           unlk %fp
 572: 4e75           rts

; recursive case: n 1 - fib n 2 - fib +
 574: 2007           movel %d7,%d0           ; n 1 - fib
 576: 5380           subql #1,%d0
 578: 4eb9 0000 0558 jsr 0x558               ; d0 = fib(n - 1)
 57e: 2207           movel %d7,%d1           ; n 2 -
 580: 5581           subql #2,%d1
 582: 2d40 fffc      movel %d0,%fp@(-4)      ; spill live fib(n - 1) across call
 586: 2001           movel %d1,%d0
 588: 4eb9 0000 0558 jsr 0x558               ; d0 = fib(n - 2)
 58e: 2200           movel %d0,%d1
 590: 202e fffc      movel %fp@(-4),%d0      ; reload fib(n - 1)
 594: d081           addl %d1,%d0            ; +
 596: 2e2e fff0      movel %fp@(-16),%d7
 59a: 4e5e           unlk %fp
 59c: 4e75           rts

; main (0x059e..0x05b5, 24 bytes)
 59e: 700a           moveq #10,%d0           ; 10 fib
 5a0: 4eb9 0000 0558 jsr 0x558
 5a6: 4eb9 0000 0514 jsr 0x514               ; typei
 5ac: 4eb9 0000 0486 jsr 0x486               ; cr
 5b2: 7000           moveq #0,%d0            ; return 0
 5b4: 4e75           rts
```

Key m68k backend behaviors visible here:

- Register calling convention: the parameter arrives in `d0`, the return value leaves in `d0`, and `reg_lower` keeps `n` in callee-saved register `d7`.
- `n 2 < if` fuses into `moveq #2,%d5; cmpl %d5,%d7; bgew`, and `1 -` / `2 -` fold into single-word `subql #1,%d0` and `subql #2,%d1`.
- Across the second recursive call, `reg_lower` sees `fib(n - 1)` live in virtual stack slot 0 (`d0`), spills it to `%fp@(-4)` before `jsr`, and reloads it for `addl %d1,%d0`.

For more frontend lowering patterns (structs, arrays, loops, switches, and local updates), see the [Lowering Guide](../lowering.md) and [Language Specification](../spec.md).
