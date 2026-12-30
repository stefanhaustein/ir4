#!/usr/bin/env python3
"""Build, stage, and publish self-hosted PASTA/80 & IR4(th) packages to GitHub Releases.

By default, builds all 6 retro targets (agon, amiga, atari, msx2, x16gs, zxnext)
and publishes their build/pasta84-<target>.zip archives to the rolling `preview`
prerelease using `gh release`.

Examples:
  python3 tools/publish_pkgs.py --dry-run            # build all 6 zips, print gh commands
  python3 tools/publish_pkgs.py                      # build & upload all 6 to `preview`
  python3 tools/publish_pkgs.py agon zxnext          # rebuild & update only agon + zxnext
  python3 tools/publish_pkgs.py --tag v0.1.0         # publish a versioned release
"""

from __future__ import annotations

import argparse
import datetime
import os
import shlex
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BUILD = ROOT / "build"

ALL_TARGETS = ("agon", "amiga", "atari", "msx2", "x16gs", "zxnext")

TARGET_META = {
    "agon": ("Agon Light / Console8", "MOS + `$B0000` MOSlet", "docs/frontend/pasta80/agon.md"),
    "amiga": ("Amiga 1200 / Workbench", "68EC020+, >= 2 MB RAM", "docs/frontend/pasta80/amiga.md"),
    "atari": ("Atari TT / Falcon", "68030+, >= 4 MB RAM", "docs/frontend/pasta80/atari.md"),
    "msx2": ("MSX2 / MSX turboR", "MSX-DOS 2, >= 1 MB RAM", "docs/frontend/pasta80/msx2.md"),
    "x16gs": ("Commander X16GS", "W65C816 + SuperRAM", "docs/frontend/pasta80/x16gs.md"),
    "zxnext": ("ZX Spectrum Next", "2 MB RAM (NextZXOS)", "docs/frontend/pasta80/zxnext.md"),
}


def run_checked(cmd: list[str], cwd: Path = ROOT, env: dict | None = None, stdin_text: str | None = None) -> None:
    print("+", " ".join(shlex.quote(c) for c in cmd), flush=True)
    r = subprocess.run(cmd, cwd=str(cwd), env=env, input=stdin_text, text=stdin_text is not None)
    if r.returncode != 0:
        sys.exit(r.returncode)


def git_rev(repo_dir: Path) -> str:
    if not (repo_dir / ".git").exists():
        return "unknown"
    r = subprocess.run(["git", "rev-parse", "--short", "HEAD"], cwd=str(repo_dir), capture_output=True, text=True)
    if r.returncode != 0:
        return "unknown"
    sha = r.stdout.strip()
    st = subprocess.run(["git", "status", "--porcelain"], cwd=str(repo_dir), capture_output=True, text=True)
    if st.returncode == 0 and st.stdout.strip():
        sha += "-dirty"
    return sha


def head_is_pushed(repo_dir: Path) -> bool:
    r = subprocess.run(
        ["git", "merge-base", "--is-ancestor", "HEAD", "origin/main"],
        cwd=str(repo_dir),
        capture_output=True,
    )
    return r.returncode == 0


def build_packages(targets: list[str]) -> None:
    env = os.environ.copy()
    agondev_bin = os.path.expanduser("~/opt/agondev/bin")
    if os.path.isdir(agondev_bin):
        env["PATH"] = agondev_bin + os.pathsep + env.get("PATH", "")

    run_checked(["make"], cwd=ROOT, env=env)

    pasta_dir = ROOT / "pasta84"
    pasta_pas = pasta_dir / "pasta80.pas"
    pasta_bin = pasta_dir / "pasta80"
    if pasta_pas.is_file():
        fpc = shutil.which("fpc")
        if fpc:
            run_checked([fpc, "pasta80.pas"], cwd=pasta_dir, env=env)
        elif not pasta_bin.is_file():
            sys.exit(f"Missing {pasta_bin} and fpc not found in PATH")

    for t in targets:
        run_checked(["make", f"{t}-pkg"], cwd=ROOT, env=env)


