#!/usr/bin/env python3
"""Run compiled -t msx2 (.com / .com+.bin) binaries under openMSX with MSX-DOS 2."""

import argparse
import os
import shutil
import subprocess
import sys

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
    if is_turbor:
        env_tr = os.environ.get("MSXDOS2_TURBOR_DIR")
        if env_tr:
            candidates.append(env_tr)
    env_dir = os.environ.get("MSXDOS2_DIR")
    if env_dir:
        candidates.append(env_dir)
    home = os.path.expanduser("~")
    if is_turbor:
        candidates.append(os.path.join(home, ".openMSX", "share", "msxdos244"))
    candidates.extend([
        os.path.join(home, ".openMSX", "share", "msxdos2"),
        os.path.join(home, "opt", "msxdos2"),
    ])
    for d in candidates:
        if d and os.path.isfile(os.path.join(d, "MSXDOS2.SYS")) and os.path.isfile(os.path.join(d, "COMMAND2.COM")):
            return d
    return None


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

debug set_bp 0x0005 {{[reg C] == 0x62 && [peek 0xC021] == 0xC3 && [reg SP] == ([peek 0xC039]*256 + [peek 0xC038])}} {{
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
        ("lib/msx2/memory.ir4", "LIB/MSX2/MEMORY.IR4"),
        ("lib/msx2/rt.ir4", "LIB/MSX2/RT.IR4"),
        ("lib/msx2/stdio.ir4", "LIB/MSX2/STDIO.IR4"),
        ("lib/msx2/system.ir4", "LIB/MSX2/SYSTEM.IR4"),
        ("lib/msx2/string.ir4", "LIB/MSX2/STRING.IR4"),
    ]
    stage_extra(disk_dir, lib_files, [])

    is_tr = is_turbor_machine(machine)
    bat_lines = [
        "MODE 80",
        "IR4C -t msx2 -I LIB -o HELLO.COM HELLO.IR4",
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

debug set_bp 0x0005 {{[reg C] == 0x62 && [peek 0xC021] == 0xC3 && [reg SP] == ([peek 0xC039]*256 + [peek 0xC038])}} {{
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


def main():
    ap = argparse.ArgumentParser(description="Run MSX2 IR4th tests under openMSX.")
    ap.add_argument("--emu", default=os.environ.get("OPENMSX", "openmsx"))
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
    ap.add_argument("tests", nargs="*", help="Test names (e.g. fib core system:ALPHA BETA)")
    args = ap.parse_args()

    if not shutil.which(args.emu):
        print(f"{args.emu} not found; skipping MSX2 execution")
        return 0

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
