#!/usr/bin/env python3
"""Extract top-level library documentation from lib/*.ir4 into docs/lib.md."""

from pathlib import Path
import re

ROOT = Path(__file__).resolve().parent.parent
LIB_DIR = ROOT / "lib"
DOCS_DIR = ROOT / "docs" / "lib"
OUT_PATH = DOCS_DIR / "README.md"


PLATFORMS = sorted(
    d.name for d in LIB_DIR.iterdir() if d.is_dir() and not d.name.startswith(".")
)

SYSTEM_MODS = {
    "file", "fp32", "heap", "i32", "memory",
    "stdio", "string", "sysexec", "system", "terminal",
}
HAL_MODS = {
    "graphics", "joystick", "mouse", "sound", "sprite", "tile",
}

MOD_PREFIX = r"(?:(?:default|@\S+)\s+)*"
FN_RE = re.compile(rf"^({MOD_PREFIX})fn\s+(\S+)\s*\(([^)]*)\)")
CODE_RE = re.compile(rf"^{MOD_PREFIX}code\s+\S+\s+(\S+)\s*\(([^)]*)\)")
ANN_LINE_RE = re.compile(r"^(?:@\S+)(?:\s+@\S+)*$")
EXTERN_RE = re.compile(r"^extern\s+(\S+)\s+(\S+)\s*\(([^)]*)\)")
CONST_RE = re.compile(r"^(?:default\s+)?const\s+(\S+)\s+\S+(:\S+)")


def parse_lib(path: Path):
    lines = path.read_text(encoding="utf-8").splitlines()
    header = []
    i = 0
    while i < len(lines) and lines[i].startswith("\\") and not lines[i].startswith("\\\\"):
        raw = lines[i][2:] if lines[i].startswith("\\ ") else lines[i][1:]
        header.append(raw.rstrip())
        i += 1

    entries = []
    pending = []
    for line in lines[i:]:
        stripped = line.strip()
        if stripped.startswith("\\\\"):
            continue
        if stripped.startswith("\\"):
            pending.append(stripped[1:].strip())
            continue
        m = FN_RE.match(stripped)
        if m:
            name, sig = m.group(2), m.group(3).strip()
            if not name.startswith("__"):
                doc = " ".join(pending)
                sig_str = f"**{name}** ( {sig} )" if sig else f"**{name}** ( )"
                entries.append((name, sig_str, doc))
            pending = []
            continue
        m = CODE_RE.match(stripped)
        if m:
            name, sig = m.group(1), m.group(2).strip()
            if not name.startswith("__"):
                doc = " ".join(pending)
                doc = re.sub(rf"^{re.escape(name)}\s*\([^)]*\)\s*", "", doc)
                sig_str = f"**{name}** ( {sig} )" if sig else f"**{name}** ( )"
                entries.append((name, sig_str, doc))
            pending = []
            continue
        m = EXTERN_RE.match(stripped)
        if m:
            name, addr, sig = m.group(1), m.group(2), m.group(3).strip()
            if not name.startswith("__"):
                doc = " ".join(pending)
                if not doc:
                    doc = f"Address `{addr}`"
                sig_str = f"**{name}** ( {sig} )" if sig else f"**{name}** ( )"
                entries.append((name, sig_str, doc))
            pending = []
            continue
        m = CONST_RE.match(stripped)
        if m:
            name, ty = m.group(1), m.group(2)
            if not name.startswith("__"):
                doc = " ".join(pending)
                sig_str = f"**{name}** ( -> {ty} )"
                entries.append((name, sig_str, doc))
            pending = []
            continue
        if stripped == "":
            pending = []
        elif ANN_LINE_RE.match(stripped):
            continue
        elif not stripped.startswith(("var ", "data ", "require ", "fwd ")):
            pending = []
    return header, entries


def strip_mod_prefix(line: str, name: str, plat: str = "") -> str:
    prefixes = [f"lib/{name} - ", f"{name} - "]
    if plat:
        prefixes = [f"lib/{plat}/{name} - ", f"{plat}/{name} - "] + prefixes
    for pfx in prefixes:
        if line.startswith(pfx):
            return line[len(pfx):]
    return line


def collect_platform_notes(mod_name: str):
    headers: list[tuple[str, list[str]]] = []
    notes: dict[str, list[tuple[str, str]]] = {}
    for plat in PLATFORMS:
        p = LIB_DIR / plat / mod_name
        if not p.exists():
            continue
        hdr, entries = parse_lib(p)
        if hdr:
            full_hdr = [strip_mod_prefix(h, mod_name, plat) for h in hdr]
            while full_hdr and not full_hdr[0]:
                full_hdr.pop(0)
            while full_hdr and not full_hdr[-1]:
                full_hdr.pop()
            if full_hdr:
                headers.append((plat, full_hdr))
        for name, _, doc in entries:
            if doc:
                notes.setdefault(name, []).append((plat, doc))
    return headers, notes


