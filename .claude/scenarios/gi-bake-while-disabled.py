"""An explicit GI bake (render.gibake start) finishes while the indirect method is not GI, and the probes it wrote
are used once GI is switched on without another bake (task 20261121-gi-bake-while-disabled).

What it checks (IrradianceProbeGrid::UpdateProbes dispatches while IsExplicitBakeActive even when GI is off):
  - optional --build: PBRApp <config> builds with no error lines
  - render.indirect ssr turns GI off (gi=0)
  - render.gibake start, then the bake reaches baked=1 probes=N/N (before the fix it stayed in Baking at 0/N)
  - after the bake GI is still off (the bake does not switch the lighting on)
  - continuous mode is turned off first (a saved continuous_mode=true never reports probes=N/N)
  - render.indirect gi turns GI on; render.gibake still reports baked=1, N/N, phase completed (no rebake was queued)
  - the IndirectIrradiance view differs between GI off and GI on by more than the frame noise + 0.5 (GI off shows the
    sky ambient fallback, GI on the probes from the bake; 2026-12-05: off 148.6, on 82.2, noise 0.005)
  - exe.log of this run has an [Exit] line
Run:      python .claude/scenarios/gi-bake-while-disabled.py [--build] [--config Release|Debug]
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

    work = tempfile.mkdtemp(prefix="gi_bake_disabled_")
    pipe_name = f"sasami_gibakeoff_{os.getpid()}"
    pids = set()
    pipe = None
    try:
        pids = lib.launch(APP, args.config, pipe_name)
        pipe = lib.Pipe(pipe_name, 60)
        ready, reply = lib.wait_ready(pipe, "render.gibake", 90)
        rep.report("render.gibake answers OK", ready, reply)
        if not ready:
            return rep.finish()

        ok = lambda r: r.startswith("OK")
        gi_off = lambda r: lib.field(r, "gi") == "0"
        lib.check(pipe, rep, "render.indirect ssr", "gi=0", gi_off)
        lib.check(pipe, rep, "render.exposure auto off", "OK", ok)
        lib.check(pipe, rep, "camera.setTarget -9 2 0", "OK", ok)
        lib.check(pipe, rep, "camera.setYawPitch 1.5708 0.05", "OK", ok)
        # A saved continuous_mode=true would restart every pass and never report probes=N/N.
        lib.check(pipe, rep, "render.gibake continuous off", "continuous=0",
                  lambda r: lib.field(r, "continuous") == "0")

        start = lib.send_retry(pipe, "render.gibake start")
        rep.report("render.gibake start accepted with GI off", start.startswith("OK"), start)
        done, reply = wait_bake(pipe, args.bake_timeout)
        rep.report("bake finishes with GI off (baked=1 probes=N/N)", done, reply)
        if not done:
            return rep.finish()
        lib.check(pipe, rep, "render.indirect", "gi=0 (bake did not switch GI on)", gi_off)

        # GI off shows the sky ambient fallback and GI on the probes, so the probes show as a GI off / on difference.
        lib.check(pipe, rep, "render.gbuffer IndirectIrradiance", "OK", ok)
        time.sleep(1.0)
        shot = lambda name: lib.capture(pipe, os.path.join(work, name + ".png"))
        off_a = shot("gi_off_a")
        time.sleep(1.0)
        off_b = shot("gi_off_b")
        lib.check(pipe, rep, "render.indirect gi", "gi=1", lambda r: lib.field(r, "gi") == "1")
        time.sleep(1.0)
        # A queued rebake would leave the completed phase and restart the probe count.
        completed = lambda r: (lib.field(r, "baked") == "1" and "completed" in r
                               and lib.field(r, "probes").split("/")[0] == lib.field(r, "probes").split("/")[-1])
        lib.check(pipe, rep, "render.gibake", "baked=1 phase completed (no rebake after GI on)", completed)
        on = shot("gi_on")
        l_off_a, l_off_b, l_on = lib.mean_luma([off_a, off_b, on], work)
        noise = abs(l_off_a - l_off_b)
        print(f"-- mean luma (IndirectIrradiance): gi off={l_off_a:.3f}/{l_off_b:.3f} gi on={l_on:.3f} noise={noise:.3f}")
        rep.report("GI on with the bake from GI off changes the view (by more than noise + 0.5)",
                   abs(l_on - l_off_b) > noise + 0.5, f"off={l_off_b:.3f} on={l_on:.3f} noise={noise:.3f}")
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
