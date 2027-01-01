#!/usr/bin/env python3
"""Stage self-hosted PASTA/80 & IR4(th) toolchain packages for retro targets."""

import argparse
import os
import shutil
import struct
import subprocess
import sys
import zipfile


EXCLUDED_EXAMPLE_DIRS = {"platform", "games/ants"}

TARGETS = {
    "agon": {
        "make_target": "agon",
        "ir4c_target": "agon",
        "ext": ".bin",
        "dolce_subdir": "mos",
        "tool_subdir": "bin",
        "lib_subdirs": ["agon"],
        "tools": ["pasta80", "pano", "selftest", "tela"],
        "uppercase": False,
        "sidecar_bin": False,
    },
    "amiga": {
        "make_target": "amiga",
        "ir4c_target": "amiga",
        "ext": "",
        "dolce_subdir": "bin",
        "tool_subdir": "bin",
        "lib_subdirs": ["amiga"],
        "tools": ["pasta80", "pano", "selftest", "tela"],
        "uppercase": False,
        "sidecar_bin": False,
        "amiga_wb": True,
    },
    "atari": {
        "make_target": "atari",
        "ir4c_target": "atari",
        "ext": ".tos",
        "dolce_subdir": "",
        "tool_subdir": "",
        "lib_subdirs": ["atari"],
        "tools": ["pasta80", "pano", "selftest", "tela"],
        "uppercase": False,
        "sidecar_bin": False,
    },
    "msx2": {
        "make_target": "msx2",
        "ir4c_target": "msx2_24",
        "ext": ".com",
        "dolce_subdir": "",
        "tool_subdir": "",
        "lib_subdirs": ["z80", "z80_24", "msx2", "msx2_24"],
        "tools": ["pasta80", "pano", "selftest", "tela"],
        "uppercase": True,
        "sidecar_bin": True,
    },
    "x16gs": {
        "make_target": "x16gs",
        "ir4c_target": "x16gs",
        "ext": ".prg",
        "dolce_subdir": "",
        "tool_subdir": "",
        "lib_subdirs": ["65816", "x16", "x16gs"],
        "tools": ["pasta80", "pano", "selftest", "tela"],
        "uppercase": True,
        "sidecar_bin": True,
    },
    "zxnext": {
        "make_target": "zxnext",
        "ir4c_target": "zxnext_24",
        "ext": ".nex",
        "dolce_subdir": "",
        "tool_subdir": "",
        "lib_subdirs": ["z80", "z80_24", "zxnext", "zxnext_24"],
        "tools": ["pasta80", "pano", "selftest", "tela"],
        "uppercase": False,
        "sidecar_bin": False,
    },
}

TOOL_SOURCES = {
    "pasta80": ("pasta80.pas", True),
    "pano": (os.path.join("ide", "pano.pas"), False),
    "selftest": ("selftest.pas", False),
    "tela": (os.path.join("ide", "tela.pas"), False),
}

IR4_TESTS = [
    "fib", "core", "muldiv", "mem", "float", "req", "include", "data",
    "math", "i32", "fnptr", "peephole", "file", "system", "rtl",
    "stdio", "terminal", "graphics", "joystick", "sound", "sprite", "mouse",
]


def make_amiga_project_info(default_tool: str, stack_size: int = 65536) -> bytes:
    """Emit a minimal valid AmigaOS WBPROJECT .info (DiskObject + 1-plane icon)."""
    w, h, depth = 32, 16, 1
    row_words = (w + 15) // 16
    plane_bytes = row_words * 2 * h
    bitmap = bytearray(plane_bytes)
    for y in range(h):
        for x_byte in range(row_words * 2):
            if y in (0, h - 1):
                bitmap[y * row_words * 2 + x_byte] = 0xFF
            elif y in (1, h - 2):
                bitmap[y * row_words * 2 + x_byte] = (
                    0x80 if x_byte == 0 else (0x01 if x_byte == row_words * 2 - 1 else 0x00)
                )
            elif x_byte == 0:
                bitmap[y * row_words * 2 + x_byte] = 0x80
            elif x_byte == row_words * 2 - 1:
                bitmap[y * row_words * 2 + x_byte] = 0x01

    no_pos = -0x80000000
    gadget = struct.pack(
        ">IhhhhHHHIIIIIHI",
        0, 0, 0, w, h,
        0x0005, 0x0003, 0x0001,
        1, 0, 0, 0, 0, 0, 0,
    )
    header = struct.pack(">HH", 0xE310, 1) + gadget + struct.pack(
        ">BBIIiiIII",
        4, 0, 1, 0, no_pos, no_pos, 0, 0, stack_size,
    )
    image = struct.pack(">hhhhhIBBI", 0, 0, w, h, depth, 1, 1, 0, 0) + bytes(bitmap)
    tool_bytes = default_tool.encode("latin1") + b"\x00"
    return header + image + struct.pack(">I", len(tool_bytes)) + tool_bytes


