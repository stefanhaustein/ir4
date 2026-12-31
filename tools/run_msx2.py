#!/usr/bin/env python3
"""Run compiled -t msx2 (.com / .com+.bin) binaries under openMSX with MSX-DOS 2."""

import argparse
import os
import shutil
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import emulators as emu_mod

DEFAULT_TESTS = [
    ("fib", ""),
    ("core", ""),
    ("data", ""),
    ("ext", ""),
    ("muldiv", ""),
    ("mem", ""),
    ("float", ""),
    ("math", ""),
    ("i32", ""),
    ("fnptr", ""),
    ("include", ""),
    ("req", ""),
    ("peephole", ""),
    ("rtl", ""),
    ("file", ""),
    ("system", "ALPHA BETA"),
    ("mouse", ""),
    ("joystick", ""),
    ("sound", ""),
    ("stdio", ""),
    ("terminal", ""),
    ("graphics", ""),
    ("sprite", ""),
    ("tile", ""),
]


def is_turbor_machine(machine):
    ml = machine.lower()
    return "turbor" in ml or "fs-a1gt" in ml or "fs-a1st" in ml


def find_dos_dir(explicit, turbor_explicit=None, is_turbor=False):
    candidates = []
    if is_turbor and turbor_explicit:
        candidates.append(turbor_explicit)
    if explicit:
        candidates.append(explicit)
    for d in candidates:
        if d and os.path.isfile(os.path.join(d, "MSXDOS2.SYS")) and os.path.isfile(os.path.join(d, "COMMAND2.COM")):
            return d
    if is_turbor:
        found = emu_mod.find_msxdos2(True)
        if found:
            return found
    return emu_mod.find_msxdos2(False)


def make_short_name(idx, name):
    stem = "".join(ch for ch in name.upper() if ch.isalnum())[:5]
    return f"T{idx:02d}{stem}.COM"


def stage_extra(disk_dir, extra_files, extra_dirs):
    for src, dst_rel in extra_files:
        dst = os.path.join(disk_dir, dst_rel)
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        shutil.copyfile(src, dst)
    for src, dst_rel in extra_dirs:
        dst = os.path.join(disk_dir, dst_rel)
        if os.path.exists(dst):
            shutil.rmtree(dst)
        shutil.copytree(src, dst)