def build_release_notes(tag: str, targets: list[str], is_prerelease: bool) -> str:
    today = datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%d")
    ir4_rev = git_rev(ROOT)
    pasta_rev = git_rev(ROOT / "pasta84")

    lines = [
        "Self-hosted PASTA/80 Pascal (`pasta80`, `dolce`, `pano`, `tela`, `selftest`) & IR4(th) (`ir4c`) toolchains, libraries, RTL, tests, and examples.",
        "",
        f"- **Updated:** {today} (IR4th `{ir4_rev}`, pasta84 `{pasta_rev}`)",
    ]
    if tag == "preview":
        lines.append("- **Channel:** Rolling preview — assets are refreshed in place from `main`.")
    elif is_prerelease:
        lines.append("- **Channel:** Prerelease snapshot.")

    lines += [
        "",
        "| Target | Package | Requirements | Guide |",
        "| --- | --- | --- | --- |",
    ]
    for t in ALL_TARGETS:
        label, req, doc = TARGET_META[t]
        zip_name = f"pasta84-{t}.zip"
        doc_url = f"https://github.com/stefanhaustein/IR4th/blob/main/{doc}"
        lines.append(f"| {label} | `{zip_name}` | {req} | [{t}.md]({doc_url}) |")

    lines += [
        "",
        "Each archive includes a `README.txt` with installation, launch commands, and editor shortcuts.",
    ]
    return "\n".join(lines) + "\n"


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("targets", nargs="*", choices=ALL_TARGETS, help="Targets to build/upload (default: all 6)")
    ap.add_argument("--tag", default="preview", help="GitHub release tag (default: preview)")
    ap.add_argument("--title", default="", help="GitHub release title")
    ap.add_argument("--prerelease", dest="prerelease", action="store_true", default=None, help="Mark as prerelease")
    ap.add_argument("--no-prerelease", dest="prerelease", action="store_false", help="Mark as full release")
    ap.add_argument("--skip-build", action="store_true", help="Upload existing build/pasta84-<target>.zip files without rebuilding")
    ap.add_argument("--dry-run", action="store_true", help="Build/verify zips and print gh commands without publishing")
    ap.add_argument("--repo", default="", help="GitHub repository override (OWNER/REPO)")
    args = ap.parse_args()

    targets = list(args.targets) if args.targets else list(ALL_TARGETS)
    tag = args.tag
    is_prerelease = (tag == "preview" or "pre" in tag.lower()) if args.prerelease is None else args.prerelease
    title = args.title or (
        "PASTA/80 & IR4(th) Rolling Preview" if tag == "preview" else f"PASTA/80 & IR4(th) {tag}"
    )

    if not args.skip_build:
        build_packages(targets)

    zips: list[Path] = []
    print("\nPackaged archives:")
    for t in targets:
        zp = BUILD / f"pasta84-{t}.zip"
        if not zp.is_file():
            sys.exit(f"Missing package archive: {zp}")
        zips.append(zp)
        print(f"  {zp.name:<22} {zp.stat().st_size:>9,} bytes")

    notes = build_release_notes(tag, targets, is_prerelease)
    repo_flags = ["-R", args.repo] if args.repo else []
    asset_args = [str(z) for z in zips]

    if args.dry_run:
        print(f"\n[dry-run] Tag: {tag} (prerelease={is_prerelease})")
        print(f"[dry-run] Title: {title}")
        print("[dry-run] Release notes:\n" + notes)
        print("[dry-run] Publish commands:")
        print(
            "  If new:     gh release create",
            shlex.quote(tag),
            *(["--prerelease"] if is_prerelease else []),
            "--title",
            shlex.quote(title),
            "--notes-file -",
            *repo_flags,
            *[shlex.quote(a) for a in asset_args],
        )
        print(
            "  If exists:  gh release upload",
            shlex.quote(tag),
            "--clobber",
            *repo_flags,
            *[shlex.quote(a) for a in asset_args],
        )
        print(
            "              gh release edit",
            shlex.quote(tag),
            "--title",
            shlex.quote(title),
            "--notes-file -",
            *(["--prerelease"] if is_prerelease else ["--prerelease=false"]),
            *repo_flags,
        )
        return 0

    if not shutil.which("gh"):
        sys.exit("gh CLI not found in PATH (install GitHub CLI and run `gh auth login`)")

    exists = subprocess.run(
        ["gh", "release", "view", tag, *repo_flags],
        cwd=str(ROOT),
        capture_output=True,
    ).returncode == 0

    if not exists:
        cmd = ["gh", "release", "create", tag, "--title", title, "--notes-file", "-"]
        if is_prerelease:
            cmd.append("--prerelease")
        cmd += repo_flags + asset_args
        run_checked(cmd, cwd=ROOT, stdin_text=notes)
    else:
        if tag == "preview":
            if head_is_pushed(ROOT):
                run_checked(["git", "push", "-f", "origin", f"HEAD:refs/tags/{tag}"], cwd=ROOT)
            else:
                print(
                    "Note: local HEAD is not yet on origin/main; updating assets and notes without moving tag.",
                    file=sys.stderr,
                )
        run_checked(["gh", "release", "upload", tag, "--clobber", *repo_flags, *asset_args], cwd=ROOT)
        edit_cmd = [
            "gh", "release", "edit", tag,
            "--title", title,
            "--notes-file", "-",
            "--prerelease" if is_prerelease else "--prerelease=false",
            *repo_flags,
        ]
        run_checked(edit_cmd, cwd=ROOT, stdin_text=notes)

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
