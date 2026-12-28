#!/usr/bin/env python3
"""Run Commander X16 (-t x16, -t x16-cart) and X16GS (-t x16gs) emulator tests."""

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

from stage_pkg import IR4_TESTS  # noqa: E402


DEFAULT_EMU = os.path.join(ROOT_DIR, "x16-emulator", "build", "x16emu")
DEFAULT_ROM = os.path.expanduser("~/opt/x16emu_macos_m1-r49/rom.bin")

# test_core.ir4 pushes 128 16-bit params (256 bytes), exceeding X16's 56-byte default ZP stack ($22..$5A).
# test_file.ir4 exceeds X16's 37.7 KB Low RAM natively and uses --compact.
X16_EXTRA_FLAGS = {
    "core": ["--no-stack-zp"],
    "file": ["--compact"],
}

CART_TESTS = [
    ("hello", os.path.join("examples", "hello.ir4"), [], "Hello, world!"),
    ("core", os.path.join("tests", "test_core.ir4"), ["--no-stack-zp"], None),
    ("math", os.path.join("tests", "test_math.ir4"), [], None),
]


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


def run_cart_suite(emu, rom):
    ir4c = os.path.join(ROOT_DIR, "build", "ir4c")
    out_dir = os.path.join(ROOT_DIR, "build", "x16-cart-tests")
    if os.path.exists(out_dir):
        shutil.rmtree(out_dir)
    os.makedirs(out_dir, exist_ok=True)

    poweroff_bas = os.path.join(out_dir, "poweroff.bas")
    with open(poweroff_bas, "w", encoding="ascii") as f:
        f.write('PRINT"@@CART"\nPOWEROFF\n')

    for name, rel_src, extra, expect_str in CART_TESTS:
        src = os.path.join(ROOT_DIR, rel_src)
        crt_path = os.path.join(out_dir, f"{name}.crt")
        run_cmd([ir4c, "-t", "x16-cart", *extra, "-o", crt_path, src])
        log_text = run_x16emu(emu, rom, poweroff_bas, cart=crt_path, gs=False, timeout=90)
        with open(os.path.join(out_dir, f"{name}.log"), "w", encoding="latin1") as f:
            f.write(log_text)
        if "B*\n   PC" in log_text:
            raise RuntimeError(f"x16-cart {name}.crt dropped to monitor:\n{log_text[:400]}")
        if "@@CART" not in log_text:
            raise RuntimeError(f"x16-cart {name}.crt did not reach BASIC:\n{log_text[:400]}")
        head = log_text.split("COMMANDER X16 BASIC", 1)[0]
        if expect_str and expect_str not in head:
            raise RuntimeError(f"x16-cart {name}.crt missing {expect_str!r} in:\n{head}")
        nums = re.findall(r"(-?\d+)\s*$", head, flags=re.MULTILINE)
        res = nums[-1] if nums else None
        print(f"x16emu x16-cart {name}.crt -> {res}")
        if res != "0":
            raise RuntimeError(f"x16-cart {name}.crt returned {res} (expected 0):\n{head}")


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
            'LOAD"IR4C.PRG"\nRUN\nEXAMPLES/HELLO.IR4\nHELLO.PRG\n'
            'LOAD"HELLO.PRG"\nRUN\n'
            'LOAD"IR4C.PRG"\nRUN\nEXAMPLES/SPHERES.IR4\nSPHERES.PRG\n'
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
        choices=["x16", "x16-cart", "x16gs", "all"],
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
        targets = ["x16", "x16-cart", "x16gs"]

    tests = [t.strip() for t in args.only.split(",") if t.strip()] if args.only else list(IR4_TESTS)

    for tgt in targets:
        if tgt == "x16":
            if not args.skip_tests:
                run_prg_suite("x16", args.emu, args.rom, tests)
        elif tgt == "x16-cart":
            run_cart_suite(args.emu, args.rom)
        elif tgt == "x16gs":
            if not args.skip_tests:
                run_prg_suite("x16gs", args.emu, args.rom, tests)
            if not args.skip_selfhost:
                run_x16gs_selfhost(args.emu, args.rom)

    print(f"OK (run_x16): {', '.join(targets)} verified")
    return 0


if __name__ == "__main__":
    sys.exit(main())