def run_batch(emu, machine, dos_dir, entries, work_dir, timeout_s, no_ext=False,
              screenshot=None, keys=None, quiet_vram=False, extra_files=None,
              extra_dirs=None):
    disk_dir = os.path.join(work_dir, "disk")
    tcl_path = os.path.join(work_dir, "run.tcl")
    if os.path.exists(disk_dir):
        shutil.rmtree(disk_dir)
    os.makedirs(disk_dir)

    for sysfile in ("MSXDOS2.SYS", "COMMAND2.COM"):
        shutil.copyfile(os.path.join(dos_dir, sysfile), os.path.join(disk_dir, sysfile))

    stage_extra(disk_dir, extra_files or [], extra_dirs or [])

    bat_lines = ["MODE 80"]
    labels = []
    for idx, (label, com_path, args) in enumerate(entries):
        base = os.path.basename(com_path)
        stem, _ = os.path.splitext(base)
        # Preserve original 8.3 name when a .BIN sidecar exists (streaming loader locates <STEM>.BIN).
        sidecar = os.path.join(os.path.dirname(com_path), stem.upper() + ".BIN")
        if not os.path.isfile(sidecar):
            sidecar = os.path.join(os.path.dirname(com_path), stem + ".BIN")
        if os.path.isfile(sidecar):
            com_name = (stem[:8] + ".COM").upper()
            bin_name = (stem[:8] + ".BIN").upper()
            shutil.copyfile(com_path, os.path.join(disk_dir, com_name))
            shutil.copyfile(sidecar, os.path.join(disk_dir, bin_name))
        else:
            com_name = make_short_name(idx, label)
            shutil.copyfile(com_path, os.path.join(disk_dir, com_name))
        cmd_stem = com_name[:-4]
        bat_lines.append(f"ECHO -- {label}")
        bat_lines.append(f"{cmd_stem} {args}".rstrip())
        labels.append(label)

    bat_lines.append("ECHO ===ALL_DONE===")
    with open(os.path.join(disk_dir, "AUTOEXEC.BAT"), "wb") as f:
        f.write(("\r\n".join(bat_lines) + "\r\n").encode("ascii"))

    tcl_labels = " ".join("{" + lb + "}" for lb in labels)
    ss_cmd = f'catch {{ screenshot -raw "{screenshot}" }} ss_err' if screenshot else ""
    keys_cmd = ""
    if keys:
        esc_keys = keys.replace("\\", "\\\\").replace('"', '\\"')
        keys_cmd = f'after time 18.0 {{ type "{esc_keys}" }}'

    # Headless by default (no GUI window or audio). Note: openMSX screenshot -raw requires
    # SDLGL-PP rather than renderer=none, so only enable the video renderer when capturing a PNG.
    if screenshot:
        headless_tcl = "set throttle off\nset sound_driver null"
        env = dict(os.environ, SDL_AUDIODRIVER="dummy")
    else:
        headless_tcl = "set renderer none\nset sound_driver null\nset throttle off"
        env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
    polls = max(20, int(timeout_s * 2))
    tcl = f"""
{headless_tcl}
set idx 0
set names [list {tcl_labels}]
set failed 0

debug set_bp 0x0005 {{[reg C] == 0x62 && (([peek 0xC021] == 0xC3 && [reg SP] == ([peek 0xC039]*256 + [peek 0xC038])) || ([peek 0x0100] == 0xC3 && [peek 0x0103] == 0xC3 && [reg SP] == ([peek 0x0108]*256 + [peek 0x0107]))) && ([peek 0x0006] != 0 || [peek [expr {{[peek 0x0007]*256 + 0xFC}}]] != 0x49 || [peek [expr {{[peek 0x0007]*256 + 0xFD}}]] != 0x34)}} {{
    set nm [lindex $::names $::idx]
    set code [reg B]
    incr ::idx
    if {{$code != 0}} {{ set ::failed 1 }}
    puts stderr [format "RESULT %02d %-16s EXIT=%d SP=%04X CPU=%s t=%.2f" $::idx $nm $code [reg SP] [get_active_cpu] [machine_info time]]
    debug cont
}}

proc dump_vram {{}} {{
    set scrmod [peek 0xFCAF]
    set linlen [peek 0xF3AE]
    set cols [expr {{$linlen > 40 ? 80 : 40}}]
    puts stderr [format "VRAM SCRMOD=%d LINLEN=%d CSRY=%d CSRX=%d" $scrmod $linlen [peek 0xF3DC] [peek 0xF3DD]]
    if {{$scrmod != 0}} {{ return }}
    set raw [debug read_block VRAM 0 [expr {{$cols * 24}}]]
    for {{set r 0}} {{$r < 24}} {{incr r}} {{
        set line ""
        for {{set c 0}} {{$c < $cols}} {{incr c}} {{
            scan [string index $raw [expr {{$r * $cols + $c}}]] %c ch
            if {{$ch < 32 || $ch > 126}} {{ set ch 32 }}
            append line [format %c $ch]
        }}
        set trimmed [string trimright $line]
        if {{$trimmed ne ""}} {{
            puts stderr [format "  %02d: %s" $r $trimmed]
        }}
    }}
}}

proc dump_diag {{}} {{
    puts stderr [format "DIAG PC=%04X SP=%04X AF=%04X BC=%04X DE=%04X HL=%04X IX=%04X IY=%04X CPU=%s cur_bank=%02X cur_vp=%02X" \
        [reg PC] [reg SP] [reg AF] [reg BC] [reg DE] [reg HL] [reg IX] [reg IY] [get_active_cpu] \
        [peek 0xC00A] [peek 0xC009]]
    puts stderr [format "DIAG MapperIO=%02X,%02X,%02X,%02X PPI_A8=%02X" \
        [debug read {{MSX Memory Mapper I/O}} 0] [debug read {{MSX Memory Mapper I/O}} 1] \
        [debug read {{MSX Memory Mapper I/O}} 2] [debug read {{MSX Memory Mapper I/O}} 3] \
        [debug read ioports 0xA8]]
    set sp [reg SP]
    set stk ""
    for {{set i 0}} {{$i < 16}} {{incr i 2}} {{
        set w [expr {{[peek [expr {{($sp+$i+1)&0xFFFF}}]]*256 + [peek [expr {{($sp+$i)&0xFFFF}}]]}}]
        append stk [format "%04X " $w]
    }}
    puts stderr "DIAG STACK: $stk"
    puts stderr "DIAG CODE@PC: [binary encode hex [debug read_block memory [reg PC] 16]]"
}}

{keys_cmd}

proc poll_done {{n}} {{
    set raw [debug read_block VRAM 0 1920]
    if {{[string first "===ALL_DONE===" $raw] >= 0 || $n >= {polls}}} {{
        set done_ok [expr {{[string first "===ALL_DONE===" $raw] >= 0}}]
        puts stderr [format "SUMMARY completed=%d/%d done_marker=%d failed=%d t=%.2f" \
            $::idx [llength $::names] $done_ok $::failed [machine_info time]]
        {ss_cmd}
        if {{!$done_ok || $::failed || $::idx < [llength $::names]}} {{
            dump_diag
            dump_vram
        }} elseif {{!{1 if quiet_vram else 0}}} {{
            dump_vram
        }}
        quit
    }}
    after time 0.5 [list poll_done [expr {{$n + 1}}]]
}}

after time 8.0 [list poll_done 0]
"""
    with open(tcl_path, "w") as f:
        f.write(tcl)

    cmd = [emu, "-machine", machine]
    if not no_ext and not is_turbor_machine(machine):
        cmd.extend(["-ext", "msxdos2"])
    cmd.extend(["-diska", disk_dir, "-script", tcl_path])

    wall_timeout = max(90, int(timeout_s * 1.5) + 30)
    r = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=wall_timeout)
    out = r.stderr or ""
    print(f"=== openMSX [{machine}] (DOS: {dos_dir}) ===")
    for line in out.splitlines():
        if line.startswith(("RESULT ", "SUMMARY ", "DIAG ", "VRAM ", "  ")):
            print(line)
    results = [ln for ln in out.splitlines() if ln.startswith("RESULT ")]
    ok = (
        len(results) == len(entries)
        and all("EXIT=0 " in ln for ln in results)
        and "done_marker=1" in out
    )
    if not ok and not any(ln.startswith("DIAG ") for ln in out.splitlines()):
        print(out)
    return ok


