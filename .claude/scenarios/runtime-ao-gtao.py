"""GTAO as the third runtime AO method (Hi-Z tracker H4a, task 20261017-todo066) on PBRApp, per backend.

What it checks (SSAO.sir GtaoVisibility, selected by u_ssaoStability2.y; RuntimeAmbientOcclusionMethod::GTAO):
  - optional --build: PBRApp <config> builds with no error lines
  - the exe is not older than its C++ sources (lib.check_exe_fresh)
  - render.runtimeao.method 2 -> runtimeAoMethod=2, method 3 -> ERR (0..2 only), method 0 -> runtimeAoMethod=0
  - FinalLit, Sponza corridor: GTAO on vs runtime AO off changes more pixels than two GTAO shots differ
  - FinalLit: GTAO vs SSAO changes more pixels than the noise (the GTAO branch really runs on this backend)
  - exe.log of this run has no SSAO shader / program failure line
Run:      python -I .claude/scenarios/runtime-ao-gtao.py [--build] [--config Release[,Release_DX11,...]] [--keep <dir>]
          --config takes a comma list (Release, Debug, Release_DX11, Release_Vulkan, Release_OpenGL); each is launched
          and closed in turn (about 30 s each without --build).
Expected: one OK / NG line per check, last line PASS, exit code 0. --keep copies the PNGs to <dir>/<config>/.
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
# Sponza corridor (LEARNINGS 20261005-todo075): columns and arches give contact darkening to show.
POSE = ["camera.setTarget -9 2 0", "camera.setYawPitch 1.5708 0.05"]
SETTLE_S = 1.5


def shoot(pipe, work, name):
    time.sleep(SETTLE_S)
    return lib.capture(pipe, os.path.join(work, name))


def run_config(rep, config, build, keep):
    tag = f"[{config}]"
    if build:
        r, errors, exists = lib.build_app(APP, config)
        if not rep.report(f"{tag} build {APP}", r.returncode == 0 and exists and not errors,
                          f"exit={r.returncode} errors={errors[:3]}"):
            return
    if not lib.check_exe_fresh(rep, APP, config):
        return

    log_path = lib.exe_log_path(APP, config)
    tmp_root = os.path.join(lib.REPO, "Build", "tmp")
    os.makedirs(tmp_root, exist_ok=True)
    work = tempfile.mkdtemp(prefix="runtime_ao_gtao_", dir=tmp_root)
    pipe_name = f"sasami_gtao_{os.getpid()}_{config}"
    pids = set()
    pipe = None
    try:
        pids = lib.launch(APP, config, pipe_name)
        pipe = lib.Pipe(pipe_name, 60)
        ready, reply = lib.wait_ready(pipe, "render.runtimeao", 90)
        if not rep.report(f"{tag} render.runtimeao answers OK (renderer initialised)", ready, reply):
            return

        lib.check(pipe, rep, "render.runtimeao.method 3", f"{tag} ERR (only 0..2)", lambda r: r.startswith("ERR"))
        lib.check(pipe, rep, "render.runtimeao 1", f"{tag} runtimeAo=1", lambda r: lib.field(r, "runtimeAo") == "1")
        for cmd in POSE:
            lib.send_retry(pipe, cmd)

        lib.check(pipe, rep, "render.runtimeao.method 0", f"{tag} runtimeAoMethod=0",
                  lambda r: lib.field(r, "runtimeAoMethod") == "0")
        ssao = shoot(pipe, work, "ssao.png")
        lib.check(pipe, rep, "render.runtimeao.method 2", f"{tag} runtimeAoMethod=2",
                  lambda r: lib.field(r, "runtimeAoMethod") == "2")
        gtao_a = shoot(pipe, work, "gtao_a.png")
        gtao_b = shoot(pipe, work, "gtao_b.png")
        lib.check(pipe, rep, "render.runtimeao 0", f"{tag} runtimeAo=0", lambda r: lib.field(r, "runtimeAo") == "0")
        off = shoot(pipe, work, "off.png")
        lib.send_retry(pipe, "render.runtimeao 1")

        _, noise_px, _ = lib.imgdiff(gtao_a, gtao_b)
        pct_off, off_px, _ = lib.imgdiff(gtao_a, off)
        pct_ssao, ssao_px, _ = lib.imgdiff(gtao_a, ssao)
        floor = max(2 * (noise_px or 0), 500)
        rep.report(f"{tag} FinalLit: GTAO vs AO off changes more pixels than two GTAO shots differ",
                   off_px is not None and off_px > floor,
                   f"noise changedPx={noise_px} gtao/off changedPx={off_px} ({pct_off}%) floor={floor}")
        rep.report(f"{tag} FinalLit: GTAO vs SSAO changes more pixels than the noise",
                   ssao_px is not None and ssao_px > floor, f"gtao/ssao changedPx={ssao_px} ({pct_ssao}%) floor={floor}")

        if keep:
            dest = os.path.join(keep, config)
            os.makedirs(dest, exist_ok=True)
            for name in os.listdir(work):
                if name.endswith(".png"):
                    shutil.copy2(os.path.join(work, name), dest)
    except (OSError, RuntimeError) as e:
        rep.report(f"{tag} scenario ran without exceptions", False, str(e))
    finally:
        if pipe:
            pipe.close()
        lib.close(pids)
        shutil.rmtree(work, ignore_errors=True)

    log = lib.log_since(log_path, 0)
    bad = [l for l in log.splitlines()
           if ("SSAO" in l or "Ssao" in l) and ("fail" in l.lower() or "error" in l.lower())]
    rep.report(f"{tag} exe.log has no SSAO shader / program failure", not bad, "; ".join(bad[:3]))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", action="store_true")
    ap.add_argument("--config", default="Release")
    ap.add_argument("--keep", default="")
    args = ap.parse_args()
    configs = [c.strip() for c in args.config.split(",") if c.strip()]
    if not configs:
        ap.error("--config needs at least one configuration")
    rep = lib.Reporter()
    for config in configs:
        run_config(rep, config, args.build, args.keep)
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
