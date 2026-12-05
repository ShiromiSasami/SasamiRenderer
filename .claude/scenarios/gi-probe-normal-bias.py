"""render.gi bias (normal offset of the GI probe lookup) on PBRApp, and the roof blotches of a shifted probe grid.

What it checks (IrradianceProbeGrid::SetNormalBias -> GIProbeGridCB g_probeNormalBias -> GI_SampleProbeGrid, task 20260902-todo114):
  - optional --build: PBRApp <config> builds with no error lines
  - render.gi reports bias=0.25 (the value hard-coded before); bias -1 / 3 / x answer ERR and leave it at 0.25
  - Bistro roofs from above (camera 60 40 -40, IndirectIrradiance view, exposure 0.15, no rebake):
    bias 0.5 changes the frame by more than 1000 pixels, and bias 0.25 again gives back the first frame (< 100 pixels)
  - informational (printed, not judged): with the grid refitted to box 0,-2,-90,120,45,30 at the same 2.84 m spacing,
    how many pixels classify off changes (the black blocks on the left roof come from probe classification)
  - exe.log of this run has an [Exit] line
PBRApp saves its scene / settings / probe cache on exit; the script copies them before launch and puts them back
(a file that did not exist before is removed). It refuses to run while another PBRApp is running.
Run:      python -I .claude/scenarios/gi-probe-normal-bias.py [--build] [--config Release|Debug]
Expected: one OK / NG line per check, last line PASS, exit code 0 (PBRApp is started and closed by the script).
"""
import argparse
import os
import shutil
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib

APP = "PBRApp"
SAVED = ["PBRApp.scene", "PBRApp.settings.ini", "PBRApp.gi_probe_cache.bin"]