def run_selfhost(emu, machine, dos_dir, build_dir, work_dir, timeout_s):
    ir4c_com = os.path.join(build_dir, "msx2", "ir4c.com")
    ir4c_bin = os.path.join(build_dir, "msx2", "IR4C.BIN")
    if not os.path.isfile(ir4c_com) or not os.path.isfile(ir4c_bin):
        print(f"Missing {ir4c_com} or {ir4c_bin}; run 'make msx2' first", file=sys.stderr)
        return False

    disk_dir = os.path.join(work_dir, "selfhost_disk")
    tcl_path = os.path.join(work_dir, "selfhost.tcl")
    if os.path.exists(disk_dir):
        shutil.rmtree(disk_dir)
    os.makedirs(disk_dir)

    for sysfile in ("MSXDOS2.SYS", "COMMAND2.COM"):
        shutil.copyfile(os.path.join(dos_dir, sysfile), os.path.join(disk_dir, sysfile))

    shutil.copyfile(ir4c_com, os.path.join(disk_dir, "IR4C.COM"))
    shutil.copyfile(ir4c_bin, os.path.join(disk_dir, "IR4C.BIN"))
    shutil.copyfile(os.path.join("examples", "hello.ir4"), os.path.join(disk_dir, "HELLO.IR4"))

    lib_files = [
        ("lib/fp32.ir4", "LIB/FP32.IR4"),
        ("lib/i32.ir4", "LIB/I32.IR4"),
        ("lib/memory.ir4", "LIB/MEMORY.IR4"),
        ("lib/stdio.ir4", "LIB/STDIO.IR4"),
        ("lib/system.ir4", "LIB/SYSTEM.IR4"),
        ("lib/string.ir4", "LIB/STRING.IR4"),
        ("lib/z80/fp32.ir4", "LIB/Z80/FP32.IR4"),
        ("lib/z80/i32.ir4", "LIB/Z80/I32.IR4"),
        ("lib/z80_24/fp32.ir4", "LIB/Z80_24/FP32.IR4"),
        ("lib/z80_24/i32.ir4", "LIB/Z80_24/I32.IR4"),
        ("lib/msx2/stdio.ir4", "LIB/MSX2/STDIO.IR4"),
        ("lib/msx2/system.ir4", "LIB/MSX2/SYSTEM.IR4"),
        ("lib/msx2_24/memory.ir4", "LIB/MSX2_24/MEMORY.IR4"),
        ("lib/msx2_24/rt.ir4", "LIB/MSX2_24/RT.IR4"),
        ("lib/msx2_24/stdio.ir4", "LIB/MSX2_24/STDIO.IR4"),
        ("lib/msx2_24/system.ir4", "LIB/MSX2_24/SYSTEM.IR4"),
        ("lib/msx2_24/string.ir4", "LIB/MSX2_24/STRING.IR4"),
    ]
    stage_extra(disk_dir, lib_files, [])

    is_tr = is_turbor_machine(machine)
    bat_lines = [
        "MODE 80",
        "IR4C -t msx2_24 -I LIB -o HELLO.COM HELLO.IR4",
    ]
    if is_tr:
        # Force Z80 before running HELLO to verify auto-R800 DRAM switch + Z80 restore
        bat_lines.append("CPU 0")
    bat_lines.extend([
        "HELLO",
        "ECHO ===ALL_DONE===",
    ])
    with open(os.path.join(disk_dir, "AUTOEXEC.BAT"), "wb") as f:
        f.write(("\r\n".join(bat_lines) + "\r\n").encode("ascii"))

    polls = max(40, int(timeout_s * 2))
    tcl = f"""
set renderer none
set sound_driver null
set throttle off
set idx 0
set names [list ir4c hello]
set failed 0
set cpu_in_hello ""

# Capture CPU mode while HELLO runs (at msx_exit entry, before CHGCPU restores old mode)
debug set_bp 0xC021 {{$::idx == 1 && [peek 0xC021] == 0xC3}} {{
    set ::cpu_in_hello [get_active_cpu]
    debug cont
}}

debug set_bp 0x0005 {{[reg C] == 0x62 && (([peek 0xC021] == 0xC3 && [reg SP] == ([peek 0xC039]*256 + [peek 0xC038])) || ([peek 0x0100] == 0xC3 && [peek 0x0103] == 0xC3 && [reg SP] == ([peek 0x0108]*256 + [peek 0x0107]))) && ([peek 0x0006] != 0 || [peek [expr {{[peek 0x0007]*256 + 0xFC}}]] != 0x49 || [peek [expr {{[peek 0x0007]*256 + 0xFD}}]] != 0x34)}} {{
    set nm [lindex $::names $::idx]
    set code [reg B]
    incr ::idx
    if {{$code != 0}} {{ set ::failed 1 }}
    puts stderr [format "RESULT %02d %-16s EXIT=%d SP=%04X CPU=%s t=%.2f" $::idx $nm $code [reg SP] [get_active_cpu] [machine_info time]]
    debug cont
}}

proc dump_vram {{}} {{
    set scrmod [peek 0xFCAF]
    set linlen [peek 0xF3AE]
    set cols [expr {{$linlen > 40 ? 80 : 40}}]
    puts stderr [format "VRAM SCRMOD=%d LINLEN=%d CSRY=%d CSRX=%d" $scrmod $linlen [peek 0xF3DC] [peek 0xF3DD]]
    if {{$scrmod != 0}} {{ return }}
    set raw [debug read_block VRAM 0 [expr {{$cols * 24}}]]
    for {{set r 0}} {{$r < 24}} {{incr r}} {{
        set line ""
        for {{set c 0}} {{$c < $cols}} {{incr c}} {{
            scan [string index $raw [expr {{$r * $cols + $c}}]] %c ch
            if {{$ch < 32 || $ch > 126}} {{ set ch 32 }}
            append line [format %c $ch]
        }}
        set trimmed [string trimright $line]
        if {{$trimmed ne ""}} {{
            puts stderr [format "  %02d: %s" $r $trimmed]
        }}
    }}
}}

proc poll_done {{n}} {{
    set raw [debug read_block VRAM 0 1920]
    if {{[string first "===ALL_DONE===" $raw] >= 0 || $n >= {polls}}} {{
        set done_ok [expr {{[string first "===ALL_DONE===" $raw] >= 0}}]
        set hello_ok [expr {{[string first "Hello, world!" $raw] >= 0}}]
        puts stderr [format "SUMMARY completed=%d/2 done_marker=%d hello_ok=%d cpu_in_hello=%s cpu_after=%s failed=%d t=%.2f" \
            $::idx $done_ok $hello_ok $::cpu_in_hello [get_active_cpu] $::failed [machine_info time]]
        dump_vram
        quit
    }}
    after time 0.5 [list poll_done [expr {{$n + 1}}]]
}}

after time 8.0 [list poll_done 0]
"""
    with open(tcl_path, "w") as f:
        f.write(tcl)

    cmd = [emu, "-machine", machine]
    if not is_tr:
        cmd.extend(["-ext", "msxdos2"])
    cmd.extend(["-diska", disk_dir, "-script", tcl_path])

    env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
    wall_timeout = max(120, int(timeout_s * 1.5) + 60)
    r = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=wall_timeout)
    out = r.stderr or ""
    print(f"=== openMSX selfhost [{machine}] (DOS: {dos_dir}) ===")
    for line in out.splitlines():
        if line.startswith(("RESULT ", "SUMMARY ", "VRAM ", "  ")):
            print(line)
    results = [ln for ln in out.splitlines() if ln.startswith("RESULT ")]
    ok = (
        len(results) == 2
        and all("EXIT=0 " in ln for ln in results)
        and "done_marker=1" in out
        and "hello_ok=1" in out
    )
    if is_tr:
        ok = ok and "cpu_in_hello=r800" in out and "cpu_after=z80" in out
    if not ok:
        print(out)
    return ok


