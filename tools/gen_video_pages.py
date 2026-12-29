#!/usr/bin/env python3
"""Generate per-demo YouTube embed pages from docs/videos/videos.ini."""

from __future__ import annotations

import argparse
import configparser
import html
import re
import sys
from pathlib import Path
from urllib.parse import parse_qs, urlparse

ROOT = Path(__file__).resolve().parent.parent
VIDEOS_DIR = ROOT / "docs" / "videos"
INI_PATH = VIDEOS_DIR / "videos.ini"
GITHUB_BLOB_BASE = "https://github.com/stefanhaustein/IR4th/blob/main/"
PASTA84_BLOB_BASE = "https://github.com/stefanhaustein/pasta84/blob/pasta84/"
HOME_DEMOS_URL = "https://github.com/stefanhaustein/IR4th#demos-videos-and-screenshots"

META_KEYS = {"title", "description", "source", "web", "web_embed"}
VIDEO_ID_RE = re.compile(r"^[A-Za-z0-9_-]{11}$")
DURATION_RE = re.compile(r"^(?:(\d+)h)?(?:(\d+)m)?(?:(\d+)s?)?$")


def parse_start_seconds(raw: str) -> int | None:
    raw = raw.strip()
    if not raw:
        return None
    if raw.isdigit():
        return int(raw)
    m = DURATION_RE.match(raw)
    if not m or not any(m.groups()):
        return None
    hours = int(m.group(1) or 0)
    minutes = int(m.group(2) or 0)
    seconds = int(m.group(3) or 0)
    total = hours * 3600 + minutes * 60 + seconds
    return total if total > 0 else None


def parse_youtube_url(url: str) -> tuple[str, int | None]:
    url = url.strip()
    if VIDEO_ID_RE.match(url):
        return url, None

    parsed = urlparse(url)
    host = parsed.netloc.lower()
    if host.startswith("www."):
        host = host[4:]
    if host.startswith("m."):
        host = host[2:]

    qs = parse_qs(parsed.query)
    start = None
    for key in ("t", "start"):
        if key in qs and qs[key]:
            start = parse_start_seconds(qs[key][0])
            if start is not None:
                break

    vid = None
    parts = [p for p in parsed.path.split("/") if p]
    if host == "youtu.be" and parts:
        vid = parts[0]
    elif host == "youtube.com":
        if parsed.path == "/watch" and "v" in qs and qs["v"]:
            vid = qs["v"][0]
        elif len(parts) >= 2 and parts[0] in ("embed", "shorts", "live", "v"):
            vid = parts[1]

    if not vid or not VIDEO_ID_RE.match(vid):
        raise ValueError(f"Could not extract YouTube video ID from: {url}")

    return vid, start


def parse_video_entry(raw: str) -> tuple[str, int | None, str]:
    if "|" in raw:
        url_part, note_part = raw.split("|", 1)
        note = note_part.strip()
    else:
        url_part, note = raw, ""
    vid, start = parse_youtube_url(url_part)
    return vid, start, note


def load_demos(ini_path: Path) -> list[dict]:
    parser = configparser.ConfigParser(interpolation=None)
    parser.optionxform = str  # preserve platform name casing
    with ini_path.open(encoding="utf-8") as f:
        parser.read_file(f)

    demos = []
    for slug in parser.sections():
        section = parser[slug]
        title = section.get("title", slug).strip()
        description = section.get("description", "").strip()
        source = section.get("source", "").strip()
        web = section.get("web", "").strip()
        web_embed = section.get("web_embed", "").strip()

        videos = []
        for key, value in section.items():
            if key in META_KEYS:
                continue
            vid, start, note = parse_video_entry(value)
            videos.append(
                {
                    "platform": key.strip(),
                    "id": vid,
                    "start": start,
                    "note": note,
                }
            )

        demos.append(
            {
                "slug": slug,
                "title": title,
                "description": description,
                "source": source,
                "web": web,
                "web_embed": web_embed,
                "videos": videos,
            }
        )
    return demos


