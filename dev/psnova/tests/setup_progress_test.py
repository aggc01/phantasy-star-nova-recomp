"""setup_progress_test.py

Checks the percent and the time left of a build in the Setup window (setup_ui.BuildProgress) with a made-up clock: a normal, a
slow and a fast PC, a step that takes far longer than usual, an update that reuses most of a build, one that finds the
game's code in it (setup.shorter_steps), and the code's steps with the English ones beside them (setup.LANES). The window
itself is in setup_window_test.py. No game data. Prints PASS/FAIL per check; exit 1 on any failure."""
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO / "dev/psnova/release"))
sys.path.insert(0, str(REPO / "decrypt"))
import setup as S  # noqa: E402
import setup_ui as UI  # noqa: E402

fails = 0


def check(ok, what):
    global fails
    print(("PASS  " if ok else "FAIL  ") + what)
    fails += not ok


check(set(UI.STEPS) == {"copy", *S.STAGES, "finishing"}, "every stage of setup.py has a name and a size")
check([s for _name, steps in UI.PHASES for s in steps] == list(UI.STEPS), "and is in the window's list, in order")


def play(steps, seconds, told=None):
    """Runs the steps against a made-up clock. Returns [(real share of the time, percent shown,
    real seconds left, seconds left shown)], one a second."""
    now = [0.0]
    bar = UI.BuildProgress(clock=lambda: now[0])
    total, seen = sum(seconds(s) for s in steps), []
    for i, name in enumerate(steps):
        bar.start([name], steps[i + 1:], told)
        end = now[0] + seconds(name)
        while now[0] < end:
            seen.append((100 * now[0] / total, bar.percent(), total - now[0], bar.seconds_left()))
            now[0] += 1
    return seen


def play_lanes(seconds):
    """The same for a whole build whose two lanes run side by side."""
    now = [0.0]
    bar = UI.BuildProgress(clock=lambda: now[0])
    times, at = {}, 0.0                      # {step: (its start, its end)}
    for name in [s for s in S.STAGES if not any(s in lane for lane in S.LANES)]:
        times[name] = at, at + seconds(name)
        at = times[name][1]
    ends = []
    for lane in S.LANES:
        t = at
        for name in lane:
            times[name] = t, t + seconds(name)
            t = times[name][1]
        ends.append(t)
    times["finishing"] = max(ends), max(ends) + seconds("finishing")
    total, seen, last = times["finishing"][1], [], None
    while now[0] < total:
        running = [s for s, (a, b) in times.items() if a <= now[0] < b]
        if running != last:
            bar.start(running, [s for s, (a, _b) in times.items() if a > now[0]], None, True)
            last = running
        seen.append((100 * now[0] / total, bar.percent(), total - now[0], bar.seconds_left()))
        now[0] += 1
    return seen


whole = [*S.STAGES, "finishing"]
usual = lambda s: UI.STEPS[s][1]  # noqa: E731
beside = lambda s: UI.BESIDE.get(s, usual(s))  # noqa: E731
for what, seconds, limit in (("the usual PC", usual, 5), ("a PC three times slower", lambda s: 3 * usual(s), 15),
                             ("a PC twice as fast", lambda s: usual(s) / 2, 15),
                             ("one step ten times slower", lambda s: usual(s) * (10 if s == "recompile" else 1), 100)):
    seen = play(whole, seconds)
    shown = [s[1] for s in seen]
    off = max(abs(s[0] - s[1]) for s in seen)
    check(shown == sorted(shown) and shown[0] < 1 and 90 < shown[-1] <= 99 and off <= limit,
          f"{what}: never goes back, ends at {shown[-1]:.0f}%, at most {off:.0f} points from the real share")
for what, seconds, limit in (("the usual PC", beside, 10), ("a PC three times slower", lambda s: 3 * beside(s), 15), ("a PC twice as fast", lambda s: beside(s) / 2, 15),
                             ("one whose movies take twice as long", lambda s: beside(s) * (2 if s == "english-movies" else 1), 40)):
    seen = play_lanes(seconds)
    shown, minutes = [s[1] for s in seen], sum(1 for _ in seen) / 60
    off, late = max(abs(s[0] - s[1]) for s in seen), max(abs(s[3] - s[2]) for s in seen if s[0] > 40) / 60
    check(shown == sorted(shown) and shown[0] < 1 and 90 < shown[-1] <= 99 and off <= limit,
          f"side by side, {what} ({minutes:.0f} minutes): never goes back, ends at {shown[-1]:.0f}%, at most {off:.0f} points from the real share, {late:.1f} minutes from the time left")
update = play(["copy", "english-text", "finishing"], usual)
check(max(abs(s[0] - s[1]) for s in update) <= 8, "an update that reuses most of a build fills the whole bar too")

short = {**S.KEPT_SECONDS, "copy": 60}
for what, times in (("an update that finds the game's code in the earlier build", 1), ("    on a PC three times slower", 3)):
    seen = play(["copy", "import", "analyze", "recompile", "build", "finishing"], lambda s: times * short.get(s, usual(s)), S.KEPT_SECONDS)
    share, left = max(abs(s[0] - s[1]) for s in seen), max(s[3] for s in seen)
    check(share <= 35 and left < 900 * times, f"{what}: at most {share:.0f} points from the real share, never says more than {left / 60:.0f} minutes")

# the time left: real steps (12-30, 9 minutes, one after another; the seconds of each), then the same on slower and faster PCs
real = dict(zip(whole, (3, 20, 1, 1, 80, 44, 146, 58, 170, 20)))
for times, first, later in ((1, 0.12, 0.12), (3, 0.7, 0.15), (0.5, 1.1, 0.15)):
    seen = play(whole, lambda s: real[s] * times)
    long = [(done, abs(shown - left) / left) for done, _, left, shown in seen if left > 180 * times]
    worst, after = max(o for _, o in long), max(o for done, o in long if done > 32)
    check(worst <= first and after <= later, f"time left, {9 * times:.0f} minutes in all: at most {100 * worst:.0f}% off, "
          f"{100 * after:.0f}% after the first third")
words = UI.BuildProgress()
words.start(["copy"], [])
check(words.time_left().startswith("usually about "), f"before this PC's pace is known: {words.time_left()}")
words.measured = lambda: True
for seconds, text in ((20, "less than a minute left"), (61, "about 1 min left"), (570, "about 10 min left"), (1980, "about 35 min left"),
                      (3600, "about 1 h left"), (5000, "about 1 h 25 min left")):
    words.seconds_left = lambda: seconds
    check(words.time_left() == text, f"{seconds} s: {text}")

listed = UI.BuildProgress()
listed.start(["base"], ["update", "import", "analyze", "recompile", "build", "english-text", "finishing"])
listed.start(["update"], ["import", "analyze", "recompile", "build", "english-text", "finishing"])
check(listed.phases()[:2] == [("Read your files", "now"), ("Read the game's code", "todo")] and len(listed.phases()) == 6, "the list has only the parts this build has")
listed.start(["recompile"], ["build", "english-text", "finishing"])
check([state for _name, state in listed.phases()] == ["done", "done", "now", "todo", "todo", "todo"], "and says what is done")
listed.start(["recompile", "english-text"], ["build", "finishing"], None, True)
check([state for _name, state in listed.phases()] == ["done", "done", "now", "todo", "now", "todo"] and listed.step == "recompile", "two at once: both are being done")
print("ALL PASS" if not fails else f"{fails} FAILED")
sys.exit(fails != 0)
