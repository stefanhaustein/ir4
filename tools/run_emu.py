#!/usr/bin/env python3
"""Canonical interactive emulator launcher for IR4(th) and PASTA/80.

Resolves patched/custom emulators via tools/emulators.py and launches targets at
real hardware speed with the documented per-target flags.

Examples:
  python3 tools/run_emu.py --doctor
  python3 tools/run_emu.py agon --ide
  python3 tools/run_emu.py agon examples/spheres.ir4
  python3 tools/run_emu.py zxnext --ide
  python3 tools/run_emu.py spectrum pasta84/examples/graphics/wire3d.pas
  python3 tools/run_emu.py x16gs examples/spheres.ir4
"""

from __future__ import annotations

import argparse
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emulators as emu_mod

ROOT = emu_mod.ROOT
BUILD = ROOT / "build"

TARGETS = ("agon", "amiga", "atari", "c64", "msx2", "msx2_24", "spectrum", "x16", "x16gs", "zx81", "zxnext", "zxnext_24")


def run_checked(cmd: list[str], cwd: Path = ROOT, env: dict | None = None) -> None:
    r = subprocess.run(cmd, cwd=str(cwd), env=env)
    if r.returncode != 0:
        sys.exit(r.returncode)


def compile_source(target: str, src: Path, out_path: Path) -> None:
    """Compile a .pas or .ir4 source file to *out_path* using host pasta80 + ir4c."""
    ir4c = BUILD / "ir4c"
    if not ir4c.is_file():
        sys.exit(f"Missing {ir4c}; run `make` first.")
    out_path.parent.mkdir(parents=True, exist_ok=True)
    ext = src.suffix.lower()
    if ext == ".pas":
        pasta80 = ROOT / "pasta84" / "pasta80"
        if not pasta80.is_file():
            sys.exit(f"Missing {pasta80}; build pasta84/pasta80 first.")
        ir4_tmp = src.with_suffix(".i4g")
        clean_env = dict(os.environ, HOME="/tmp")
        try:
            run_checked([str(pasta80), "--release", str(src)], cwd=ROOT, env=clean_env)
            run_checked(
                [str(ir4c), "-t", target, "-I", str(ROOT / "pasta84" / "rtl"), "-o", str(out_path), str(ir4_tmp)],
                cwd=ROOT,
            )
        finally:
            if ir4_tmp.exists():
                ir4_tmp.unlink()
    elif ext in (".ir4", ".i4g"):
        run_checked([str(ir4c), "-t", target, "-o", str(out_path), str(src)], cwd=ROOT)
    else:
        if src.resolve() != out_path.resolve():
            shutil.copy2(src, out_path)
        if out_path.suffix.lower() in (".prg", ".com"):
            for sc_ext in (".BIN", ".bin"):
                sc_src = src.with_suffix(sc_ext)
                if sc_src.is_file():
                    sc_dst = out_path.with_name(out_path.stem.upper() + ".BIN")
                    if sc_src.resolve() != sc_dst.resolve():
                        shutil.copy2(sc_src, sc_dst)
                    break


def write_x16_ir4a_bas(bas_path: Path, prg_name: str, argv: list[str]) -> None:
    """Write a BASIC launcher that populates the $0500 IR4A mailbox and runs *prg_name*."""
    payload = b"IR4A" + bytes([len(argv)]) + b"".join(a.encode("ascii") + b"\x00" for a in argv)
    if len(payload) > 256:
        sys.exit("IR4A argument list exceeds 256 bytes")
    lines = [
        "NEW",
        f"10 FOR I=0 TO {len(payload) - 1}:READ B:POKE $0500+I,B:NEXT",
    ]
    line_no = 20
    for i in range(0, len(payload), 16):
        chunk = ",".join(str(b) for b in payload[i : i + 16])
        lines.append(f"{line_no} DATA {chunk}")
        line_no += 10
    lines += [
        "RUN",
        f'LOAD"{prg_name}"',
        "RUN",
    ]
    bas_path.parent.mkdir(parents=True, exist_ok=True)
    bas_path.write_text("\n".join(lines) + "\n", encoding="ascii")