def run_sysexec_test(emu, machine, dos_dir, build_dir, work_dir, timeout_s):
    ir4c = os.path.join(build_dir, "ir4c")
    sx_dir = os.path.join(work_dir, "sysexec_src")
    os.makedirs(sx_dir, exist_ok=True)

    # Inline child (<= 42 KB): verifies args, PROGRAM, heap, exit code, and optional nested sysexec
    child1_src = os.path.join(sx_dir, "child1.ir4")
    with open(child1_src, "w") as f:
        f.write(
            'require "stdio.ir4"\n'
            'require "system.ir4"\n'
            'require "heap.ir4"\n'
            'require "string.ir4"\n'
            'require "sysexec.ir4"\n'
            'data s_nest "--nest" 0:i8 end\n'
            'data s_zero "--zero" 0:i8 end\n'
            'data s_foo "FOO" 0:i8 end\n'
            'data s_bar "BAR" 0:i8 end\n'
            'data s_123 "123" 0:i8 end\n'
            'data s_c1 "CHILD1.COM" 0:i8 end\n'
            'data s_c2 "CHILD2.COM" 0:i8 end\n'
            'data s_nargs "NESTED OK" 0:i8 end\n'
            'data s_ok "CHILD1 OK" 0:i8 end\n'
            'var buf :bytes 64\n'
            'fn main ( -> :i )\n'
            '  0 buf 63 sysargv -> var l0 :i\n'
            '  l0 0 <= if 10 return then\n'
            '  0 buf l0 a+ i8!\n'
            '  buf s_c1 strcmp0 0 <> if 11 return then\n'
            '  1 buf 63 sysargv -> var l1 :i\n'
            '  l1 0 <= if 12 return then\n'
            '  0 buf l1 a+ i8!\n'
            '  buf s_nest strcmp0 0 = if\n'
            '    s_c2 s_nargs sysexec0 -> var rc :i\n'
            '    rc 7 <> if 13 return then\n'
            '    99 return\n'
            '  then\n'
            '  buf s_zero strcmp0 0 = if 0 return then\n'
            '  sysargc 4 <> if 14 return then\n'
            '  buf s_foo strcmp0 0 <> if 15 return then\n'
            '  2 buf 63 sysargv -> var l2 :i\n'
            '  l2 0 <= if 16 return then\n'
            '  0 buf l2 a+ i8!\n'
            '  buf s_bar strcmp0 0 <> if 17 return then\n'
            '  3 buf 63 sysargv -> var l3 :i\n'
            '  l3 0 <= if 18 return then\n'
            '  0 buf l3 a+ i8!\n'
            '  buf s_123 strcmp0 0 <> if 19 return then\n'
            '  1024 i>i32 heapalloc -> var p :a\n'
            '  p 0 i>a a= if 20 return then\n'
            '  $5A p i8! $A5 p 1023 a+ i8!\n'
            '  p u8@ $5A <> p 1023 a+ u8@ $A5 <> or if 21 return then\n'
            '  p heapfree\n'
            '  s_ok type0 cr\n'
            '  42\n'
            'end\n'
        )

    # Streaming child (> 42 KB -> CHILD2.COM + CHILD2.BIN): 44 KB init data across 3 vpages
    child2_src = os.path.join(sx_dir, "child2.ir4")
    with open(child2_src, "w") as f:
        f.write(
            'require "stdio.ir4"\n'
            'require "system.ir4"\n'
            'require "string.ir4"\n'
            'data s_c2 "CHILD2.COM" 0:i8 end\n'
            'data s_stream "STREAM" 0:i8 end\n'
            'data s_nested "NESTED" 0:i8 end\n'
            'data s_ok_arg "OK" 0:i8 end\n'
            'data s_msg "CHILD2 OK" 0:i8 end\n'
            'data big_blob\n'
        )
        row = " ".join(f"{(i * 7 + 3) & 0xFF}:i8" for i in range(16))
        for _ in range(2816):  # 2816 * 16 = 45,056 bytes > 42,000 inline limit
            f.write(f"  {row}\n")
        f.write(
            'end\n'
            'var buf :bytes 64\n'
            'fn main ( -> :i )\n'
            '  sysargc 3 <> if 30 return then\n'
            '  0 buf 63 sysargv -> var l0 :i\n'
            '  l0 0 <= if 31 return then\n'
            '  0 buf l0 a+ i8!\n'
            '  buf s_c2 strcmp0 0 <> if 32 return then\n'
            '  1 buf 63 sysargv -> var l1 :i\n'
            '  l1 0 <= if 33 return then\n'
            '  0 buf l1 a+ i8!\n'
            '  buf s_stream strcmp0 0 <> buf s_nested strcmp0 0 <> and if 34 return then\n'
            '  2 buf 63 sysargv -> var l2 :i\n'
            '  l2 0 <= if 35 return then\n'
            '  0 buf l2 a+ i8!\n'
            '  buf s_ok_arg strcmp0 0 <> if 36 return then\n'
            '  big_blob u8@ 3 <> if 37 return then\n'
            '  big_blob 20000 a+ u8@ 3 <> if 38 return then\n'
            '  big_blob 20000 a+ 25055 a+ u8@ 108 <> if 39 return then\n'
            '  s_msg type0 cr\n'
            '  7\n'
            'end\n'
        )

    # Parent runner: tests missing file, inline child, streaming child, nested child, heap & env preservation
    parent_src = os.path.join(sx_dir, "parent.ir4")
    with open(parent_src, "w") as f:
        f.write(
            'require "stdio.ir4"\n'
            'require "system.ir4"\n'
            'require "heap.ir4"\n'
            'require "string.ir4"\n'
            'require "sysexec.ir4"\n'
            'data s_nofile "NOFILE.COM" 0:i8 end\n'
            'data s_c1 "CHILD1.COM" 0:i8 end\n'
            'data s_c2 "CHILD2.COM" 0:i8 end\n'
            'data s_a1 "FOO BAR 123" 0:i8 end\n'
            'data s_a2 "STREAM OK" 0:i8 end\n'
            'data s_nest "--nest" 0:i8 end\n'
            'data s_zero "--zero" 0:i8 end\n'
            'data s_parg "P_ARG" 0:i8 end\n'
            'data s_empty 0:i8 end\n'
            'data s_pvar "PROGRAM" 0:i8 end\n'
            'data s_pass "SYSEXEC ALL PASS" 0:i8 end\n'
            'var pprog0 :bytes 64\n'
            'var pprog1 :bytes 64\n'
            'var argbuf :bytes 64\n'
            'fn main ( -> :i )\n'
            '  sysargc 2 <> if 1 return then\n'
            '  1 argbuf 63 sysargv -> var al :i\n'
            '  al 0 <= if 2 return then\n'
            '  0 argbuf al a+ i8!\n'
            '  argbuf s_parg strcmp0 0 <> if 3 return then\n'
            '  s_pvar pprog0 63 sysenv0 -> var pl0 :i\n'
            '  pl0 0 < if 4 return then\n'
            '  0 pprog0 pl0 a+ i8!\n'
            '  256 i>i32 heapalloc -> var hbuf :a\n'
            '  hbuf 0 i>a a= if 5 return then\n'
            '  0 -> var i :i\n'
            '  begin i 256 < while\n'
            '    i 3 * 17 + 255 and hbuf i a+ i8!\n'
            '    1 +-> i\n'
            '  repeat\n'
            '  heaptail -> var ht0 :i32\n'
            '  s_nofile s_empty sysexec0 0 >= if 6 return then\n'
            '  s_c1 s_zero sysexec0 0 <> if 17 return then\n'
            '  s_c1 s_a1 sysexec0 42 <> if 7 return then\n'
            '  s_c2 s_a2 sysexec0 7 <> if 8 return then\n'
            '  s_c1 s_nest sysexec0 99 <> if 9 return then\n'
            '  \\ Verify parent args, PROGRAM env, live heap block, and zero leaked mapper segments\n'
            '  sysargc 2 <> if 10 return then\n'
            '  1 argbuf 63 sysargv -> al\n'
            '  al 0 <= if 11 return then\n'
            '  0 argbuf al a+ i8!\n'
            '  argbuf s_parg strcmp0 0 <> if 12 return then\n'
            '  s_pvar pprog1 63 sysenv0 -> var pl1 :i\n'
            '  pl1 pl0 <> if 13 return then\n'
            '  0 pprog1 pl1 a+ i8!\n'
            '  pprog0 pprog1 strcmp0 0 <> if 14 return then\n'
            '  0 -> i\n'
            '  begin i 256 < while\n'
            '    hbuf i a+ u8@ i 3 * 17 + 255 and <> if 15 return then\n'
            '    1 +-> i\n'
            '  repeat\n'
            '  heaptail ht0 i32<> if 16 return then\n'
            '  hbuf heapfree\n'
            '  s_pass type0 cr\n'
            '  0\n'
            'end\n'
        )

    c1_com = os.path.join(sx_dir, "CHILD1.COM")
    c2_com = os.path.join(sx_dir, "CHILD2.COM")
    c2_bin = os.path.join(sx_dir, "CHILD2.BIN")
    p_com = os.path.join(sx_dir, "PARENT.COM")
    for src, out in ((child1_src, c1_com), (child2_src, c2_com), (parent_src, p_com)):
        subprocess.run([ir4c, "-t", "msx2_24", "-o", out, src], check=True)
    if not os.path.isfile(c2_bin):
        print(f"Expected streaming sidecar {c2_bin}", file=sys.stderr)
        return False

    extra_files = [
        (c1_com, "CHILD1.COM"),
        (c2_com, "CHILD2.COM"),
        (c2_bin, "CHILD2.BIN"),
    ]
    return run_batch(
        emu, machine, dos_dir,
        [("sysexec", p_com, "P_ARG")],
        os.path.join(work_dir, "sysexec_run"),
        timeout_s,
        quiet_vram=False,
        extra_files=extra_files,
    )


