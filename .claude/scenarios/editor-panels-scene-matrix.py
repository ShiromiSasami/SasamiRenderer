"""Editor panel toggles over the pipe and static-model rotation / scale in scene files (task 20261023-todo009).

Checks, on PBRApp (Release by default, headless, private pipe):
  - `editor panels` lists the editor's own WorldObjects / Details / Content Browser (category Editor),
  - `editor panel Details off|on` and `editor panel Content Browser off` change their open= flag,
  - an unknown name is still refused, and closing a maximized panel restores the maximize,
  - scene.load of a file whose [static_model] has `matrix =` (rotated about Y and scaled by 2) followed by scene.save
    writes the same 16 values back (|diff| < 1e-4) with format = obj, a [static_model] without `matrix` (older files)
    loads with identity rotation at its x/y/z, and a truncated `matrix` (3 values) is ignored (x/y/z kept).

  python -I .claude/scenarios/editor-panels-scene-matrix.py [--build] [--config Release|Debug]

Prints one OK / NG line per check; exit code 0 when all pass. Refuses to run (NG) if PBRApp is already running.
The scene files go to a temporary folder under Build/tmp and are removed at the end.
"""
import argparse
import math
import os
import shutil
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

APP = "PBRApp"
EDITOR_PANELS = ("WorldObjects", "Details", "Content Browser")


def rotated_scaled_matrix():
    # Row vectors, row-major: rows = scaled basis, last row = translation (EditorTransformMath convention).
    a, s = math.radians(30.0), 2.0
    c, n = math.cos(a) * s, math.sin(a) * s
    return [c, 0.0, -n, 0.0, 0.0, s, 0.0, 0.0, n, 0.0, c, 0.0, 1.0, 2.0, 3.0, 1.0]


def scene_text(matrix):
    return "\n".join([
        "# SasamiRenderer Scene v1", "",
        "[camera]", "position_x = 0", "position_y = 1", "position_z = -5", "yaw = 0", "pitch = 0", "distance = 2.5", "",
        "[static_model]", "path = Models/Bunny.obj", "format = obj", "uniform_scale = 1",
        "x = 1", "y = 2", "z = 3", "matrix = " + " ".join(repr(v) for v in matrix), "",
        "[static_model]", "path = Models/Bunny.obj", "format = obj", "uniform_scale = 1",
        "x = -1", "y = 0.5", "z = 4", "",
        # A truncated matrix (3 values) must be ignored, not read as the [instance] translation shorthand.
        "[static_model]", "path = Models/Bunny.obj", "format = obj", "uniform_scale = 1",
        "x = 5", "y = 6", "z = 7", "matrix = 1 0 0", "",
    ])


def static_models(path):
    """(format, matrix values or None) of every [static_model] section of a saved scene, in file order."""
    out, current, in_model = [], None, False
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if line.startswith("["):
                if in_model:
                    out.append(tuple(current))
                in_model, current = line == "[static_model]", [None, None]
            elif in_model and line.startswith("format ="):
                current[0] = line.split("=", 1)[1].strip()
            elif in_model and line.startswith("matrix ="):
                current[1] = [float(v) for v in line.split("=", 1)[1].split()]
    if in_model:
        out.append(tuple(current))
    return out


def panel_open(reply, name):
    tag = f"[Editor/{name} "
    i = reply.find(tag)
    if i < 0:
        return None
    return reply[i:].split("]", 1)[0].split("open=")[1].split()[0]


def close_enough(a, b):
    return a is not None and len(a) == len(b) and all(abs(x - y) < 1e-4 for x, y in zip(a, b))


def wait_file(path, seconds=20):
    deadline = time.time() + seconds
    while time.time() < deadline:
        if os.path.exists(path) and os.path.getsize(path) > 0:
            return True
        time.sleep(0.5)
    return False


