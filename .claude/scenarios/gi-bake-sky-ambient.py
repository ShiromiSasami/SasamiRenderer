"""The GI probe bake takes its hit-point flat ambient from the sky ambient (render.skyambient) on PBRApp.

What it checks (GlobalIlluminationSystem::StepBake -> LightSystem::GetSkyAmbientFlatColor, task 20260825-todo185):
  - optional --build: PBRApp <config> builds with no error lines
  - render.indirect gi + render.gibake start finishes (baked=1, probes=N/N)
  - render.skyambient 0 alone (no rebake) and two frames 2 s apart give the frame noise (the fox animates)
  - after a rebake with render.skyambient 0 the frame is darker than before that rebake, by more than the noise
  - render.skyambient 0.5 + rebake brings the mean luma back to within the noise + 0.5 of the first bake
  - exe.log of this run has an [Exit] line
Run:      python -I .claude/scenarios/gi-bake-sky-ambient.py [--build] [--config Release|Debug]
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

    work = tempfile.mkdtemp(prefix="gi_skyamb_")
    pipe_name = f"sasami_giskyamb_{os.getpid()}"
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
            lib.send_retry(pipe, "render.gibake start")
            done, reply = wait_bake(pipe, args.bake_timeout)
            rep.report(f"bake finished ({tag})", done, reply)
            time.sleep(1.0)
            return done

        lib.check(pipe, rep, "render.indirect gi", "gi=1", lambda r: lib.field(r, "gi") == "1")
        # The saved settings may hold another intensity; start from the default.
        lib.check(pipe, rep, "render.skyambient 0.5", "skyAmbient=0.5", lambda r: lib.num(r, "skyAmbient") == 0.5)
        if not bake("skyambient default"):
            return rep.finish()
        shot = lambda name: lib.capture(pipe, os.path.join(work, name + ".png"))
        a = shot("a_default")

        lib.check(pipe, rep, "render.skyambient 0", "skyAmbient=0", lambda r: lib.num(r, "skyAmbient") == 0.0)
        time.sleep(1.0)
        b = shot("b_skyamb0_old_bake")
        time.sleep(2.0)
        b2 = shot("b2_skyamb0_old_bake")
        bake("skyambient 0")
        c = shot("c_skyamb0_rebaked")

        lib.check(pipe, rep, "render.skyambient 0.5", "skyAmbient=0.5", lambda r: lib.num(r, "skyAmbient") == 0.5)
        bake("skyambient 0.5 again")
        d = shot("d_default_rebaked")

        la, lb, lb2, lc, ld = lib.mean_luma([a, b, b2, c, d], work)
        noise = abs(lb - lb2)
        print(f"-- mean luma: default={la:.3f} skyamb0(old bake)={lb:.3f}/{lb2:.3f} skyamb0(rebaked)={lc:.3f} "
              f"default(rebaked)={ld:.3f} noise={noise:.3f}")
        rep.report("rebake with skyambient 0 darkens the frame (by more than the noise)",
                   lb - lc > max(noise, 0.05), f"before={lb:.3f} after={lc:.3f} noise={noise:.3f}")
        rep.report("rebake with skyambient 0.5 restores the first bake (within noise + 0.5)",
                   abs(ld - la) <= noise + 0.5, f"first={la:.3f} restored={ld:.3f} noise={noise:.3f}")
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