def run_cmd(cmd, cwd, env=None):
    r = subprocess.run(cmd, cwd=cwd, env=env, capture_output=True, text=True)
    if r.returncode != 0:
        print(f"Command failed: {' '.join(cmd)}\n{r.stdout}\n{r.stderr}", file=sys.stderr)
        sys.exit(r.returncode)


def fmt_name(stem: str, ext: str, uppercase: bool) -> str:
    name = stem + ext
    return name.upper() if uppercase else name


def copy_with_sidecar(src_dir: str, dst_dir: str, stem: str, ext: str, uppercase: bool, sidecar_bin: bool):
    os.makedirs(dst_dir, exist_ok=True)
    # Locate built artifact (case-insensitive check for mixed-case build dir names like ir4c.prg)
    dst_name = fmt_name(stem, ext, uppercase)
    src_path = os.path.join(src_dir, dst_name)
    if not os.path.isfile(src_path):
        alt = os.path.join(src_dir, stem + ext)
        if os.path.isfile(alt):
            src_path = alt
        else:
            print(f"Missing built binary: {src_path}", file=sys.stderr)
            sys.exit(1)
    shutil.copy2(src_path, os.path.join(dst_dir, dst_name))

    if sidecar_bin:
        sc_name = stem.upper() + ".BIN"
        sc_src = os.path.join(src_dir, sc_name)
        if os.path.isfile(sc_src):
            shutil.copy2(sc_src, os.path.join(dst_dir, sc_name))


EDITOR_SHORTCUTS_TXT = (
    "Editor Shortcuts (pano):\n"
    "  Esc      Open menu bar (File / Edit / Go / Run / Help)\n"
    "  Ctrl+B   Build current/main file\n"
    "  Ctrl+R   Build & Run\n"
    "  Ctrl+L   Open file (opening a .tga launches the tela sprite editor)\n"
    "  Ctrl+O   Save file\n"
    "  Ctrl+W   Find / Replace (Ctrl+N: Find next)\n"
    "  Ctrl+G   Go to line\n"
    "  Ctrl+K   Cut line (Ctrl+U: Uncut)\n"
    "  Ctrl+Y   Page Up\n"
    "  Ctrl+V   Page Down\n"
    "  Ctrl+X   Exit editor\n"
)