def build_hd_image(emu, dos_dir, src_dir, hd_path, work_dir, autoexec_lines=None, size="16M"):
    """Create a bootable Sunrise IDE MSX-DOS 2 hard disk image using openMSX diskmanipulator."""
    hd_abs = os.path.abspath(hd_path)
    os.makedirs(os.path.dirname(hd_abs), exist_ok=True)
    if os.path.exists(hd_abs):
        os.remove(hd_abs)

    stage_dir = os.path.abspath(os.path.join(work_dir, "hd_stage"))
    if os.path.exists(stage_dir):
        shutil.rmtree(stage_dir)
    shutil.copytree(src_dir, stage_dir)

    for sysfile in ("MSXDOS2.SYS", "COMMAND2.COM"):
        shutil.copyfile(os.path.join(dos_dir, sysfile), os.path.join(stage_dir, sysfile))

    if autoexec_lines is not None:
        with open(os.path.join(stage_dir, "AUTOEXEC.BAT"), "wb") as f:
            f.write(("\r\n".join(autoexec_lines) + "\r\n").encode("ascii"))

    tcl_path = os.path.abspath(os.path.join(work_dir, "make_hd.tcl"))
    tcl = (
        "set renderer none\n"
        "set sound_driver null\n"
        "set power off\n"
        "if {[catch {\n"
        f'  diskmanipulator create "{hd_abs}" -dos2 {size}\n'
        f'  hda "{hd_abs}"\n'
        f'  diskmanipulator partition hda -dos2 {size}\n'
        f'  diskmanipulator import hda1 "{stage_dir}"\n'
        "} err]} {\n"
        '  puts stderr "HD_BUILD_ERROR: $err"\n'
        "  exit 1\n"
        "}\n"
        "quit\n"
    )
    with open(tcl_path, "w") as f:
        f.write(tcl)

    env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
    r = subprocess.run(
        [emu, "-machine", "Boosted_MSXturboR_with_IDE", "-script", tcl_path],
        env=env, capture_output=True, text=True, timeout=60,
    )
    if r.returncode != 0 or "HD_BUILD_ERROR:" in (r.stderr or "") or not os.path.isfile(hd_abs):
        print(f"diskmanipulator failed (rc={r.returncode}):\n{r.stdout}\n{r.stderr}", file=sys.stderr)
        return False
    return True


