"""Scenario for the light.point debug command and the point-light cube shadow path (task 20260917-todo083).

Launches PBRApp Release (headless, private debug pipe) through Source/NativeTools/Debug/run-wsl.ps1, hides the UI, switches `render.localshadowslots order` (shadow slots by list order) and checks:
  - `light.point clear` empties the list, invalid input (range=0, intensity=-1, color with a negative, a bad index,
    an unknown option) returns ERR and adds nothing,
  - add / set / list / remove replies (index < 4 -> shadow=1, index 4 -> shadow=0),
  - the cube shadow reaches the image: in the Sponza corridor (camera.setTarget -9 2 0, yaw 1.5708 pitch 0.05) one
    light at LIGHT_POS is shot as index 0 (shadowed) and as index 4 behind four intensity-0 dummies (not shadowed).
    The two shots must differ (changed>8) by more than SHADOW_FACTOR x the noise floor (two shots of the same state;
    the Fox keeps moving) and by at least MIN_SHADOW_PCT; the light itself must change the image (no light vs shadowed).
The app this script started is closed with Source/NativeTools/Debug/close-app.ps1 at the end.

  python -I .claude/scenarios/20260917-todo083.py

Prints one OK / NG line per check; exit code 0 when all pass.
"""
import os
import re
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

SHOT_DIR = os.path.join(lib.REPO, "Build", "tmp", "todo083_scenario")
APP = "PBRApp"
CONFIG = "Release"
SETTLE_SECONDS = 1.0
LIGHT_POS = "-6,1.2,0"
LIGHT_OPTS = "range=20 intensity=40 color=1,0.85,0.6"
SHADOW_FACTOR = 3.0
MIN_SHADOW_PCT = 0.5


def changed_over8_pct(a, b):
    pct, _, out = lib.imgdiff(a, b)
    if pct is None:
        raise RuntimeError("imgdiff failed: " + out.strip()[:300])
    return pct, out.strip()