TARGET_READMES = {
    "agon": (
        "PASTA/80 & IR4(th) IDE for Agon Light / Console8\n"
        "================================================\n\n"
        "Installation (SD Card):\n"
        "  Copy the contents of this directory (mos/, bin/, lib/, pasta84/, examples/)\n"
        "  to the root of your Agon SD card. Keep dolce.bin in /mos/ ($B0000 MOSlet)\n"
        "  and ir4c.bin, pasta80.bin, pano.bin, tela.bin, selftest.bin in /bin/.\n\n"
        "Installation (fab-agon-emulator):\n"
        "  fab-agon-emulator --scale integer --sdcard agon-fs\n\n"
        "Quick Start (from the MOS prompt):\n"
        "  dolce                               Launch the IDE (opens /examples/hello.pas)\n"
        "  dolce /examples/graphics/boing.pas  Open Boing demo in the IDE\n"
        "  dolce /examples/ir4/spheres.ir4     Open IR4(th) Spheres demo in the IDE\n"
        "  dolce --selftest                    Run on-device PASTA/80 compiler tests\n\n"
        "Standalone CLI Compilation (from the MOS prompt):\n"
        "  load /bin/pasta80.bin\n"
        "  run . /examples/hello.pas\n"
        "  load /bin/ir4c.bin\n"
        "  run . -t agon -I /pasta84/rtl -I /lib -o /hello.bin /examples/hello.i4g\n"
        "  load /hello.bin\n"
        "  run\n\n"
        + EDITOR_SHORTCUTS_TXT
    ),
    "atari": (
        "PASTA/80 & IR4(th) IDE for Atari TT / Falcon\n"
        "============================================\n\n"
        "Requirements:\n"
        "  Atari TT030 or Falcon030 (68030+, >= 4 MB RAM) for PASTA/80 and the IDE.\n"
        "  (Standalone C/IR4 programs compiled with ir4c also run on 68000 ST/STE.)\n\n"
        "Installation:\n"
        "  Copy the contents of this directory onto your Atari drive, or launch in Hatari:\n"
        "    hatari --machine tt --memsize 10 --tos-res ttmed --harddrive atari-fs\n\n"
        "Quick Start (from a TOS shell or launcher):\n"
        "  dolce.tos                               Launch the IDE (opens examples/hello.pas)\n"
        "  dolce.tos examples/graphics/wire3d.pas  Open Wire3D demo in the IDE\n"
        "  dolce.tos --selftest                    Run on-device PASTA/80 compiler tests\n\n"
        + EDITOR_SHORTCUTS_TXT
    ),
    "msx2": (
        "PASTA/80 & IR4(th) IDE for MSX2 / MSX turboR\n"
        "============================================\n\n"
        "Requirements:\n"
        "  MSX2 / MSX2+ / MSX turboR under MSX-DOS 2 with >= 1 MB primary mapper RAM\n"
        "  and >= 2 MB storage (Sunrise IDE / Nextor / SD hard disk image).\n"
        "  On MSX turboR, programs switch to R800 DRAM mode automatically.\n\n"
        "Installation:\n"
        "  Copy the contents of this directory (all .COM/.BIN pairs, lib/, pasta84/,\n"
        "  examples/) onto your MSX-DOS 2 hard drive or SD partition.\n\n"
        "Quick Start (from the MSX-DOS 2 prompt, in MODE 80):\n"
        "  DOLCE                           Launch the IDE (opens examples/hello.pas)\n"
        "  DOLCE examples/ir4/spheres.ir4  Open IR4(th) Spheres demo in the IDE\n"
        "  DOLCE --selftest                Run on-device PASTA/80 compiler tests\n\n"
        + EDITOR_SHORTCUTS_TXT
    ),
    "x16gs": (
        "PASTA/80 & IR4(th) IDE for Commander X16GS\n"
        "==========================================\n\n"
        "Requirements:\n"
        "  Commander X16GS (W65C816 + SuperRAM) or x16emu with -gs:\n"
        "    x16emu -gs -mhz 12 -rom rom.bin -fsroot x16gs-fs -prg x16gs-fs/DOLCE.PRG -run\n\n"
        "Installation:\n"
        "  Copy the contents of this directory (all .PRG/.BIN pairs, lib/, pasta84/,\n"
        "  examples/) to your SD card or HostFS root directory.\n\n"
        "Quick Start:\n"
        "  LOAD\"DOLCE.PRG\"\n"
        "  RUN\n"
        "  Opens examples/hello.pas in pano. Press Ctrl+L to browse examples/.\n\n"
        + EDITOR_SHORTCUTS_TXT
    ),
    "zxnext": (
        "PASTA/80 & IR4(th) IDE for ZX Spectrum Next\n"
        "===========================================\n\n"
        "Requirements:\n"
        "  2 MB ZX Spectrum Next for the full on-device compile-and-run toolchain\n"
        "  (editing and running user .nex binaries also work on 1 MB Next).\n\n"
        "Installation:\n"
        "  Copy the contents of this directory (all .nex binaries, lib/, pasta84/,\n"
        "  examples/) to a directory on your Next SD card (or ESXDOS root in ZEsarUX).\n\n"
        "Quick Start:\n"
        "  Launch dolce.nex from NextZXOS / ESXDOS.\n"
        "  Opens examples/hello.pas in pano. Press Ctrl+L to browse examples/.\n\n"
        + EDITOR_SHORTCUTS_TXT
    ),
}


def add_target_readme(target: str, out_dir: str):
    readme = TARGET_READMES.get(target)
    if readme:
        with open(os.path.join(out_dir, "README.txt"), "w", encoding="ascii") as f:
            f.write(readme)


