"""Scenario for task 20261014-todo067: back-to-back scene.load must not hang the GPU.

Launches PBRApp Release (headless, private debug pipe) through Source/NativeTools/Debug/run-wsl.ps1 and checks:
  - the default scene saves to a.scene, an instanced spline (scene.spline) is added, the result saves to b.scene,
  - scene.load b, a, b, a all return OK and the app answers `app.ui hide` after each one,
  - <exe>.log written since the launch has no "Present failed" (DEVICE_HUNG / device removed) line,
  - the app still renders afterwards (debug.screenshot is written).
The app this script started is closed with Source/NativeTools/Debug/close-app.ps1 at the end.

  python -I .claude/scenarios/20261014-todo067.py

Prints one OK / NG line per check; exit code 0 when all pass.
"""
import os
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

APP = "PBRApp"
CONFIG = "Release"
EXE_LOG = lib.exe_log_path(APP, CONFIG)
LOAD_ORDER = ["b", "a", "b", "a"]


def main():
    rep = lib.Reporter()
    report = rep.report
    pipe_name = f"SasamiRenderer.SceneLoadScenario.{os.getpid()}"
    started = set()
    pipe = None
    tmp = tempfile.mkdtemp(prefix="sceneload_")
    log_offset = 0  # the app truncates <exe>.log at start, so the whole file is this run
    try:
        started = lib.launch(APP, CONFIG, pipe_name)
        print(f"-- launched {APP} {CONFIG} pid={sorted(started)} pipe={pipe_name}")
        pipe = lib.Pipe(pipe_name, timeout=60)

        def wait_ready(seconds):
            return lib.wait_ready(pipe, "app.ui hide", seconds)

        ready, reply = wait_ready(180)
        if not report(f"pipe ready ({lib.READY_STREAK} x app.ui hide -> OK in a row)", ready, f"last reply: {reply}"):
            return 1

        def send(cmd):
            return lib.send_retry(pipe, cmd)

        scenes = {k: os.path.join(tmp, f"{k}.scene") for k in ("a", "b")}
        r = send(f"scene.save {scenes['a']}")
        report("scene.save a.scene (default scene) -> OK", r.startswith("OK") and os.path.exists(scenes["a"]), r)
        r = send("scene.spline Models/Bunny.obj obj 1 -3 -3 3 3")
        report("scene.spline (instanced bunnies) -> OK", r.startswith("OK"), r)
        r = send(f"scene.save {scenes['b']}")
        report("scene.save b.scene (with the spline) -> OK", r.startswith("OK") and os.path.exists(scenes["b"]), r)

        for i, key in enumerate(LOAD_ORDER, 1):
            r = send(f"scene.load {scenes[key]}")
            report(f"load {i}: scene.load {key}.scene -> OK", r.startswith("OK"), r)
            ready, reply = wait_ready(60)
            report(f"load {i}: app answers afterwards", ready, f"last reply: {reply}")
            time.sleep(2.0)  # let a few frames present before the next load

        path = os.path.join(tmp, "after.png")
        status = lib.screenshot(pipe, path)
        report("app still renders: debug.screenshot written", os.path.exists(path), status)

        log = lib.log_since(EXE_LOG, log_offset)
        bad = [line for line in log.splitlines() if "Present failed" in line or "device removed" in line.lower()]
        report(f"{APP}.exe.log since launch has no Present failed / device removed line",
               bool(log) and not bad, bad[0] if bad else ("log empty" if not log else ""))
    except Exception as e:  # noqa: BLE001 - any failure is a NG line, not a traceback
        report("scenario ran", False, f"{type(e).__name__}: {e}")
    finally:
        if pipe:
            pipe.close()
        lib.close(started)
        for name in os.listdir(tmp):
            os.remove(os.path.join(tmp, name))
        os.rmdir(tmp)
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