def msx_short_stem(stem: str) -> str:
    """Return a valid uppercase MSX-DOS 8.3 stem (1..8 chars)."""
    clean = re.sub(r"[^A-Z0-9_]", "", stem.upper())[:8]
    return clean or "APP"


def patch_nex_ir4a(src_nex: Path, dst_nex: Path, argv: list[str]) -> None:
    """Copy a .nex executable, set 2 MB RAM header, and populate the $7E1A IR4A mailbox."""
    raw = bytearray(src_nex.read_bytes())
    raw[8] = 1  # 2 MB Next RAM for full self-hosted toolchain
    mb = 512 + 0x2000 + (0x7E1A - 0x6000)
    payload = bytearray(b"IR4A") + bytes([len(argv)]) + b"".join(a.encode("ascii") + b"\x00" for a in argv)
    if len(payload) > 230:
        sys.exit("IR4A argument list exceeds 230 bytes")
    raw[mb : mb + 230] = payload.ljust(230, b"\x00")
    dst_nex.parent.mkdir(parents=True, exist_ok=True)
    dst_nex.write_bytes(raw)


def launch(cmd: list[str], cwd: Path | None = None, dry_run: bool = False) -> int:
    if dry_run:
        print(" ".join(cmd))
        return 0
    r = subprocess.run(cmd, cwd=str(cwd) if cwd else None)
    return r.returncode


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--doctor", action="store_true", help="Print emulator availability and patch status")
    ap.add_argument("target", nargs="?", choices=TARGETS, help="Target platform")
    ap.add_argument("file", nargs="?", help="Source (.pas/.ir4), binary, or on-target path with --ide")
    ap.add_argument("--ide", action="store_true", help="Boot the staged dolce/pano IDE (uses build/<target>-fs)")
    ap.add_argument("--no-build", action="store_true", help="Do not compile/stage; launch existing build artifacts")
    ap.add_argument("--scale", default="integer", help="Agon emulator scaling (default: integer)")
    ap.add_argument(
        "--allow-unpatched",
        action="store_true",
        help="Allow stock ZEsarUX on zxnext even when local-dev patches are absent",
    )
    ap.add_argument("--dry-run", action="store_true", help="Print the emulator command without launching")

    raw_argv = sys.argv[1:]
    if "--" in raw_argv:
        split_idx = raw_argv.index("--")
        main_argv, extra = raw_argv[:split_idx], raw_argv[split_idx + 1 :]
    else:
        main_argv, extra = raw_argv, []

    args = ap.parse_args(main_argv)

    if args.doctor:
        return emu_mod.print_doctor(ROOT)
    if not args.target:
        ap.error("specify a target or --doctor")

    t = args.target

    if t == "agon":
        emu, mos, vdp = emu_mod.find_agon_emu()
        if not emu:
            sys.exit("fab-agon-emulator not found (set AGON_EMU or install in ~/opt/fab-agon-emulator)")
        if args.ide:
            fs_dir = BUILD / "agon-fs"
            if not fs_dir.is_dir():
                sys.exit(f"Missing {fs_dir}; run `make agon-pkg` first.")
            if args.file:
                ide_file = args.file
                if not ide_file.startswith("/"):
                    ide_file = "/" + ide_file
                (fs_dir / "autoexec.txt").write_text(f"dolce {ide_file}\n", encoding="ascii")
            else:
                (fs_dir / "autoexec.txt").write_text("dolce\n", encoding="ascii")
            sd_dir = fs_dir
        else:
            if not args.file:
                ap.error("agon requires a file or --ide")
            src = Path(args.file)
            sd_dir = BUILD / "agon-run"
            out_bin = sd_dir / (src.stem + ".bin")
            if not args.no_build:
                compile_source("agon", src, out_bin)
            elif not out_bin.is_file():
                sys.exit(f"Missing {out_bin}")
            (sd_dir / "autoexec.txt").write_text(f"load {out_bin.name}\nrun\n", encoding="ascii")
        cmd = [emu, "--scale", args.scale]
        if mos:
            cmd += ["--mos", mos]
        if vdp:
            cmd += ["--vdp", vdp]
        cmd += ["--sdcard", str(sd_dir), *extra]
        return launch(cmd, cwd=Path(os.path.realpath(emu)).parent, dry_run=args.dry_run)

    if t in ("zxnext", "zxnext_24"):
        emu, patched = emu_mod.find_zesarux(ROOT)
        if not emu:
            sys.exit(f"zesarux not found (build {emu_mod.ZESARUX_FORK_URL} branch {emu_mod.ZESARUX_FORK_BRANCH})")
        if not patched:
            msg = (
                f"ZEsarUX at {emu} lacks the NextREG $B0/$B1 & ESXDOS patches "
                f"(build {emu_mod.ZESARUX_FORK_URL} branch {emu_mod.ZESARUX_FORK_BRANCH} "
                f"or pass --allow-unpatched)."
            )
            if not args.allow_unpatched:
                sys.exit("Error: " + msg)
            print("Warning: " + msg, file=sys.stderr)

        if args.ide:
            fs_dir = BUILD / "zxnext-fs"
            dolce = fs_dir / "dolce.nex"
            if not dolce.is_file():
                sys.exit(f"Missing {dolce}; run `make zxnext-pkg` first.")
            if args.file:
                ide_file = args.file.lstrip("/")
                nex_path = BUILD / "dolce_run.nex"
                patch_nex_ir4a(dolce, nex_path, ["dolce", ide_file])
            else:
                nex_path = dolce
            esx_dir = fs_dir
        else:
            if not args.file:
                ap.error(f"{t} requires a file or --ide")
            src = Path(args.file)
            esx_dir = BUILD / f"{t}-run"
            nex_path = esx_dir / (src.stem + ".nex")
            if not args.no_build:
                compile_source(t, src, nex_path)
            elif not nex_path.is_file():
                sys.exit(f"Missing {nex_path}")
        cmd = [
            emu,
            "--noconfigfile",
            "--machine", "tbblue",
            "--joystickemulated", "None",
            "--allowturbotbbluerom",
            "--tbblue-autoconfigure-sd-already-asked",
            "--enable-divmmc-paging",
            "--enable-esxdos-handler",
            "--nex-no-automount-esxdos",
            "--esxdos-root-dir", str(esx_dir),
            *extra,
            str(nex_path),
        ]
        return launch(cmd, cwd=Path(os.path.realpath(emu)).parent, dry_run=args.dry_run)

    if t == "spectrum":
        if args.ide:
            ap.error("--ide is not supported on spectrum")
        emu, _ = emu_mod.find_zesarux(ROOT)
        if not emu:
            sys.exit("zesarux not found")
        if not args.file:
            ap.error("spectrum requires a file")
        src = Path(args.file)
        tap = BUILD / f"{src.stem}_spec.tap"
        if not args.no_build:
            compile_source("spectrum", src, tap)
        elif not tap.is_file():
            sys.exit(f"Missing {tap}")
        cmd = [emu, "--noconfigfile", "--machine", "48k", *extra, str(tap)]
        return launch(cmd, cwd=Path(os.path.realpath(emu)).parent, dry_run=args.dry_run)

    if t == "zx81":
        if args.ide:
            ap.error("--ide is not supported on zx81")
        emu, _ = emu_mod.find_zesarux(ROOT)
        if not emu:
            sys.exit("zesarux not found")
        if not args.file:
            ap.error("zx81 requires a file")
        src = Path(args.file)
        pfile = BUILD / f"{src.stem}_zx81.p"
        if not args.no_build:
            compile_source("zx81", src, pfile)
        elif not pfile.is_file():
            sys.exit(f"Missing {pfile}")
        cmd = [emu, "--noconfigfile", "--machine", "ZX81", "--zx8081mem", "16", "--snap", str(pfile), *extra]
        return launch(cmd, cwd=Path(os.path.realpath(emu)).parent, dry_run=args.dry_run)

    if t in ("x16", "x16gs"):
        emu, rom, has_gs = emu_mod.find_x16emu(ROOT)
        if not emu or not rom:
            sys.exit(f"x16emu or rom.bin not found (build {emu_mod.X16EMU_REPO_URL} master; set X16_EMU/X16_ROM)")
        if t == "x16gs" and not has_gs:
            sys.exit(f"{emu} does not support -gs (build {emu_mod.X16EMU_REPO_URL} master)")
        bas_path = None
        if args.ide:
            if t != "x16gs":
                ap.error("--ide is only supported on x16gs")
            fs_dir = BUILD / "x16gs-fs"
            prg = fs_dir / "DOLCE.PRG"
            if not prg.is_file():
                sys.exit(f"Missing {prg}; run `make x16gs-pkg` first.")
            if args.file:
                ide_file = args.file.lstrip("/")
                bas_path = BUILD / "x16gs_ide.bas"
                write_x16_ir4a_bas(bas_path, "DOLCE.PRG", ["dolce", ide_file])
        else:
            if not args.file:
                ap.error(f"{t} requires a file" + (" or --ide" if t == "x16gs" else ""))
            src = Path(args.file)
            fs_dir = BUILD / f"{t}-run"
            prg = fs_dir / (src.stem.upper() + ".PRG")
            if not args.no_build:
                compile_source(t, src, prg)
            elif not prg.is_file():
                sys.exit(f"Missing {prg}")
        cmd = [emu]
        if t == "x16gs":
            cmd += ["-gs", "-mhz", "12"]
        cmd += ["-rom", rom, "-fsroot", str(fs_dir)]
        if bas_path is not None:
            cmd += ["-bas", str(bas_path), *extra]
        else:
            cmd += ["-prg", str(prg), "-run", *extra]
        return launch(cmd, dry_run=args.dry_run)

    if t == "c64":
        if args.ide:
            ap.error("--ide is not supported on c64")
        emu = emu_mod.find_tool("X64SC", "x64sc")
        if not emu:
            sys.exit("x64sc not found in PATH")
        if not args.file:
            ap.error("c64 requires a file")
        src = Path(args.file)
        prg = BUILD / f"{src.stem}_c64.prg"
        if not args.no_build:
            compile_source("c64", src, prg)
        elif not prg.is_file():
            sys.exit(f"Missing {prg}")
        cmd = [emu, "-autostartprgmode", "1", "-autostart", str(prg), *extra]
        return launch(cmd, dry_run=args.dry_run)

    if t == "atari":
        emu = emu_mod.find_tool("HATARI", "hatari")
        if not emu:
            sys.exit("hatari not found in PATH")
        if args.ide:
            if args.file:
                ap.error("atari --ide does not accept a file argument (open files inside the IDE)")
            fs_dir = BUILD / "atari-fs"
            if not fs_dir.is_dir():
                sys.exit(f"Missing {fs_dir}; run `make atari-pkg` first.")
            cmd = [emu, "--machine", "tt", "--memsize", "10", "--tos-res", "ttmed", "--harddrive", str(fs_dir), *extra]
        else:
            if not args.file:
                ap.error("atari requires a file or --ide")
            src = Path(args.file)
            run_dir = BUILD / "atari-run"
            tos = run_dir / (src.stem + ".tos")
            if not args.no_build:
                compile_source("atari", src, tos)
            elif not tos.is_file():
                sys.exit(f"Missing {tos}")
            cmd = [emu, "--machine", "tt", "--memsize", "10", "--tos-res", "ttmed", "--harddrive", str(run_dir), str(tos), *extra]
        return launch(cmd, dry_run=args.dry_run)

    if t == "amiga":
        emu = emu_mod.find_tool("FS_UAE", "fs-uae")
        if not emu:
            sys.exit("fs-uae not found in PATH")
        if args.ide:
            hd_dir = BUILD / "amiga-fs"
            if not hd_dir.is_dir():
                sys.exit(f"Missing {hd_dir}; run `make amiga-pkg` first.")
            dolce_cmd = "C:dolce >NIL: <NIL:"
            if args.file:
                dolce_cmd += " " + args.file.lstrip("/")
            s_dir = hd_dir / "S"
            s_dir.mkdir(parents=True, exist_ok=True)
            (s_dir / "Startup-Sequence").write_text(
                "FailAt 20\n"
                "CD DH0:\n"
                "Assign >NIL: C: bin ADD\n"
                f"{dolce_cmd}\n"
                "EndCLI >NIL:\n",
                encoding="ascii",
            )
        else:
            if not args.file:
                ap.error("amiga requires a file or --ide")
            src = Path(args.file)
            hd_dir = BUILD / "amiga-run"
            out_bin = hd_dir / "C" / src.stem
            if not args.no_build:
                compile_source("amiga", src, out_bin)
            elif not out_bin.is_file():
                sys.exit(f"Missing {out_bin}")
            s_dir = hd_dir / "S"
            s_dir.mkdir(parents=True, exist_ok=True)
            (s_dir / "Startup-Sequence").write_text(
                "FailAt 20\n"
                "CD DH0:\n"
                f"C:{out_bin.name}\n",
                encoding="ascii",
            )
        cmd = [
            emu,
            "--amiga_model=A1200",
            "--hard_drive_0=" + str(hd_dir),
            "--joystick_port_1=none",
            "--floppy_drive_volume=0",
            "--floppy_drive_volume_empty=0",
            *extra,
        ]
        return launch(cmd, dry_run=args.dry_run)

    if t in ("msx2", "msx2_24"):
        emu = emu_mod.find_openmsx()
        if not emu:
            sys.exit("openmsx not found")
        if args.ide:
            if args.file:
                ap.error(f"{t} --ide does not accept a file argument (open files inside the IDE)")
            dsk = BUILD / "msx2" / "pasta84-msx2.dsk"
            if not dsk.is_file():
                sys.exit(f"Missing {dsk}; run `make msx2-pkg` and `python3 tools/run_msx2.py --make-hd {dsk}` first.")
            cmd = [emu, "-machine", "Boosted_MSXturboR_with_IDE", "-hda", str(dsk), *extra]
        else:
            if not args.file:
                ap.error(f"{t} requires a file or --ide")
            dos_dir = emu_mod.find_msxdos2(False)
            if not dos_dir:
                sys.exit("MSX-DOS 2 files (MSXDOS2.SYS, COMMAND2.COM) not found; set MSXDOS2_DIR")
            src = Path(args.file)
            run_dir = BUILD / f"{t}-run"
            if src.suffix.lower() == ".com":
                if len(src.stem) > 8:
                    sys.exit(f"Prebuilt MSX-DOS .COM stem exceeds 8 characters: {src.name}")
                short = src.stem.upper()
            else:
                short = msx_short_stem(src.stem)
            com = run_dir / (short + ".COM")
            if not args.no_build:
                stale_bin = com.with_suffix(".BIN")
                if stale_bin.exists():
                    stale_bin.unlink()
                compile_source(t, src, com)
            elif not com.is_file():
                sys.exit(f"Missing {com}")
            for sysfile in ("MSXDOS2.SYS", "COMMAND2.COM"):
                shutil.copy2(Path(dos_dir) / sysfile, run_dir / sysfile)
            (run_dir / "AUTOEXEC.BAT").write_text(f"{com.stem}\r\n", encoding="ascii")
            cmd = [emu, "-machine", "Boosted_MSX2_EN", "-ext", "msxdos2", "-diska", str(run_dir), *extra]
        return launch(cmd, dry_run=args.dry_run)

    ap.error(f"unsupported target: {t}")
    return 1


if __name__ == "__main__":
    raise SystemExit(main())
