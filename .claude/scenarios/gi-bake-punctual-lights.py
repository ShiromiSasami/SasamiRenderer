"""The GI probe bake picks up point lights at probe-ray hits, so a rebake with a point light brightens the
incoming-indirect view on PBRApp (task 20260825-todo188).

What it checks (GlobalIlluminationSystem::StepBake -> IrradianceProbeGrid::FillLightDataBuffer -> GI_ProbeTracing.hlsli):
  - optional --build: PBRApp <config> builds with no error lines
  - render.indirect gi, light.point clear, auto exposure off, view IndirectIrradiance (incoming E/pi, before albedo)
  - bake with no point light; then a point light is added in the Sponza corridor (same spot as 20260917-todo083)
  - without a rebake the view stays within the frame noise (the view shows probes only, not the direct light)
  - after a rebake the view is brighter than before that rebake, by more than the noise
  - light.point clear + rebake brings the mean luma back to within the noise + 0.5 of the first bake
  - exe.log of this run has an [Exit] line
Run:      python -I .claude/scenarios/gi-bake-punctual-lights.py [--build] [--config Release|Debug]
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
LIGHT_POS = "-6 1.2 0"
LIGHT_OPTS = "range=20 intensity=40 color=1,0.85,0.6"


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

    work = tempfile.mkdtemp(prefix="gi_punctual_")
    pipe_name = f"sasami_gipunctual_{os.getpid()}"
    pids = set()
    pipe = None
    try:
        pids = lib.launch(APP, args.config, pipe_name)
        pipe = lib.Pipe(pipe_name, 60)
        ready, reply = lib.wait_ready(pipe, "render.gibake", 90)
        rep.report("render.gibake answers OK", ready, reply)
        if not ready:
            return rep.finish()

        def bake(tag):
            start = lib.send_retry(pipe, "render.gibake start")
            rep.report(f"render.gibake start accepted ({tag})", start.startswith("OK"), start)
            done, reply = wait_bake(pipe, args.bake_timeout)
            rep.report(f"bake finished ({tag})", done, reply)
            time.sleep(1.0)
            return done

        ok = lambda r: r.startswith("OK")
        lib.check(pipe, rep, "render.indirect gi", "gi=1", lambda r: lib.field(r, "gi") == "1")
        lib.check(pipe, rep, "light.point clear", "OK", ok)
        lib.check(pipe, rep, "render.exposure auto off", "OK", ok)
        lib.check(pipe, rep, "camera.setTarget -9 2 0", "OK", ok)
        lib.check(pipe, rep, "camera.setYawPitch 1.5708 0.05", "OK", ok)
        lib.check(pipe, rep, "render.gbuffer IndirectIrradiance", "OK", ok)
        if not bake("no point light"):
            return rep.finish()
        shot = lambda name: lib.capture(pipe, os.path.join(work, name + ".png"))
        a = shot("a_no_light")

        lib.check(pipe, rep, f"light.point add {LIGHT_POS} {LIGHT_OPTS}", "OK 0", lambda r: r.startswith("OK 0 "))
        time.sleep(1.0)
        b = shot("b_light_old_bake")
        time.sleep(2.0)
        b2 = shot("b2_light_old_bake")
        bake("point light")
        c = shot("c_light_rebaked")

        lib.check(pipe, rep, "light.point clear", "OK", ok)
        bake("point light cleared")
        d = shot("d_no_light_rebaked")

        la, lb, lb2, lc, ld = lib.mean_luma([a, b, b2, c, d], work)
        noise = abs(lb - lb2)
        print(f"-- mean luma (IndirectIrradiance): no light={la:.3f} light(old bake)={lb:.3f}/{lb2:.3f} "
              f"light(rebaked)={lc:.3f} cleared(rebaked)={ld:.3f} noise={noise:.3f}")
        rep.report("adding the light without a rebake leaves the view within noise + 0.5",
                   abs(lb - la) <= noise + 0.5, f"before={la:.3f} after={lb:.3f} noise={noise:.3f}")
        rep.report("rebake with the point light brightens the view (by more than the noise)",
                   lc - lb > max(noise, 0.05), f"before={lb:.3f} after={lc:.3f} noise={noise:.3f}")
        rep.report("clearing the light and rebaking restores the first bake (within noise + 0.5)",
                   abs(ld - la) <= noise + 0.5, f"first={la:.3f} restored={ld:.3f} noise={noise:.3f}")
        lib.check(pipe, rep, "render.gbuffer 0", "OK", ok)
    except (OSError, RuntimeError, ValueError) as e:
        rep.report("scenario ran without exceptions", False, str(e))
    finally:
        if pipe:
            pipe.close()
        lib.close(pids)
        shutil.rmtree(work, ignore_errors=True)

    log = lib.log_since(lib.exe_log_path(APP, args.config), 0)
    rep.report("exe.log has an [Exit] line", "[Exit]" in log)
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