def wait_bake(pipe, seconds):
    deadline = time.time() + seconds
    reply = ""
    while time.time() < deadline:
        reply = lib.send_retry(pipe, "render.gibake")
        probes = lib.field(reply, "probes").split("/")
        if lib.field(reply, "baked") == "1" and len(probes) == 2 and probes[0] == probes[1] and probes[0] != "0":
            return True, reply
        time.sleep(0.5)
    return False, reply


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", action="store_true")
    ap.add_argument("--config", default="Release")
    ap.add_argument("--bake-timeout", type=float, default=120.0)
    args = ap.parse_args()
    rep = lib.Reporter()

    if args.build:
        r, errors, exists = lib.build_app(APP, args.config)
        rep.report(f"build {APP} {args.config}", r.returncode == 0 and exists and not errors,
                   f"exit={r.returncode} errors={errors[:3]}")
        if not rep.ok:
            return rep.finish()

    # Another PBRApp would share the GPU (timings, frames) and the scene / settings / cache files restored below.
    others = lib.app_pids(APP)
    rep.report(f"no other {APP}.exe is running", not others, f"pids {sorted(others)}")
    if not rep.ok:
        return rep.finish()

    tmp_root = os.path.join(lib.REPO, "Build", "tmp")
    os.makedirs(tmp_root, exist_ok=True)
    work = tempfile.mkdtemp(prefix="gi_bias_", dir=tmp_root)
    for name in SAVED:
        src = os.path.join(lib.REPO, name)
        if os.path.exists(src):
            shutil.copy2(src, os.path.join(work, name))
    pipe_name = f"sasami_gibias_{os.getpid()}"
    pids = set()
    pipe = None
    try:
        pids = lib.launch(APP, args.config, pipe_name)
        pipe = lib.Pipe(pipe_name, 60)
        ready, reply = lib.wait_ready(pipe, "render.gibake", 90)
        rep.report("render.gibake answers OK", ready, reply)
        if not ready:
            return rep.finish()

        lib.check(pipe, rep, "render.indirect gi", "gi=1", lambda r: lib.field(r, "gi") == "1")
        # After boot the bounce passes can still be running (render.gi bakePass climbs), which changes every
        # frame; bake once to the end so only the bias changes between the A/B frames.
        ok = lambda r: r.startswith("OK")
        # A saved [gi] continuous_mode=1 would restart the bake as soon as it finishes.
        lib.check(pipe, rep, "render.gibake continuous off", "continuous=0",
                  lambda r: lib.field(r, "continuous") == "0")
        lib.check(pipe, rep, "render.gibake start", "OK", ok)
        done, reply = wait_bake(pipe, args.bake_timeout)
        rep.report("bake of the default grid finished", done, reply)
        lib.check(pipe, rep, "render.gi", "bakePass == bouncePasses",
                  lambda r: lib.field(r, "bakePass") == lib.field(r, "bouncePasses"))
        lib.check(pipe, rep, "render.gi", "bias=0.25", lambda r: lib.num(r, "bias") == 0.25)
        for bad in ("-1", "3", "x"):
            lib.check(pipe, rep, f"render.gi bias {bad}", "ERR", lambda r: r.startswith("ERR"))
        lib.check(pipe, rep, "render.gi", "bias still 0.25", lambda r: lib.num(r, "bias") == 0.25)

        for cmd in ("render.exposure auto off", "render.exposure 0.15", "camera.setTarget 60 40 -40",
                    "camera.setYawPitch 0 0.7", "render.gbuffer IndirectIrradiance"):
            lib.check(pipe, rep, cmd, "OK", ok)
        if not rep.ok:
            return rep.finish()
        shot = lambda name: lib.capture(pipe, os.path.join(work, name + ".png"))
        # Wait until two frames 1 s apart agree, so streaming / exposure changes do not count as the bias.
        a = shot("bias025")
        for _ in range(10):
            time.sleep(1.0)
            a2 = shot("bias025_settle")
            _, px_settle, _ = lib.imgdiff(a, a2)
            shutil.copy2(a2, a)
            if px_settle is not None and px_settle < 100:
                break
        rep.report("frame settles before the A/B (< 100 px between two frames)",
                   px_settle is not None and px_settle < 100, f"changedPx={px_settle}")
        lib.check(pipe, rep, "render.gi bias 0.5", "bias=0.5", lambda r: lib.num(r, "bias") == 0.5)
        time.sleep(1.0)
        b = shot("bias05")
        lib.check(pipe, rep, "render.gi bias 0.25", "bias=0.25", lambda r: lib.num(r, "bias") == 0.25)
        time.sleep(1.0)
        c = shot("bias025_again")
        _, px_ab, _ = lib.imgdiff(a, b)
        _, px_ac, _ = lib.imgdiff(a, c)
        rep.report("bias 0.5 changes the frame (> 1000 px)", px_ab is not None and px_ab > 1000, f"changedPx={px_ab}")
        rep.report("bias 0.25 again restores it (< 100 px)", px_ac is not None and px_ac < 100, f"changedPx={px_ac}")

        lib.check(pipe, rep, "render.giprobes 2.84 400000 box=0,-2,-90,120,45,30 margin=1", "spacing=2.84",
                  lambda r: lib.num(r, "spacing") is not None and abs(lib.num(r, "spacing") - 2.84) < 0.01)
        done, reply = wait_bake(pipe, args.bake_timeout)
        rep.report("bake of the shifted 2.84 m grid finished", done, reply)
        time.sleep(1.0)
        d = shot("shifted_classify")
        lib.send_retry(pipe, "render.gi classify off")
        time.sleep(1.0)
        e = shot("shifted_noclassify")
        lib.send_retry(pipe, "render.gi classify 0.25")
        _, px_de, _ = lib.imgdiff(d, e)
        print(f"-- shifted grid: classify off changes {px_de} px (black roof blocks with classification)")
    except (OSError, RuntimeError, ValueError) as e:
        rep.report("scenario ran without exceptions", False, str(e))
    finally:
        if pipe:
            pipe.close()
        lib.close(pids)
        for name in SAVED:
            saved = os.path.join(work, name)
            target = os.path.join(lib.REPO, name)
            if os.path.exists(saved):
                shutil.copy2(saved, target)
            elif os.path.exists(target):
                os.remove(target)  # did not exist before the run: PBRApp wrote it on exit
        shutil.rmtree(work, ignore_errors=True)

    log = lib.log_since(lib.exe_log_path(APP, args.config), 0)
    rep.report("exe.log has an [Exit] line", "[Exit]" in log)
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