def run(rep, config, work):
    started, pipe = set(), None
    try:
        if not rep.report("no PBRApp running before launch", not lib.app_pids(APP), f"pids={lib.app_pids(APP)}"):
            return
        if not lib.check_exe_fresh(rep, APP, config):
            return
        pipe_name = f"SasamiRenderer.EditorPanels.{os.getpid()}"
        started = lib.launch(APP, config, pipe_name)
        pipe = lib.Pipe(pipe_name, timeout=60)
        ready, reply = lib.wait_ready(pipe, "editor on", 180)
        if not rep.report("pipe ready (editor on)", ready, f"last reply: {reply}"):
            return

        r = lib.send_retry(pipe, "editor panels")
        rep.report("editor panels lists WorldObjects / Details / Content Browser",
                   all(panel_open(r, n) == "1" for n in EDITOR_PANELS), r[:400])
        lib.check(pipe, rep, "editor panel Details off", "OK open=0", lambda x: x == "OK panel=Details open=0")
        lib.check(pipe, rep, "editor panel Content Browser off", "OK open=0",
                  lambda x: x == "OK panel=Content Browser open=0")
        r = lib.send_retry(pipe, "editor panels")
        rep.report("editor panels shows Details / Content Browser closed, WorldObjects open",
                   panel_open(r, "Details") == "0" and panel_open(r, "Content Browser") == "0"
                   and panel_open(r, "WorldObjects") == "1", r[:400])
        lib.check(pipe, rep, "editor panel Details on", "OK open=1", lambda x: x == "OK panel=Details open=1")
        r = lib.send_retry(pipe, "editor panels")
        rep.report("editor panels shows Details open again", panel_open(r, "Details") == "1", r[:400])
        lib.check(pipe, rep, "editor panel NoSuchPanel off", "ERR", lambda x: x.startswith("ERR no panel"))
        # Closing a maximized panel also restores the maximize (it would otherwise stay on screen).
        lib.check(pipe, rep, "editor maximize Details", "pending Details",
                  lambda x: x.startswith("OK maximize=Details"))
        lib.check(pipe, rep, "editor panel Details off", "OK open=0", lambda x: x == "OK panel=Details open=0")
        lib.check(pipe, rep, "editor maximize", "maximize=off", lambda x: x.startswith("OK maximize=off"))
        lib.check(pipe, rep, "editor panel Details on", "OK open=1", lambda x: x == "OK panel=Details open=1")

        matrix = rotated_scaled_matrix()
        src = os.path.join(work, "in.scene").replace("\\", "/")
        dst = os.path.join(work, "out.scene").replace("\\", "/")
        with open(src, "w", encoding="utf-8", newline="\n") as f:
            f.write(scene_text(matrix))
        # Sent once: a timed-out command still runs later, so a resend would load twice.
        r = pipe.send("scene.load " + src)
        rep.report("scene.load in.scene -> OK or ERR timeout", r in ("OK", "ERR timeout"), r)
        ready, reply = lib.wait_ready(pipe, "editor status", 60)
        rep.report("pipe answers after scene.load", ready, f"last reply: {reply}")
        r = pipe.send("scene.save " + dst)
        rep.report("scene.save out.scene -> OK or ERR timeout", r in ("OK", "ERR timeout"), r)
        if not rep.report("out.scene written", wait_file(dst), dst):
            return
        saved = static_models(dst)
        rep.report("three [static_model] sections saved", len(saved) == 3, f"saved={saved}")
        if len(saved) == 3:
            rep.report("format = obj is kept", all(fmt == "obj" for fmt, _ in saved), f"saved={saved}")
            rep.report("rotated / scaled matrix round-trips", close_enough(saved[0][1], matrix),
                       f"expected={matrix} got={saved[0][1]}")
            identity_at = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -1, 0.5, 4, 1]
            rep.report("model without matrix loads at x/y/z with identity rotation", close_enough(saved[1][1], identity_at),
                       f"expected={identity_at} got={saved[1][1]}")
            kept_at = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 5, 6, 7, 1]
            rep.report("truncated matrix (3 values) is ignored, x/y/z kept", close_enough(saved[2][1], kept_at),
                       f"expected={kept_at} got={saved[2][1]}")
    except Exception as e:  # noqa: BLE001 - any failure is a NG line, not a traceback
        rep.report("scenario ran", False, f"{type(e).__name__}: {e}")
    finally:
        if pipe:
            try:
                pipe.close()
            except OSError:
                pass
        lib.close([p for p in started if p in lib.app_pids(APP)])


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", action="store_true", help="build PBRApp first (build-app.ps1)")
    ap.add_argument("--config", default="Release", choices=["Release", "Debug"])
    args = ap.parse_args()
    rep = lib.Reporter()
    if args.build:
        r, errors, _ = lib.build_app(APP, args.config)
        if not rep.report(f"build {APP} {args.config}", r.returncode == 0 and not errors,
                          f"exit={r.returncode} errors={errors[:3]}"):
            return rep.finish()
    tmp_root = os.path.join(lib.REPO, "Build", "tmp")
    os.makedirs(tmp_root, exist_ok=True)
    work = tempfile.mkdtemp(prefix="editor_panels_", dir=tmp_root)
    try:
        run(rep, args.config, work)
    finally:
        shutil.rmtree(work, ignore_errors=True)
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
