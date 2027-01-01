CC      = clang
CFLAGS  = -std=c89 -Wall -Wextra -O2 -Isrc

BUILD   = build
TARGET  = $(BUILD)/ir4c
SRCS    = src/ir4c.c src/frontend/frontend.c src/frontend/lexer.c src/frontend/ir_emit.c src/frontend/i4o.c src/codebuf.c src/path.c src/collections.c \
          src/backend/z80.c src/backend/ez80.c src/backend/6502.c src/backend/65816.c src/backend/arm64.c src/backend/rv32.c src/backend/m68k.c src/backend/reg_lower.c src/backend/bc.c \
          src/platform/cpm.c src/platform/zx81.c src/platform/spectrum.c src/platform/zxnext.c src/platform/msx2.c src/platform/agon.c src/platform/sim65.c src/platform/x16gs.c src/platform/c64.c src/platform/x16.c \
          src/platform/macho.c src/platform/elf64.c src/platform/elf.c src/platform/virt_m68k.c src/platform/amiga.c src/platform/atari.c src/platform/bc.c
OBJS    = $(patsubst src/%.c,$(BUILD)/%.o,$(SRCS))

AGON_EMU ?= $(HOME)/opt/fab-agon-emulator/fab-agon-emulator
X16_EMU  ?= ./x16-emulator/build/x16emu
X16_ROM  ?= $(HOME)/opt/x16emu_macos_m1-r49/rom.bin
OPENMSX  ?= openmsx
MSXDOS2_DIR ?= $(HOME)/.openMSX/share/msxdos2
MSXDOS2_TURBOR_DIR ?= $(HOME)/.openMSX/share/msxdos244
LCC_RCC  ?= ./lcc/build/rcc

.PHONY: all test test-codebuf test-reg-lower test-path test-i4o test-m68k test-amiga test-atari test-amiga-emu test-amiga-selfhost test-err test-z80 test-msx2 test-msx2-sysexec test-msx2-selfhost test-ez80 test-6502 test-65816 test-rv32 test-web test-x16 test-x16gs docs-web rt rt-ez80 rt-6502 rt-rv32 rt-m68k rt-web agon agon-pkg x16gs x16gs-pkg zxnext zxnext-pkg msx2 msx2-pkg amiga amiga-pkg atari atari-pkg web selfhost pkgs publish-preview clean

