#!/usr/bin/env python3
"""Run Commander X16 (-t x16) and X16GS (-t x16gs) emulator tests."""

import argparse
import filecmp
import os
import re
import shutil
import subprocess
import sys

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
ROOT_DIR = os.path.dirname(SCRIPT_DIR)
sys.path.insert(0, SCRIPT_DIR)

from emulators import find_x16emu  # noqa: E402
from stage_pkg import IR4_TESTS  # noqa: E402


_EMU, _ROM, _ = find_x16emu(ROOT_DIR)
DEFAULT_EMU = _EMU or os.path.join(ROOT_DIR, "x16-emulator", "build", "x16emu")
DEFAULT_ROM = _ROM or os.path.expanduser("~/opt/x16emu_macos_m1-r49/rom.bin")

# test_core.ir4 pushes 128 16-bit params (256 bytes), exceeding X16's 56-byte default ZP stack ($22..$5A).
X16_EXTRA_FLAGS = {
    "core": ["--no-stack-zp"],
}


def run_cmd(cmd, cwd=ROOT_DIR, env=None, timeout=180):
    r = subprocess.run(cmd, cwd=cwd, env=env, capture_output=True, text=True, timeout=timeout)
    if r.returncode != 0:
        raise RuntimeError(f"Command failed ({r.returncode}): {' '.join(cmd)}\n{r.stdout}\n{r.stderr}")
    return r


def clean_x16_log(raw_bytes):
    text = raw_bytes.replace(b"\r", b"\n").decode("latin1")
    return "".join(ch for ch in text if ch == "\n" or (32 <= ord(ch) <= 126))


def run_x16emu(emu, rom, bas_path, fsroot=None, cart=None, gs=False, timeout=180):
    cmd = [emu]
    if gs:
        cmd.extend(["-gs", "-mhz", "40"])
    cmd.extend(["-rom", rom])
    if fsroot:
        cmd.extend(["-fsroot", fsroot])
    if cart:
        cmd.extend(["-cart", cart])
    cmd.extend(["-bas", bas_path, "-warp", "-echo", "raw", "-sound", "none"])
    env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
    r = subprocess.run(cmd, cwd=ROOT_DIR, env=env, capture_output=True, timeout=timeout)
    if r.returncode != 0:
        err = r.stderr.decode("latin1", errors="replace")
        raise RuntimeError(f"x16emu exited {r.returncode}: {' '.join(cmd)}\n{err}")
    return clean_x16_log(r.stdout)


def find_ci_file(directory, filename):
    want = filename.lower()
    for fn in os.listdir(directory):
        if fn.lower() == want:
            return os.path.join(directory, fn)
    return None


def parse_batch_result(log_text, name):
    uname = name.upper()
    start_marker = f"SEARCHING FOR T_{uname}.PRG"
    end_marker = f"@@{uname}"
    start = log_text.find(start_marker)
    if start < 0:
        return None, f"missing {start_marker}"
    end = log_text.find(end_marker, start)
    if end < 0:
        return None, f"missing {end_marker}"
    chunk = log_text[start:end]
    for bad in ("FILE NOT FOUND", "?SYNTAX", "B*\n   PC"):
        if bad in chunk:
            return None, f"runtime error ({bad.strip()}) in output:\n{chunk[-400:]}"
    nums = re.findall(r"(-?\d+)\s*$", chunk, flags=re.MULTILINE)
    if not nums:
        return None, f"no return code found in output:\n{chunk[-400:]}"
    return nums[-1], None


def run_prg_suite(target, emu, rom, tests):
    gs = target == "x16gs"
    ir4c = os.path.join(ROOT_DIR, "build", "ir4c")
    fsroot = os.path.join(ROOT_DIR, "build", f"{target}-tests")
    if os.path.exists(fsroot):
        shutil.rmtree(fsroot)
    os.makedirs(fsroot, exist_ok=True)

    bas_lines = []
    for name in tests:
        src = os.path.join(ROOT_DIR, "tests", f"test_{name}.ir4")
        out_prg = os.path.join(fsroot, f"t_{name}.prg")
        extra = [] if gs else X16_EXTRA_FLAGS.get(name, [])
        run_cmd([ir4c, "-t", target, *extra, "-o", out_prg, src])
        uname = name.upper()
        bas_lines.append(f'LOAD"T_{uname}.PRG"\nRUN\n\n\n\nPRINT"@@{uname}"\n')
    bas_lines.append("POWEROFF\n")

    bas_path = os.path.join(fsroot, "run_all.bas")
    with open(bas_path, "w", encoding="ascii") as f:
        f.writelines(bas_lines)

    log_text = run_x16emu(emu, rom, bas_path, fsroot=fsroot, gs=gs, timeout=180)
    with open(os.path.join(fsroot, "all.log"), "w", encoding="latin1") as f:
        f.write(log_text)

    for name in tests:
        res, err = parse_batch_result(log_text, name)
        label = "x16emu -gs" if gs else "x16emu"
        print(f"{label} {target} test_{name}.ir4 -> {res if err is None else 'FAIL'}")
        if err is not None:
            raise RuntimeError(f"{target} test_{name}.ir4 failed: {err}")
        if res != "0":
            raise RuntimeError(f"{target} test_{name}.ir4 returned {res} (expected 0)")


