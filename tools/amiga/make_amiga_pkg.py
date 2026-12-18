#!/usr/bin/env python3
"""Build a self-contained, portable PASTA/80 IDE package for Amiga / TheA1200."""

import argparse
import os
import shutil
import struct
import subprocess
import sys
import zipfile


EXCLUDED_EXAMPLES = {
    "beepfx.pas",        # ZX Spectrum only
    "divmod.pas",        # Z80 assembly include
    "hexdump.pas",       # Agon or CP/M only
    "knight8.pas",       # ZX Spectrum only
    "screen.pas",        # Agon only
    "ulam.pas",          # ZX Spectrum only
    "wire3d.pas",        # Excluded on Amiga
    "zxattrs.pas",       # ZX Spectrum only
    "zxsum.pas",         # ZX Spectrum only
}


def make_project_info(default_tool: str, stack_size: int = 65536) -> bytes:
    """Emit a minimal valid AmigaOS WBPROJECT .info (DiskObject + 1-plane icon)."""
    w, h, depth = 32, 16, 1
    row_words = (w + 15) // 16
    plane_bytes = row_words * 2 * h
    # Simple 2-color icon bitmap: solid border with inner frame
    bitmap = bytearray(plane_bytes)
    for y in range(h):
        for x_byte in range(row_words * 2):
            if y in (0, h - 1):
                bitmap[y * row_words * 2 + x_byte] = 0xFF
            elif y in (1, h - 2):
                bitmap[y * row_words * 2 + x_byte] = 0x80 if x_byte == 0 else (0x01 if x_byte == row_words * 2 - 1 else 0x00)
            elif x_byte == 0:
                bitmap[y * row_words * 2 + x_byte] = 0x80
            elif x_byte == row_words * 2 - 1:
                bitmap[y * row_words * 2 + x_byte] = 0x01

    # DiskObject (78 bytes): Magic($E310), Version(1), Gadget(44 bytes), Type(4=WBPROJECT),
    # DefaultTool(non-zero ptr), ToolTypes(0), CurrentX/Y($80000000=NO_ICON_POSITION),
    # DrawerData(0), ToolWindow(0), StackSize
    no_pos = -0x80000000
    gadget = struct.pack(
        ">IhhhhHHHIIIIIHI",
        0,          # NextGadget (4)
        0, 0,       # LeftEdge, TopEdge (4)
        w, h,       # Width, Height (4)
        0x0005,     # Flags: GFLG_GADGIMAGE | GFLG_GADGHCOMP (2)
        0x0003,     # Activation (2)
        0x0001,     # GadgetType: BOOLGADGET (2)
        1,          # GadgetRender (non-zero -> Image follows) (4)
        0,          # SelectRender (4)
        0,          # GadgetText (4)
        0,          # MutualExclude (4)
        0,          # SpecialInfo (4)
        0,          # GadgetID (2)
        0,          # UserData (4) -> total 44 bytes
    )
    assert len(gadget) == 44, len(gadget)

    header = struct.pack(">HH", 0xE310, 1) + gadget + struct.pack(
        ">BBIIiiIII",
        4,              # do_Type = WBPROJECT
        0,              # pad
        1,              # do_DefaultTool (non-zero)
        0,              # do_ToolTypes
        no_pos, no_pos, # do_CurrentX, do_CurrentY
        0,              # do_DrawerData
        0,              # do_ToolWindow
        stack_size,     # do_StackSize
    )
    assert len(header) == 78, len(header)

    # Image struct (20 bytes) + plane data
    image = struct.pack(
        ">hhhhhIBBI",
        0, 0, w, h, depth,
        1,          # ImageData (non-zero)
        1, 0,       # PlanePick, PlaneOnOff
        0,          # NextImage
    ) + bytes(bitmap)

    tool_bytes = default_tool.encode("latin1") + b"\x00"
    tool_block = struct.pack(">I", len(tool_bytes)) + tool_bytes
    return header + image + tool_block


def run_cmd(cmd, cwd):
    r = subprocess.run(cmd, cwd=cwd, capture_output=True, text=True)
    if r.returncode != 0:
        print(f"Command failed: {' '.join(cmd)}\n{r.stdout}\n{r.stderr}", file=sys.stderr)
        sys.exit(r.returncode)


