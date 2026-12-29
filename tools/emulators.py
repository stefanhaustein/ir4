#!/usr/bin/env python3
"""Canonical, machine-independent emulator discovery and capability checks for IR4(th).

Used by tools/run_emu.py, tools/run_x16.py, and pasta84/selftest.py so every
script resolves the same binaries (preferring patched forks over stock installs)
without hardcoding user paths.
"""

from __future__ import annotations

import glob
import os
import shutil
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

ZESARUX_FORK_URL = "https://github.com/stefanhaustein/zesarux"
ZESARUX_FORK_BRANCH = "local-dev"
X16EMU_REPO_URL = "https://github.com/X16Community/x16-emulator"

_ZESARUX_PATCH_MARKER = b"tbblue_extended_key_event"


def _is_exec(path: str | Path | None) -> bool:
    if not path:
        return False
    p = str(path)
    return os.path.isfile(p) and os.access(p, os.X_OK)


def zesarux_is_patched(path: str | Path) -> bool:
    """Return True if *path* includes the local-dev patch marker.

    Checks for ``tbblue_extended_key_event`` (from ``feat-next-ext-keys``),
    which serves as a lightweight marker for the ``local-dev`` branch that
    carries both the NextREG $B0/$B1 extended-key and ESXDOS fixes.
    """
    p = Path(path)
    try:
        data = p.read_bytes()
        if _ZESARUX_PATCH_MARKER in data:
            return True
    except OSError:
        return False
    # Fallback for stripped binaries built inside a source checkout
    for rel in ("machines/tbblue.h", "src/machines/tbblue.h"):
        hdr = p.parent / rel
        try:
            if hdr.is_file() and _ZESARUX_PATCH_MARKER in hdr.read_bytes():
                return True
        except OSError:
            pass
    return False


def find_zesarux(root: str | Path = ROOT) -> tuple[str | None, bool]:
    """Return (path, is_patched) for ZEsarUX.

    Respects ZESARUX_EMU if set. Otherwise searches sibling/conventional build
    directories, PATH, and /Applications, preferring a patched build over a
    stock install.
    """
    env = os.environ.get("ZESARUX_EMU")
    if env:
        if _is_exec(env):
            return env, zesarux_is_patched(env)
        return None, False

    root_p = Path(root).resolve()
    candidates = [
        str(root_p.parent / "zesarux" / "src" / "zesarux"),
        str(root_p.parent / "zesarux" / "zesarux"),
        os.path.expanduser("~/src/zesarux/src/zesarux"),
        os.path.expanduser("~/src/zesarux/zesarux"),
        os.path.expanduser("~/opt/zesarux/zesarux"),
        shutil.which("zesarux"),
        "/Applications/zesarux.app/Contents/MacOS/zesarux",
    ]
    seen = set()
    first_unpatched = None
    for cand in candidates:
        if not cand:
            continue
        real = os.path.realpath(cand)
        if real in seen:
            continue
        seen.add(real)
        if not _is_exec(cand):
            continue
        if zesarux_is_patched(cand):
            return cand, True
        if first_unpatched is None:
            first_unpatched = cand
    return first_unpatched, False


def x16emu_supports_gs(path: str | Path) -> bool:
    """Return True if *path* supports W65C816 / -gs mode."""
    try:
        r = subprocess.run(
            [str(path), "-help"],
            capture_output=True,
            text=True,
            timeout=5,
        )
        out = r.stdout + "\n" + r.stderr
        return "-gs" in out or "-c816" in out
    except (OSError, subprocess.SubprocessError):
        return False


