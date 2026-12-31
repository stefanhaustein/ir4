#!/usr/bin/env python3
"""Run compiled -t amiga binaries in fs-uae (AROS) and verify exit codes."""

import argparse
import os
import shutil
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import emulators as emu_mod


DEFAULT_TESTS = [
    ("hello", "build/hello_amiga", "", "hello_out.txt", "Hello, world!"),
    ("fnptr", "build/fnptr_amiga", "", None, None),
    ("float", "build/float_amiga", "", None, None),
    ("stdio", "build/stdio_amiga", "<NIL:", "stdio_out.txt", None),
    ("terminal", "build/terminal_amiga", "<NIL:", "term_out.txt", None),
    ("system", "build/system_amiga", "ALPHA BETA", None, None),
    ("system_noargs", "build/system_amiga", "", None, None),
    ("file", "build/file_amiga", "", None, None),
    ("graphics", "build/graphics_amiga", "", None, None),
    ("sprite", "build/sprite_amiga", "", None, None),
    ("tile", "build/tile_amiga", "", None, None),
    ("sound", "build/sound_amiga", "", None, None),
]


def parse_spec(spec):
    """Parse NAME:PATH[:ARGS] into (name, path, args, out_file, expect)."""
    parts = spec.split(":", 2)
    if len(parts) < 2:
        raise ValueError(f"invalid spec {spec!r}, expected NAME:PATH[:ARGS]")
    name = parts[0]
    path = parts[1]
    args = parts[2] if len(parts) > 2 else ""
    return (name, path, args, None, None)


def stage_hd(hd_dir, tests):
    c_dir = os.path.join(hd_dir, "C")
    s_dir = os.path.join(hd_dir, "S")
    os.makedirs(c_dir, exist_ok=True)
    os.makedirs(s_dir, exist_ok=True)

    for fname in ("results.txt", "done.txt"):
        p = os.path.join(hd_dir, fname)
        if os.path.exists(p):
            os.remove(p)

    lines = ["FailAt 1000000"]
    for name, bin_path, args, out_file, _ in tests:
        if not os.path.isfile(bin_path):
            raise FileNotFoundError(f"missing Amiga binary: {bin_path}")
        base = os.path.basename(bin_path)
        shutil.copy2(bin_path, os.path.join(c_dir, base))
        cmd = f"C:{base}"
        if args:
            cmd += f" {args}"
        if out_file:
            out_p = os.path.join(hd_dir, out_file)
            if os.path.exists(out_p):
                os.remove(out_p)
            cmd += f" >DH0:{out_file}"
        lines.append(cmd)
        lines.append(f'Echo "{name}=$RC" >>DH0:results.txt')
    lines.append('Echo "done" >DH0:done.txt')

    with open(os.path.join(s_dir, "Startup-Sequence"), "w", encoding="ascii") as f:
        f.write("\n".join(lines) + "\n")


def run_fsuae(fsuae_bin, hd_dir, timeout_s, amiga_model="A1200", realtime=False):
    abs_hd = os.path.abspath(hd_dir)
    base_dir = os.path.join(os.path.dirname(abs_hd), ".fsuae_base")
    os.makedirs(base_dir, exist_ok=True)
    done_path = os.path.join(abs_hd, "done.txt")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy")
    proc = subprocess.Popen(
        [
            fsuae_bin,
            f"--base_dir={base_dir}",
            f"--amiga_model={amiga_model}",
            f"--warp_mode={0 if realtime else 1}",
            "--headless=1",
            "--grab_input=0",
            "--sound_volume=0",
            "--floppy_drive_volume=0",
            "--floppy_drive_volume_empty=0",
            "--console_debugger=0",
            f"--hard_drive_0={abs_hd}",
        ],
        env=env,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )
    try:
        deadline = time.monotonic() + timeout_s
        while time.monotonic() < deadline:
            if os.path.isfile(done_path):
                return True
            if proc.poll() is not None:
                return os.path.isfile(done_path)
            time.sleep(0.25)
        return os.path.isfile(done_path)
    finally:
        if proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(timeout=3)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()


def main():
    ap = argparse.ArgumentParser(description="Run Amiga HUNK tests in fs-uae.")
    ap.add_argument("--hd", default="build/amiga_hd", help="Staging HD directory")
    ap.add_argument("--timeout", type=float, default=15.0, help="Boot+run timeout (s)")
    ap.add_argument("--model", default="A1200", help="Amiga model for fs-uae (e.g. A500, A1200)")
    ap.add_argument("specs", nargs="*", help="Optional NAME:PATH[:ARGS] test specs")
    args = ap.parse_args()

    fsuae_bin = emu_mod.find_tool("FS_UAE", "fs-uae")
    if not fsuae_bin:
        print("fs-uae not found; skipping Amiga runtime tests", file=sys.stderr)
        return 1

    tests = [parse_spec(s) for s in args.specs] if args.specs else DEFAULT_TESTS
    stage_hd(args.hd, tests)

    if not run_fsuae(fsuae_bin, args.hd, args.timeout, args.model):
        print(f"FAIL: fs-uae timed out after {args.timeout:.1f}s", file=sys.stderr)
        res_path = os.path.join(args.hd, "results.txt")
        if os.path.isfile(res_path):
            with open(res_path, encoding="ascii", errors="replace") as f:
                print(f.read().strip(), file=sys.stderr)
        return 1

    res_path = os.path.join(args.hd, "results.txt")
    if not os.path.isfile(res_path):
        print("FAIL: missing DH0:results.txt", file=sys.stderr)
        return 1

    got = {}
    with open(res_path, encoding="ascii", errors="replace") as f:
        for line in f:
            line = line.strip()
            if "=" in line:
                k, v = line.split("=", 1)
                got[k] = v

    ok = True
    for name, _, _, out_file, expect in tests:
        rc = got.get(name)
        if rc != "0":
            print(f"FAIL: {name} -> RC={rc}", file=sys.stderr)
            ok = False
            continue
        if expect and out_file:
            out_p = os.path.join(args.hd, out_file)
            text = open(out_p, encoding="ascii", errors="replace").read() if os.path.isfile(out_p) else ""
            if expect not in text:
                print(f"FAIL: {name} output missing {expect!r}", file=sys.stderr)
                ok = False
                continue
        print(f"fs-uae {name} -> 0")

    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