def add_amiga_workbench(out_dir: str, startup_seq: str):
    start_script = (
        "FailAt 20\n"
        "Assign >NIL: C: bin ADD\n"
        "C:dolce >NIL: <NIL:\n"
    )
    start_path = os.path.join(out_dir, "Start_IDE")
    with open(start_path, "w", encoding="ascii") as f:
        f.write(start_script)
    with open(start_path + ".info", "wb") as f:
        f.write(make_amiga_project_info("C:IconX"))

    readme = (
        "PASTA/80 & IR4(th) IDE for Amiga / TheA1200\n"
        "===========================================\n\n"
        "Quick Start (Workbench):\n"
        "  Double-click Start_IDE to launch the IDE (opens examples/hello.pas).\n\n"
        "Quick Start (Shell / CLI):\n"
        "  CD <this drawer>\n"
        "  Execute Start_IDE\n"
        "  (or: Assign C: bin ADD / C:dolce examples/hello.pas)\n\n"
        "Menus & Editor Shortcuts:\n"
        "  Right mouse button opens native Intuition File / Edit / Go / Run menus.\n"
        "  Ctrl+B   Build current/main file\n"
        "  Ctrl+R   Build & Run\n"
        "  Ctrl+L   Open file\n"
        "  Ctrl+O   Save file\n"
        "  Ctrl+Y   Page Up\n"
        "  Ctrl+V   Page Down\n"
        "  Ctrl+X   Exit editor\n"
    )
    with open(os.path.join(out_dir, "README.txt"), "w", encoding="ascii") as f:
        f.write(readme)

    c_dir = os.path.join(out_dir, "C")
    os.makedirs(c_dir, exist_ok=True)
    for tool in ("dolce", "ir4c", "pano", "pasta80", "selftest", "tela"):
        src_tool = os.path.join(out_dir, "bin", tool)
        if os.path.isfile(src_tool):
            shutil.copy2(src_tool, os.path.join(c_dir, tool))

    s_dir = os.path.join(out_dir, "S")
    os.makedirs(s_dir, exist_ok=True)
    with open(os.path.join(s_dir, "Startup-Sequence"), "w", encoding="ascii") as f:
        f.write(startup_seq)