def find_x16emu(root: str | Path = ROOT) -> tuple[str | None, str | None, bool]:
    """Return (emu_path, rom_path, has_gs) for Commander X16 / X16GS.

    Respects X16_EMU / X16_ROM if set. Otherwise scans conventional build
    directories and PATH, preferring a binary with W65C816 (-gs) support.
    """
    root_p = Path(root).resolve()

    env_emu = os.environ.get("X16_EMU")
    if env_emu:
        emu = env_emu if _is_exec(env_emu) else None
        has_gs = x16emu_supports_gs(emu) if emu else False
    else:
        candidates = (
            str(root_p / "x16-emulator" / "build" / "x16emu"),
            str(root_p.parent / "x16-emulator" / "build" / "x16emu"),
            os.path.expanduser("~/src/x16-emulator/build/x16emu"),
            shutil.which("x16emu"),
        )
        seen = set()
        emu = None
        has_gs = False
        first_no_gs = None
        for cand in candidates:
            if not cand:
                continue
            real = os.path.realpath(cand)
            if real in seen:
                continue
            seen.add(real)
            if not _is_exec(cand):
                continue
            if x16emu_supports_gs(cand):
                emu = cand
                has_gs = True
                break
            if first_no_gs is None:
                first_no_gs = cand
        if emu is None:
            emu = first_no_gs

    rom = os.environ.get("X16_ROM")
    if rom:
        rom = rom if os.path.isfile(rom) else None
    else:
        rom_cands = []
        if emu:
            rom_cands.append(str(Path(emu).parent / "rom.bin"))
        rom_cands.append(os.path.expanduser("~/opt/x16emu_macos_m1-r49/rom.bin"))
        rom_cands.extend(sorted(glob.glob(os.path.expanduser("~/opt/x16emu*/rom.bin"))))
        for cand in rom_cands:
            if cand and os.path.isfile(cand):
                rom = cand
                break

    return emu, rom, has_gs


def find_agon_emu() -> tuple[str | None, str | None, str | None]:
    """Return (emu_path, mos_path, vdp_path) for fab-agon-emulator."""
    env = os.environ.get("AGON_EMU")
    emu = None
    if env:
        emu = env if _is_exec(env) else None
    else:
        for cand in (
            os.path.expanduser("~/opt/fab-agon-emulator/fab-agon-emulator"),
            shutil.which("fab-agon-emulator"),
        ):
            if _is_exec(cand):
                emu = cand
                break

    mos = None
    vdp = None
    if emu:
        fw_dir = Path(os.path.realpath(emu)).parent / "firmware"
        m = fw_dir / "mos_platform.bin"
        if m.is_file():
            mos = str(m)
        for vname in ("vdp_platform.so", "vdp_platform.dylib"):
            v = fw_dir / vname
            if v.is_file():
                vdp = str(v)
                break
    return emu, mos, vdp


def find_openmsx() -> str | None:
    for cand in (
        os.environ.get("OPENMSX"),
        shutil.which("openmsx"),
        "/opt/homebrew/bin/openmsx",
        "/Applications/openMSX.app/Contents/MacOS/openmsx",
    ):
        if _is_exec(cand):
            return cand
    return None


def find_msxdos2(turbor: bool = False) -> str | None:
    if turbor:
        cands = (
            os.environ.get("MSXDOS2_TURBOR_DIR"),
            os.path.expanduser("~/.openMSX/share/msxdos244"),
            os.path.expanduser("~/opt/msxdos244"),
        )
    else:
        cands = (
            os.environ.get("MSXDOS2_DIR"),
            os.path.expanduser("~/.openMSX/share/msxdos2"),
            os.path.expanduser("~/opt/msxdos2"),
        )
    for d in cands:
        if (
            d
            and os.path.isfile(os.path.join(d, "MSXDOS2.SYS"))
            and os.path.isfile(os.path.join(d, "COMMAND2.COM"))
        ):
            return d
    return None


def find_js_runner() -> list[str] | None:
    node = shutil.which("node")
    if node:
        return [node]
    jsc = "/System/Library/Frameworks/JavaScriptCore.framework/Versions/A/Helpers/jsc"
    if _is_exec(jsc):
        return [jsc]
    return None