def run_hd_batch(emu, machine, hd_path, work_dir, timeout_s, done_marker="===ALL_DONE===",
                 screenshots=None, key_events=None, quiet_vram=False):
    """Boot a Sunrise IDE HD image via -hda and monitor VRAM / optional screenshots & keystrokes."""
    hd_abs = os.path.abspath(hd_path)
    tcl_path = os.path.abspath(os.path.join(work_dir, "run_hd.tcl"))
    need_video = bool(screenshots)
    if need_video:
        headless_tcl = "set throttle off\nset sound_driver null"
        env = dict(os.environ, SDL_AUDIODRIVER="dummy")
    else:
        headless_tcl = "set renderer none\nset sound_driver null\nset throttle off"
        env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")

    sched_lines = []
    for t_s, action in sorted(key_events or [], key=lambda x: x[0]):
        sched_lines.append(f"after time {t_s:.2f} {{ {action} }}")
    for t_s, ss_path in sorted(screenshots or [], key=lambda x: x[0]):
        ss_abs = os.path.abspath(ss_path)
        os.makedirs(os.path.dirname(ss_abs), exist_ok=True)
        sched_lines.append(
            f'after time {t_s:.2f} {{ puts stderr "SCREENSHOT {ss_abs} t=[machine_info time]"; '
            f'catch {{ screenshot -raw "{ss_abs}" }} ss_err; dump_vram }}'
        )
    sched_tcl = "\n".join(sched_lines)

    polls = max(20, int(timeout_s * 2))
    tcl = f"""
{headless_tcl}

proc dump_vram {{}} {{
    set scrmod [peek 0xFCAF]
    set linlen [peek 0xF3AE]
    set cols [expr {{$linlen > 40 ? 80 : 40}}]
    puts stderr [format "VRAM SCRMOD=%d LINLEN=%d CSRY=%d CSRX=%d t=%.2f" $scrmod $linlen [peek 0xF3DC] [peek 0xF3DD] [machine_info time]]
    if {{$scrmod != 0}} {{ return }}
    set raw [debug read_block VRAM 0 [expr {{$cols * 24}}]]
    for {{set r 0}} {{$r < 24}} {{incr r}} {{
        set line ""
        for {{set c 0}} {{$c < $cols}} {{incr c}} {{
            scan [string index $raw [expr {{$r * $cols + $c}}]] %c ch
            if {{$ch < 32 || $ch > 126}} {{ set ch 32 }}
            append line [format %c $ch]
        }}
        set trimmed [string trimright $line]
        if {{$trimmed ne ""}} {{
            puts stderr [format "  %02d: %s" $r $trimmed]
        }}
    }}
}}

{sched_tcl}

proc poll_done {{n}} {{
    set raw [debug read_block VRAM 0 1920]
    if {{[string first "{done_marker}" $raw] >= 0 || $n >= {polls}}} {{
        set done_ok [expr {{[string first "{done_marker}" $raw] >= 0}}]
        puts stderr [format "SUMMARY done_marker=%d t=%.2f" $done_ok [machine_info time]]
        if {{!$done_ok || !{1 if quiet_vram else 0}}} {{
            dump_vram
        }}
        quit
    }}
    after time 0.5 [list poll_done [expr {{$n + 1}}]]
}}

after time 6.0 [list poll_done 0]
"""
    with open(tcl_path, "w") as f:
        f.write(tcl)

    cmd = [emu, "-machine", machine]
    if not is_turbor_machine(machine):
        cmd.extend(["-ext", "ide"])
    cmd.extend(["-hda", hd_abs, "-script", tcl_path])

    wall_timeout = max(120, int(timeout_s * 1.5) + 60)
    r = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=wall_timeout)
    out = r.stderr or ""
    print(f"=== openMSX HD [{machine}] ({hd_path}) ===")
    for line in out.splitlines():
        if line.startswith(("SUMMARY ", "VRAM ", "SCREENSHOT ", "  ")):
            print(line)
    ok = "done_marker=1" in out
    if not ok:
        print(out)
    return ok