def main():
    rep = lib.Reporter()
    report = rep.report

    pipe_name = f"SasamiRenderer.Todo083Scenario.{os.getpid()}"
    os.makedirs(SHOT_DIR, exist_ok=True)
    started = set()
    pipe = None
    try:
        started = lib.launch(APP, CONFIG, pipe_name)
        print(f"-- launched {APP} {CONFIG} pid={sorted(started)} pipe={pipe_name}")
        pipe = lib.Pipe(pipe_name, timeout=60)

        ready, reply = lib.wait_ready(pipe, "app.ui hide", 180)
        if not report(f"pipe ready ({lib.READY_STREAK} x app.ui hide -> OK in a row)", ready,
                      f"last reply: {reply}"):
            return 1

        def send(cmd):
            return lib.send_retry(pipe, cmd)

        def count():
            m = re.match(r"OK count=(\d+)", send("light.point list"))
            return int(m.group(1)) if m else -1

        # Every successful change re-submits the whole scene. Until task 20261126-srv-heap-exhausted-resubmit each
        # re-submit leaked SRV descriptors and ~16 changes exhausted the heap; that is fixed (its scenario runs 100
        # changes), the 8 changes here are just what the checks need.
        # The checks below rely on list order deciding the cube shadow slots; the default picks them by
        # importance since task 20260825-todo189 (covered by local-shadow-slots.py).
        for cmd in ["render.localshadowslots order", "camera.setTarget -9 2 0", "camera.setYawPitch 1.5708 0.05"]:
            r = send(cmd)
            report(cmd, r.startswith("OK"), f"got: {r}")

        def capture(name):
            time.sleep(SETTLE_SECONDS)
            path = os.path.join(SHOT_DIR, name + ".png")
            if os.path.exists(path):
                os.remove(path)
            # lib.screenshot does not resend on timeout: the first request is usually queued already and a resend
            # returns "ERR could not queue capture"; its status poll tells whether it was written.
            status = lib.screenshot(pipe, path)
            if status.startswith("ERR") or not os.path.exists(path):
                raise RuntimeError(f"screenshot {name}: {status}")
            return path

        def shadow_list():
            return re.findall(r"\[(\d+) pos=(\S+) [^\]]*intensity=(\S+) [^\]]*shadow=(\d)\]", send("light.point list"))

        # --- clear and rejected input (no change) ---
        r = send("light.point clear")
        report("clear -> OK count=0", r.startswith("OK") and r.endswith("count=0"), r)
        report("list after clear -> count=0", count() == 0)
        for cmd in ["light.point add 0 1 0 range=0", "light.point add 0 1 0 intensity=-1",
                    "light.point add 0 1 0 color=1,-1,1", "light.point add 0 1 0 bogus=1",
                    "light.point add 0 1", "light.point set 0 range=2", "light.point remove 0",
                    "light.point frobnicate"]:
            r = send(cmd)
            report(f"'{cmd}' -> ERR", r.startswith("ERR"), r)
        report("nothing added by the rejected commands", count() == 0)

        x, y, z = LIGHT_POS.split(",")
        none_png = capture("no_light")

        # --- four intensity-0 dummies take the shadowed slots, the test light lands at index 4 ---
        for i in range(4):
            r = send(f"light.point add {x} {y} {z} range=1 intensity=0 color=1,0.5,0.25")
            report(f"add dummy -> index {i} with the given values and shadow=1",
                   r.startswith(f"OK {i} pos={LIGHT_POS} ") and "range=1" in r and "intensity=0" in r
                   and "color=1,0.5,0.25" in r and r.endswith("shadow=1"), r)
        r = send(f"light.point add {x} {y} {z} {LIGHT_OPTS}")
        report("test light at index 4 behind 4 dummies (shadow=0)", r.startswith("OK 4 ") and r.endswith("shadow=0"), r)
        shadows = [(i, s) for i, _, _, s in shadow_list()]
        report("list of 5: index 0-3 shadow=1, index 4 shadow=0",
               shadows == [("0", "1"), ("1", "1"), ("2", "1"), ("3", "1"), ("4", "0")], str(shadows))
        no_shadow = capture("no_shadow")

        # --- set (dummy 0 stays at intensity 0, so the image is not affected) ---
        r = send("light.point set 0 at=4,5,6 range=7 intensity=0 color=0,1,0")
        report("set 0 -> new values",
               r.startswith("OK 0 pos=4,5,6") and "range=7" in r and "intensity=0" in r and "color=0,1,0" in r, r)
        r = send("light.point set 0 range=-1")
        report("set with range=-1 -> ERR and keeps range=7",
               r.startswith("ERR") and "range=7" in send("light.point list"), r)

        # --- remove 0 moves the test light into the shadowed slot 3 ---
        r = send("light.point remove 0")
        report("remove 0 -> OK removed=0 count=4", r == "OK removed=0 count=4", r)
        entries = shadow_list()
        report("test light is now index 3 with shadow=1",
               len(entries) == 4 and entries[3][0] == "3" and entries[3][1] == LIGHT_POS
               and entries[3][2] == "40" and entries[3][3] == "1", str(entries))
        shadow_a = capture("shadow_a")
        shadow_b = capture("shadow_b")

        r = send("light.point remove 9")
        report("remove 9 (out of range) -> ERR", r.startswith("ERR"), r)
        r = send("light.point clear")
        report("clear -> OK removed=4 count=0", r == "OK removed=4 count=0", r)

        noise, line = changed_over8_pct(shadow_a, shadow_b)
        print(f"-- noise floor (shadowed vs shadowed): {line}")
        lit, line = changed_over8_pct(none_png, shadow_a)
        print(f"-- no light vs shadowed: {line}")
        diff, line = changed_over8_pct(shadow_a, no_shadow)
        print(f"-- shadowed vs not shadowed: {line}")
        report(f"the light changes the image ({lit:.3f}% > {SHADOW_FACTOR} x noise {noise:.3f}%)",
               lit > SHADOW_FACTOR * noise and lit >= MIN_SHADOW_PCT)
        report(f"the cube shadow changes the image ({diff:.3f}% > {SHADOW_FACTOR} x noise {noise:.3f}%,"
               f" >= {MIN_SHADOW_PCT}%)", diff > SHADOW_FACTOR * noise and diff >= MIN_SHADOW_PCT)
    except Exception as e:  # noqa: BLE001 - any failure is a NG line, not a traceback
        report("scenario ran", False, f"{type(e).__name__}: {e}")
    finally:
        if pipe:
            pipe.close()
        lib.close(started)
    print(f"-- shots in {SHOT_DIR}")
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