def main():
    ap = argparse.ArgumentParser(description="Stage portable PASTA/80 Amiga package")
    ap.add_argument("--out-dir", default="build/PASTA80-amiga", help="Output drawer directory")
    ap.add_argument("--zip", default="build/pasta80-amiga.zip", help="Output zip path")
    ap.add_argument("--hd-dir", default="build/amiga_amicon_hd", help="Bootable emulator HD directory to wipe and re-sync (empty to skip)")
    ap.add_argument("--skip-make-amiga", action="store_true", help="Skip 'make amiga' if already built")
    args = ap.parse_args()

    root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    out_dir = os.path.join(root, args.out_dir) if not os.path.isabs(args.out_dir) else args.out_dir
    zip_path = os.path.join(root, args.zip) if not os.path.isabs(args.zip) else args.zip

    if not args.skip_make_amiga:
        run_cmd(["make", "amiga"], cwd=root)

    pasta_dir = os.path.join(root, "pasta84")
    pasta80_host = os.path.join(pasta_dir, "pasta80")
    ir4c_host = os.path.join(root, "build", "ir4c")
    rtl_dir = os.path.join(pasta_dir, "rtl")
    lib_dir = os.path.join(root, "lib")

    if os.path.exists(out_dir):
        shutil.rmtree(out_dir)
    bin_dir = os.path.join(out_dir, "bin")
    dst_lib = os.path.join(out_dir, "lib")
    dst_lib_ami = os.path.join(dst_lib, "amiga")
    dst_rtl = os.path.join(out_dir, "pasta84", "rtl")
    dst_ex = os.path.join(out_dir, "examples")
    for d in (bin_dir, dst_lib_ami, dst_rtl, dst_ex):
        os.makedirs(d, exist_ok=True)

    amiga_build = os.path.join(root, "build", "amiga")
    shutil.copy2(os.path.join(amiga_build, "ir4c"), os.path.join(bin_dir, "ir4c"))
    shutil.copy2(os.path.join(amiga_build, "dolce"), os.path.join(bin_dir, "dolce"))

    for name, src, cwd in (
        ("pano", os.path.join(pasta_dir, "ide", "pano.pas"), root),
        ("tela", os.path.join(pasta_dir, "ide", "tela.pas"), root),
        ("pasta80", os.path.join(pasta_dir, "pasta80.pas"), pasta_dir),
        ("selftest", os.path.join(pasta_dir, "selftest.pas"), root),
    ):
        run_cmd([pasta80_host, "--release", src], cwd=cwd)
        ir4_path = os.path.splitext(src)[0] + ".i4g"
        built_bin = os.path.join(amiga_build, name)
        run_cmd(
            [ir4c_host, "-t", "amiga", "-I", rtl_dir, ir4_path, "-o", built_bin],
            cwd=root,
        )
        os.remove(ir4_path)
        shutil.copy2(built_bin, os.path.join(bin_dir, name))

    for f in os.listdir(lib_dir):
        if f.endswith(".ir4"):
            shutil.copy2(os.path.join(lib_dir, f), os.path.join(dst_lib, f))
    ami_src = os.path.join(lib_dir, "amiga")
    for f in os.listdir(ami_src):
        if f.endswith(".ir4"):
            shutil.copy2(os.path.join(ami_src, f), os.path.join(dst_lib_ami, f))
    for f in os.listdir(rtl_dir):
        if f.endswith(".pas") or f.endswith(".ir4"):
            shutil.copy2(os.path.join(rtl_dir, f), os.path.join(dst_rtl, f))

    ex_src = os.path.join(pasta_dir, "examples")
    copied_ex = 0
    for f in sorted(os.listdir(ex_src)):
        if not f.endswith(".pas") or f in EXCLUDED_EXAMPLES:
            continue
        p = os.path.join(ex_src, f)
        if os.path.isfile(p):
            shutil.copy2(p, os.path.join(dst_ex, f))
            copied_ex += 1

    start_script = (
        "FailAt 20\n"
        "Assign >NIL: C: bin ADD\n"
        "C:dolce >NIL: <NIL: examples/boing.pas\n"
    )
    start_path = os.path.join(out_dir, "Start_IDE")
    with open(start_path, "w", encoding="ascii") as f:
        f.write(start_script)
    with open(start_path + ".info", "wb") as f:
        f.write(make_project_info("C:IconX"))

    readme = (
        "PASTA/80 IDE for Amiga / TheA1200\n"
        "=================================\n\n"
        "Quick Start (Workbench):\n"
        "  Double-click Start_IDE to launch the IDE with examples/boing.pas.\n\n"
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

    os.makedirs(os.path.dirname(zip_path), exist_ok=True)
    with zipfile.ZipFile(zip_path, "w", zipfile.ZIP_DEFLATED) as zf:
        base_parent = os.path.dirname(out_dir)
        for cur, _, files in os.walk(out_dir):
            for fn in sorted(files):
                full = os.path.join(cur, fn)
                rel = os.path.relpath(full, base_parent)
                zf.write(full, rel)

    print(f"Staged {out_dir} ({copied_ex} examples) and {zip_path} ({os.path.getsize(zip_path)} bytes)")

    if args.hd_dir:
        hd_dir = os.path.join(root, args.hd_dir) if not os.path.isabs(args.hd_dir) else args.hd_dir
        startup_path = os.path.join(hd_dir, "S", "Startup-Sequence")
        startup_seq = (
            "FailAt 20\n"
            "CD DH0:\n"
            "Assign >NIL: C: bin ADD\n"
            "C:dolce >NIL: <NIL: examples/boing.pas\n"
            "EndCLI >NIL:\n"
        )
        if os.path.isfile(startup_path):
            with open(startup_path, "r", encoding="latin1") as f:
                startup_seq = f.read()
        if os.path.exists(hd_dir):
            shutil.rmtree(hd_dir)
        shutil.copytree(out_dir, hd_dir)
        c_dir = os.path.join(hd_dir, "C")
        os.makedirs(c_dir, exist_ok=True)
        for tool in ("dolce", "ir4c", "pano", "pasta80", "selftest", "tela"):
            src_tool = os.path.join(out_dir, "bin", tool)
            if os.path.isfile(src_tool):
                shutil.copy2(src_tool, os.path.join(c_dir, tool))
        tests_src = os.path.join(pasta_dir, "tests")
        if os.path.isdir(tests_src):
            shutil.copytree(tests_src, os.path.join(hd_dir, "pasta84", "tests"))
        s_dir = os.path.join(hd_dir, "S")
        os.makedirs(s_dir, exist_ok=True)
        with open(os.path.join(s_dir, "Startup-Sequence"), "w", encoding="ascii") as f:
            f.write(startup_seq)
        print(f"Synced clean HD {hd_dir}")


if __name__ == "__main__":
    main()