def main():
    files = sorted(
        (p for p in LIB_DIR.glob("*.ir4") if not p.name.startswith("_")),
        key=lambda p: p.stem.lower(),
    )

    index_out = [
        "# IR4(th) Companion Library",
        "",
        "> Generated from `lib/*.ir4` by `tools/gen_lib_docs.py`.",
        "",
        "## Naming Convention",
        "",
        "- **Public words & scalar constants:** Lowercase without underscores (`typeiw`, `sprmaxw`, `fsopen`).",
        "- **Enum / option constants:** `<group>_<value>` in lowercase (`fsmode_read`, `fsmode_write`).",
        "- **Internal library symbols:** Prefixed with `__` (`__gfx_w`, `__c64_modes`, `__heap_ptr`).",
        "- **Frontend symbols:** Language frontends targeting IR4(th) are expected to mangle or prefix user-defined names to avoid colliding with built-in keywords, companion library words, or `__` internals.",
        "",
    ]

    parsed = [(p, *parse_lib(p)) for p in files]
    DOCS_DIR.mkdir(parents=True, exist_ok=True)
    expected_docs = {p.stem for p in files} | {"README"}
    for stale in DOCS_DIR.glob("*.md"):
        if stale.stem not in expected_docs:
            stale.unlink()

    sys_links = []
    hal_links = []
    util_links = []

    for p, header, entries in parsed:
        mod_stem = p.stem
        summary = strip_mod_prefix(header[0], p.name) if header else ""
        link = f"- [{mod_stem}]({mod_stem}.md) — {summary}"
        if mod_stem in SYSTEM_MODS:
            sys_links.append(link)
        elif mod_stem in HAL_MODS:
            hal_links.append(link)
        else:
            util_links.append(link)

        mod_out = [
            f"# {mod_stem}",
            "",
            f"[← Library Index](README.md) · Source: [lib/{p.name}](../../lib/{p.name})",
            "",
        ]
        body_hdr = [strip_mod_prefix(h, p.name) for h in header]
        if body_hdr:
            mod_out.extend(body_hdr)
            mod_out.append("")
        plat_headers, plat_notes = collect_platform_notes(p.name)
        mod_out.append("## Functions")
        mod_out.append("")
        for name, sig_md, doc in sorted(entries, key=lambda e: e[0].lower()):
            pnotes = plat_notes.get(name, [])
            if doc and len(sig_md) + len(doc) <= 88:
                mod_out.append(f"- {sig_md} — {doc}")
            else:
                mod_out.append(f"- {sig_md}")
                if doc:
                    mod_out.append("")
                    mod_out.append(f"  {doc}")
            for plat, pdoc in pnotes:
                mod_out.append(f"  - *{plat}:* {pdoc}")
            if not (doc and len(sig_md) + len(doc) <= 88 and not pnotes):
                mod_out.append("")
        if plat_headers:
            if mod_out and mod_out[-1] != "":
                mod_out.append("")
            mod_out.append("## Platform Specifics")
            mod_out.append("")
            for plat, phdr in plat_headers:
                mod_out.append(f"### {plat}")
                mod_out.append("")
                mod_out.extend(phdr)
                mod_out.append("")
        if mod_out and mod_out[-1] != "":
            mod_out.append("")
        (DOCS_DIR / f"{mod_stem}.md").write_text("\n".join(mod_out), encoding="utf-8")

    for heading, links in (
        ("System & Core Runtime", sys_links),
        ("Optional HAL", hal_links),
        ("Utilities (Pure IR4th)", util_links),
    ):
        if links:
            index_out.append(f"## {heading}")
            index_out.append("")
            index_out.extend(links)
            index_out.append("")
    if index_out and index_out[-1] == "":
        index_out.pop()

    top_names = {p.name for p in files}
    native_mods: list[tuple[str, Path, list[str], list[tuple[str, str, str]]]] = []
    for plat in PLATFORMS:
        plat_dir = LIB_DIR / plat
        for p in sorted(plat_dir.glob("*.ir4"), key=lambda x: x.stem.lower()):
            if p.name in top_names:
                continue
            hdr, ents = parse_lib(p)
            if not ents:
                continue
            native_mods.append((plat, p, hdr, ents))

    if native_mods:
        index_out.append("")
        index_out.append("## Platform-Native APIs")
        index_out.append("")
        expected_by_plat: dict[str, set[str]] = {}
        for plat, p, hdr, ents in native_mods:
            mod_stem = p.stem
            expected_by_plat.setdefault(plat, set()).add(mod_stem)
            summary = strip_mod_prefix(hdr[0], p.name, plat) if hdr else ""
            index_out.append(
                f"- [{plat}/{mod_stem}]({plat}/{mod_stem}.md) — {summary}"
            )
            ldir = DOCS_DIR / plat
            ldir.mkdir(parents=True, exist_ok=True)
            mod_out = [
                f"# {plat}/{mod_stem}",
                "",
                f"[← Library Index](../README.md) · [Target Overview](../../target/{plat}/README.md) · Source: [lib/{plat}/{p.name}](../../../lib/{plat}/{p.name})",
                "",
                f"Include with `require \"{plat}/{p.name}\"`.",
                "",
            ]
            body_hdr = [strip_mod_prefix(h, p.name, plat) for h in hdr]
            if body_hdr:
                mod_out.extend(body_hdr)
                mod_out.append("")
            mod_out.append("## Bindings")
            mod_out.append("")
            for name, sig_md, doc in sorted(ents, key=lambda e: e[0].lower()):
                if doc and len(sig_md) + len(doc) <= 88:
                    mod_out.append(f"- {sig_md} — {doc}")
                else:
                    mod_out.append(f"- {sig_md}")
                    if doc:
                        mod_out.append("")
                        mod_out.append(f"  {doc}")
            if mod_out and mod_out[-1] != "":
                mod_out.append("")
            (ldir / f"{mod_stem}.md").write_text("\n".join(mod_out), encoding="utf-8")
        for plat, expected in expected_by_plat.items():
            for stale in (DOCS_DIR / plat).glob("*.md"):
                if stale.stem not in expected:
                    stale.unlink()

    index_out.append("")
    OUT_PATH.write_text("\n".join(index_out), encoding="utf-8")
    print(f"Wrote {DOCS_DIR.relative_to(ROOT)}/*.md ({len(parsed)} modules) + {len(native_mods)} platform-native modules")


if __name__ == "__main__":
    main()