ASM_SYNC ?= 1
ASM_IR4_FILES = $(wildcard lib/*.ir4 lib/*/*.ir4 pasta84/rtl/*.ir4)

all: $(BUILD)/.asm_sync $(TARGET)

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/.asm_sync: $(ASM_IR4_FILES) tools/sync_asm.py | $(BUILD)
	@if [ "$(ASM_SYNC)" != "0" ]; then \
		python3 tools/sync_asm.py --since $(BUILD)/.asm_sync $(ASM_IR4_FILES); \
	fi
	@touch $(BUILD)/.asm_sync

$(BUILD)/%.o: src/%.c src/ir4.h src/collections.h
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/ir4c.o: src/codebuf.h src/frontend.h src/path.h src/backend/bc.h src/backend/z80_24.h
$(BUILD)/frontend/frontend.o: src/codebuf.h src/frontend.h src/frontend/internal.h src/frontend/i4o.h
$(BUILD)/frontend/lexer.o: src/frontend.h src/frontend/internal.h src/path.h
$(BUILD)/frontend/ir_emit.o: src/codebuf.h src/frontend.h src/frontend/internal.h
$(BUILD)/frontend/i4o.o: src/codebuf.h src/frontend.h src/frontend/internal.h src/frontend/i4o.h $(filter-out $(BUILD)/frontend/i4o.o,$(OBJS))
$(BUILD)/codebuf.o: src/codebuf.h
$(BUILD)/path.o: src/path.h
$(BUILD)/backend/bc.o: src/backend/bc.h src/codebuf.h
$(BUILD)/backend/z80.o: src/codebuf.h src/backend/z80.h src/backend/z80_24.h
$(BUILD)/backend/ez80.o: src/codebuf.h src/backend/ez80.h src/backend/ez80_rt.h
$(BUILD)/backend/6502.o: src/codebuf.h src/backend/6502.h src/backend/6502_wozfp.h src/backend/bc.h
$(BUILD)/backend/arm64.o: src/codebuf.h src/backend/reg_lower.h
$(BUILD)/backend/rv32.o: src/codebuf.h src/backend/reg_lower.h src/backend/rv32.h src/backend/rv32_fp.h
$(BUILD)/backend/m68k.o: src/codebuf.h src/backend/reg_lower.h src/backend/m68k.h src/backend/m68k_fp.h
$(BUILD)/backend/reg_lower.o: src/backend/reg_lower.h src/codebuf.h src/frontend/internal.h
$(BUILD)/platform/bc.o: src/backend/bc.h src/codebuf.h src/frontend.h src/plat_web_vm.h
$(BUILD)/platform/cpm.o: src/codebuf.h src/frontend.h src/backend/z80.h
$(BUILD)/platform/zx81.o: src/codebuf.h src/frontend.h src/backend/z80.h
$(BUILD)/platform/spectrum.o: src/codebuf.h src/frontend.h src/backend/z80.h
$(BUILD)/platform/zxnext.o: src/codebuf.h src/frontend.h src/backend/z80.h src/backend/z80_24.h
$(BUILD)/platform/msx2.o: src/codebuf.h src/frontend.h src/backend/z80.h src/backend/z80_24.h
$(BUILD)/platform/agon.o: src/codebuf.h src/frontend.h src/backend/ez80.h
$(BUILD)/platform/sim65.o: src/codebuf.h src/frontend.h src/backend/6502.h
$(BUILD)/platform/c64.o: src/codebuf.h src/frontend.h src/backend/6502.h
$(BUILD)/platform/x16.o: src/codebuf.h src/frontend.h src/backend/6502.h
$(BUILD)/platform/jit.o: src/codebuf.h src/frontend.h
$(BUILD)/platform/elf.o: src/codebuf.h src/frontend.h src/backend/rv32.h
$(BUILD)/platform/virt_m68k.o: src/codebuf.h src/frontend.h src/backend/m68k.h
$(BUILD)/platform/amiga.o: src/codebuf.h src/frontend.h src/backend/m68k.h
$(BUILD)/platform/atari.o: src/codebuf.h src/frontend.h src/backend/m68k.h

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) $(OBJS) -o $(TARGET) -lm

HOST_TARGET := $(if $(filter Darwin,$(shell uname -s)),macos,linux)

test: $(BUILD)/.asm_sync $(TARGET) tests/test_*.ir4
	./$(TARGET) -t z80   -o $(BUILD)/fib_z80.bin      tests/test_fib.ir4
	./$(TARGET) -t 6502  -o $(BUILD)/fib_6502.bin     tests/test_fib.ir4
	./$(TARGET) -t $(HOST_TARGET) -o $(BUILD)/fib_host tests/test_fib.ir4 && ./$(BUILD)/fib_host
	./$(TARGET) -t z80   -o $(BUILD)/core_z80.bin     tests/test_core.ir4
	./$(TARGET) -t 6502  -o $(BUILD)/core_6502.bin    tests/test_core.ir4
	./$(TARGET) -t $(HOST_TARGET) -o $(BUILD)/core_host tests/test_core.ir4 && ./$(BUILD)/core_host
	./$(TARGET) -t z80   -o $(BUILD)/muldiv_z80.bin   tests/test_muldiv.ir4
	./$(TARGET) -t 6502  -o $(BUILD)/muldiv_6502.bin  tests/test_muldiv.ir4
	./$(TARGET) -t $(HOST_TARGET) -o $(BUILD)/muldiv_host tests/test_muldiv.ir4 && ./$(BUILD)/muldiv_host
	./$(TARGET) -t z80   -o $(BUILD)/mem_z80.bin      tests/test_mem.ir4
	./$(TARGET) -t 6502  -o $(BUILD)/mem_6502.bin     tests/test_mem.ir4
	./$(TARGET) -t $(HOST_TARGET) -o $(BUILD)/mem_host tests/test_mem.ir4 && ./$(BUILD)/mem_host
	./$(TARGET) -t z80   -o $(BUILD)/float_z80.bin     tests/test_float.ir4
	./$(TARGET) -t 6502  -o $(BUILD)/float_6502.bin    tests/test_float.ir4
	./$(TARGET) -t $(HOST_TARGET) -o $(BUILD)/float_host tests/test_float.ir4 && ./$(BUILD)/float_host
	./$(TARGET) -t z80   -o $(BUILD)/req_z80.bin       tests/test_req.ir4
	./$(TARGET) -t 6502  -o $(BUILD)/req_6502.bin      tests/test_req.ir4
	./$(TARGET) -t $(HOST_TARGET) -o $(BUILD)/req_host tests/test_req.ir4 && ./$(BUILD)/req_host
	./$(TARGET) -t z80   -o $(BUILD)/inc_z80.bin       tests/test_include.ir4
	./$(TARGET) -t 6502  -o $(BUILD)/inc_6502.bin      tests/test_include.ir4
	./$(TARGET) -t $(HOST_TARGET) -o $(BUILD)/inc_host tests/test_include.ir4 && ./$(BUILD)/inc_host
	./$(TARGET) -t z80   -o $(BUILD)/data_z80.bin      tests/test_data.ir4
	./$(TARGET) -t 6502  -o $(BUILD)/data_6502.bin     tests/test_data.ir4
	./$(TARGET) -t $(HOST_TARGET) -o $(BUILD)/data_host tests/test_data.ir4 && ./$(BUILD)/data_host
	./$(TARGET) -t $(HOST_TARGET) -o $(BUILD)/ext_host tests/test_ext.ir4 && ./$(BUILD)/ext_host
	./$(TARGET) -t z80   -o $(BUILD)/math_z80.bin     tests/test_math.ir4
	./$(TARGET) -t 6502  -o $(BUILD)/math_6502.bin    tests/test_math.ir4
	./$(TARGET) -t $(HOST_TARGET) -o $(BUILD)/math_host tests/test_math.ir4 && ./$(BUILD)/math_host
	./$(TARGET) -t z80   -o $(BUILD)/pix8_z80.bin     tests/test_pix8.ir4
	./$(TARGET) -t 6502  -o $(BUILD)/pix8_6502.bin    tests/test_pix8.ir4
	./$(TARGET) -t $(HOST_TARGET) -o $(BUILD)/pix8_host tests/test_pix8.ir4 && ./$(BUILD)/pix8_host
	./$(TARGET) -t z80   -o $(BUILD)/tga_z80.bin      tests/test_tga.ir4
	./$(TARGET) -t 6502  -o $(BUILD)/tga_6502.bin     tests/test_tga.ir4
	./$(TARGET) -t $(HOST_TARGET) -o $(BUILD)/tga_host tests/test_tga.ir4 && ./$(BUILD)/tga_host
	./$(TARGET) -t z80   -o $(BUILD)/i32_z80.bin      tests/test_i32.ir4
	./$(TARGET) -t 6502  -o $(BUILD)/i32_6502.bin     tests/test_i32.ir4
	./$(TARGET) -t $(HOST_TARGET) -o $(BUILD)/i32_host tests/test_i32.ir4 && ./$(BUILD)/i32_host
	./$(TARGET) -t z80   -o $(BUILD)/fnptr_z80.bin    tests/test_fnptr.ir4
	./$(TARGET) -t 6502  -o $(BUILD)/fnptr_6502.bin   tests/test_fnptr.ir4
	./$(TARGET) -t $(HOST_TARGET) -o $(BUILD)/fnptr_host tests/test_fnptr.ir4 && ./$(BUILD)/fnptr_host
	./$(TARGET) -t z80   -o $(BUILD)/peephole_z80.bin   tests/test_peephole.ir4
	./$(TARGET) -t 6502  -o $(BUILD)/peephole_6502.bin  tests/test_peephole.ir4
	./$(TARGET) -t $(HOST_TARGET) -o $(BUILD)/peephole_host tests/test_peephole.ir4 && ./$(BUILD)/peephole_host
	./$(TARGET) -O0 -t $(HOST_TARGET) -o $(BUILD)/peephole_o0_host tests/test_peephole.ir4 && ./$(BUILD)/peephole_o0_host
	./$(TARGET) -t cpm   -o $(BUILD)/file_cpm.com     tests/test_file.ir4
	cd $(BUILD) && ../$(TARGET) -t $(HOST_TARGET) -o file_host ../tests/test_file.ir4 && ./file_host && rm -f IR4TEST.TMP
	./$(TARGET) -t c64   -o $(BUILD)/system_c64.prg     tests/test_system.ir4
	./$(TARGET) -t x16   -o $(BUILD)/system_x16.prg     tests/test_system.ir4
	./$(TARGET) -t cpm   -o $(BUILD)/system_cpm.com     tests/test_system.ir4
	./$(TARGET) -t $(HOST_TARGET) -o $(BUILD)/system_host tests/test_system.ir4 && ./$(BUILD)/system_host ALPHA BETA
	./$(TARGET) -t c64   -o $(BUILD)/rtl_c64.prg        tests/test_rtl.ir4
	./$(TARGET) -t x16   -o $(BUILD)/rtl_x16.prg        tests/test_rtl.ir4
	./$(TARGET) -t $(HOST_TARGET) -o $(BUILD)/rtl_host tests/test_rtl.ir4 && ./$(BUILD)/rtl_host
	./$(TARGET) -t c64   -o $(BUILD)/stdio_c64.prg      tests/test_stdio.ir4
	./$(TARGET) -t x16   -o $(BUILD)/stdio_x16.prg      tests/test_stdio.ir4
	./$(TARGET) -t $(HOST_TARGET) -o $(BUILD)/stdio_host tests/test_stdio.ir4 && ./$(BUILD)/stdio_host
	./$(TARGET) -t c64   -o $(BUILD)/terminal_c64.prg   tests/test_terminal.ir4
	./$(TARGET) -t x16   -o $(BUILD)/terminal_x16.prg   tests/test_terminal.ir4
	./$(TARGET) -t $(HOST_TARGET) -o $(BUILD)/terminal_host tests/test_terminal.ir4 && ./$(BUILD)/terminal_host
	./$(TARGET) -t c64   -o $(BUILD)/graphics_c64.prg   tests/test_graphics.ir4
	./$(TARGET) -t x16   -o $(BUILD)/graphics_x16.prg   tests/test_graphics.ir4
	./$(TARGET) -t $(HOST_TARGET) -o $(BUILD)/graphics_host tests/test_graphics.ir4 && ./$(BUILD)/graphics_host
	./$(TARGET) -t c64   -o $(BUILD)/joystick_c64.prg   tests/test_joystick.ir4
	./$(TARGET) -t x16   -o $(BUILD)/joystick_x16.prg   tests/test_joystick.ir4
	./$(TARGET) -t $(HOST_TARGET) -o $(BUILD)/joystick_host tests/test_joystick.ir4 && ./$(BUILD)/joystick_host
	./$(TARGET) -t c64   -o $(BUILD)/sound_c64.prg      tests/test_sound.ir4
	./$(TARGET) -t x16   -o $(BUILD)/sound_x16.prg      tests/test_sound.ir4
	./$(TARGET) -t $(HOST_TARGET) -o $(BUILD)/sound_host tests/test_sound.ir4 && ./$(BUILD)/sound_host
	./$(TARGET) -t c64   -o $(BUILD)/sprite_c64.prg     tests/test_sprite.ir4
	./$(TARGET) -t x16   -o $(BUILD)/sprite_x16.prg     tests/test_sprite.ir4
	./$(TARGET) -t $(HOST_TARGET) -o $(BUILD)/sprite_host tests/test_sprite.ir4 && ./$(BUILD)/sprite_host
	./$(TARGET) -t c64   -o $(BUILD)/tile_c64.prg       tests/test_tile.ir4
	./$(TARGET) -t x16   -o $(BUILD)/tile_x16.prg       tests/test_tile.ir4
	./$(TARGET) -t $(HOST_TARGET) -o $(BUILD)/tile_host tests/test_tile.ir4 && ./$(BUILD)/tile_host
	$(MAKE) test-codebuf
	$(MAKE) test-reg-lower
	$(MAKE) test-path
	$(MAKE) test-i4o
	$(MAKE) test-65816
	$(MAKE) test-m68k
	$(MAKE) test-amiga
	$(MAKE) test-atari
	$(MAKE) test-err
	$(MAKE) test-examples
	@if [ -d lcc ] || [ -x "$(LCC_RCC)" ]; then $(MAKE) selfhost; fi

test-codebuf: $(BUILD)/codebuf.o $(BUILD)/collections.o tests/test_codebuf.c
	$(CC) $(CFLAGS) tests/test_codebuf.c $(BUILD)/codebuf.o $(BUILD)/collections.o -o $(BUILD)/test_codebuf
	./$(BUILD)/test_codebuf

test-reg-lower: $(BUILD)/backend/reg_lower.o $(BUILD)/codebuf.o $(BUILD)/collections.o tests/test_reg_lower.c
	$(CC) $(CFLAGS) tests/test_reg_lower.c $(BUILD)/backend/reg_lower.o $(BUILD)/codebuf.o $(BUILD)/collections.o -o $(BUILD)/test_reg_lower
	./$(BUILD)/test_reg_lower

test-path: $(BUILD)/path.o $(BUILD)/collections.o tests/test_path.c
	$(CC) $(CFLAGS) tests/test_path.c $(BUILD)/path.o $(BUILD)/collections.o -o $(BUILD)/test_path
	./$(BUILD)/test_path

test-i4o: $(TARGET) $(BUILD)/frontend/i4o.o $(BUILD)/codebuf.o $(BUILD)/collections.o tests/test_i4o.c
	$(CC) $(CFLAGS) tests/test_i4o.c $(BUILD)/frontend/i4o.o $(BUILD)/codebuf.o $(BUILD)/collections.o -o $(BUILD)/test_i4o
	./$(BUILD)/test_i4o
	@rm -rf $(BUILD)/i4o_e2e && mkdir -p $(BUILD)/i4o_e2e && \
	./$(TARGET) -t z80 -o $(BUILD)/i4o_e2e/cold.bin tests/test_req.ir4 >/dev/null && \
	./$(TARGET) -t z80 -o $(BUILD)/i4o_e2e/warm.bin tests/test_req.ir4 >/dev/null && \
	cmp -s $(BUILD)/i4o_e2e/cold.bin $(BUILD)/i4o_e2e/warm.bin && \
	./$(TARGET) -t z80 -o $(BUILD)/i4o_e2e/data_cold.bin tests/test_data.ir4 >/dev/null && \
	./$(TARGET) -t z80 -o $(BUILD)/i4o_e2e/data_warm.bin tests/test_data.ir4 >/dev/null && \
	cmp -s $(BUILD)/i4o_e2e/data_cold.bin $(BUILD)/i4o_e2e/data_warm.bin && \
	./$(TARGET) -t amiga -o $(BUILD)/i4o_e2e/hello_cold examples/hello.ir4 >/dev/null && \
	./$(TARGET) -t amiga -o $(BUILD)/i4o_e2e/hello_warm examples/hello.ir4 >/dev/null && \
	cmp -s $(BUILD)/i4o_e2e/hello_cold $(BUILD)/i4o_e2e/hello_warm && \
	printf 'fn target_fn ( -> :i ) 42 end\n' > $(BUILD)/i4o_e2e/base.ir4 && \
	printf 'require "base.ir4"\nfn mid_call ( -> :i ) target_fn end\n' > $(BUILD)/i4o_e2e/mid.ir4 && \
	printf 'require "mid.ir4"\nfn main ( -> :i ) mid_call 42 - end\n' > $(BUILD)/i4o_e2e/top1.ir4 && \
	printf 'require "base.ir4"\nfn main ( -> :i ) target_fn drop 0 end\n' > $(BUILD)/i4o_e2e/top2.ir4 && \
	./$(TARGET) -I $(BUILD)/i4o_e2e -o $(BUILD)/i4o_e2e/top1.bin $(BUILD)/i4o_e2e/top1.ir4 >/dev/null && \
	printf 'fn decoy_fn ( -> :i ) 99 end\nfn target_fn ( -> :i ) 42 end\n' > $(BUILD)/i4o_e2e/base.ir4 && \
	./$(TARGET) -I $(BUILD)/i4o_e2e -o $(BUILD)/i4o_e2e/top2.bin $(BUILD)/i4o_e2e/top2.ir4 >/dev/null && \
	./$(TARGET) -t $(HOST_TARGET) -I $(BUILD)/i4o_e2e -o $(BUILD)/i4o_e2e/top1b $(BUILD)/i4o_e2e/top1.ir4 >/dev/null && \
	./$(BUILD)/i4o_e2e/top1b && \
	./$(TARGET) -t cpm-ovl --rebuild -o $(BUILD)/i4o_e2e/ovl.com tests/test_fnptr.ir4 >/dev/null && \
	mv $(BUILD)/i4o_e2e/ovl.com $(BUILD)/i4o_e2e/ovl_c.com && \
	mv $(BUILD)/i4o_e2e/ovl.ovl $(BUILD)/i4o_e2e/ovl_c.ovl && \
	./$(TARGET) -t cpm-ovl -o $(BUILD)/i4o_e2e/ovl.com tests/test_fnptr.ir4 >/dev/null && \
	cmp -s $(BUILD)/i4o_e2e/ovl_c.com $(BUILD)/i4o_e2e/ovl.com && \
	cmp -s $(BUILD)/i4o_e2e/ovl_c.ovl $(BUILD)/i4o_e2e/ovl.ovl && \
	./$(TARGET) -t zxnext --rebuild -o $(BUILD)/i4o_e2e/zxn_c.nex examples/spheres.ir4 >/dev/null && \
	./$(TARGET) -t zxnext -o $(BUILD)/i4o_e2e/zxn_w.nex examples/spheres.ir4 >/dev/null && \
	cmp -s $(BUILD)/i4o_e2e/zxn_c.nex $(BUILD)/i4o_e2e/zxn_w.nex && \
	./$(TARGET) -t zxnext --rebuild -o $(BUILD)/i4o_e2e/zxn_m_c.nex tests/test_math.ir4 >/dev/null && \
	./$(TARGET) -t zxnext -o $(BUILD)/i4o_e2e/zxn_m_w.nex tests/test_math.ir4 >/dev/null && \
	cmp -s $(BUILD)/i4o_e2e/zxn_m_c.nex $(BUILD)/i4o_e2e/zxn_m_w.nex && \
	./$(TARGET) -t zxnext_24 --rebuild -o $(BUILD)/i4o_e2e/zxn24_c.nex examples/spheres.ir4 >/dev/null && \
	./$(TARGET) -t zxnext_24 -o $(BUILD)/i4o_e2e/zxn24_w.nex examples/spheres.ir4 >/dev/null && \
	cmp -s $(BUILD)/i4o_e2e/zxn24_c.nex $(BUILD)/i4o_e2e/zxn24_w.nex && \
	./$(TARGET) -t msx2 --rebuild -o $(BUILD)/i4o_e2e/msx_c.com examples/spheres.ir4 >/dev/null && \
	./$(TARGET) -t msx2 -o $(BUILD)/i4o_e2e/msx_w.com examples/spheres.ir4 >/dev/null && \
	cmp -s $(BUILD)/i4o_e2e/msx_c.com $(BUILD)/i4o_e2e/msx_w.com && \
	./$(TARGET) -t msx2 --rebuild -o $(BUILD)/i4o_e2e/msx_m_c.com tests/test_math.ir4 >/dev/null && \
	./$(TARGET) -t msx2 -o $(BUILD)/i4o_e2e/msx_m_w.com tests/test_math.ir4 >/dev/null && \
	cmp -s $(BUILD)/i4o_e2e/msx_m_c.com $(BUILD)/i4o_e2e/msx_m_w.com && \
	./$(TARGET) -t msx2_24 --rebuild -o $(BUILD)/i4o_e2e/msx24_c.com examples/spheres.ir4 >/dev/null && \
	./$(TARGET) -t msx2_24 -o $(BUILD)/i4o_e2e/msx24_w.com examples/spheres.ir4 >/dev/null && \
	cmp -s $(BUILD)/i4o_e2e/msx24_c.com $(BUILD)/i4o_e2e/msx24_w.com && \
	./$(TARGET) -t x16 --rebuild -o $(BUILD)/i4o_e2e/x16_c.prg examples/hello.ir4 >/dev/null && \
	./$(TARGET) -t x16 -o $(BUILD)/i4o_e2e/x16_w.prg examples/hello.ir4 >/dev/null && \
	cmp -s $(BUILD)/i4o_e2e/x16_c.prg $(BUILD)/i4o_e2e/x16_w.prg && \
	./$(TARGET) -t x16 --no-stack-zp -o $(BUILD)/i4o_e2e/x16_nzp_w.prg examples/hello.ir4 >/dev/null && \
	./$(TARGET) -t x16 --no-stack-zp --rebuild -o $(BUILD)/i4o_e2e/x16_nzp_c.prg examples/hello.ir4 >/dev/null && \
	cmp -s $(BUILD)/i4o_e2e/x16_nzp_c.prg $(BUILD)/i4o_e2e/x16_nzp_w.prg && \
	./$(TARGET) -t cpm -o $(BUILD)/i4o_e2e/cpm_flat.com tests/test_fnptr.ir4 >/dev/null && \
	./$(TARGET) -t cpm-ovl -o $(BUILD)/i4o_e2e/ovl.com tests/test_fnptr.ir4 >/dev/null && \
	cmp -s $(BUILD)/i4o_e2e/ovl_c.com $(BUILD)/i4o_e2e/ovl.com && \
	cmp -s $(BUILD)/i4o_e2e/ovl_c.ovl $(BUILD)/i4o_e2e/ovl.ovl && \
	python3 -c 'import sys; d=sys.argv[1]; body=" ".join(["1 + 2 - 3 + 2 -"]*120); fns=lambda p,n:"\n".join(f"fn {p}_{i} ( x :i -> :i ) x {body} end" for i in range(n)); chain=lambda p,n:" ".join(f"{p}_{i}" for i in range(n)); open(f"{d}/b1.ir4","w").write(fns("b1",12)+"\nfwd cross_fn ( x :i -> :i )\nfn run_b1 ( x :i -> :i ) x "+chain("b1",12)+" cross_fn end\n"); open(f"{d}/b2.ir4","w").write(fns("b2",12)+"\nfn cross_fn ( x :i -> :i ) x "+chain("b2",12)+" end\nfn apply1 ( x :i fp :a -> :i ) x fp ( :i -> :i ) end\n"); open(f"{d}/warm_seed.ir4","w").write("require \"b1.ir4\"\nfn cross_fn ( x :i -> :i ) x end\nfn main ( -> :i ) 7 run_b1 7 - end\n"); open(f"{d}/multi.ir4","w").write("require \"b1.ir4\"\nrequire \"b2.ir4\"\nfn main ( -> :i ) 19 & run_b1 apply1 19 - end\n")' $(BUILD)/i4o_e2e && \
	./$(TARGET) -t cpm-ovl -I $(BUILD)/i4o_e2e -o $(BUILD)/i4o_e2e/seed.com $(BUILD)/i4o_e2e/warm_seed.ir4 >/dev/null && \
	./$(TARGET) -t cpm-ovl -I $(BUILD)/i4o_e2e -o $(BUILD)/i4o_e2e/multi.com $(BUILD)/i4o_e2e/multi.ir4 >/dev/null && \
	mv $(BUILD)/i4o_e2e/multi.com $(BUILD)/i4o_e2e/mwarm.com && \
	mv $(BUILD)/i4o_e2e/multi.ovl $(BUILD)/i4o_e2e/mwarm.ovl && \
	./$(TARGET) -t cpm-ovl --rebuild -I $(BUILD)/i4o_e2e -o $(BUILD)/i4o_e2e/multi.com $(BUILD)/i4o_e2e/multi.ir4 >/dev/null && \
	cmp -s $(BUILD)/i4o_e2e/multi.com $(BUILD)/i4o_e2e/mwarm.com && \
	cmp -s $(BUILD)/i4o_e2e/multi.ovl $(BUILD)/i4o_e2e/mwarm.ovl && \
	./$(TARGET) -t x16 -I $(BUILD)/i4o_e2e -o $(BUILD)/i4o_e2e/xseed.prg $(BUILD)/i4o_e2e/warm_seed.ir4 >/dev/null && \
	./$(TARGET) -t x16 -I $(BUILD)/i4o_e2e -o $(BUILD)/i4o_e2e/xmulti.prg $(BUILD)/i4o_e2e/multi.ir4 >/dev/null && \
	mv $(BUILD)/i4o_e2e/xmulti.prg $(BUILD)/i4o_e2e/xmwarm.prg && \
	mv $(BUILD)/i4o_e2e/XMULTI.BIN $(BUILD)/i4o_e2e/XMWARM.BIN && \
	./$(TARGET) -t x16 --rebuild -I $(BUILD)/i4o_e2e -o $(BUILD)/i4o_e2e/xmulti.prg $(BUILD)/i4o_e2e/multi.ir4 >/dev/null && \
	cmp -s $(BUILD)/i4o_e2e/xmulti.prg $(BUILD)/i4o_e2e/xmwarm.prg && \
	cmp -s $(BUILD)/i4o_e2e/XMULTI.BIN $(BUILD)/i4o_e2e/XMWARM.BIN && \
	if command -v tnylpo >/dev/null 2>&1; then \
		out=$$(cd $(BUILD)/i4o_e2e && tnylpo multi.com | tr -d '\r\n'); \
		test "$$out" = "0" || exit 1; \
	fi && \
	printf 'var g_cv :i\nfwd c_fwd ( )\nfn ir4_add3 ( ) 3 +-> g_cv end\ncode z80 c_back ( ) $$"2A" & g_cv $$"23 22" & g_cv end\n@hot code z80 c_hot ( ) $$"CD" & c_back end\ncode z80 c_chain ( ) $$"CD" & c_back $$"CD" & c_fwd $$"C3" & ir4_add3 end\ncode z80 c_fwd ( ) $$"2A" & g_cv $$"23 23 22" & g_cv end\ncode z80 c_dead_b ( ) end\ncode z80 c_dead_a ( ) $$"CD" & c_dead_b end\nfn main ( -> :i ) 35 -> g_cv c_chain c_hot g_cv 42 - end\n' > $(BUILD)/i4o_e2e/crel_z80.ir4 && \
	./$(TARGET) -t cpm-ovl --rebuild -o $(BUILD)/i4o_e2e/crel.com $(BUILD)/i4o_e2e/crel_z80.ir4 >/dev/null && \
	mv $(BUILD)/i4o_e2e/crel.com $(BUILD)/i4o_e2e/crel_c.com && \
	mv $(BUILD)/i4o_e2e/crel.ovl $(BUILD)/i4o_e2e/crel_c.ovl && \
	./$(TARGET) -t cpm-ovl -o $(BUILD)/i4o_e2e/crel.com $(BUILD)/i4o_e2e/crel_z80.ir4 >/dev/null && \
	cmp -s $(BUILD)/i4o_e2e/crel_c.com $(BUILD)/i4o_e2e/crel.com && \
	cmp -s $(BUILD)/i4o_e2e/crel_c.ovl $(BUILD)/i4o_e2e/crel.ovl && \
	if command -v tnylpo >/dev/null 2>&1; then \
		out=$$(cd $(BUILD)/i4o_e2e && tnylpo crel.com | tr -d '\r\n'); \
		test "$$out" = "0" || exit 1; \
	fi && \
	printf 'code 6502 c65_nop ( ) end\ncode 6502 c65_call ( ) $$"20" & c65_nop end\nfn main ( -> :i ) c65_call 0 end\n' > $(BUILD)/i4o_e2e/crel_6502.ir4 && \
	./$(TARGET) -t sim65 --rebuild -o $(BUILD)/i4o_e2e/crel65_c.bin $(BUILD)/i4o_e2e/crel_6502.ir4 >/dev/null && \
	./$(TARGET) -t sim65 -o $(BUILD)/i4o_e2e/crel65_w.bin $(BUILD)/i4o_e2e/crel_6502.ir4 >/dev/null && \
	cmp -s $(BUILD)/i4o_e2e/crel65_c.bin $(BUILD)/i4o_e2e/crel65_w.bin && \
	if command -v sim65 >/dev/null 2>&1; then \
		out=$$(sim65 $(BUILD)/i4o_e2e/crel65_w.bin | tr -d '\r\n'); \
		test "$$out" = "0" || exit 1; \
	fi && \
	printf 'fwd c816_inc ( x :i -> :i )\ncode 65816 c816_go ( x :i -> :i ) $$"22" & c816_inc end\ncode 65816 c816_inc ( x :i -> :i ) $$"E6 84" end\nfn main ( -> :i ) 41 c816_go 42 - end\n' > $(BUILD)/i4o_e2e/crel_816.ir4 && \
	./$(TARGET) -t x16gs --rebuild -o $(BUILD)/i4o_e2e/crel816_c.prg $(BUILD)/i4o_e2e/crel_816.ir4 >/dev/null && \
	./$(TARGET) -t x16gs -o $(BUILD)/i4o_e2e/crel816_w.prg $(BUILD)/i4o_e2e/crel_816.ir4 >/dev/null && \
	cmp -s $(BUILD)/i4o_e2e/crel816_c.prg $(BUILD)/i4o_e2e/crel816_w.prg && \
	printf 'fn inc_val ( -> :i ) 10 end\n' > $(BUILD)/i4o_e2e/inc_part.ir4 && \
	printf 'include "inc_part.ir4"\nfn mod_val ( -> :i ) inc_val end\n' > $(BUILD)/i4o_e2e/inc_mod.ir4 && \
	printf 'require "inc_mod.ir4"\nrequire "inc_part.ir4"\nfn main ( -> :i ) mod_val 10 - end\n' > $(BUILD)/i4o_e2e/inc_top.ir4 && \
	./$(TARGET) -t z80 --rebuild -I $(BUILD)/i4o_e2e -o $(BUILD)/i4o_e2e/inc_c.bin $(BUILD)/i4o_e2e/inc_top.ir4 >/dev/null && \
	./$(TARGET) -t z80 -I $(BUILD)/i4o_e2e -o $(BUILD)/i4o_e2e/inc_w.bin $(BUILD)/i4o_e2e/inc_top.ir4 >/dev/null && \
	cmp -s $(BUILD)/i4o_e2e/inc_c.bin $(BUILD)/i4o_e2e/inc_w.bin && \
	./$(TARGET) -t $(HOST_TARGET) --rebuild -I $(BUILD)/i4o_e2e -o $(BUILD)/i4o_e2e/inc_h $(BUILD)/i4o_e2e/inc_top.ir4 >/dev/null && \
	./$(BUILD)/i4o_e2e/inc_h && \
	printf 'fn inc_val ( -> :i ) 12345 end\n' > $(BUILD)/i4o_e2e/inc_part.ir4 && \
	./$(TARGET) -t z80 -I $(BUILD)/i4o_e2e -o $(BUILD)/i4o_e2e/inc_chg.bin $(BUILD)/i4o_e2e/inc_top.ir4 >/dev/null && \
	! cmp -s $(BUILD)/i4o_e2e/inc_w.bin $(BUILD)/i4o_e2e/inc_chg.bin && \
	printf 'require "inc_mod.ir4"\nrequire "inc_part.ir4"\nfn main ( -> :i ) mod_val 12345 - end\n' > $(BUILD)/i4o_e2e/inc_top2.ir4 && \
	./$(TARGET) -t $(HOST_TARGET) -I $(BUILD)/i4o_e2e -o $(BUILD)/i4o_e2e/inc_h2 $(BUILD)/i4o_e2e/inc_top2.ir4 >/dev/null && \
	./$(BUILD)/i4o_e2e/inc_h2 && \
	printf 'default fn cb_before ( x :i -> :i ) x 9 + end\ndefault fn cb_after ( x :i -> :i ) x 8 + end\nfn cb_run ( x :i -> :i ) x cb_before cb_after end\n' > $(BUILD)/i4o_e2e/cb_inc.ir4 && \
	printf 'code z80 cb_before ( x :i -> :i ) $$"E1 23 E5" end\ninclude "cb_inc.ir4"\ncode z80 cb_after ( x :i -> :i ) $$"E1 23 23 E5" end\nfn main ( -> :i ) 39 cb_run 42 - end\n' > $(BUILD)/i4o_e2e/cb_top.ir4 && \
	./$(TARGET) -t z80_24 --rebuild -I $(BUILD)/i4o_e2e -o $(BUILD)/i4o_e2e/cb_c.bin $(BUILD)/i4o_e2e/cb_top.ir4 >/dev/null && \
	./$(TARGET) -t z80_24 -I $(BUILD)/i4o_e2e -o $(BUILD)/i4o_e2e/cb_w.bin $(BUILD)/i4o_e2e/cb_top.ir4 >/dev/null && \
	cmp -s $(BUILD)/i4o_e2e/cb_c.bin $(BUILD)/i4o_e2e/cb_w.bin && \
	printf 'fn main ( -> :i ) 0 end\n' > $(BUILD)/i4o_e2e/UPPER.IR4 && \
	./$(TARGET) -t z80 --rebuild -o $(BUILD)/i4o_e2e/upper_c.bin $(BUILD)/i4o_e2e/UPPER.IR4 >/dev/null && \
	test -f $(BUILD)/i4o_e2e/UPPER.i4o && test ! -e $(BUILD)/i4o_e2e/UPPER.IR4.i4o && \
	./$(TARGET) -t z80 -o $(BUILD)/i4o_e2e/upper_w.bin $(BUILD)/i4o_e2e/UPPER.IR4 >/dev/null && \
	cmp -s $(BUILD)/i4o_e2e/upper_c.bin $(BUILD)/i4o_e2e/upper_w.bin && \
	printf 'fn main ( -> :i ) 0 end\n' > $(BUILD)/i4o_e2e/alt.src && \
	./$(TARGET) -t z80 --rebuild -o $(BUILD)/i4o_e2e/alt_c.bin $(BUILD)/i4o_e2e/alt.src >/dev/null && \
	test -f $(BUILD)/i4o_e2e/alt_src.i4o && test ! -e $(BUILD)/i4o_e2e/alt.src.i4o && \
	echo "OK: test_i4o_e2e" && \
	rm -rf $(BUILD)/i4o_e2e

test-examples: $(TARGET)
	@set -e; for f in examples/*.ir4; do \
		./$(TARGET) -t arm64 -o $(BUILD)/ex_arm64.bin $$f >/dev/null; \
		./$(TARGET) -t c64   -o $(BUILD)/ex_c64.prg   $$f >/dev/null; \
		./$(TARGET) -t x16   -o $(BUILD)/ex_x16.prg   $$f >/dev/null; \
		./$(TARGET) -t x16gs -o $(BUILD)/ex_x16gs.prg $$f >/dev/null; \
		./$(TARGET) -t cpm   -o $(BUILD)/ex_cpm.com   $$f >/dev/null; \
		./$(TARGET) -t spectrum -o $(BUILD)/ex_spec.tap $$f >/dev/null; \
		./$(TARGET) -t zxnext -o $(BUILD)/ex_zxnext.nex $$f >/dev/null; \
		./$(TARGET) -t zxnext_24 -o $(BUILD)/ex_zxnext24.nex $$f >/dev/null; \
		./$(TARGET) -t msx2 -o $(BUILD)/ex_msx2.com $$f >/dev/null; \
		./$(TARGET) -t msx2_24 -o $(BUILD)/ex_msx24.com $$f >/dev/null; \
		echo "OK (examples): $$f"; \
	done

test-err: $(TARGET)
	@for f in tests/errors/*.ir4; do \
		if ./$(TARGET) -t arm64 -o $(BUILD)/err.bin $$f >/dev/null 2>&1; then \
			echo "FAIL: expected error for $$f"; exit 1; \
		else \
			echo "OK (rejected): $$f"; \
		fi; \
	done
	@printf "var big :bytes 42000\nfn main ( )\n  big drop\nend\n" > $(BUILD)/agon_stack_err.ir4; \
	msg=$$(./$(TARGET) -t agon -b 0x0B0000 -o $(BUILD)/err.bin $(BUILD)/agon_stack_err.ir4 2>&1 || true); \
	echo "$$msg" | grep -q "leaves only .* bytes for stack" || { echo "FAIL: expected Agon stack margin error, got: $$msg"; rm -f $(BUILD)/agon_stack_err.ir4; exit 1; }; \
	printf "var huge :bytes 46000\nfn main ( )\n  huge drop\nend\n" > $(BUILD)/agon_stack_err.ir4; \
	msg=$$(./$(TARGET) -t agon -b 0x0B0000 -o $(BUILD)/err.bin $(BUILD)/agon_stack_err.ir4 2>&1 || true); \
	echo "$$msg" | grep -q "exceeds SP limit" || { echo "FAIL: expected Agon SP limit error, got: $$msg"; rm -f $(BUILD)/agon_stack_err.ir4; exit 1; }; \
	rm -f $(BUILD)/agon_stack_err.ir4 $(BUILD)/agon_stack_err.i4o; \
	echo "OK (rejected): Agon binary size / stack margin checks"
	@printf 'code z80 bad_ref ( ) $$"CD" & no_such_fn end\nfn main ( ) bad_ref end\n' > $(BUILD)/code_rel_err.ir4; \
	msg=$$(./$(TARGET) -t z80 -o $(BUILD)/err.bin $(BUILD)/code_rel_err.ir4 2>&1 || true); \
	echo "$$msg" | grep -q "expected 'var', 'data', or function identifier" || { echo "FAIL: expected raw code '&' error, got: $$msg"; rm -f $(BUILD)/code_rel_err.ir4; exit 1; }; \
	rm -f $(BUILD)/code_rel_err.ir4 $(BUILD)/code_rel_err.i4o; \
	echo "OK (rejected): raw code unknown '&' symbol"
	@printf 'fn unpinned ( ) end\n@pinned code zxnext bad_pin ( ) $$"CD" & unpinned end\nfn main ( ) bad_pin end\n' > $(BUILD)/pin_rel_err.ir4; \
	msg=$$(./$(TARGET) -t zxnext -o $(BUILD)/err.bin $(BUILD)/pin_rel_err.ir4 2>&1 || true); \
	echo "$$msg" | grep -q "pinned 'code' block cannot reference non-pinned function" || { echo "FAIL: expected pinned raw code '&' error, got: $$msg"; rm -f $(BUILD)/pin_rel_err.ir4; exit 1; }; \
	rm -f $(BUILD)/pin_rel_err.ir4 $(BUILD)/pin_rel_err.i4o; \
	echo "OK (rejected): pinned raw code referencing non-pinned '&' symbol"
	@mkdir -p $(BUILD)/inc_err && \
	printf 'fn get_p ( -> :i ) LATE_CONST end\n' > $(BUILD)/inc_err/use_late.ir4 && \
	printf 'include "use_late.ir4"\nconst LATE_CONST 7:i\nfn main ( -> :i ) get_p end\n' > $(BUILD)/inc_err/late_top.ir4 && \
	msg=$$(./$(TARGET) -t arm64 -o $(BUILD)/err.bin $(BUILD)/inc_err/late_top.ir4 2>&1 || true) && \
	echo "$$msg" | grep -q "unknown word 'LATE_CONST'" || { echo "FAIL: expected late const error, got: $$msg"; rm -rf $(BUILD)/inc_err; exit 1; }; \
	printf 'include "cyc_b.ir4"\nfn main ( -> :i ) 0 end\n' > $(BUILD)/inc_err/cyc_a.ir4 && \
	printf 'include "cyc_a.ir4"\n' > $(BUILD)/inc_err/cyc_b.ir4 && \
	msg=$$(./$(TARGET) -t arm64 -o $(BUILD)/err.bin $(BUILD)/inc_err/cyc_a.ir4 2>&1 || true) && \
	echo "$$msg" | grep -q "file already included or required" || { echo "FAIL: expected include cycle error, got: $$msg"; rm -rf $(BUILD)/inc_err; exit 1; }; \
	printf 'fn dup_h ( -> :i ) 1 end\n' > $(BUILD)/inc_err/dup_h.ir4 && \
	printf 'include "dup_h.ir4"\ninclude "dup_h.ir4"\nfn main ( -> :i ) dup_h end\n' > $(BUILD)/inc_err/dup_top.ir4 && \
	msg=$$(./$(TARGET) -t arm64 -o $(BUILD)/err.bin $(BUILD)/inc_err/dup_top.ir4 2>&1 || true) && \
	echo "$$msg" | grep -q "file already included or required" || { echo "FAIL: expected double-include error, got: $$msg"; rm -rf $(BUILD)/inc_err; exit 1; }; \
	printf 'code z80 bad_ptr ( p :a -> :i ) $$"21 00 00" end\nfn main ( -> :i ) 0 i>a bad_ptr end\n' > $(BUILD)/inc_err/z80_ptr.ir4 && \
	msg=$$(./$(TARGET) -t z80_24 -o $(BUILD)/err.bin $(BUILD)/inc_err/z80_ptr.ir4 2>&1 || true) && \
	echo "$$msg" | grep -q "cannot use ':a' in signature" || { echo "FAIL: expected z80_24 :a error, got: $$msg"; rm -rf $(BUILD)/inc_err; exit 1; }; \
	printf 'var g_z24 :i\ncode z80 bad_data ( ) $$"2A" & g_z24 end\nfn main ( ) bad_data end\n' > $(BUILD)/inc_err/z80_data.ir4 && \
	msg=$$(./$(TARGET) -t z80_24 -o $(BUILD)/err.bin $(BUILD)/inc_err/z80_data.ir4 2>&1 || true) && \
	echo "$$msg" | grep -q "cannot reference 'var' or 'data' with '&'" || { echo "FAIL: expected z80_24 & data error, got: $$msg"; rm -rf $(BUILD)/inc_err; exit 1; }; \
	mkdir -p $(BUILD)/inc_err/msx2 $(BUILD)/inc_err/msx2_24 && \
	printf 'code msx2 need_ovr ( p :a -> :i ) $$"E1 E5" end\n' > $(BUILD)/inc_err/msx2/m_ovr.ir4 && \
	printf 'require "m_ovr.ir4"\nfn main ( -> :i ) 0 i>a need_ovr end\n' > $(BUILD)/inc_err/use_ovr.ir4 && \
	msg=$$(./$(TARGET) -t msx2_24 -I $(BUILD)/inc_err -o $(BUILD)/err.com $(BUILD)/inc_err/use_ovr.ir4 2>&1 || true) && \
	echo "$$msg" | grep -q "missing 'msx2_24' override" || { echo "FAIL: expected missing msx2_24 override error, got: $$msg"; rm -rf $(BUILD)/inc_err; exit 1; }; \
	printf 'code msx2_24 need_ovr ( p :a -> :i ) $$"E1 D1 E5" end\n' > $(BUILD)/inc_err/msx2_24/m_ovr.ir4 && \
	./$(TARGET) -t msx2_24 --rebuild -I $(BUILD)/inc_err -o $(BUILD)/inc_err/ok_ovr.com $(BUILD)/inc_err/use_ovr.ir4 >/dev/null && \
	mkdir -p $(BUILD)/inc_err/x16 $(BUILD)/inc_err/x16gs && \
	printf 'code x16 x16_only ( x :i -> :i ) $$"BD" 0:as $$"20" & x16_missing_sym end\n' > $(BUILD)/inc_err/x16/x_ovr.ir4 && \
	printf 'require "x_ovr.ir4"\nfn main ( -> :i ) 1 x16_only end\n' > $(BUILD)/inc_err/use_xovr.ir4 && \
	msg=$$(./$(TARGET) -t 65816 --platform x16gs,x16 -I $(BUILD)/inc_err -o $(BUILD)/err.bin $(BUILD)/inc_err/use_xovr.ir4 2>&1 || true) && \
	echo "$$msg" | grep -q "missing 'x16gs' override" || { echo "FAIL: expected missing x16gs override error, got: $$msg"; rm -rf $(BUILD)/inc_err; exit 1; }; \
	printf 'fn x16_only ( x :i -> :i ) x 1 + end\n' > $(BUILD)/inc_err/x16gs/x_ovr.ir4 && \
	./$(TARGET) -t 65816 --platform x16gs,x16 --rebuild -I $(BUILD)/inc_err -o $(BUILD)/inc_err/ok_xovr.bin $(BUILD)/inc_err/use_xovr.ir4 >/dev/null && \
	printf 'fwd missing_hook_sym ( )\nfn main ( ) missing_hook_sym end\n' > $(BUILD)/inc_err/fwd_miss.ir4 && \
	msg=$$(./$(TARGET) -t msx2_24 -o $(BUILD)/err.com $(BUILD)/inc_err/fwd_miss.ir4 2>&1 || true) && \
	echo "$$msg" | grep -q "missing_hook_sym" || { echo "FAIL: expected fwd symbol name in error, got: $$msg"; rm -rf $(BUILD)/inc_err; exit 1; }; \
	rm -rf $(BUILD)/inc_err && \
	echo "OK (rejected): include ordering/cycle/duplicate and z80/cross-ISA ancestor-override guards"

test-z80: $(BUILD)/.asm_sync $(TARGET) tests/test_*.ir4
	./$(TARGET) -t cpm -o build/fib.com      tests/test_fib.ir4
	./$(TARGET) -t cpm -o build/core.com     tests/test_core.ir4
	./$(TARGET) -t cpm -o build/muldiv.com   tests/test_muldiv.ir4
	./$(TARGET) -t cpm -o build/mem.com      tests/test_mem.ir4
	./$(TARGET) -t cpm -o build/float.com    tests/test_float.ir4
	./$(TARGET) -t cpm -o build/math.com     tests/test_math.ir4
	./$(TARGET) -t cpm -o build/req.com      tests/test_req.ir4
	./$(TARGET) -t cpm -o build/data.com     tests/test_data.ir4
	./$(TARGET) -t cpm -o build/ext.com      tests/test_ext.ir4
	./$(TARGET) -t cpm -o build/i32.com      tests/test_i32.ir4
	./$(TARGET) -t cpm -o build/fnptr.com    tests/test_fnptr.ir4
	./$(TARGET) -t cpm -o build/peephole.com tests/test_peephole.ir4
	./$(TARGET) -t cpm -o build/file.com     tests/test_file.ir4
	./$(TARGET) -t cpm -o build/system.com   tests/test_system.ir4
	./$(TARGET) -t cpm -o build/rtl.com      tests/test_rtl.ir4
	./$(TARGET) -t cpm -o build/stdio.com    tests/test_stdio.ir4
	./$(TARGET) -t cpm -o build/terminal.com tests/test_terminal.ir4
	./$(TARGET) -t cpm -o build/graphics.com tests/test_graphics.ir4
	./$(TARGET) -t cpm -o build/joystick.com tests/test_joystick.ir4
	./$(TARGET) -t cpm -o build/sound.com    tests/test_sound.ir4
	./$(TARGET) -t cpm -o build/sprite.com   tests/test_sprite.ir4
	./$(TARGET) -t cpm-ovl -o build/coreovl.com   tests/test_core.ir4
	./$(TARGET) -t cpm-ovl -o build/mathovl.com   tests/test_math.ir4
	./$(TARGET) -t cpm-ovl -o build/fnptrovl.com  tests/test_fnptr.ir4
	./$(TARGET) -t cpm-ovl -o build/sysovl.com    tests/test_system.ir4
	@if command -v tnylpo >/dev/null 2>&1; then \
		for pair in "fib.com:0" "core.com:0" "muldiv.com:0" "mem.com:0" "float.com:0" "math.com:0" "req.com:0" "data.com:0" "ext.com:OK0" "i32.com:0" "fnptr.com:0" "peephole.com:0" "file.com:0" "system.com:0" "joystick.com:0" "sound.com:0" "coreovl.com:0" "mathovl.com:0" "fnptrovl.com:0"; do \
			f=$${pair%%:*}; exp=$${pair#*:}; \
			out=$$(cd $(BUILD) && tnylpo $$f | tr -d '\r\n'); \
			echo "tnylpo $$f -> $$out"; \
			test "$$out" = "$$exp" || exit 1; \
		done; \
		out=$$(cd $(BUILD) && tnylpo system.com ALPHA BETA | tr -d '\r\n'); \
		echo "tnylpo system.com ALPHA BETA -> $$out"; \
		test "$$out" = "0" || exit 1; \
		out=$$(cd $(BUILD) && tnylpo sysovl.com ALPHA BETA | tr -d '\r\n'); \
		echo "tnylpo sysovl.com ALPHA BETA -> $$out"; \
		test "$$out" = "0" || exit 1; \
		rm -f $(BUILD)/IR4TEST.TMP; \
		for f in rtl.com stdio.com terminal.com graphics.com sprite.com; do \
			out=$$(cd $(BUILD) && tnylpo $$f | tr -d '\r' | grep . | tail -n 1); \
			echo "tnylpo $$f -> $$out"; \
			test "$$out" = "0" || exit 1; \
		done; \
	else \
		echo "tnylpo not found; skipping Z80 execution"; \
	fi

test-msx2: $(BUILD)/.asm_sync $(TARGET) tests/test_*.ir4
	@for f in tests/test_*.ir4; do \
		b=$$(basename "$$f" .ir4); \
		./$(TARGET) -t $(or $(MSX2_TARGET),msx2) -o "$(BUILD)/msx_$${b}.com" "$$f" >/dev/null || exit 1; \
	done
	python3 tools/run_msx2.py --emu "$(OPENMSX)" --dos-dir "$(MSXDOS2_DIR)" --turbor-dos-dir "$(MSXDOS2_TURBOR_DIR)" --quiet-vram --machine "$(or $(MSX2_MACHINE),both)" $(MSX2_TESTS)

test-msx2-sysexec: $(BUILD)/.asm_sync $(TARGET)
	python3 tools/run_msx2.py --emu "$(OPENMSX)" --dos-dir "$(MSXDOS2_DIR)" --turbor-dos-dir "$(MSXDOS2_TURBOR_DIR)" --sysexec --machine "$(or $(MSX2_MACHINE),both)"

test-msx2-selfhost: msx2
	python3 tools/run_msx2.py --emu "$(OPENMSX)" --dos-dir "$(MSXDOS2_DIR)" --turbor-dos-dir "$(MSXDOS2_TURBOR_DIR)" --selfhost --timeout 1200 --machine "$(or $(MSX2_MACHINE),both)"

test-ez80: $(BUILD)/.asm_sync $(TARGET) tests/test_*.ir4
	./$(TARGET) -t agon -o $(BUILD)/fib_agon.bin      tests/test_fib.ir4
	./$(TARGET) -t agon -o $(BUILD)/core_agon.bin     tests/test_core.ir4
	./$(TARGET) -t agon -o $(BUILD)/muldiv_agon.bin   tests/test_muldiv.ir4
	./$(TARGET) -t agon -o $(BUILD)/mem_agon.bin      tests/test_mem.ir4
	./$(TARGET) -t agon -o $(BUILD)/float_agon.bin    tests/test_float.ir4
	./$(TARGET) -t agon -o $(BUILD)/req_agon.bin      tests/test_req.ir4
	./$(TARGET) -t agon -o $(BUILD)/data_agon.bin     tests/test_data.ir4
	./$(TARGET) -t agon -o $(BUILD)/ext_agon.bin      tests/test_ext.ir4
	./$(TARGET) -t agon -o $(BUILD)/math_agon.bin     tests/test_math.ir4
	./$(TARGET) -t agon -o $(BUILD)/fnptr_agon.bin    tests/test_fnptr.ir4
	./$(TARGET) -t agon -o $(BUILD)/i32_agon.bin      tests/test_i32.ir4
	./$(TARGET) -t agon -o $(BUILD)/peephole_agon.bin tests/test_peephole.ir4
	./$(TARGET) -t agon -o $(BUILD)/file_agon.bin     tests/test_file.ir4
	./$(TARGET) -t agon -o $(BUILD)/system_agon.bin   tests/test_system.ir4
	./$(TARGET) -t agon -o $(BUILD)/rtl_agon.bin      tests/test_rtl.ir4
	./$(TARGET) -t agon -o $(BUILD)/stdio_agon.bin    tests/test_stdio.ir4
	./$(TARGET) -t agon -o $(BUILD)/terminal_agon.bin tests/test_terminal.ir4
	./$(TARGET) -t agon -o $(BUILD)/graphics_agon.bin tests/test_graphics.ir4
	./$(TARGET) -t agon -o $(BUILD)/joystick_agon.bin tests/test_joystick.ir4
	./$(TARGET) -t agon -o $(BUILD)/sound_agon.bin    tests/test_sound.ir4
	./$(TARGET) -t agon -o $(BUILD)/sprite_agon.bin   tests/test_sprite.ir4
	./$(TARGET) -t agon -o $(BUILD)/tile_agon.bin     tests/test_tile.ir4
	@emu=$$(command -v "$(AGON_EMU)" 2>/dev/null || true); \
	if [ -n "$$emu" ] && [ -x "$$emu" ]; then \
		sd="$$(pwd)/$(BUILD)/agon-sd"; \
		mkdir -p "$$sd"; \
		for pair in "fib_agon.bin:000000" "core_agon.bin:000000" "muldiv_agon.bin:000000" "mem_agon.bin:000000" "float_agon.bin:000000" "req_agon.bin:000000" "data_agon.bin:000000" "ext_agon.bin:000000" "math_agon.bin:000000" "fnptr_agon.bin:000000" "i32_agon.bin:000000" "peephole_agon.bin:000000" "file_agon.bin:000000" "system_agon.bin:000000" "rtl_agon.bin:000000" "stdio_agon.bin:000000" "terminal_agon.bin:000000" "graphics_agon.bin:000000" "joystick_agon.bin:000000" "sound_agon.bin:000000" "sprite_agon.bin:000000" "tile_agon.bin:000000"; do \
			f=$${pair%%:*}; exp=$${pair#*:}; \
			cp $(BUILD)/$$f "$$sd/test.bin"; \
			printf "load test.bin\nrun\n" > "$$sd/autoexec.txt"; \
			bc=$$(cd "$$(dirname "$$emu")" && printf "state\nexit\n" | SDL_AUDIODRIVER=dummy SDL_VIDEO_DRIVER=dummy SDL_VIDEODRIVER=dummy "./$$(basename "$$emu")" -u --sdcard "$$sd" --debugger -b 0x000d5f | sed -n 's/.*\* 000d5f:.* BC:\([0-9a-fA-F]*\).*/\1/p' | head -n1); \
			echo "fab-agon-emulator $$f -> BC=$$bc"; \
			test "$$bc" = "$$exp" || exit 1; \
		done; \
	else \
		echo "fab-agon-emulator not found; skipping eZ80 execution"; \
	fi

test-6502: $(BUILD)/.asm_sync $(TARGET) tests/test_*.ir4
	./$(TARGET) -t sim65 -o $(BUILD)/fib_sim65.bin      tests/test_fib.ir4
	./$(TARGET) -t sim65 -o $(BUILD)/core_sim65.bin     tests/test_core.ir4
	./$(TARGET) -t sim65 -o $(BUILD)/muldiv_sim65.bin   tests/test_muldiv.ir4
	./$(TARGET) -t sim65 -o $(BUILD)/mem_sim65.bin      tests/test_mem.ir4
	./$(TARGET) -t sim65 -o $(BUILD)/float_sim65.bin    tests/test_float.ir4
	./$(TARGET) -t sim65 -o $(BUILD)/req_sim65.bin      tests/test_req.ir4
	./$(TARGET) -t sim65 -o $(BUILD)/data_sim65.bin     tests/test_data.ir4
	./$(TARGET) -t sim65 -o $(BUILD)/ext_sim65.bin      tests/test_ext.ir4
	./$(TARGET) -t sim65 -o $(BUILD)/math_sim65.bin     tests/test_math.ir4
	./$(TARGET) -t sim65 -o $(BUILD)/i32_sim65.bin      tests/test_i32.ir4
	./$(TARGET) -t sim65 -o $(BUILD)/fnptr_sim65.bin    tests/test_fnptr.ir4
	./$(TARGET) -t sim65 -o $(BUILD)/peephole_sim65.bin tests/test_peephole.ir4
	./$(TARGET) -t sim65 -o $(BUILD)/file_sim65.bin     tests/test_file.ir4
	./$(TARGET) -t sim65 -o $(BUILD)/system_sim65.bin   tests/test_system.ir4
	./$(TARGET) -t sim65 -o $(BUILD)/rtl_sim65.bin      tests/test_rtl.ir4
	./$(TARGET) -t sim65 -o $(BUILD)/stdio_sim65.bin    tests/test_stdio.ir4
	./$(TARGET) -t sim65 -o $(BUILD)/terminal_sim65.bin tests/test_terminal.ir4
	./$(TARGET) -t sim65 -o $(BUILD)/graphics_sim65.bin tests/test_graphics.ir4
	./$(TARGET) -t sim65 -o $(BUILD)/joystick_sim65.bin tests/test_joystick.ir4
	./$(TARGET) -t sim65 -o $(BUILD)/sound_sim65.bin    tests/test_sound.ir4
	./$(TARGET) -t sim65 -o $(BUILD)/sprite_sim65.bin   tests/test_sprite.ir4
	./$(TARGET) -t sim65 -b 0x0203 -o $(BUILD)/mem_unaligned_sim65.bin  tests/test_mem.ir4
	./$(TARGET) -t sim65 -b 0x0203 -o $(BUILD)/data_unaligned_sim65.bin tests/test_data.ir4
	./$(TARGET) -t sim65 --compact -o $(BUILD)/core_compact_sim65.bin     tests/test_core.ir4
	./$(TARGET) -t sim65 --compact -o $(BUILD)/peephole_compact_sim65.bin tests/test_peephole.ir4
	./$(TARGET) -t sim65 --compact -o $(BUILD)/float_compact_sim65.bin    tests/test_float.ir4
	./$(TARGET) -t sim65 --compact -o $(BUILD)/i32_compact_sim65.bin      tests/test_i32.ir4
	@if command -v sim65 >/dev/null 2>&1; then \
		for pair in "fib_sim65.bin:0" "core_sim65.bin:0" "core_compact_sim65.bin:0" "muldiv_sim65.bin:0" "mem_sim65.bin:0" "mem_unaligned_sim65.bin:0" "float_sim65.bin:0" "float_compact_sim65.bin:0" "req_sim65.bin:0" "data_sim65.bin:0" "data_unaligned_sim65.bin:0" "ext_sim65.bin:OK0" "math_sim65.bin:0" "i32_sim65.bin:0" "i32_compact_sim65.bin:0" "fnptr_sim65.bin:0" "peephole_sim65.bin:0" "peephole_compact_sim65.bin:0" "file_sim65.bin:0" "system_sim65.bin:0" "joystick_sim65.bin:0" "sound_sim65.bin:0"; do \
			f=$${pair%%:*}; exp=$${pair#*:}; \
			out=$$(sim65 $(BUILD)/$$f | tr -d '\r\n'); \
			echo "sim65 $$f -> $$out"; \
			test "$$out" = "$$exp" || exit 1; \
		done; \
		for f in rtl_sim65.bin stdio_sim65.bin terminal_sim65.bin graphics_sim65.bin sprite_sim65.bin; do \
			out=$$(sim65 $(BUILD)/$$f | tr -d '\r' | grep . | tail -n 1); \
			echo "sim65 $$f -> $$out"; \
			test "$$out" = "0" || exit 1; \
		done; \
	else \
		echo "sim65 not found; skipping 6502 execution"; \
	fi

test-65816: $(BUILD)/.asm_sync $(TARGET) tests/test_*.ir4
	@for name in fib core muldiv mem float req include data math i32 fnptr peephole file system rtl stdio terminal graphics joystick sound sprite mouse; do \
		./$(TARGET) -t x16gs -o $(BUILD)/$${name}_x16gs.prg tests/test_$${name}.ir4 >/dev/null || exit 1; \
	done
	./$(TARGET) -t x16gs -o $(BUILD)/hello_x16gs.prg examples/hello.ir4
	python3 tools/run_x16.py --target x16gs --skip-selfhost --emu "$(X16_EMU)" --rom "$(X16_ROM)"

test-rv32: $(TARGET) tests/test_*.ir4
	./$(TARGET) -t virt -o $(BUILD)/fib_rv32.elf      tests/test_fib.ir4
	./$(TARGET) -t virt -o $(BUILD)/core_rv32.elf     tests/test_core.ir4
	./$(TARGET) -t virt -o $(BUILD)/muldiv_rv32.elf   tests/test_muldiv.ir4
	./$(TARGET) -t virt -o $(BUILD)/mem_rv32.elf      tests/test_mem.ir4
	./$(TARGET) -t virt -o $(BUILD)/float_rv32.elf    tests/test_float.ir4
	./$(TARGET) -t virt -o $(BUILD)/req_rv32.elf      tests/test_req.ir4
	./$(TARGET) -t virt -o $(BUILD)/data_rv32.elf     tests/test_data.ir4
	./$(TARGET) -t virt -o $(BUILD)/ext_rv32.elf      tests/test_ext.ir4
	./$(TARGET) -t virt -o $(BUILD)/math_rv32.elf     tests/test_math.ir4
	./$(TARGET) -t virt -o $(BUILD)/i32_rv32.elf      tests/test_i32.ir4
	./$(TARGET) -t virt -o $(BUILD)/fnptr_rv32.elf    tests/test_fnptr.ir4
	./$(TARGET) -t virt -o $(BUILD)/peephole_rv32.elf tests/test_peephole.ir4
	./$(TARGET) -t virt -o $(BUILD)/file_rv32.elf     tests/test_file.ir4
	./$(TARGET) -t virt -o $(BUILD)/system_rv32.elf   tests/test_system.ir4
	./$(TARGET) -t virt -o $(BUILD)/rtl_rv32.elf      tests/test_rtl.ir4
	./$(TARGET) -t virt -o $(BUILD)/stdio_rv32.elf    tests/test_stdio.ir4
	./$(TARGET) -t virt -o $(BUILD)/terminal_rv32.elf tests/test_terminal.ir4
	./$(TARGET) -t virt -o $(BUILD)/graphics_rv32.elf tests/test_graphics.ir4
	./$(TARGET) -t virt -o $(BUILD)/joystick_rv32.elf tests/test_joystick.ir4
	./$(TARGET) -t virt -o $(BUILD)/sound_rv32.elf    tests/test_sound.ir4
	./$(TARGET) -t virt -o $(BUILD)/sprite_rv32.elf   tests/test_sprite.ir4
	@if command -v qemu-system-riscv32 >/dev/null 2>&1; then \
		for pair in "fib_rv32.elf:0" "core_rv32.elf:0" "muldiv_rv32.elf:0" "mem_rv32.elf:0" "float_rv32.elf:0" "req_rv32.elf:0" "data_rv32.elf:0" "ext_rv32.elf:OK0" "math_rv32.elf:0" "i32_rv32.elf:0" "fnptr_rv32.elf:0" "peephole_rv32.elf:0" "file_rv32.elf:0" "system_rv32.elf:0" "joystick_rv32.elf:0" "sound_rv32.elf:0"; do \
			f=$${pair%%:*}; exp=$${pair#*:}; \
			out=$$(qemu-system-riscv32 -machine virt -cpu rv32 -bios none -nographic -kernel $(BUILD)/$$f | tr -d '\r\n'); \
			echo "qemu-system-riscv32 $$f -> $$out"; \
			test "$$out" = "$$exp" || exit 1; \
		done; \
		for f in rtl_rv32.elf stdio_rv32.elf terminal_rv32.elf graphics_rv32.elf sprite_rv32.elf; do \
			out=$$(qemu-system-riscv32 -machine virt -cpu rv32 -bios none -nographic -kernel $(BUILD)/$$f | tr -d '\r' | grep . | tail -n 1); \
			echo "qemu-system-riscv32 $$f -> $$out"; \
			test "$$out" = "0" || exit 1; \
		done; \
	else \
		echo "qemu-system-riscv32 not found; skipping RV32 execution"; \
	fi

test-m68k: $(TARGET) tests/test_*.ir4
	./$(TARGET) -t virt-m68k -o $(BUILD)/fib_m68k.elf      tests/test_fib.ir4
	./$(TARGET) -t virt-m68k -o $(BUILD)/core_m68k.elf     tests/test_core.ir4
	./$(TARGET) -t virt-m68k -o $(BUILD)/muldiv_m68k.elf   tests/test_muldiv.ir4
	./$(TARGET) -t virt-m68k -o $(BUILD)/mem_m68k.elf      tests/test_mem.ir4
	./$(TARGET) -t virt-m68k -o $(BUILD)/float_m68k.elf    tests/test_float.ir4
	./$(TARGET) -t virt-m68k -o $(BUILD)/req_m68k.elf      tests/test_req.ir4
	./$(TARGET) -t virt-m68k -o $(BUILD)/data_m68k.elf     tests/test_data.ir4
	./$(TARGET) -t virt-m68k -o $(BUILD)/math_m68k.elf     tests/test_math.ir4
	./$(TARGET) -t virt-m68k -o $(BUILD)/i32_m68k.elf      tests/test_i32.ir4
	./$(TARGET) -t virt-m68k -o $(BUILD)/fnptr_m68k.elf    tests/test_fnptr.ir4
	./$(TARGET) -t virt-m68k -o $(BUILD)/peephole_m68k.elf tests/test_peephole.ir4
	@if command -v qemu-system-m68k >/dev/null 2>&1; then \
		for f in fib_m68k.elf core_m68k.elf muldiv_m68k.elf mem_m68k.elf float_m68k.elf req_m68k.elf data_m68k.elf math_m68k.elf i32_m68k.elf fnptr_m68k.elf peephole_m68k.elf; do \
			out=$$(qemu-system-m68k -machine virt -cpu m68000 -nographic -kernel $(BUILD)/$$f | tr -d '\r\n'); \
			echo "qemu-system-m68k $$f -> $$out"; \
			test "$$out" = "0" || exit 1; \
		done; \
	else \
		echo "qemu-system-m68k not found; skipping m68k execution"; \
	fi

test-amiga: $(TARGET) examples/hello.ir4 tests/test_fnptr.ir4 tests/test_float.ir4 tests/test_stdio.ir4 tests/test_terminal.ir4 tests/test_system.ir4 tests/test_file.ir4 tests/test_graphics.ir4 tests/test_sprite.ir4 tests/test_tile.ir4 tests/test_sound.ir4
	./$(TARGET) -t amiga -o $(BUILD)/hello_amiga examples/hello.ir4
	./$(TARGET) -t amiga -o $(BUILD)/fnptr_amiga tests/test_fnptr.ir4
	./$(TARGET) -t amiga -o $(BUILD)/float_amiga tests/test_float.ir4
	./$(TARGET) -t amiga -o $(BUILD)/stdio_amiga tests/test_stdio.ir4
	./$(TARGET) -t amiga -o $(BUILD)/terminal_amiga tests/test_terminal.ir4
	./$(TARGET) -t amiga -o $(BUILD)/system_amiga tests/test_system.ir4
	./$(TARGET) -t amiga -o $(BUILD)/file_amiga tests/test_file.ir4
	./$(TARGET) -t amiga -o $(BUILD)/graphics_amiga tests/test_graphics.ir4
	./$(TARGET) -t amiga -o $(BUILD)/sprite_amiga tests/test_sprite.ir4
	./$(TARGET) -t amiga -o $(BUILD)/tile_amiga tests/test_tile.ir4
	./$(TARGET) -t amiga -o $(BUILD)/sound_amiga tests/test_sound.ir4
	@python3 tools/m68k/check_hunk.py $(BUILD)/hello_amiga $(BUILD)/fnptr_amiga $(BUILD)/float_amiga $(BUILD)/stdio_amiga $(BUILD)/terminal_amiga $(BUILD)/system_amiga $(BUILD)/file_amiga $(BUILD)/graphics_amiga $(BUILD)/sprite_amiga $(BUILD)/tile_amiga $(BUILD)/sound_amiga

test-atari: $(TARGET) examples/hello.ir4 tests/test_fnptr.ir4 tests/test_float.ir4 tests/test_stdio.ir4 tests/test_terminal.ir4 tests/test_system.ir4 tests/test_file.ir4 tests/test_tile.ir4 tests/test_sound.ir4 tests/test_joystick.ir4
	./$(TARGET) -t atari -o $(BUILD)/hello_atari.tos examples/hello.ir4
	./$(TARGET) -t atari -o $(BUILD)/fnptr_atari.tos tests/test_fnptr.ir4
	./$(TARGET) -t atari -o $(BUILD)/float_atari.tos tests/test_float.ir4
	./$(TARGET) -t atari -o $(BUILD)/stdio_atari.tos tests/test_stdio.ir4
	./$(TARGET) -t atari -o $(BUILD)/terminal_atari.tos tests/test_terminal.ir4
	./$(TARGET) -t atari -o $(BUILD)/system_atari.tos tests/test_system.ir4
	./$(TARGET) -t atari -o $(BUILD)/file_atari.tos tests/test_file.ir4
	./$(TARGET) -t atari -o $(BUILD)/tile_atari.tos tests/test_tile.ir4
	./$(TARGET) -t atari -o $(BUILD)/sound_atari.tos tests/test_sound.ir4
	./$(TARGET) -t atari -o $(BUILD)/joystick_atari.tos tests/test_joystick.ir4
	@python3 tools/m68k/check_tos.py $(BUILD)/hello_atari.tos $(BUILD)/fnptr_atari.tos $(BUILD)/float_atari.tos $(BUILD)/stdio_atari.tos $(BUILD)/terminal_atari.tos $(BUILD)/system_atari.tos $(BUILD)/file_atari.tos $(BUILD)/tile_atari.tos $(BUILD)/sound_atari.tos $(BUILD)/joystick_atari.tos

test-amiga-emu: test-amiga
	@if command -v fs-uae >/dev/null 2>&1; then \
		python3 tools/m68k/run_amiga.py --model A500; \
	else \
		echo "fs-uae not found; skipping Amiga runtime tests"; \
	fi

# Note: HOME=/tmp isolates pasta80 from ~/.pasta80.cfg overriding HomeDir away from pasta84/rtl;
# --amiga_model=A1200 (68EC020) avoids 68000 traps on pasta80's unpadded record fields.
test-amiga-selfhost: amiga test-amiga
	@if ! command -v fs-uae >/dev/null 2>&1; then \
		echo "fs-uae not found; skipping Amiga self-host tests"; \
	else \
		set -e; \
		HD="$(BUILD)/amiga_selfhost_hd"; \
		python3 tools/stage_pkg.py amiga --skip-make --no-zip --out-dir "$$HD"; \
		printf "FailAt 1000000\nStack 65536\n" > "$$HD/S/Startup-Sequence"; \
		printf "C:ir4c -t amiga -I DH0:lib -o DH0:hello_self DH0:examples/ir4/hello.ir4 >DH0:selfhost.out\n" >> "$$HD/S/Startup-Sequence"; \
		printf "Echo \"ir4c_hello=\$$RC\" >DH0:results.txt\n" >> "$$HD/S/Startup-Sequence"; \
		printf "DH0:hello_self >DH0:hello_self.out\n" >> "$$HD/S/Startup-Sequence"; \
		printf "Echo \"run_hello=\$$RC\" >>DH0:results.txt\n" >> "$$HD/S/Startup-Sequence"; \
		HAS_PASTA=0; \
		if [ -f "$$HD/C/pasta80" ]; then \
			HAS_PASTA=1; \
			python3 tools/m68k/check_hunk.py "$$HD/C/pasta80"; \
			printf "C:pasta80 DH0:examples/basics/fibo.pas >>DH0:selfhost.out\n" >> "$$HD/S/Startup-Sequence"; \
			printf "Echo \"pasta_fibo=\$$RC\" >>DH0:results.txt\n" >> "$$HD/S/Startup-Sequence"; \
			printf "C:ir4c -t amiga -I DH0:lib -I DH0:pasta84/rtl -o DH0:fibo DH0:examples/basics/fibo.i4g >>DH0:selfhost.out\n" >> "$$HD/S/Startup-Sequence"; \
			printf "Echo \"ir4c_fibo=\$$RC\" >>DH0:results.txt\n" >> "$$HD/S/Startup-Sequence"; \
			printf "DH0:fibo >DH0:fibo_run.out\n" >> "$$HD/S/Startup-Sequence"; \
			printf "Echo \"run_fibo=\$$RC\" >>DH0:results.txt\n" >> "$$HD/S/Startup-Sequence"; \
		else \
			echo "pasta84/pasta80 not found; skipping PASTA/80 self-host check"; \
		fi; \
		printf "Echo \"done\" >DH0:done.txt\n" >> "$$HD/S/Startup-Sequence"; \
		printf "import sys\nsys.path.insert(0, 'tools/m68k')\nfrom run_amiga import run_fsuae\nsys.exit(0 if run_fsuae('fs-uae', sys.argv[1], 45, 'A1200') else 1)\n" | python3 - "$$HD"; \
		grep -q "ir4c_hello=0" "$$HD/results.txt"; \
		grep -q "run_hello=0" "$$HD/results.txt"; \
		cmp -s $(BUILD)/hello_amiga "$$HD/hello_self"; \
		echo "fs-uae selfhost ir4c hello -> 0 (byte-identical)"; \
		if [ "$$HAS_PASTA" = "1" ]; then \
			grep -q "pasta_fibo=0" "$$HD/results.txt"; \
			grep -q "ir4c_fibo=0" "$$HD/results.txt"; \
			grep -q "run_fibo=0" "$$HD/results.txt"; \
			grep -q "^28657$$" "$$HD/fibo_run.out"; \
			echo "fs-uae selfhost pasta80+ir4c fibo -> 0"; \
		fi; \
	fi

rt: rt-ez80 rt-6502 rt-rv32 rt-m68k rt-web
	python3 tools/sync_asm.py --force $(ASM_IR4_FILES)

rt-web:
	python3 tools/web/gen_web_vm.py --input tools/web/ir4vm.js --output src/plat_web_vm.h

test-web: $(TARGET) tests/test_*.ir4
	@js=""; \
	if command -v node >/dev/null 2>&1; then \
		js="node tools/web/ir4vm.js"; \
	elif [ -x /System/Library/Frameworks/JavaScriptCore.framework/Versions/A/Helpers/jsc ]; then \
		js="/System/Library/Frameworks/JavaScriptCore.framework/Versions/A/Helpers/jsc tools/web/ir4vm.js --"; \
	fi; \
	for name in fib core muldiv mem float req data ext math i32 fnptr peephole file system rtl stdio terminal graphics joystick sound sprite tile; do \
		./$(TARGET) -t bc32 --platform web -o $(BUILD)/$${name}_web.bin tests/test_$${name}.ir4 >/dev/null || exit 1; \
		if [ -n "$$js" ]; then \
			out=$$($$js $(BUILD)/$${name}_web.bin | tr -d '\r' | grep . | tail -n 1); \
			echo "web test_$${name}.ir4 -> $$out"; \
			test "$$out" = "0" || exit 1; \
		fi; \
	done
	./$(TARGET) -t web -o $(BUILD)/hello_web.html examples/hello.ir4
	./$(TARGET) -t web -o $(BUILD)/julia_web.html examples/julia.ir4
	./$(TARGET) -t web -o $(BUILD)/spheres_web.html examples/spheres.ir4

docs-web: $(TARGET) tools/web/ir4vm.js examples/spheres.ir4
	mkdir -p docs/web
	cp tools/web/ir4vm.js docs/web/ir4vm.js
	./$(TARGET) -t web-js -o docs/web/spheres.js examples/spheres.ir4
	@if [ -x pasta84/pasta80 ]; then \
		python3 pasta84/gen_web_demos.py; \
	else \
		echo "pasta84/pasta80 not found; skipping PASTA/80 web demos"; \
	fi

rt-ez80:
	python3 tools/ez80/gen_ez80_rt.py --output src/backend/ez80_rt.h

rt-6502:
	python3 tools/6502/gen_wozfp.py --input tools/6502/wozfp.asm --output src/backend/6502_wozfp.h

rt-rv32:
	python3 tools/rv32/gen_rv32_fp.py --input tools/rv32/rv32_fp.c --output src/backend/rv32_fp.h

rt-m68k:
	python3 tools/m68k/gen_m68k_fp.py --input tools/m68k/m68k_fp.c --output src/backend/m68k_fp.h

AGON_SRCS = src/ir4c.c src/frontend/frontend.c src/frontend/lexer.c src/frontend/ir_emit.c src/frontend/i4o.c src/codebuf.c src/path.c src/collections.c \
            src/backend/ez80.c src/platform/agon.c

agon: $(BUILD)/agon/ir4c.bin
	@if [ -f pasta84/ide/dolce.ir4 ]; then $(MAKE) $(BUILD)/agon/dolce.bin; fi

$(BUILD)/agon/ir4c.bin: $(AGON_SRCS) src/ir4.h src/collections.h src/codebuf.h src/path.h src/frontend.h src/frontend/internal.h src/frontend/i4o.h src/backend/ez80.h src/backend/ez80_rt.h
	@PATH="$(HOME)/opt/agondev/bin:$$PATH"; \
	if ! command -v agondev-config >/dev/null 2>&1; then \
		echo "agondev-config not found (install agondev or add its bin/ to PATH)"; exit 1; \
	fi; \
	rm -rf $(BUILD)/agon-build/src $(BUILD)/agon-build/obj; \
	mkdir -p $(BUILD)/agon-build/src $(BUILD)/agon; \
	cp $(AGON_SRCS) $(BUILD)/agon-build/src/; \
	{ \
		echo "NAME = ir4c"; \
		echo "LDHAS_ARG_PROCESSING = 1"; \
		echo "LDHAS_EXIT_HANDLER = 0"; \
		echo "include $$(agondev-config --makefile)"; \
		echo "CFLAGS += -I$(CURDIR)/src -I$(CURDIR)/src/frontend -DIR4_TARGETED -DIR4_TARGET_AGON=1"; \
	} > $(BUILD)/agon-build/Makefile; \
	$(MAKE) -C $(BUILD)/agon-build && \
	cp $(BUILD)/agon-build/bin/ir4c.bin $(BUILD)/agon/ir4c.bin && \
	echo "Built $(BUILD)/agon/ir4c.bin"

$(BUILD)/agon/dolce.bin: $(BUILD)/.asm_sync $(TARGET) pasta84/ide/dolce.ir4 lib/*.ir4 lib/agon/*.ir4
	@mkdir -p $(BUILD)/agon
	./$(TARGET) -t agon -b 0xB0000 -I lib -o $(BUILD)/agon/dolce.bin pasta84/ide/dolce.ir4
	@echo "Built $(BUILD)/agon/dolce.bin"

agon-pkg: agon
	@python3 tools/stage_pkg.py agon --skip-make

X16GS_SRCS = src/collections.c src/path.c src/codebuf.c \
             src/frontend/frontend.c src/frontend/lexer.c src/frontend/i4o.c \
             src/backend/reg_lower.c src/backend/65816.c \
             src/frontend/ir_emit.c src/platform/x16gs.c src/ir4c.c

X16GS_CPP_FLAGS = -E -P -nostdinc -U__APPLE__ -Ilcc/include/ir4 -Isrc -Isrc/frontend \
                  -D__IR4_16__ -D__IR4_16X24__ -DIR4_HOST_X16GS -DIR4_TARGETED \
                  -DIR4_TARGET_X16GS=1

x16gs: $(BUILD)/x16gs/ir4c.prg
	@if [ -f pasta84/ide/dolce.ir4 ]; then $(MAKE) $(BUILD)/x16gs/DOLCE.PRG; fi

$(BUILD)/x16gs/ir4c.prg: $(BUILD)/.asm_sync $(TARGET) $(X16GS_SRCS) src/ir4.h src/codebuf.h src/frontend.h src/frontend/internal.h src/backend/reg_lower.h src/backend/65816.h lcc/lib/libc.c lcc/lib/c.ir4 lib/*.ir4 lib/65816/*.ir4 lib/x16/*.ir4 lib/x16gs/*.ir4
	@if [ ! -x "$(LCC_RCC)" ]; then \
		if [ -d lcc ]; then \
			mkdir -p lcc/build && $(MAKE) -C lcc BUILDDIR=build rcc; \
		else \
			echo "$(LCC_RCC) not found (build lcc or set LCC_RCC=...)"; exit 1; \
		fi; \
	fi
	@mkdir -p $(BUILD)/x16gs-build $(BUILD)/x16gs
	@if [ ! -f lcc/lib/libc16x24.ir4 ] || [ lcc/lib/libc.c -nt lcc/lib/libc16x24.ir4 ] || [ "$(LCC_RCC)" -nt lcc/lib/libc16x24.ir4 ]; then \
		$(CC) -E -P -nostdinc -U__APPLE__ -Ilcc/include/ir4 -D__IR4_16__ -D__IR4_16X24__ lcc/lib/libc.c -o $(BUILD)/x16gs-build/libc16x24.i && \
		"$(LCC_RCC)" -target=ir4/16x24 $(BUILD)/x16gs-build/libc16x24.i lcc/lib/libc16x24.ir4; \
	fi
	@rm -f $(BUILD)/x16gs-build/ir4c_all.i4g; \
	i=0; \
	for s in $(X16GS_SRCS); do \
		$(CC) $(X16GS_CPP_FLAGS) "$$s" -o "$(BUILD)/x16gs-build/m$$i.i" || exit 1; \
		"$(LCC_RCC)" -target=ir4/16x24 -prefix="p$${i}_" "$(BUILD)/x16gs-build/m$$i.i" "$(BUILD)/x16gs-build/m$$i.i4g" || exit 1; \
		echo "require \"m$$i.i4g\"" >> $(BUILD)/x16gs-build/ir4c_all.i4g; \
		i=$$((i + 1)); \
	done
	./$(TARGET) -t x16gs -I lcc/lib -I $(BUILD)/x16gs-build -o $(BUILD)/x16gs/ir4c.prg $(BUILD)/x16gs-build/ir4c_all.i4g
	@echo "Built $(BUILD)/x16gs/ir4c.prg + $(BUILD)/x16gs/IR4C.BIN"

$(BUILD)/x16gs/DOLCE.PRG: $(BUILD)/.asm_sync $(TARGET) pasta84/ide/dolce.ir4 lib/*.ir4 lib/65816/*.ir4 lib/x16/*.ir4 lib/x16gs/*.ir4
	@mkdir -p $(BUILD)/x16gs
	./$(TARGET) -t x16gs -b 0xF01000 -I lib -o $(BUILD)/x16gs/DOLCE.PRG pasta84/ide/dolce.ir4
	@echo "Built $(BUILD)/x16gs/DOLCE.PRG + $(BUILD)/x16gs/DOLCE.BIN"

x16gs-pkg: x16gs
	@python3 tools/stage_pkg.py x16gs --skip-make

ZXNEXT_SRCS = src/collections.c src/path.c src/codebuf.c \
              src/frontend/frontend.c src/frontend/lexer.c src/frontend/i4o.c \
              src/backend/z80.c \
              src/frontend/ir_emit.c src/platform/zxnext.c src/ir4c.c

ZXNEXT_CPP_FLAGS = -E -P -nostdinc -U__APPLE__ -Ilcc/include/ir4 -Isrc -Isrc/frontend \
                   -D__IR4_16__ -D__IR4_16X24__ -DIR4_HOST_ZXNEXT -DIR4_TARGETED \
                   -DIR4_TARGET_ZXNEXT_24=1

zxnext: $(BUILD)/zxnext/ir4c.nex
	@if [ -f pasta84/ide/dolce.ir4 ]; then $(MAKE) $(BUILD)/zxnext/dolce.nex; fi

$(BUILD)/zxnext/ir4c.nex: $(BUILD)/.asm_sync $(TARGET) $(ZXNEXT_SRCS) src/ir4.h src/codebuf.h src/frontend.h src/frontend/internal.h src/backend/z80.h src/backend/z80_24.h lcc/lib/libc.c lcc/lib/c.ir4 lib/*.ir4 lib/z80/fp32.ir4 lib/z80/i32.ir4 lib/z80_24/*.ir4 lib/zxnext/*.ir4 lib/zxnext_24/*.ir4
	@if [ ! -x "$(LCC_RCC)" ]; then \
		if [ -d lcc ]; then \
			mkdir -p lcc/build && $(MAKE) -C lcc CC="$(CC) -std=gnu89 -Wno-implicit-function-declaration" BUILDDIR="$$(pwd)/lcc/build" rcc; \
		else \
			echo "$(LCC_RCC) not found (build lcc or set LCC_RCC=...)"; exit 1; \
		fi; \
	fi
	@mkdir -p $(BUILD)/zxnext-build $(BUILD)/zxnext
	@if [ ! -f lcc/lib/libc16x24.ir4 ] || [ lcc/lib/libc.c -nt lcc/lib/libc16x24.ir4 ] || [ "$(LCC_RCC)" -nt lcc/lib/libc16x24.ir4 ]; then \
		$(CC) -E -P -nostdinc -U__APPLE__ -Ilcc/include/ir4 -D__IR4_16__ -D__IR4_16X24__ lcc/lib/libc.c -o $(BUILD)/zxnext-build/libc16x24.i && \
		"$(LCC_RCC)" -target=ir4/16x24 $(BUILD)/zxnext-build/libc16x24.i lcc/lib/libc16x24.ir4; \
	fi
	@rm -f $(BUILD)/zxnext-build/ir4c_all.i4g; \
	i=0; \
	for s in $(ZXNEXT_SRCS); do \
		$(CC) $(ZXNEXT_CPP_FLAGS) "$$s" -o "$(BUILD)/zxnext-build/m$$i.i" || exit 1; \
		"$(LCC_RCC)" -target=ir4/16x24 -prefix="p$${i}_" "$(BUILD)/zxnext-build/m$$i.i" "$(BUILD)/zxnext-build/m$$i.i4g" || exit 1; \
		echo "require \"m$$i.i4g\"" >> $(BUILD)/zxnext-build/ir4c_all.i4g; \
		i=$$((i + 1)); \
	done
	./$(TARGET) -t zxnext_24 -I lcc/lib -I $(BUILD)/zxnext-build -o $(BUILD)/zxnext/ir4c.nex $(BUILD)/zxnext-build/ir4c_all.i4g
	@echo "Built $(BUILD)/zxnext/ir4c.nex"

$(BUILD)/zxnext/dolce.nex: $(BUILD)/.asm_sync $(TARGET) pasta84/ide/dolce.ir4 lib/*.ir4 lib/z80/fp32.ir4 lib/z80/i32.ir4 lib/z80_24/*.ir4 lib/zxnext/*.ir4 lib/zxnext_24/*.ir4
	@mkdir -p $(BUILD)/zxnext
	./$(TARGET) -t zxnext_24 -I lib -o $(BUILD)/zxnext/dolce.nex pasta84/ide/dolce.ir4
	@echo "Built $(BUILD)/zxnext/dolce.nex"

zxnext-pkg: zxnext
	@python3 tools/stage_pkg.py zxnext --skip-make

MSX2_SRCS = src/collections.c src/path.c src/codebuf.c \
            src/frontend/frontend.c src/frontend/lexer.c src/frontend/i4o.c \
            src/backend/z80.c \
            src/frontend/ir_emit.c src/platform/msx2.c src/ir4c.c

MSX2_CPP_FLAGS = -E -P -nostdinc -U__APPLE__ -Ilcc/include/ir4 -Isrc -Isrc/frontend \
                 -D__IR4_16__ -D__IR4_16X24__ -DIR4_HOST_MSX2 -DIR4_TARGETED \
                 -DIR4_TARGET_MSX2_24=1

msx2: $(BUILD)/msx2/ir4c.com
	@if [ -f pasta84/ide/dolce.ir4 ]; then $(MAKE) $(BUILD)/msx2/dolce.com; fi

$(BUILD)/msx2/ir4c.com: $(BUILD)/.asm_sync $(TARGET) $(MSX2_SRCS) src/ir4.h src/codebuf.h src/frontend.h src/frontend/internal.h src/backend/z80.h src/backend/z80_24.h lcc/lib/libc.c lcc/lib/c.ir4 lib/*.ir4 lib/z80/fp32.ir4 lib/z80/i32.ir4 lib/z80_24/*.ir4 lib/msx2/*.ir4 lib/msx2_24/*.ir4
	@if [ ! -x "$(LCC_RCC)" ]; then \
		if [ -d lcc ]; then \
			mkdir -p lcc/build && $(MAKE) -C lcc CC="$(CC) -std=gnu89 -Wno-implicit-function-declaration" BUILDDIR="$$(pwd)/lcc/build" rcc; \
		else \
			echo "$(LCC_RCC) not found (build lcc or set LCC_RCC=...)"; exit 1; \
		fi; \
	fi
	@mkdir -p $(BUILD)/msx2-build $(BUILD)/msx2
	@if [ ! -f lcc/lib/libc16x24.ir4 ] || [ lcc/lib/libc.c -nt lcc/lib/libc16x24.ir4 ] || [ "$(LCC_RCC)" -nt lcc/lib/libc16x24.ir4 ]; then \
		$(CC) -E -P -nostdinc -U__APPLE__ -Ilcc/include/ir4 -D__IR4_16__ -D__IR4_16X24__ lcc/lib/libc.c -o $(BUILD)/msx2-build/libc16x24.i && \
		"$(LCC_RCC)" -target=ir4/16x24 $(BUILD)/msx2-build/libc16x24.i lcc/lib/libc16x24.ir4; \
	fi
	@rm -f $(BUILD)/msx2-build/ir4c_all.i4g; \
	i=0; \
	for s in $(MSX2_SRCS); do \
		$(CC) $(MSX2_CPP_FLAGS) "$$s" -o "$(BUILD)/msx2-build/m$$i.i" || exit 1; \
		"$(LCC_RCC)" -target=ir4/16x24 -prefix="p$${i}_" "$(BUILD)/msx2-build/m$$i.i" "$(BUILD)/msx2-build/m$$i.i4g" || exit 1; \
		echo "require \"m$$i.i4g\"" >> $(BUILD)/msx2-build/ir4c_all.i4g; \
		i=$$((i + 1)); \
	done
	./$(TARGET) -t msx2_24 -I lcc/lib -I $(BUILD)/msx2-build -o $(BUILD)/msx2/ir4c.com $(BUILD)/msx2-build/ir4c_all.i4g
	@echo "Built $(BUILD)/msx2/ir4c.com"

$(BUILD)/msx2/dolce.com: $(BUILD)/.asm_sync $(TARGET) pasta84/ide/dolce.ir4 lib/*.ir4 lib/z80/fp32.ir4 lib/z80/i32.ir4 lib/z80_24/*.ir4 lib/msx2/*.ir4 lib/msx2_24/*.ir4
	@mkdir -p $(BUILD)/msx2
	./$(TARGET) -t msx2_24 -I lib -o $(BUILD)/msx2/dolce.com pasta84/ide/dolce.ir4
	@echo "Built $(BUILD)/msx2/dolce.com"

msx2-pkg: msx2
	@python3 tools/stage_pkg.py msx2 --skip-make

AMIGA_SRCS = src/collections.c src/path.c src/codebuf.c \
             src/frontend/frontend.c src/frontend/lexer.c src/frontend/i4o.c \
             src/backend/reg_lower.c src/backend/m68k.c \
             src/frontend/ir_emit.c src/platform/amiga.c src/ir4c.c

AMIGA_CPP_FLAGS = -E -P -nostdinc -U__APPLE__ -Ilcc/include/ir4 -Isrc -Isrc/frontend \
                  -D__IR4_32__ -DIR4_HOST_AMIGA -DIR4_TARGETED \
                  -DIR4_TARGET_AMIGA=1 -DIR4_TARGET_M68K=1

amiga: $(BUILD)/amiga/ir4c $(BUILD)/amiga/dolce

$(BUILD)/amiga/ir4c: $(BUILD)/.asm_sync $(TARGET) $(AMIGA_SRCS) src/ir4.h src/codebuf.h src/frontend.h src/frontend/internal.h src/backend/reg_lower.h src/backend/m68k.h lcc/lib/libc.c lcc/lib/c.ir4 lib/*.ir4 lib/amiga/*.ir4
	@if [ ! -x "$(LCC_RCC)" ]; then \
		if [ -d lcc ]; then \
			mkdir -p lcc/build && $(MAKE) -C lcc BUILDDIR=build rcc; \
		else \
			echo "$(LCC_RCC) not found (build lcc or set LCC_RCC=...)"; exit 1; \
		fi; \
	fi
	@mkdir -p $(BUILD)/amiga-build $(BUILD)/amiga
	@if [ ! -f lcc/lib/libc32.ir4 ] || [ lcc/lib/libc.c -nt lcc/lib/libc32.ir4 ] || [ "$(LCC_RCC)" -nt lcc/lib/libc32.ir4 ]; then \
		$(CC) -E -P -nostdinc -U__APPLE__ -Ilcc/include/ir4 -D__IR4_32__ lcc/lib/libc.c -o $(BUILD)/amiga-build/libc32.i && \
		"$(LCC_RCC)" -target=ir4/32 $(BUILD)/amiga-build/libc32.i lcc/lib/libc32.ir4; \
	fi
	@rm -f $(BUILD)/amiga-build/ir4c_all.i4g; \
	i=0; \
	for s in $(AMIGA_SRCS); do \
		$(CC) $(AMIGA_CPP_FLAGS) "$$s" -o "$(BUILD)/amiga-build/m$$i.i" || exit 1; \
		"$(LCC_RCC)" -target=ir4/32 -prefix="p$${i}_" "$(BUILD)/amiga-build/m$$i.i" "$(BUILD)/amiga-build/m$$i.i4g" || exit 1; \
		echo "require \"m$$i.i4g\"" >> $(BUILD)/amiga-build/ir4c_all.i4g; \
		i=$$((i + 1)); \
	done
	./$(TARGET) -t amiga -I lcc/lib -I $(BUILD)/amiga-build -o $(BUILD)/amiga/ir4c $(BUILD)/amiga-build/ir4c_all.i4g
	@python3 tools/m68k/check_hunk.py $(BUILD)/amiga/ir4c
	@echo "Built $(BUILD)/amiga/ir4c"

$(BUILD)/amiga/dolce: $(BUILD)/amiga/ir4c tools/amiga/dolce/dolce.c tools/amiga/dolce/amiga_os.h tools/amiga/dolce/dolce_sys.ir4 lcc/lib/c.ir4 lib/*.ir4 lib/amiga/*.ir4
	@mkdir -p $(BUILD)/amiga-dolce $(BUILD)/amiga
	$(CC) -E -P -nostdinc -U__APPLE__ -Ilcc/include/ir4 -Itools/amiga/dolce -D__IR4_32__ -DIR4_HOST_AMIGA tools/amiga/dolce/dolce.c -o $(BUILD)/amiga-dolce/dolce.i
	"$(LCC_RCC)" -target=ir4/32 -prefix="p0_" $(BUILD)/amiga-dolce/dolce.i $(BUILD)/amiga-dolce/dolce.i4g
	@printf 'require "dolce_sys.ir4"\nrequire "dolce.i4g"\n' > $(BUILD)/amiga-dolce/all.i4g
	./$(TARGET) -t amiga -I lcc/lib -I tools/amiga/dolce -I $(BUILD)/amiga-dolce -o $(BUILD)/amiga/dolce $(BUILD)/amiga-dolce/all.i4g
	@python3 tools/m68k/check_hunk.py $(BUILD)/amiga/dolce
	@echo "Built $(BUILD)/amiga/dolce"

amiga-pkg: amiga
	@python3 tools/stage_pkg.py amiga --skip-make

ATARI_SRCS = src/collections.c src/codebuf.c src/path.c \
             src/frontend/frontend.c src/frontend/lexer.c src/frontend/i4o.c \
             src/backend/reg_lower.c src/backend/m68k.c \
             src/frontend/ir_emit.c src/platform/atari.c src/ir4c.c

ATARI_CPP_FLAGS = -E -P -nostdinc -U__APPLE__ -Ilcc/include/ir4 -Isrc -Isrc/frontend \
                  -D__IR4_32__ -DIR4_HOST_ATARI -DIR4_TARGETED \
                  -DIR4_TARGET_ATARI=1 -DIR4_TARGET_M68K=1

atari: $(BUILD)/atari/ir4c.tos $(BUILD)/atari/dolce.tos

$(BUILD)/atari/ir4c.tos: $(BUILD)/.asm_sync $(TARGET) $(ATARI_SRCS) src/ir4.h src/codebuf.h src/frontend.h src/frontend/internal.h src/backend/reg_lower.h src/backend/m68k.h lcc/lib/libc.c lcc/lib/c.ir4 lib/*.ir4 lib/atari/*.ir4
	@if [ ! -x "$(LCC_RCC)" ]; then \
		if [ -d lcc ]; then \
			mkdir -p lcc/build && $(MAKE) -C lcc BUILDDIR=build rcc; \
		else \
			echo "$(LCC_RCC) not found (build lcc or set LCC_RCC=...)"; exit 1; \
		fi; \
	fi
	@mkdir -p $(BUILD)/atari-build $(BUILD)/atari
	@if [ ! -f lcc/lib/libc32.ir4 ] || [ lcc/lib/libc.c -nt lcc/lib/libc32.ir4 ] || [ "$(LCC_RCC)" -nt lcc/lib/libc32.ir4 ]; then \
		$(CC) -E -P -nostdinc -U__APPLE__ -Ilcc/include/ir4 -D__IR4_32__ lcc/lib/libc.c -o $(BUILD)/atari-build/libc32.i && \
		"$(LCC_RCC)" -target=ir4/32 $(BUILD)/atari-build/libc32.i lcc/lib/libc32.ir4; \
	fi
	@rm -f $(BUILD)/atari-build/ir4c_all.i4g; \
	i=0; \
	for s in $(ATARI_SRCS); do \
		$(CC) $(ATARI_CPP_FLAGS) "$$s" -o "$(BUILD)/atari-build/m$$i.i" || exit 1; \
		"$(LCC_RCC)" -target=ir4/32 -prefix="p$${i}_" "$(BUILD)/atari-build/m$$i.i" "$(BUILD)/atari-build/m$$i.i4g" || exit 1; \
		echo "require \"m$$i.i4g\"" >> $(BUILD)/atari-build/ir4c_all.i4g; \
		i=$$((i + 1)); \
	done
	./$(TARGET) -t atari -I lcc/lib -I $(BUILD)/atari-build -o $(BUILD)/atari/ir4c.tos $(BUILD)/atari-build/ir4c_all.i4g
	@python3 tools/m68k/check_tos.py $(BUILD)/atari/ir4c.tos
	@echo "Built $(BUILD)/atari/ir4c.tos"

$(BUILD)/atari/dolce.tos: $(TARGET) pasta84/ide/dolce.ir4 lib/*.ir4 lib/atari/*.ir4
	@mkdir -p $(BUILD)/atari
	./$(TARGET) -t atari -I lib -o $(BUILD)/atari/dolce.tos pasta84/ide/dolce.ir4
	@python3 tools/m68k/check_tos.py $(BUILD)/atari/dolce.tos
	@echo "Built $(BUILD)/atari/dolce.tos"

atari-pkg: atari
	@python3 tools/stage_pkg.py atari --skip-make

WEB_SRCS = src/collections.c src/path.c src/codebuf.c \
           src/frontend/frontend.c src/frontend/lexer.c src/frontend/i4o.c \
           src/backend/bc.c \
           src/frontend/ir_emit.c src/platform/bc.c src/ir4c.c

WEB_CPP_FLAGS = -E -P -nostdinc -U__APPLE__ -Ilcc/include/ir4 -Isrc -Isrc/frontend \
                -D__IR4_32__ -DIR4_HOST_WEB -DIR4_TARGETED -DIR4_TARGET_BC=1

web: $(BUILD)/web/ir4c.bc $(BUILD)/web/pasta80.bc

selfhost: x16gs zxnext msx2 amiga atari web

pkgs:
	python3 tools/publish_pkgs.py --dry-run

publish-preview:
	python3 tools/publish_pkgs.py --tag preview

$(BUILD)/web/ir4c.bc: $(BUILD)/.asm_sync $(TARGET) $(WEB_SRCS) src/ir4.h src/codebuf.h src/frontend.h src/frontend/internal.h src/backend/bc.h lcc/lib/libc.c lcc/lib/c.ir4 lib/*.ir4 lib/bc32/*.ir4
	@if [ ! -x "$(LCC_RCC)" ]; then \
		if [ -d lcc ]; then \
			mkdir -p lcc/build && $(MAKE) -C lcc BUILDDIR=build rcc; \
		else \
			echo "$(LCC_RCC) not found (build lcc or set LCC_RCC=...)"; exit 1; \
		fi; \
	fi
	@mkdir -p $(BUILD)/web-build $(BUILD)/web
	@if [ ! -f lcc/lib/libc32.ir4 ] || [ lcc/lib/libc.c -nt lcc/lib/libc32.ir4 ] || [ "$(LCC_RCC)" -nt lcc/lib/libc32.ir4 ]; then \
		$(CC) -E -P -nostdinc -U__APPLE__ -Ilcc/include/ir4 -D__IR4_32__ lcc/lib/libc.c -o $(BUILD)/web-build/libc32.i && \
		"$(LCC_RCC)" -target=ir4/32 $(BUILD)/web-build/libc32.i lcc/lib/libc32.ir4; \
	fi
	@rm -f $(BUILD)/web-build/ir4c_all.i4g; \
	i=0; \
	for s in $(WEB_SRCS); do \
		$(CC) $(WEB_CPP_FLAGS) "$$s" -o "$(BUILD)/web-build/m$$i.i" || exit 1; \
		"$(LCC_RCC)" -target=ir4/32 -prefix="p$${i}_" "$(BUILD)/web-build/m$$i.i" "$(BUILD)/web-build/m$$i.i4g" || exit 1; \
		echo "require \"m$$i.i4g\"" >> $(BUILD)/web-build/ir4c_all.i4g; \
		i=$$((i + 1)); \
	done
	./$(TARGET) -t bc32 --platform web -I lcc/lib -I $(BUILD)/web-build -o $(BUILD)/web/ir4c.bc $(BUILD)/web-build/ir4c_all.i4g
	@echo "Built $(BUILD)/web/ir4c.bc"

$(BUILD)/web/pasta80.bc: $(BUILD)/.asm_sync $(TARGET) pasta84/pasta80.pas pasta84/rtl/*.ir4 lib/*.ir4 lib/bc32/*.ir4
	@mkdir -p $(BUILD)/web
	@if [ -x pasta84/pasta80 ]; then \
		HOME=/tmp ./pasta84/pasta80 pasta84/pasta80.pas && \
		./$(TARGET) -t bc32 --platform web -I pasta84/rtl -o $(BUILD)/web/pasta80.bc pasta84/pasta80.i4g && \
		rm -f pasta84/pasta80.i4g && \
		echo "Built $(BUILD)/web/pasta80.bc"; \
	else \
		echo "pasta84/pasta80 not found; skipping pasta80.bc"; \
	fi

test-x16: $(BUILD)/.asm_sync $(TARGET)
	python3 tools/run_x16.py --target x16 --emu "$(X16_EMU)" --rom "$(X16_ROM)"

test-x16gs: x16gs
	python3 tools/run_x16.py --target x16gs --emu "$(X16_EMU)" --rom "$(X16_ROM)"

clean:
	rm -rf $(BUILD)
