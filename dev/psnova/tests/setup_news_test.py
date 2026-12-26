"""setup_news_test.py <work folder> [<an earlier release's folder>]

Checks the patch notes with pictures: packing (setup_news.pack), reading, unpacking only what belongs there, and the whole way
of an update's notes: publish_update_feed.py signs them into a feed, Setup finds them through the signed manifest over HTTP on
this PC, shows them, and falls back to the plain text when they are missing, changed or not named. With an earlier release's
folder: its Setup must still take a manifest that names patch notes (an entry it does not know). <work folder> is emptied first;
keys, pictures and components are made here. Run with the release's own Python. Prints PASS/FAIL per check; exit 1 on any
failure."""
import functools
import http.server
import json
from pathlib import Path
import shutil
import subprocess
import sys
import threading
import zipfile

REPO = Path(__file__).resolve().parents[3]
RELEASE = REPO / "dev/psnova/release"
work = Path(sys.argv[1]).resolve()
earlier = Path(sys.argv[2]).resolve() if len(sys.argv) > 2 else None
sys.path.insert(0, str(RELEASE))
sys.path.insert(0, str(REPO / "decrypt"))
from PIL import Image  # noqa: E402
import setup as S  # noqa: E402
import setup_news as N  # noqa: E402
import setup_updates as U  # noqa: E402

shutil.rmtree(work, ignore_errors=True)
work.mkdir(parents=True)
fails = 0


def check(ok, what):
    global fails
    print(("PASS  " if ok else "FAIL  ") + what)
    fails += not ok


def fails_with(error, call):
    try:
        call()
    except error as problem:
        return str(problem) or type(problem).__name__
    return None


# 1. pack and read
pictures = work / "pictures"
pictures.mkdir()
Image.new("RGB", (1600, 900), "#334455").save(pictures / "wide.jpg")
Image.new("RGB", (300, 200), "#667788").save(pictures / "small.png")
notes = {"schema": 1, "version": "9.9 Beta", "date": "2026-12-26", "items": [
    {"title": "First  thing", "text": "One.\n\nTwo\nlines.", "picture": "wide.jpg", "crop": [100, 100, 1500, 800]},
    {"title": "Second", "picture": "small.png"}, {"title": "Third", "text": "No picture."}], "fixes": ["A fix.", "Another."]}
(work / "notes.json").write_text(json.dumps(notes), encoding="utf-8")
N.pack(work / "notes.json", pictures, work / "a", work / "a.zip")
news = N.pack(work / "notes.json", pictures, work / "b", work / "b.zip")
check((work / "a.zip").read_bytes() == (work / "b.zip").read_bytes(), "packing the same notes twice gives the same ZIP")
check([i.title for i in news.items] == ["First thing", "Second", "Third"] and news.items[0].text == "One.\n\nTwo lines.", "titles and paragraphs")
check(Image.open(news.items[0].picture).size == (1200, 600) and Image.open(news.items[1].picture).size == (300, 200)
      and news.items[2].picture is None, "a large picture is cropped and made smaller, a small one stays, one can be left out")
check(news.fixes == ["A fix.", "Another."] and news.version == "9.9 Beta", "fixes and version")

# 2. what cannot be read is no news, never an error
for name, text in (("none", None), ("broken", "{"), ("other", '{"schema": 2, "version": "x", "items": [{"title": "a"}]}'), ("empty", '{"schema": 1, "version": "x"}'),
                   ("odd", '{"schema": 1, "version": 3, "items": "no", "fixes": 5}')):
    folder = work / "bad" / name
    folder.mkdir(parents=True)
    if text is not None:
        (folder / N.NOTES).write_text(text, encoding="utf-8")
    check(N.read(folder) is None, f"{name}: no news")
folder = work / "bad" / "names"
folder.mkdir()
(folder / N.NOTES).write_text(json.dumps({"schema": 1, "version": "x", "items": [{"title": "a", "picture": "../../secret.jpg"}, {"title": "b", "picture": "gone.jpg"}, {"text": "no title"}]}), encoding="utf-8")
check([(i.title, i.picture) for i in N.read(folder).items] == [("a", None), ("b", None)], "a picture outside the folder or missing is left out")
plain = N.from_text("1.0", "2026-12-01T10:00:00Z", "Better text.\n- one\n- two")
check((plain.items[0].text, plain.fixes, plain.date) == ("Better text.", ["one", "two"], "2026-12-01"), "plain notes become text and a list")
check(N.from_text("1.0", "", "  ") is None, "empty plain notes are no news")

# 3. a ZIP with something else in it is refused, and leaves nothing behind
for name, members in (("path", {"../x.jpg": b"x"}), ("program", {"news.json": b"{}", "run.exe": b"MZ"}), ("no notes", {"a.jpg": b"x"})):
    bad = work / f"{name}.zip"
    with zipfile.ZipFile(bad, "w") as archive:
        for member, data in members.items():
            archive.writestr(member, data)
    check(fails_with(ValueError, lambda bad=bad: N.unpack(bad, work / "out")) and not (work / "out").exists() and not (work / "out.tmp").exists(), f"refused: {name}")