def find_tool(env_var: str, name: str, extra: tuple[str, ...] = ()) -> str | None:
    env = os.environ.get(env_var)
    if env:
        return env if _is_exec(env) else None
    w = shutil.which(name)
    if w:
        return w
    for cand in extra:
        expanded = os.path.expanduser(cand)
        if _is_exec(expanded):
            return expanded
    return None


def doctor_rows(root: str | Path = ROOT) -> list[tuple[str, str, str]]:
    """Return [(target_label, status, detail), ...] for all supported emulators."""
    rows = []

    z_path, z_patched = find_zesarux(root)
    if not z_path:
        rows.append((
            "zxnext / spectrum / zx81",
            "MISSING",
            f"zesarux not found (build {ZESARUX_FORK_URL} branch {ZESARUX_FORK_BRANCH})",
        ))
    elif not z_patched:
        rows.append((
            "zxnext / spectrum / zx81",
            "UNPATCHED",
            f"{z_path} (missing NextREG $B0/$B1 & ESXDOS patches; build {ZESARUX_FORK_URL} branch {ZESARUX_FORK_BRANCH})",
        ))
    else:
        rows.append(("zxnext / spectrum / zx81", "OK (patched)", z_path))

    x_emu, x_rom, x_gs = find_x16emu(root)
    if not x_emu:
        rows.append(("x16gs / x16", "MISSING", f"x16emu not found (build {X16EMU_REPO_URL} master)"))
    elif not x_rom:
        rows.append(("x16gs / x16", "NO ROM", f"{x_emu} (set X16_ROM to rom.bin)"))
    elif not x_gs:
        rows.append((
            "x16gs / x16",
            "NO -gs",
            f"{x_emu} (missing W65C816 -gs; build {X16EMU_REPO_URL} master)",
        ))
    else:
        rows.append(("x16gs / x16", "OK (-gs)", f"{x_emu} + {x_rom}"))

    a_emu, a_mos, a_vdp = find_agon_emu()
    if not a_emu:
        rows.append(("agon", "MISSING", "fab-agon-emulator not found (set AGON_EMU)"))
    elif not (a_mos and a_vdp):
        rows.append(("agon", "NO FW", f"{a_emu} (firmware/mos_platform.bin or vdp_platform.so missing)"))
    else:
        rows.append(("agon", "OK", a_emu))

    msx_emu = find_openmsx()
    msx_dos = find_msxdos2(False)
    msx_tr = find_msxdos2(True)
    if not msx_emu:
        rows.append(("msx2", "MISSING", "openmsx not found"))
    elif not msx_dos:
        rows.append(("msx2", "NO DOS", f"{msx_emu} (set MSXDOS2_DIR with MSXDOS2.SYS + COMMAND2.COM)"))
    else:
        extra = f", turboR={msx_tr}" if msx_tr else ""
        rows.append(("msx2", "OK", f"{msx_emu} (dos={msx_dos}{extra})"))

    for label, env_var, exe in (
        ("amiga", "FS_UAE", "fs-uae"),
        ("atari", "HATARI", "hatari"),
        ("c64", "X64SC", "x64sc"),
        ("cpm", "TNYLPO", "tnylpo"),
        ("sim65", "SIM65", "sim65"),
        ("rv32", "QEMU_RV32", "qemu-system-riscv32"),
        ("m68k", "QEMU_M68K", "qemu-system-m68k"),
    ):
        p = find_tool(env_var, exe)
        rows.append((label, "OK" if p else "MISSING", p or f"{exe} not in PATH"))

    js = find_js_runner()
    rows.append(("web", "OK" if js else "MISSING", js[0] if js else "node / jsc not found"))
    return rows


def print_doctor(root: str | Path = ROOT) -> int:
    rows = doctor_rows(root)
    w0 = max(len(r[0]) for r in rows)
    w1 = max(len(r[1]) for r in rows)
    bad = 0
    for target, status, detail in rows:
        print(f"{target:<{w0}}  {status:<{w1}}  {detail}")
        if not status.startswith("OK"):
            bad += 1
    return 1 if bad else 0


if __name__ == "__main__":
    raise SystemExit(print_doctor())