def render_demo_page(demo: dict, all_demos: list[dict]) -> str:
    esc = html.escape
    slug = demo["slug"]
    title = demo["title"]

    nav_items = [f'<a href="{esc(HOME_DEMOS_URL)}">IR4(th)</a>']
    for other in all_demos:
        label = esc(other["title"].split(" (", 1)[0])
        if other["slug"] == slug:
            nav_items.append(f"<strong>{label}</strong>")
        else:
            nav_items.append(f'<a href="{esc(other["slug"])}.html">{label}</a>')
    nav_html = " | ".join(nav_items)

    meta_links = []
    if demo["web"] and not demo["web_embed"]:
        meta_links.append(f'<a href="{esc(demo["web"])}">Try Live in Browser</a>')
    if demo["source"]:
        src_rel = demo["source"].lstrip("/")
        if src_rel.startswith("pasta84/"):
            src_url = PASTA84_BLOB_BASE + src_rel[len("pasta84/"):]
        else:
            src_url = GITHUB_BLOB_BASE + src_rel
        meta_links.append(
            f'Source: <a href="{esc(src_url)}"><code>{esc(demo["source"])}</code></a>'
        )
    meta_html = ""
    if meta_links:
        meta_html = f'  <p>{" · ".join(meta_links)}</p>\n'

    desc_html = ""
    if demo["description"]:
        desc_html = f"  <p>{esc(demo['description'])}</p>\n"

    cards = []
    if demo["web_embed"]:
        web_url = demo["web_embed"]
        sep = "&" if "?" in web_url else "?"
        web_embed_url = f"{web_url}{sep}embed"
        web_title = esc(f"Web VM — {title}")
        cards.append(
            f'    <div class="video-card" data-kind="web" data-src="{esc(web_embed_url)}">\n'
            f"      <h3>Web VM (live)</h3>\n"
            f'      <button type="button" class="yt-facade web-facade" aria-label="Run {web_title}">\n'
            f'        <span class="yt-play" aria-hidden="true"></span>\n'
            f'        <span class="web-facade-label">Run live in browser (IR4th Web VM)</span>\n'
            f"      </button>\n"
            f"    </div>"
        )
    for v in demo["videos"]:
        thumb_url = f"https://i.ytimg.com/vi/{v['id']}/hqdefault.jpg"
        start_attr = f' data-start="{v["start"]}"' if v["start"] is not None else ""

        heading = esc(v["platform"])
        if v["note"]:
            heading += f" ({esc(v['note'])})"
        iframe_title = esc(f"{v['platform']} — {title}")
        cards.append(
            f'    <div class="video-card" data-kind="yt" data-yt="{esc(v["id"])}"{start_attr}>\n'
            f"      <h3>{heading}</h3>\n"
            f'      <button type="button" class="yt-facade" aria-label="Play {iframe_title}">\n'
            f'        <img src="{esc(thumb_url)}" alt="{iframe_title}" loading="lazy">\n'
            f'        <span class="yt-play" aria-hidden="true"></span>\n'
            f"      </button>\n"
            f"    </div>"
        )

    grid_html = "\n".join(cards)
    controls_html = ""
    if len(cards) > 1:
        controls_html = (
            '  <p class="video-controls">'
            '<button type="button" id="play-all" class="play-all">Play all (muted)</button>'
            '<button type="button" id="restart-all" class="play-all">Restart all</button>'
            "</p>\n"
        )

    return (
        f"<!DOCTYPE html>\n"
        f"<!-- Generated from docs/videos/videos.ini by tools/gen_video_pages.py -->\n"
        f'<html lang="en">\n'
        f"<head>\n"
        f'  <meta charset="utf-8">\n'
        f'  <meta name="viewport" content="width=device-width, initial-scale=1">\n'
        f"  <title>IR4(th) — {esc(title)}</title>\n"
        f'  <link rel="stylesheet" href="../style.css">\n'
        f"</head>\n"
        f'<body class="wide">\n'
        f"  <p>{nav_html}</p>\n"
        f"  <h1>{esc(title)}</h1>\n"
        f'  <div class="video-grid">\n'
        f"{grid_html}\n"
        f"  </div>\n"
        f"{controls_html}"
        f"{desc_html}"
        f"{meta_html}"
        f'  <script src="player.js"></script>\n'
        f"</body>\n"
        f"</html>\n"
    )


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument(
        "--check",
        action="store_true",
        help="Verify generated pages are up to date without writing files.",
    )
    args = ap.parse_args()

    demos = load_demos(INI_PATH)
    changed = []

    for demo in demos:
        out_path = VIDEOS_DIR / f"{demo['slug']}.html"
        content = render_demo_page(demo, demos)
        if not out_path.exists() or out_path.read_text(encoding="utf-8") != content:
            changed.append(out_path)
            if not args.check:
                out_path.write_text(content, encoding="utf-8")

    if args.check:
        if changed:
            for p in changed:
                print(f"OUT OF DATE: {p.relative_to(ROOT)}", file=sys.stderr)
            return 1
        print(f"OK: {len(demos)} video pages up to date.")
        return 0

    print(f"Generated {len(demos)} video pages ({len(changed)} file(s) updated).")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