def main():
    ap = argparse.ArgumentParser(description="Stage self-hosted PASTA/80 & IR4(th) target package")
    ap.add_argument("target", choices=sorted(TARGETS.keys()), help="Target platform to stage")
    ap.add_argument("--out-dir", default="", help="Output directory (default: build/<target>-fs)")
    ap.add_argument("--zip", default="", help="Output zip path (default: build/pasta84-<target>.zip)")
    ap.add_argument("--no-zip", action="store_true", help="Skip creating .zip archive")
    ap.add_argument("--skip-make", action="store_true", help="Skip 'make <target>' if already built")
    ap.add_argument(
        "--with-ir4-tests",
        action="store_true",
        help="Also compile tests/test_*.ir4 into <out-dir>/ir4tests/ (off by default)",
    )
    args = ap.parse_args()

    cfg = TARGETS[args.target]
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    out_dir = args.out_dir or os.path.join(root, "build", f"{args.target}-fs")
    if not os.path.isabs(out_dir):
        out_dir = os.path.join(root, out_dir)
    zip_path = args.zip or os.path.join(root, "build", f"pasta84-{args.target}.zip")
    if not os.path.isabs(zip_path):
        zip_path = os.path.join(root, zip_path)

    if not args.skip_make:
        run_cmd(["make", cfg["make_target"]], cwd=root)

    pasta_dir = os.path.join(root, "pasta84")
    pasta80_host = os.path.join(pasta_dir, "pasta80")
    ir4c_host = os.path.join(root, "build", "ir4c")
    rtl_dir = os.path.join(pasta_dir, "rtl")
    lib_dir = os.path.join(root, "lib")
    target_build = os.path.join(root, "build", args.target)

    # Preserve custom Amiga S/Startup-Sequence across re-stages if present
    amiga_startup = (
        "FailAt 20\n"
        "CD DH0:\n"
        "Assign >NIL: C: bin ADD\n"
        "C:dolce >NIL: <NIL:\n"
        "EndCLI >NIL:\n"
    )
    if cfg.get("amiga_wb"):
        sp = os.path.join(out_dir, "S", "Startup-Sequence")
        if os.path.isfile(sp):
            with open(sp, "r", encoding="latin1") as f:
                amiga_startup = (
                    f.read()
                    .replace("C:dolce >NIL: <NIL: examples/graphics/boing.pas", "C:dolce >NIL: <NIL:")
                    .replace("C:dolce >NIL: <NIL: examples/boing.pas", "C:dolce >NIL: <NIL:")
                )

    if os.path.exists(out_dir):
        shutil.rmtree(out_dir)

    dst_lib = os.path.join(out_dir, "lib")
    dst_rtl = os.path.join(out_dir, "pasta84", "rtl")
    dst_tests = os.path.join(out_dir, "pasta84", "tests")
    dst_ex = os.path.join(out_dir, "examples")
    os.makedirs(dst_lib, exist_ok=True)
    os.makedirs(dst_rtl, exist_ok=True)
    os.makedirs(dst_ex, exist_ok=True)

    # 1. Stage ir4c + dolce from build/<target>/
    tool_dst = os.path.join(out_dir, cfg["tool_subdir"]) if cfg["tool_subdir"] else out_dir
    dolce_dst = os.path.join(out_dir, cfg["dolce_subdir"]) if cfg["dolce_subdir"] else out_dir
    copy_with_sidecar(target_build, tool_dst, "ir4c", cfg["ext"], cfg["uppercase"], cfg["sidecar_bin"])
    copy_with_sidecar(target_build, dolce_dst, "dolce", cfg["ext"], cfg["uppercase"], cfg["sidecar_bin"])

    # 2. Build & stage Pascal toolchain binaries (pasta80, pano, selftest, ...)
    if os.path.isfile(pasta80_host):
        clean_env = dict(os.environ, HOME="/tmp")
        for tool in cfg["tools"]:
            rel_src, run_in_pasta = TOOL_SOURCES[tool]
            src_path = os.path.join(pasta_dir, rel_src)
            if not os.path.isfile(src_path):
                continue
            ir4_path = os.path.splitext(src_path)[0] + ".i4g"
            built_name = fmt_name(tool, cfg["ext"], cfg["uppercase"])
            built_path = os.path.join(target_build, built_name)
            try:
                run_cmd(
                    [pasta80_host, "--release", src_path],
                    cwd=pasta_dir if run_in_pasta else root,
                    env=clean_env,
                )
                run_cmd(
                    [ir4c_host, "-t", cfg["ir4c_target"], "-I", rtl_dir, "-o", built_path, ir4_path],
                    cwd=root,
                )
            finally:
                if os.path.exists(ir4_path):
                    os.remove(ir4_path)
            copy_with_sidecar(target_build, tool_dst, tool, cfg["ext"], cfg["uppercase"], cfg["sidecar_bin"])
    else:
        print(f"Warning: {pasta80_host} not found; skipping Pascal toolchain binaries", file=sys.stderr)

    # 3. Stage IR4th libraries (root + arch/target subdirs)
    for f in sorted(os.listdir(lib_dir)):
        if f.endswith(".ir4"):
            shutil.copy2(os.path.join(lib_dir, f), os.path.join(dst_lib, f))
    for sub in cfg["lib_subdirs"]:
        src_sub = os.path.join(lib_dir, sub)
        dst_sub = os.path.join(dst_lib, sub)
        if os.path.isdir(src_sub):
            os.makedirs(dst_sub, exist_ok=True)
            for f in sorted(os.listdir(src_sub)):
                if f.endswith(".ir4"):
                    shutil.copy2(os.path.join(src_sub, f), os.path.join(dst_sub, f))

    # 4. Stage PASTA/84 RTL and test suites
    if os.path.isdir(rtl_dir):
        for f in sorted(os.listdir(rtl_dir)):
            if f.endswith(".pas") or f.endswith(".ir4"):
                shutil.copy2(os.path.join(rtl_dir, f), os.path.join(dst_rtl, f))
    tests_src = os.path.join(pasta_dir, "tests")
    if os.path.isdir(tests_src):
        shutil.copytree(
            tests_src,
            dst_tests,
            ignore=shutil.ignore_patterns(
                "*.i4?", "*.bc", "*.bin", "*.BIN", "*.com", "*.nex",
                "*.prg", "*.tos", "*.ovr", "*.p", "*.tap", "*.sna",
                "*.z80", "*.lst", "*.log", "*.sym", "*.brk", "*.tny",
                "*.[0-9][0-9][0-9]", "__pycache__", ".*",
            ),
        )

    # 5. Stage curated Pascal examples (mirroring pasta84/examples/ category folders)
    #    plus IR4th examples & assets (e.g. sphere.tga) under examples/ir4/
    subdir_exts = (".pas", ".inc", ".tga", ".hlp", ".mcs", ".txt", ".md", ".ir4")
    copied_ex = 0
    pas_ex_src = os.path.join(pasta_dir, "examples")
    if os.path.isdir(pas_ex_src):
        for f in sorted(os.listdir(pas_ex_src)):
            if f in EXCLUDED_EXAMPLE_DIRS or f.startswith(".") or f == "__pycache__":
                continue
            p = os.path.join(pas_ex_src, f)
            if os.path.isdir(p):
                dst_sub = os.path.join(dst_ex, f)
                for cur, dirs, files in os.walk(p):
                    rel_cur = os.path.relpath(cur, pas_ex_src).replace("\\", "/")
                    dirs[:] = sorted(
                        d for d in dirs
                        if not d.startswith(".") and d != "__pycache__"
                        and f"{rel_cur}/{d}" not in EXCLUDED_EXAMPLE_DIRS
                    )
                    rel_dir = os.path.relpath(cur, p)
                    out_sub = dst_sub if rel_dir == "." else os.path.join(dst_sub, rel_dir)
                    for fn in sorted(files):
                        if not fn.lower().endswith(subdir_exts):
                            continue
                        os.makedirs(out_sub, exist_ok=True)
                        shutil.copy2(os.path.join(cur, fn), os.path.join(out_sub, fn))
                        copied_ex += 1
            elif os.path.isfile(p) and (f.endswith(".pas") or f.endswith(".tga") or f.endswith(".md")):
                shutil.copy2(p, os.path.join(dst_ex, f))
                copied_ex += 1
    ir4_ex_src = os.path.join(root, "examples")
    if os.path.isdir(ir4_ex_src):
        dst_ir4 = os.path.join(dst_ex, "ir4")
        os.makedirs(dst_ir4, exist_ok=True)
        for f in sorted(os.listdir(ir4_ex_src)):
            p = os.path.join(ir4_ex_src, f)
            if os.path.isfile(p) and (f.endswith(".ir4") or f.endswith(".tga")):
                shutil.copy2(p, os.path.join(dst_ir4, f))
                copied_ex += 1

    # 6. Optional compiled IR4th unit/library tests (for hardware bring-up; off by default)
    if args.with_ir4_tests:
        ir4_tests_dir = os.path.join(out_dir, "ir4tests")
        os.makedirs(ir4_tests_dir, exist_ok=True)
        for name in IR4_TESTS:
            src_ir4 = os.path.join(root, "tests", f"test_{name}.ir4")
            out_bin = os.path.join(ir4_tests_dir, fmt_name(f"t_{name}", cfg["ext"], cfg["uppercase"]))
            run_cmd([ir4c_host, "-t", cfg["ir4c_target"], "-o", out_bin, src_ir4], cwd=root)
        for fn in os.listdir(ir4_tests_dir):
            if fn.endswith(".i4o"):
                os.remove(os.path.join(ir4_tests_dir, fn))

    # 7. Platform-specific extras (per-target README.txt; Amiga Workbench Start_IDE + C/ + S/Startup-Sequence)
    if cfg.get("amiga_wb"):
        add_amiga_workbench(out_dir, amiga_startup)
    else:
        add_target_readme(args.target, out_dir)

    # 8. Optional zip archive
    if not args.no_zip:
        os.makedirs(os.path.dirname(zip_path), exist_ok=True)
        with zipfile.ZipFile(zip_path, "w", zipfile.ZIP_DEFLATED) as zf:
            base_parent = os.path.dirname(out_dir)
            for cur, _, files in os.walk(out_dir):
                for fn in sorted(files):
                    full = os.path.join(cur, fn)
                    rel = os.path.relpath(full, base_parent)
                    zf.write(full, rel)
        print(f"Staged {out_dir} ({copied_ex} examples) and {zip_path} ({os.path.getsize(zip_path)} bytes)")
    else:
        print(f"Staged {out_dir} ({copied_ex} examples)")


if __name__ == "__main__":
    main()