def main():
    ap = argparse.ArgumentParser(description="Run MSX2 IR4th tests under openMSX.")
    ap.add_argument("--emu", default=emu_mod.find_openmsx() or "openmsx")
    ap.add_argument("--machine", default="both",
                    help="openMSX machine name, or 'both' for Boosted_MSX2_EN + Panasonic_FS-A1GT")
    ap.add_argument("--dos-dir", default=None,
                    help="MSX-DOS 2.20 directory (default: ~/.openMSX/share/msxdos2)")
    ap.add_argument("--turbor-dos-dir", default=None,
                    help="MSX-DOS 2.31+/2.44 directory for turboR (default: ~/.openMSX/share/msxdos244)")
    ap.add_argument("--build-dir", default="build", help="Directory containing msx_test_*.com")
    ap.add_argument("--work-dir", default="build/msx2-run", help="Staging directory for DirAsDSK and Tcl")
    ap.add_argument("--timeout", type=float, default=250.0, help="Emulated seconds timeout per batch")
    ap.add_argument("--no-ext", action="store_true", help="Do not add -ext msxdos2")
    ap.add_argument("--screenshot", default=None, help="Save raw V9938 screenshot PNG to this path")
    ap.add_argument("--keys", default=None, help="Type keys into openMSX after boot")
    ap.add_argument("--com", action="append", default=[], help="Explicit .com path (optionally path:args)")
    ap.add_argument("--extra", action="append", default=[], help="Extra host file to copy to disk (src:DSTREL)")
    ap.add_argument("--extra-dir", action="append", default=[], help="Extra host directory to copy to disk (src:DSTREL)")
    ap.add_argument("--quiet-vram", action="store_true", help="Suppress VRAM dump when all tests pass")
    ap.add_argument("--selfhost", action="store_true",
                    help="Run streaming build/msx2/ir4c.com + IR4C.BIN self-host check on hello.ir4")
    ap.add_argument("--sysexec", action="store_true",
                    help="Run MSX2 sysexec test (inline, streaming .COM+.BIN, nested, heap/env preservation)")
    ap.add_argument("--make-hd", default=None,
                    help="Create a bootable Sunrise IDE HD image (.dsk) from --pkg-dir (default: build/msx2-fs)")
    ap.add_argument("--pkg-dir", default="build/msx2-fs",
                    help="Staged MSX2 package directory for --make-hd / --pkg-selftest")
    ap.add_argument("--pkg-selftest", default=None,
                    help="Boot staged HD image and run DOLCE --selftest <suite> (e.g. params)")
    ap.add_argument("tests", nargs="*", help="Test names (e.g. fib core system:ALPHA BETA)")
    args = ap.parse_args()

    if not shutil.which(args.emu):
        print(f"{args.emu} not found; skipping MSX2 execution")
        return 0

    if args.make_hd:
        is_tr = is_turbor_machine(args.machine) or args.machine == "both"
        dos_dir = find_dos_dir(args.dos_dir, turbor_explicit=args.turbor_dos_dir, is_turbor=is_tr)
        if not dos_dir:
            print("MSX-DOS 2 files (MSXDOS2.SYS, COMMAND2.COM) not found", file=sys.stderr)
            return 1
        os.makedirs(args.work_dir, exist_ok=True)
        autoexec = ["MODE 80"]
        if not build_hd_image(args.emu, dos_dir, args.pkg_dir, args.make_hd, args.work_dir, autoexec_lines=autoexec):
            return 1
        print(f"Built bootable Sunrise IDE HD image: {args.make_hd} ({os.path.getsize(args.make_hd)} bytes)")
        return 0

    if args.pkg_selftest:
        machine = "Boosted_MSXturboR_with_IDE" if args.machine == "both" else args.machine
        is_tr = is_turbor_machine(machine)
        dos_dir = find_dos_dir(args.dos_dir, turbor_explicit=args.turbor_dos_dir, is_turbor=is_tr)
        if not dos_dir:
            print(f"MSX-DOS 2 files not found for {machine}; skipping")
            return 0
        os.makedirs(args.work_dir, exist_ok=True)
        hd_path = os.path.join(args.work_dir, "pkg_selftest.dsk")
        st_cmd = "DOLCE --selftest" if args.pkg_selftest == "all" else f"DOLCE --selftest {args.pkg_selftest}"
        autoexec = [
            "MODE 80",
            st_cmd,
            "ECHO ===ALL_DONE===",
        ]
        if not build_hd_image(args.emu, dos_dir, args.pkg_dir, hd_path, args.work_dir, autoexec_lines=autoexec):
            return 1
        ok = run_hd_batch(args.emu, machine, hd_path, args.work_dir, max(args.timeout, 1200.0))
        return 0 if ok else 1

    if args.sysexec:
        machines = (
            ["Boosted_MSX2_EN", "Panasonic_FS-A1GT"]
            if args.machine == "both"
            else [args.machine]
        )
        os.makedirs(args.work_dir, exist_ok=True)
        all_ok = True
        for m in machines:
            is_tr = is_turbor_machine(m)
            dos_dir = find_dos_dir(args.dos_dir, turbor_explicit=args.turbor_dos_dir, is_turbor=is_tr)
            if not dos_dir:
                print(f"MSX-DOS 2 files (MSXDOS2.SYS, COMMAND2.COM) not found for {m}; skipping")
                continue
            if not run_sysexec_test(args.emu, m, dos_dir, args.build_dir, args.work_dir, args.timeout):
                all_ok = False
        return 0 if all_ok else 1

    if args.selfhost:
        machines = (
            ["Boosted_MSX2_EN", "Boosted_MSXturboR_with_IDE"]
            if args.machine == "both"
            else [args.machine]
        )
        os.makedirs(args.work_dir, exist_ok=True)
        all_ok = True
        for m in machines:
            is_tr = is_turbor_machine(m)
            dos_dir = find_dos_dir(args.dos_dir, turbor_explicit=args.turbor_dos_dir, is_turbor=is_tr)
            if not dos_dir:
                print(f"MSX-DOS 2 files (MSXDOS2.SYS, COMMAND2.COM) not found for {m}; skipping")
                continue
            if not run_selfhost(args.emu, m, dos_dir, args.build_dir, args.work_dir, args.timeout):
                all_ok = False
        return 0 if all_ok else 1

    entries = []
    if args.com:
        for spec in args.com:
            if ":" in spec:
                path, cargs = spec.split(":", 1)
            else:
                path, cargs = spec, ""
            entries.append((os.path.basename(path), path, cargs))
    elif args.tests:
        for spec in args.tests:
            if ":" in spec:
                name, cargs = spec.split(":", 1)
            else:
                name, cargs = spec, ""
            path = os.path.join(args.build_dir, f"msx_test_{name}.com")
            if not os.path.isfile(path):
                print(f"Missing binary: {path}", file=sys.stderr)
                return 1
            entries.append((name, path, cargs))
    else:
        for name, cargs in DEFAULT_TESTS:
            path = os.path.join(args.build_dir, f"msx_test_{name}.com")
            if os.path.isfile(path):
                entries.append((name, path, cargs))

    extra_files = [spec.split(":", 1) for spec in args.extra]
    extra_dirs = [spec.split(":", 1) for spec in args.extra_dir]

    machines = ["Boosted_MSX2_EN", "Panasonic_FS-A1GT"] if args.machine == "both" else [args.machine]
    os.makedirs(args.work_dir, exist_ok=True)
    all_ok = True
    for m in machines:
        is_tr = is_turbor_machine(m)
        dos_dir = find_dos_dir(args.dos_dir, turbor_explicit=args.turbor_dos_dir, is_turbor=is_tr)
        if not dos_dir:
            print(f"MSX-DOS 2 files (MSXDOS2.SYS, COMMAND2.COM) not found for {m}; skipping")
            continue
        ok = run_batch(
            args.emu, m, dos_dir, entries, args.work_dir, args.timeout,
            no_ext=args.no_ext, screenshot=args.screenshot, keys=args.keys,
            quiet_vram=args.quiet_vram, extra_files=extra_files,
            extra_dirs=extra_dirs,
        )
        if not ok:
            all_ok = False
    return 0 if all_ok else 1


if __name__ == "__main__":
    sys.exit(main())
