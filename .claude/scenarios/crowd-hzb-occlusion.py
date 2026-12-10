"""Scenario for the crowd HZB occlusion test (task 20261020-todo063, `crowd.cull occlusion on|off`).

Launches CrowdApp (default Release, headless, private debug pipe) with sasami_lib, freezes the default crowd
(5000 Fox, half extent 30) with `crowd.update off`, puts the fly camera 60 m above the crowd looking straight down and reads
`crowd.status` visibleTotal (GPU cull result of the last frame):
  1. occlusion off: frustum-only count A > 0, occlusionRecorded=0.
  2. occlusion on with the ground at y = 0: occlusionRecorded=1 and nothing visible is dropped (>= 95% of A).
  3. the crowd is put back on y = 0 (`crowdapp.terrain crowd=0`) and the height-field ground (static model 0) is
     raised until its lowest point is 5 m up, so it covers every agent: occlusion on drops the count below
     10% of A, occlusion off brings it back (>= 95% of A).
  4. oblique camera (0,40,-60 pitch 0.6) over the raised ground: occlusion on still drops agents (fewer than off).
     It does not drop them all: the 2x2 HZB lookup over a grazing ground keeps far agents (about half with the box
     ground on 2026-12-05, about 830 of 5000 with the height field on 2026-12-06), the same conservative test the
     cluster path uses.
It also checks the bad-argument reply, that the log has no "ClusterHzb initialization failed" and, with
--config Debug, that the D3D12 debug layer logged only the known harmless ids (e.g. no depth state mismatch).
Step 2 also compares on/off screenshots (debug.screenshot into a temp folder, imgdiff.ps1).
The app this script started is closed at the end. Nothing is left on disk.

  python -I .claude/scenarios/crowd-hzb-occlusion.py [--config Release|Debug]

Build first (Source/NativeTools/Compile/Build/build-app.ps1 -App CrowdApp). Prints one OK / NG line per check;
exit code 0 when all pass.
"""
import argparse
import os
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402
from sasami_lib import field, num  # noqa: E402

