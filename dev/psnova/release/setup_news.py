"""What's new: patch notes with pictures, for the setup window.

The notes are a folder: news.json and the pictures it names. One comes with the release (engine\\release\\news). For an update
that is not installed yet, the signed manifest can name a small ZIP of the same kind ("news": payload, size, sha256), so you
can look before you download anything big. An update without one shows the plain text of its manifest.

news.json: {"schema": 1, "version": "0.3.0 Beta", "date": "2026-12-24",
            "items": [{"title": "...", "text": "...", "picture": "coop.jpg"}, ...], "fixes": ["...", ...]}
A picture is optional. In the text, an empty line starts a new paragraph.

Maintainers write it with the pictures' full-size originals and pack it:
  setup_news.py pack <notes.json> <pictures folder> <out folder> [--zip OUT.zip]
There each item may also carry "crop": [left, top, right, bottom], in pixels of its original.
"""

from __future__ import annotations

from dataclasses import dataclass, field
import json
from pathlib import Path
import re
import shutil
import sys
import zipfile

NOTES = "news.json"
PICTURE = re.compile(r"[A-Za-z0-9][A-Za-z0-9_-]{0,60}\.(jpg|png)")
MAX_ITEMS, MAX_FIXES, MAX_PICTURE = 24, 60, 4 * 1024**2
MAX_UNPACKED = 40 * 1024**2
PICTURE_WIDTH = 1200                # enough for the window on a screen at 150%


@dataclass
class Item:
    title: str
    text: str = ""
    picture: Path | None = None


@dataclass
class News:
    version: str
    date: str = ""
    items: list = field(default_factory=list)
    fixes: list = field(default_factory=list)


def line(value, limit) -> str:
    return " ".join(value.split())[:limit] if isinstance(value, str) else ""


def paragraphs(value, limit=2000) -> str:
    if not isinstance(value, str):
        return ""
    return "\n\n".join(" ".join(part.split()) for part in value[:limit].split("\n\n") if part.strip())


def read(folder: Path) -> News | None:
    """The notes in a folder, or None when there are none or they cannot be read. Never raises: they are only news."""
    folder = Path(folder)
    try:
        data = json.loads((folder / NOTES).read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return None
    if not isinstance(data, dict) or data.get("schema") != 1:
        return None
    news = News(line(data.get("version"), 40), line(data.get("date"), 20))
    for raw in data.get("items") if isinstance(data.get("items"), list) else []:
        if not isinstance(raw, dict) or not line(raw.get("title"), 120):
            continue
        name = raw.get("picture")
        picture = folder / name if isinstance(name, str) and PICTURE.fullmatch(name) else None
        news.items.append(Item(line(raw["title"], 120), paragraphs(raw.get("text")), picture if picture and picture.is_file() else None))
    news.fixes = [line(fix, 400) for fix in data.get("fixes") if line(fix, 400)] if isinstance(data.get("fixes"), list) else []
    news.items, news.fixes = news.items[:MAX_ITEMS], news.fixes[:MAX_FIXES]
    return news if news.version and (news.items or news.fixes) else None


def from_text(version: str, date: str, text: str) -> News | None:
    """The plain notes of an update's manifest as News: lines that start with "-" are its list, the rest is text."""
    fixes, rest = [], []
    for raw in text.splitlines():
        if raw.lstrip().startswith(("- ", "* ")):
            fixes.append(raw.lstrip()[2:].strip())
        else:
            rest.append(raw.strip())
    body = paragraphs("\n".join(rest).strip(), 6000)
    items = [Item("What's new", body)] if body else []
    return News(version, date[:10], items, fixes) if items or fixes else None


def unpack(archive_path: Path, destination: Path) -> Path:
    """Unpack a news ZIP (its size and SHA-256 already checked against the signed manifest) into the new folder `destination`.
    Only news.json and the picture names it may use are taken. Raises ValueError or zipfile.BadZipFile."""
    partial = destination.with_name(destination.name + ".tmp")
    shutil.rmtree(partial, ignore_errors=True)
    partial.mkdir(parents=True)
    try:
        with zipfile.ZipFile(archive_path) as archive:
            total = 0
            for member in archive.infolist():
                if member.filename != NOTES and not PICTURE.fullmatch(member.filename):
                    raise ValueError(f"a file that is not allowed: {member.filename!r}")
                total += member.file_size
                if member.file_size > MAX_PICTURE or total > MAX_UNPACKED:
                    raise ValueError("larger than expected")
                with archive.open(member) as source, (partial / member.filename).open("wb") as out:
                    shutil.copyfileobj(source, out)
        if read(partial) is None:
            raise ValueError("no readable notes in it")
        shutil.rmtree(destination, ignore_errors=True)
        partial.replace(destination)
    finally:
        shutil.rmtree(partial, ignore_errors=True)
    return destination


# ---- for maintainers

def pack(notes: Path, pictures: Path, out: Path, archive: Path | None = None) -> News:
    """Write the notes with their pictures cropped and at the window's size into `out`, and into a ZIP for the update feed.
    The ZIP is the same, byte for byte, for the same notes."""
    from PIL import Image
    data = json.loads(notes.read_text(encoding="utf-8"))
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    for item in data["items"]:
        crop, name = item.pop("crop", None), item.get("picture")
        if not name:
            continue
        if not PICTURE.fullmatch(name):
            raise SystemExit(f"picture name not allowed: {name}")
        with Image.open(pictures / name) as image:
            image = image.convert("RGB")
            image = image.crop(crop) if crop else image
            if image.width > PICTURE_WIDTH:
                image = image.resize((PICTURE_WIDTH, round(image.height * PICTURE_WIDTH / image.width)), Image.LANCZOS)
            image.save(out / name, quality=86)
    (out / NOTES).write_text(json.dumps(data, indent=2, ensure_ascii=False) + "\n", encoding="utf-8", newline="\n")
    news = read(out)
    if news is None or len(news.items) != len(data["items"]) or sum(1 for i in news.items if i.picture) != sum(1 for i in data["items"] if i.get("picture")):
        raise SystemExit("the notes do not read back as written")
    if archive:
        archive.parent.mkdir(parents=True, exist_ok=True)
        with zipfile.ZipFile(archive, "w", zipfile.ZIP_STORED) as target:
            for path in sorted(out.iterdir()):
                target.writestr(zipfile.ZipInfo(path.name, (2026, 1, 1, 0, 0, 0)), path.read_bytes())
    return news


def main():
    import argparse
    parser = argparse.ArgumentParser(description="Pack patch notes for the setup window and the update feed")
    commands = parser.add_subparsers(dest="command", required=True)
    p = commands.add_parser("pack")
    p.add_argument("notes", type=Path)
    p.add_argument("pictures", type=Path)
    p.add_argument("out", type=Path)
    p.add_argument("--zip", type=Path)
    args = parser.parse_args()
    news = pack(args.notes, args.pictures, args.out, args.zip)
    size = sum(path.stat().st_size for path in args.out.iterdir())
    print(f"{news.version}: {len(news.items)} items, {sum(1 for i in news.items if i.picture)} pictures, {len(news.fixes)} fixes, {size:,} bytes")


if __name__ == "__main__":
    sys.exit(main())