def run_x16_banked_smoke(emu, rom):
    """Verify multi-bank streaming (.BIN sidecar), fn pointers, and >8 KB auto-compact on x16emu."""
    ir4c = os.path.join(ROOT_DIR, "build", "ir4c")
    fsroot = os.path.join(ROOT_DIR, "build", "x16-banked-smoke")
    if os.path.exists(fsroot):
        shutil.rmtree(fsroot)
    os.makedirs(fsroot, exist_ok=True)

    # 1) Multi-bank streaming sidecar (>40 KB across >=6 High RAM banks + cross-bank fnptr + IR4A mailbox)
    body = " ".join(["1 + 2 - 3 + 2 -"] * 120)
    fns = "\n".join(f"fn f_{i} ( x :i -> :i ) x {body} end" for i in range(16))
    chain = " ".join(f"f_{i}" for i in range(16))
    stream_src = os.path.join(fsroot, "t_stream.ir4")
    with open(stream_src, "w", encoding="ascii") as f:
        f.write(
            'require "system.ir4"\n'
            "var abuf :bytes 16\n"
            f"{fns}\n"
            f"fn run_all ( x :i -> :i ) x {chain} end\n"
            f"fn apply1 ( x :i fp :a -> :i ) x fp ( :i -> :i ) end\n"
            "fn main ( -> :i )\n"
            "  sysargc 2 <> if 1 return then\n"
            "  1 abuf 16 sysargv 2 <> if 2 return then\n"
            "  abuf u8@ 79 <> if 3 return then\n"
            "  abuf 1 a+ u8@ 75 <> if 4 return then\n"
            "  19 & run_all apply1 19 -\n"
            "end\n"
        )
    stream_prg = os.path.join(fsroot, "t_stream.prg")
    run_cmd([ir4c, "-t", "x16", "--rebuild", "-o", stream_prg, stream_src])
    if not os.path.isfile(os.path.join(fsroot, "T_STREAM.BIN")):
        raise RuntimeError("Expected T_STREAM.BIN sidecar for >40 KB multi-bank test")

    # 2) >8 KB native function auto-compacted into a High RAM bank + cross-bank call
    big_body = " ".join(["1 + 2 - 3 + 2 -"] * 220)
    ac_src = os.path.join(fsroot, "t_autocomp.ir4")
    with open(ac_src, "w", encoding="ascii") as f:
        f.write(
            f"fn helper ( x :i -> :i ) x 5 + end\n"
            f"fn big_fn ( x :i -> :i ) x {big_body} helper end\n"
            f"fn main ( -> :i ) 37 big_fn 42 - end\n"
        )
    ac_prg = os.path.join(fsroot, "t_autocomp.prg")
    run_cmd([ir4c, "-t", "x16", "--rebuild", "-o", ac_prg, ac_src])

    bas_path = os.path.join(fsroot, "run_smoke.bas")
    ir4a = b"IR4A\x02\x00OK\x00"
    ir4a_data = ",".join(str(b) for b in ir4a)
    with open(bas_path, "w", encoding="ascii") as f:
        f.write(
            "NEW\n"
            f"10 FOR I=0 TO {len(ir4a) - 1}:READ B:POKE $0500+I,B:NEXT\n"
            f"20 DATA {ir4a_data}\n"
            "RUN\n"
            'LOAD"T_STREAM.PRG"\nRUN\n\n\n\nPRINT"@@STREAM"\n'
            "POKE $0500,0\n"
            'LOAD"T_AUTOCOMP.PRG"\nRUN\n\n\n\nPRINT"@@AUTOCOMP"\n'
            "POWEROFF\n"
        )
    log_text = run_x16emu(emu, rom, bas_path, fsroot=fsroot, gs=False, timeout=90)
    with open(os.path.join(fsroot, "smoke.log"), "w", encoding="latin1") as f:
        f.write(log_text)
    for name in ("stream", "autocomp"):
        res, err = parse_batch_result(log_text, name)
        print(f"x16emu x16 banked_{name} -> {res if err is None else 'FAIL'}")
        if err is not None:
            raise RuntimeError(f"x16 banked_{name} failed: {err}")
        if res != "0":
            raise RuntimeError(f"x16 banked_{name} returned {res} (expected 0)")


