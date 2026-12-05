"""Scenario for CrowdApp's sky (task 20261103-todo234 CA-4): CrowdApp OnInit loads the HDR panorama
Assets/HDR/citrus_orchard_road_puresky_4k.hdr with LoadSkyboxAsync instead of leaving the 1x1 fallback cube.

Launches CrowdApp (default Release, headless, private debug pipe) with sasami_lib and checks this run's exe.log:
  1. "Loaded HDR equirect environment map" appears (within --sky-timeout seconds),
  2. no "skybox load failed", "LoadSkyboxAsync: HDR decode/IBL generation failed" or "Falling back to solid cubemap".
Then looks slightly up from (0, 2, 0) and takes a screenshot under Build/tmp (kept only with --keep <dir>, for a
person to look at; the image itself is not judged); check 2 reads the log again after the screenshot. Refuses to run
next to a CrowdApp of the same configuration (the exe.log is shared); the app it started is closed at the end.

  python -I .claude/scenarios/crowdapp-sky.py [--build] [--config Release|Debug] [--keep <dir>]

Prints one OK / NG line per check; exit code 0 when all pass. About 5 s without --build.
"""
import argparse
import os
import shutil
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

APP = "CrowdApp"
LOADED = "Loaded HDR equirect environment map"
FAILURES = ("skybox load failed", "LoadSkyboxAsync: HDR decode/IBL generation failed", "Falling back to solid cubemap")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", action="store_true")
    ap.add_argument("--config", default="Release", choices=["Release", "Debug"])
    ap.add_argument("--keep", default=None, help="folder to copy the screenshot into")
    ap.add_argument("--ready-timeout", type=float, default=180.0)
    ap.add_argument("--sky-timeout", type=float, default=60.0)
    args = ap.parse_args()

    rep = lib.Reporter()
    if args.build:
        r, errors, _ = lib.build_app(APP, args.config)
        if not rep.report(f"build {APP} {args.config}", r.returncode == 0 and not errors, (errors or [r.stdout[-300:]])[0]):
            return rep.finish()
    if not lib.check_exe_fresh(rep, APP, args.config):
        return rep.finish()

    log_path = lib.exe_log_path(APP, args.config)

    def body(pipe, rep):
        deadline = time.time() + args.sky_timeout
        log = lib.log_since(log_path, 0)
        while LOADED not in log and time.time() < deadline:
            time.sleep(0.5)
            log = lib.log_since(log_path, 0)
        rep.report(f"exe.log has '{LOADED}'", LOADED in log)

        lib.check(pipe, rep, "camera.setTarget 0 2 0", "OK", lambda r: r == "OK")
        lib.check(pipe, rep, "camera.setYawPitch 0 -0.35", "OK", lambda r: r == "OK")
        time.sleep(1.0)
        tmp_root = os.path.join(lib.REPO, "Build", "tmp")
        os.makedirs(tmp_root, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="crowdapp-sky-", dir=tmp_root) as tmp:
            png = lib.capture(pipe, os.path.join(tmp, "sky_up.png"))
            rep.report("screenshot looking up", os.path.getsize(png) > 0)
            if args.keep:
                os.makedirs(args.keep, exist_ok=True)
                shutil.copy(png, args.keep)
                print(f"-- kept {os.path.join(args.keep, 'sky_up.png')}")
        # Read again after the screenshot: the cube upload (and its fallback line) comes after the loaded line.
        log = lib.log_since(log_path, 0)
        for text in FAILURES:
            rep.report(f"exe.log has no '{text}'", text not in log)

    lib.launch_checked(rep, APP, args.config, "crowd.status", body, args.ready_timeout, "CrowdSkyScenario")
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
