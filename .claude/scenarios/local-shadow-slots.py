"""Scenario for how spot / point shadow slots are chosen (`render.localshadowslots`, task 20260825-todo189).

Launches PBRApp Release (headless, private debug pipe) through Source/NativeTools/Debug/run-wsl.ps1, hides the UI and checks:
  - `render.localshadowslots` reports importance by default, rejects an unknown mode, switches to order and back,
  - with the atlas off (`render.localshadowatlas off`: the old caps of 4 point shadows, task 20261204) and
    four intensity-0 point lights at index 0-3 and the test light at index 4 (Sponza corridor, same camera and
    light as 20260917-todo083.py), importance mode gives the cube shadow to the test light (list: 0-3 shadow=0,
    4 shadow=1) while order mode gives it to the dummies (0-3 shadow=1, 4 shadow=0),
  - the image follows: importance vs order differ (changed>8) by more than SHADOW_FACTOR x the noise floor (two shots
    in importance mode; the Fox keeps moving) and by at least MIN_SHADOW_PCT.
The app this script started is closed with Source/NativeTools/Debug/close-app.ps1 at the end.

  python -I .claude/scenarios/local-shadow-slots.py

Prints one OK / NG line per check; exit code 0 when all pass (about 60-90 s, like 20260917-todo083.py).
"""
import os
import re
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

SHOT_DIR = os.path.join(lib.REPO, "Build", "tmp", "local_shadow_slots_scenario")
APP = "PBRApp"
CONFIG = "Release"
SETTLE_SECONDS = 1.0
LIGHT_POS = "-6,1.2,0"
LIGHT_OPTS = "range=20 intensity=40 color=1,0.85,0.6"
SHADOW_FACTOR = 3.0
MIN_SHADOW_PCT = 0.5


def main():
    rep = lib.Reporter()
    report = rep.report

    pipe_name = f"SasamiRenderer.LocalShadowSlots.{os.getpid()}"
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

        def capture(name):
            time.sleep(SETTLE_SECONDS)
            path = os.path.join(SHOT_DIR, name + ".png")
            if os.path.exists(path):
                os.remove(path)
            status = lib.screenshot(pipe, path)
            if status.startswith("ERR") or not os.path.exists(path):
                raise RuntimeError(f"screenshot {name}: {status}")
            return path

        def shadow_flags():
            # shadow= is the slot of the last rendered frame, so give the renderer a frame first.
            time.sleep(SETTLE_SECONDS)
            return [s for _, s in re.findall(r"\[(\d+) [^\]]*shadow=(\d)[^\]]*\]", send("light.point list"))]

        def diff_pct(a, b):
            pct, _, out = lib.imgdiff(a, b)
            if pct is None:
                raise RuntimeError("imgdiff failed: " + out.strip()[:300])
            return pct, out.strip()

        # --- the command ---
        r = send("render.localshadowslots")
        report("default -> OK localShadowSlots=importance", r == "OK localShadowSlots=importance", r)
        r = send("render.localshadowslots bogus")
        report("unknown mode -> ERR and the mode stays importance",
               r.startswith("ERR") and send("render.localshadowslots") == "OK localShadowSlots=importance", r)
        r = send("render.localshadowslots order")
        report("order -> OK localShadowSlots=order", r == "OK localShadowSlots=order", r)
        r = send("render.localshadowslots importance")
        report("importance -> OK localShadowSlots=importance", r == "OK localShadowSlots=importance", r)

        # --- four dark lights ahead of the test light in the list ---
        # The atlas holds 16 point shadows, so order mode would shadow all five; the old cap of 4 needs it off.
        for cmd in ["render.localshadowatlas off", "camera.setTarget -9 2 0", "camera.setYawPitch 1.5708 0.05", "light.point clear"]:
            r = send(cmd)
            report(cmd, r.startswith("OK"), f"got: {r}")
        x, y, z = LIGHT_POS.split(",")
        for i in range(4):
            r = send(f"light.point add {x} {y} {z} range=1 intensity=0")
            report(f"add intensity-0 dummy -> index {i}", r.startswith(f"OK {i} "), r)
        r = send(f"light.point add {x} {y} {z} {LIGHT_OPTS}")
        report("add test light -> index 4", r.startswith("OK 4 "), r)

        flags = shadow_flags()
        report("importance: the test light holds a shadow slot, the dark lights none",
               flags == ["0", "0", "0", "0", "1"], str(flags))
        importance_a = capture("importance_a")
        importance_b = capture("importance_b")

        send("render.localshadowslots order")
        flags = shadow_flags()
        report("order: the first four hold the slots, the test light none",
               flags == ["1", "1", "1", "1", "0"], str(flags))
        order = capture("order")

        send("render.localshadowslots importance")
        send("light.point clear")
        send("render.localshadowatlas on")

        noise, line = diff_pct(importance_a, importance_b)
        print(f"-- noise floor (importance vs importance): {line}")
        diff, line = diff_pct(importance_a, order)
        print(f"-- importance vs order: {line}")
        report(f"the slot choice changes the image ({diff:.3f}% > {SHADOW_FACTOR} x noise {noise:.3f}%,"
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