def run_x16gs_selfhost(emu, rom):
    ir4c = os.path.join(ROOT_DIR, "build", "ir4c")
    stage_dir = os.path.join(ROOT_DIR, "build", "x16gs-selfhost")
    ref_dir = os.path.join(ROOT_DIR, "build", "x16gs-selfhost-ref")
    if os.path.exists(ref_dir):
        shutil.rmtree(ref_dir)
    os.makedirs(ref_dir, exist_ok=True)

    run_cmd([
        sys.executable,
        os.path.join(SCRIPT_DIR, "stage_pkg.py"),
        "x16gs",
        "--skip-make",
        "--no-zip",
        "--out-dir",
        stage_dir,
    ])

    ref_hello = os.path.join(ref_dir, "hello.prg")
    ref_spheres = os.path.join(ref_dir, "spheres.prg")
    run_cmd([ir4c, "-t", "x16gs", "-o", ref_hello, os.path.join(ROOT_DIR, "examples", "hello.ir4")])
    run_cmd([ir4c, "-t", "x16gs", "-o", ref_spheres, os.path.join(ROOT_DIR, "examples", "spheres.ir4")])

    bas_path = os.path.join(stage_dir, "run_selfhost.bas")
    with open(bas_path, "w", encoding="ascii") as f:
        f.write(
            'LOAD"IR4C.PRG"\nRUN\nEXAMPLES/IR4/HELLO.IR4\nHELLO.PRG\n'
            'LOAD"HELLO.PRG"\nRUN\n'
            'LOAD"IR4C.PRG"\nRUN\nEXAMPLES/IR4/SPHERES.IR4\nSPHERES.PRG\n'
            'POWEROFF\n'
        )

    log_text = run_x16emu(emu, rom, bas_path, fsroot=stage_dir, gs=True, timeout=240)
    with open(os.path.join(stage_dir, "selfhost.log"), "w", encoding="latin1") as f:
        f.write(log_text)

    if "Hello, world!" not in log_text:
        raise RuntimeError(f"X16GS self-host missing 'Hello, world!' output:\n{log_text[-800:]}")

    for stem, ref_path in (("hello.prg", ref_hello), ("spheres.prg", ref_spheres)):
        got_path = find_ci_file(stage_dir, stem)
        if not got_path:
            raise RuntimeError(f"X16GS self-host did not produce {stem}:\n{log_text[-800:]}")
        if not filecmp.cmp(ref_path, got_path, shallow=False):
            raise RuntimeError(f"X16GS self-host mismatch: {got_path} != {ref_path}")
        ref_bin = os.path.join(ref_dir, os.path.splitext(stem)[0].upper() + ".BIN")
        if os.path.isfile(ref_bin):
            got_bin = find_ci_file(stage_dir, os.path.basename(ref_bin))
            if not got_bin or not filecmp.cmp(ref_bin, got_bin, shallow=False):
                raise RuntimeError(f"X16GS self-host sidecar mismatch for {ref_bin}")

    print("x16emu -gs selfhost IR4C.PRG hello.ir4 + spheres.ir4 -> 0 (byte-identical)")


def main():
    ap = argparse.ArgumentParser(description="Run Commander X16 / X16GS emulator test suites")
    ap.add_argument(
        "--target",
        action="append",
        choices=["x16", "x16gs", "all"],
        help="Target suite to run (repeatable; default: x16gs)",
    )
    ap.add_argument("--emu", default=os.environ.get("X16_EMU", DEFAULT_EMU), help="Path to x16emu binary")
    ap.add_argument("--rom", default=os.environ.get("X16_ROM", DEFAULT_ROM), help="Path to X16 rom.bin")
    ap.add_argument("--only", default="", help="Comma-separated subset of IR4th test names")
    ap.add_argument("--skip-tests", action="store_true", help="Skip compiled tests/test_*.ir4 suite")
    ap.add_argument("--skip-selfhost", action="store_true", help="Skip X16GS self-host verification")
    args = ap.parse_args()

    if not (os.path.isfile(args.emu) and os.access(args.emu, os.X_OK) and os.path.isfile(args.rom)):
        print(f"x16emu ({args.emu}) or rom.bin ({args.rom}) not found; skipping X16 execution")
        return 0

    targets = args.target or ["x16gs"]
    if "all" in targets:
        targets = ["x16", "x16gs"]

    tests = [t.strip() for t in args.only.split(",") if t.strip()] if args.only else list(IR4_TESTS)

    for tgt in targets:
        if tgt == "x16":
            if not args.skip_tests:
                run_prg_suite("x16", args.emu, args.rom, tests)
            if not args.only:
                run_x16_banked_smoke(args.emu, args.rom)
        elif tgt == "x16gs":
            if not args.skip_tests:
                run_prg_suite("x16gs", args.emu, args.rom, tests)
            if not args.skip_selfhost:
                run_x16gs_selfhost(args.emu, args.rom)

    print(f"OK (run_x16): {', '.join(targets)} verified")
    return 0


if __name__ == "__main__":
    sys.exit(main())