# 4. the whole way: publish, check, show
tool = RELEASE / "engine/release/publish_update_feed.py"
components = work / "components"
for name in ("engine/runtime/x.c", "loc/build_text.py", "loc/text/messages.json"):
    (components / name).parent.mkdir(parents=True, exist_ok=True)
    (components / name).write_text("new", encoding="utf-8")


def feed_tool(*argv):
    code = f"import sys, runpy; sys.path[:0] = {[str(RELEASE), str(REPO / 'decrypt')]!r}; sys.argv = {[str(tool), *map(str, argv)]!r}; runpy.run_path({str(tool)!r}, run_name='__main__')"
    done = subprocess.run([sys.executable, "-s", "-B", "-c", code], capture_output=True, text=True)
    if done.returncode:
        print(done.stdout, done.stderr)
    return done


def publish(release, *more):
    return feed_tool("publish", "--private", work / "key", "--out", work / "feed", "--release", release, "--version", f"{release}.0", "--notes",
                     "Plain notes.\n- a fix", "--engine-root", components / "engine", "--localization-root", components / "loc", "--components", "engine,text", *more)


feed_tool("keygen", "--private", work / "key", "--public", work / "key.pub")
check(publish(50, "--news", work / "a.zip").returncode == 0, "a feed with patch notes is published")
check("patch notes with pictures" in feed_tool("verify", "--public", work / "key.pub", "--feed", work / "feed").stdout, "and verifies")


class Quiet(http.server.SimpleHTTPRequestHandler):
    asked = []

    def log_message(self, *_):
        Quiet.asked.append(self.path)


server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), functools.partial(Quiet, directory=str(work / "feed")))
threading.Thread(target=server.serve_forever, daemon=True).start()
root = work / "install"
(root / "engine/release").mkdir(parents=True)
(root / "engine/release/update.json").write_text(json.dumps({"enabled": True, "feed_url": f"http://127.0.0.1:{server.server_port}/", "public_key": (work / "key.pub").read_text().strip(),
                                                             "allow_loopback_http": True, "channel": "stable"}), encoding="utf-8")
(root / "engine/release/release.json").write_text('{"release": 7, "version": "7.0"}', encoding="utf-8")
S.ROOT, S.ENGINE, S.DATA = root, root / "engine", root / "NovaData"


def check_now():
    return U.check_for_updates(root, {}, force=True)


check(S.update_news() is None and S.installed_news() is None, "no update and no notes: nothing to show")
check(check_now().get("available", {}).get("release") == 50, "the update is found")
news = S.update_news()
check(news and news.version == "9.9 Beta" and news.items[0].picture.is_file(), "its patch notes come with their pictures")
asked = len(Quiet.asked)
check(S.update_news().items[1].picture and len(Quiet.asked) == asked, "shown again: nothing is downloaded a second time")
check(not list((root / "NovaData/Updates/news").glob("*.zip")), "the ZIP is not kept")

manifest = json.loads((work / "feed/stable/manifest.json").read_text(encoding="utf-8"))
payload = work / "feed/stable/payloads" / manifest["news"]["payload"]
shutil.rmtree(root / "NovaData/Updates/news")
payload.write_bytes(payload.read_bytes()[:-1] + b"!")
news = S.update_news()
check(news and news.items[0].text == "Plain notes." and news.fixes == ["a fix"], "changed on the server: refused, and the plain notes show instead")
check(not list((root / "NovaData/Updates/news").glob("*")), "nothing of it is kept")
payload.unlink()
check(S.update_news().fixes == ["a fix"], "missing on the server: the plain notes")
check(publish(51).returncode == 0 and check_now()["available"]["release"] == 51 and S.update_news().version == "51.0", "an update without pictures: the plain notes")
for entry in ({"payload": "../x.zip"}, {"size": U.MAX_NEWS + 1}, {"sha256": "x"}, {"size": True}):
    check(U.news_entry({"news": {**manifest["news"], **entry}}) is None, f"an entry with {entry} counts as none")
check(U.news_entry({"news": [1]}) is None and U.news_entry({}) is None, "and so does anything else")
U.accept_release(S.DATA, 51)
check(S.update_news() is None, "an update that is installed is no news any more")

# 5. a Setup from before patch notes takes the same manifest
if earlier:
    code = f"""import sys, json; sys.path.insert(0, {str(earlier)!r})
import setup_updates as U
from pathlib import Path
assert not hasattr(U, "news_entry"), "this release already knows patch notes"
config = U.Config(enabled=True, public_key=bytes.fromhex(Path({str(work / 'key.pub')!r}).read_text().strip()))
base = Path({str(work / 'feed/stable')!r})
manifest = U.verify_manifest((base / "manifest.json").read_bytes(), bytes.fromhex((base / "manifest.sig").read_text().strip()), config)
print(manifest["release"], "news" in manifest, U.plan_update(manifest, {{}})["components"])"""
    publish(52, "--news", work / "a.zip")
    done = subprocess.run([sys.executable, "-s", "-B", "-c", code], capture_output=True, text=True)
    check(done.stdout.strip() == "52 True ['engine', 'text']", f"the earlier Setup accepts it ({done.stdout.strip()}{done.stderr.strip()[-300:]})")
server.shutdown()
print("\nsetup_news_test:", "all passed" if not fails else f"{fails} FAILED")
sys.exit(1 if fails else 0)