APP = "CrowdApp"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--config", default="Release", choices=["Release", "Debug"])
    ap.add_argument("--ready-timeout", type=float, default=180.0)
    args = ap.parse_args()

    rep = lib.Reporter()
    pipe_name = f"SasamiRenderer.CrowdHzbScenario.{os.getpid()}"
    started = set()
    pipe = None
    try:
        started = lib.launch(APP, args.config, pipe_name)
        print(f"-- launched {APP} {args.config} pid={sorted(started)} pipe={pipe_name}")
        pipe = lib.Pipe(pipe_name, timeout=60)

        ready, reply = lib.wait_ready(pipe, "crowd.status", args.ready_timeout)
        if not rep.report(f"pipe ready ({lib.READY_STREAK} x crowd.status -> OK in a row)", ready, f"last reply: {reply}"):
            return 1

        def check(cmd, name, predicate):
            return lib.check(pipe, rep, cmd, name, predicate)

        def status_until(predicate, timeout=10.0):
            """Poll crowd.status (each reply waits for the GPU) until predicate holds; returns the last reply."""
            deadline = time.time() + timeout
            r = ""
            while time.time() < deadline:
                r = lib.send_retry(pipe, "crowd.status")
                try:
                    if predicate(r):
                        return r
                except TypeError:
                    pass
                time.sleep(0.3)
            return r

        def visible(r):
            return num(r, "visibleTotal")

        # Wait until the default spawn has happened (CrowdApp spawns after the asset bake).
        st = status_until(lambda r: num(r, "agents") and num(r, "agents") > 0 and visible(r) is not None, 120.0)
        if not rep.report("crowd spawned (agents > 0, visibleTotal reported)",
                          num(st, "agents") and visible(st) is not None, f"got: {st[:300]}"):
            return 1
        check("crowd.update off", "OK", lambda r: r.startswith("OK"))
        check("camera.setTarget 0 60 0", "OK", lambda r: r == "OK")
        check("camera.setYawPitch 0 1.5", "OK", lambda r: r == "OK")
        check("crowd.cull occlusion maybe", "ERR on bad argument", lambda r: r.startswith("ERR"))

        check("crowd.cull occlusion off", "occlusion=off", lambda r: r.startswith("OK") and field(r, "occlusion") == "off")
        time.sleep(1.0)
        a_reply = status_until(lambda r: field(r, "occlusionRecorded") == "0" and visible(r) > 0)
        a = visible(a_reply) or 0
        rep.report("occlusion off: frustum-only visibleTotal > 0, occlusionRecorded=0",
                   a > 0 and field(a_reply, "occlusionRecorded") == "0", f"got: {a_reply[-200:]}")
        print(f"-- A (off, ground at 0) visibleTotal={a:.0f}")

        check("crowd.cull occlusion on", "occlusion=on", lambda r: r.startswith("OK") and field(r, "occlusion") == "on")
        time.sleep(1.0)
        b_reply = status_until(lambda r: field(r, "occlusionRecorded") == "1")
        b = visible(b_reply) or 0
        rep.report("occlusion on, ground at 0: occlusionRecorded=1 and >= 95% of A stays visible",
                   field(b_reply, "occlusionRecorded") == "1" and b >= 0.95 * a, f"A={a:.0f} got: {b_reply[-200:]}")
        print(f"-- B (on, ground at 0) visibleTotal={b:.0f}")

        # Image check: with nothing occluded, on and off must draw the same frame.
        with tempfile.TemporaryDirectory(prefix="crowd-hzb-") as tmp:
            on_png = lib.capture(pipe, os.path.join(tmp, "on.png"))
            check("crowd.cull occlusion off", "occlusion=off", lambda r: r.startswith("OK") and field(r, "occlusion") == "off")
            time.sleep(1.0)
            off_png = lib.capture(pipe, os.path.join(tmp, "off.png"))
            changed, px, raw = lib.imgdiff(on_png, off_png)
            rep.report("ground at 0: on and off screenshots match (changed>8 < 0.1%)",
                       changed is not None and changed < 0.1, f"imgdiff: {raw.strip()[:300]}")
            print(f"-- imgdiff on/off changed>8={changed}% changedPx={px}")
        check("crowd.cull occlusion on", "occlusion=on", lambda r: r.startswith("OK") and field(r, "occlusion") == "on")

        # Since 36c849a the ground is a height field (model 0 at the origin, hills of about +-6 m) and the crowd
        # stands on it with a cull sphere widened by the height range. Put the crowd back on y = 0 (no widening)
        # and raise the terrain so its lowest point is 5 m up.
        check("scene.models", "ground is model 0 at the origin", lambda r: r.startswith("OK") and " 0:0,0,0" in r)
        t_reply = check("crowdapp.terrain crowd=0", "crowd on y=0", lambda r: r.startswith("OK") and field(r, "crowd") == "0")
        min_y = num(t_reply, "minY") or 0.0
        lift = 5.0 - min(min_y, 0.0)
        check(f"scene.move 0 0 {lift:.3f} 0", f"ground raised by {lift:.2f} (lowest point at 5 m)",
              lambda r: r.startswith("OK model=0 pos=") and abs(lib.vec(r, "pos")[1] - lift) < 0.01)
        d_reply = status_until(lambda r: visible(r) < 0.1 * a, 15.0)
        d = visible(d_reply)
        rep.report("occlusion on, ground at 5 m covers the crowd: visibleTotal < 10% of A",
                   d is not None and d < 0.1 * a, f"A={a:.0f} got: {d_reply[-200:]}")
        print(f"-- D (on, ground at 5) visibleTotal={d}")

        check("crowd.cull occlusion off", "occlusion=off", lambda r: r.startswith("OK") and field(r, "occlusion") == "off")
        c_reply = status_until(lambda r: field(r, "occlusionRecorded") == "0" and visible(r) >= 0.95 * a)
        c = visible(c_reply)
        rep.report("occlusion off, ground at 5: back to >= 95% of A",
                   c is not None and c >= 0.95 * a and field(c_reply, "occlusionRecorded") == "0",
                   f"A={a:.0f} got: {c_reply[-200:]}")
        print(f"-- C (off, ground at 5) visibleTotal={c}")

        check("camera.setTarget 0 40 -60", "OK", lambda r: r == "OK")
        check("camera.setYawPitch 0 0.6", "OK", lambda r: r == "OK")
        time.sleep(1.0)
        e_reply = status_until(lambda r: field(r, "occlusionRecorded") == "0" and visible(r) > 0)
        e = visible(e_reply) or 0
        check("crowd.cull occlusion on", "occlusion=on", lambda r: r.startswith("OK") and field(r, "occlusion") == "on")
        f_reply = status_until(lambda r: field(r, "occlusionRecorded") == "1" and visible(r) < e)
        f = visible(f_reply)
        rep.report("oblique camera, ground at 5: occlusionRecorded=1 and on < off", f is not None and f < e and field(f_reply, "occlusionRecorded") == "1",
                   f"off={e:.0f} got: {f_reply[-200:]}")
        print(f"-- oblique off visibleTotal={e:.0f} on visibleTotal={f}")

        log = lib.log_since(lib.exe_log_path(APP, args.config), 0)
        rep.report("exe log exists and is not empty", bool(log))
        rep.report("log has no 'ClusterHzb initialization failed'", "ClusterHzb initialization failed" not in log)
        if args.config == "Debug":
            _, ids, unknown = lib.d3d12_lines(log)
            rep.report(f"debug layer: only known warnings (ids={','.join(ids)})", not unknown,
                       f"first: {unknown[0][:300] if unknown else ''}")
        return rep.finish()
    finally:
        if pipe is not None:
            pipe.close()
        lib.close(started)


if __name__ == "__main__":
    sys.exit(main())
