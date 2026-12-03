"""Directional shadow pass smoke test on PBRApp (task 20260828-todo173: SWRT shadow source mode set after the dispatch).

What it checks:
  - optional --build: PBRApp <config> builds with no error lines
  - PBRApp starts and answers "app.ui hide"; a screenshot of the startup scene is written
  - exe.log of this run exists and has no "ShadowRenderPass::Execute" failure line
The shadow path is whatever PBRApp.settings.ini selects (raster cascades by default, SWRT when the saved
rasterSoftwareRayTracedDirectionalShadowEnabled is 1); the script does not force or report it.
  - --config Debug: no [D3D12] debug-layer line beyond the known sev=2 ids (sasami_lib.KNOWN_D3D12_IDS)
The SWRT directional shadow has no CLI switch (PBRApp UI checkbox / PBRApp.settings.ini only), so its first-frame
behaviour is checked by hand (see the task's 動作確認).
Run:      python -I .claude/scenarios/shadow-pass-smoke.py [--build] [--config Release|Debug] [--keep <dir>]
Expected: one OK / NG line per check, last line PASS, exit code 0 (PBRApp is started and closed by the script).
"""
import argparse
import os
import shutil
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib

APP = "PBRApp"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", action="store_true")
    ap.add_argument("--config", default="Release")
    ap.add_argument("--keep", default="")
    args = ap.parse_args()
    rep = lib.Reporter()

    if args.build:
        r, errors, exists = lib.build_app(APP, args.config)
        rep.report(f"build {APP} {args.config}", r.returncode == 0 and exists and not errors,
                   f"exit={r.returncode} errors={errors[:3]}")
        if not rep.ok:
            return rep.finish()

    tmp_root = os.path.join(lib.REPO, "Build", "tmp")
    os.makedirs(tmp_root, exist_ok=True)
    work = tempfile.mkdtemp(prefix="shadow_smoke_", dir=tmp_root)
    pipe_name = f"sasami_shadowsmoke_{os.getpid()}"
    pids = set()
    pipe = None
    try:
        pids = lib.launch(APP, args.config, pipe_name)
        pipe = lib.Pipe(pipe_name, 60)
        ready, reply = lib.wait_ready(pipe, "app.ui hide", 180)
        rep.report("pipe ready (app.ui hide -> OK)", ready, reply)
        if not ready:
            return rep.finish()
        png = os.path.join(work, "default.png")
        shot = lib.capture(pipe, png)
        rep.report("screenshot of the startup scene", bool(shot) and os.path.exists(png), str(shot))
        if args.keep and os.path.exists(png):
            os.makedirs(args.keep, exist_ok=True)
            shutil.copy2(png, args.keep)
    except (OSError, RuntimeError, ValueError) as e:
        rep.report("scenario ran without exceptions", False, str(e))
    finally:
        if pipe:
            pipe.close()
        lib.close(pids)
        shutil.rmtree(work, ignore_errors=True)

    log = lib.log_since(lib.exe_log_path(APP, args.config), 0)
    rep.report("exe.log of this run exists and is not empty", bool(log.strip()), lib.exe_log_path(APP, args.config))
    bad = [l for l in log.splitlines() if "ShadowRenderPass::Execute" in l]
    rep.report("exe.log has no ShadowRenderPass::Execute failure", not bad, "; ".join(bad[:3]))
    if args.config == "Debug":
        _, ids, unknown = lib.d3d12_lines(log)
        rep.report("Debug: no D3D12 debug-layer message beyond the known sev=2 ids", not unknown,
                   f"ids={ids} first={unknown[:3]}")
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
