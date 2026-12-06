"""Scenario for CrowdApp's height-field ground, the crowd standing on it and the foliage on it (task
20261103-todo234 CA-2 / CA-3).

Launches CrowdApp (default Release, headless, private debug pipe) with sasami_lib and checks:
  1. crowdapp.foliage selftest -> OK checks=7 (per-species spacing, determinism, every species, terrain
     interpolation exact at the samples / continuous across the diagonal / centre at 0),
  2. crowdapp.terrain -> resolution=257, minY < maxY, crowd=1 once the start-up crowd has spawned (agents > 0),
  3. with crowd.update off, two screenshots with crowd=1 differ by 0 px (the frame is still), and crowd=0 (agents on
     y = 0, half of them under the hills) differs from crowd=1 (the VS adds the ground height),
  4. crowdapp.foliage place seed=3 extent=40 -> tree, rock and bush counts all > 0, and the same counts again on a
     second run with the same seed,
  5. crowdapp.foliage clear -> OK cleared.
Screenshots go to a temp folder under Build/tmp (copied with --keep <dir> for a person to look at). Refuses to run
next to a CrowdApp of the same configuration; the app it started is closed at the end. Build first (or --build).

  python -I .claude/scenarios/crowdapp-terrain-foliage.py [--build] [--config Release|Debug] [--keep <dir>]

Prints one OK / NG line per check; exit code 0 when all pass.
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


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", action="store_true")
    ap.add_argument("--config", default="Release", choices=["Release", "Debug"])
    ap.add_argument("--keep", default=None, help="folder to copy the screenshots into")
    ap.add_argument("--ready-timeout", type=float, default=180.0)
    ap.add_argument("--spawn-timeout", type=float, default=60.0)
    args = ap.parse_args()

    rep = lib.Reporter()
    if args.build:
        r, errors, _ = lib.build_app(APP, args.config)
        if not rep.report(f"build {APP} {args.config}", r.returncode == 0 and not errors, (errors or [r.stdout[-300:]])[0]):
            return rep.finish()
    if not lib.check_exe_fresh(rep, APP, args.config):
        return rep.finish()

    def body(pipe, rep):
        lib.check(pipe, rep, "crowdapp.foliage selftest", "OK checks=7", lambda r: r == "OK checks=7")

        deadline = time.time() + args.spawn_timeout
        status = lib.send_retry(pipe, "crowd.status")
        while (lib.num(status, "agents") or 0) <= 0 and time.time() < deadline:
            time.sleep(0.5)
            status = lib.send_retry(pipe, "crowd.status")
        rep.report("start-up crowd spawned (agents > 0)", (lib.num(status, "agents") or 0) > 0, f"got: {status}")
        lib.check(pipe, rep, "crowdapp.terrain", "resolution=257, minY < maxY, crowd=1",
                  lambda r: r.startswith("OK") and lib.field(r, "resolution") == "257"
                  and lib.num(r, "minY") < lib.num(r, "maxY") and lib.field(r, "crowd") == "1")

        lib.check(pipe, rep, "crowd.update off", "OK", lambda r: r.startswith("OK"))
        # Slightly above the crowd square, looking down across it.
        lib.check(pipe, rep, "camera.setTarget 0 14 -40", "OK", lambda r: r == "OK")
        lib.check(pipe, rep, "camera.setYawPitch 0 0.35", "OK", lambda r: r == "OK")
        tmp_root = os.path.join(lib.REPO, "Build", "tmp")
        os.makedirs(tmp_root, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="crowdapp-terrain-", dir=tmp_root) as tmp:
            time.sleep(1.0)
            on_a = lib.capture(pipe, os.path.join(tmp, "crowd_on_a.png"))
            on_b = lib.capture(pipe, os.path.join(tmp, "crowd_on_b.png"))
            lib.check(pipe, rep, "crowdapp.terrain crowd=0", "crowd=0", lambda r: lib.field(r, "crowd") == "0")
            time.sleep(0.5)
            off = lib.capture(pipe, os.path.join(tmp, "crowd_off.png"))
            lib.check(pipe, rep, "crowdapp.terrain crowd=1", "crowd=1", lambda r: lib.field(r, "crowd") == "1")

            _, still_px, out = lib.imgdiff(on_a, on_b)
            rep.report("crowd=1 twice: 0 px changed (still frame)", still_px == 0, f"changedPx={still_px} {out[-200:]}")
            _, toggle_px, out = lib.imgdiff(on_a, off)
            rep.report("crowd=1 vs crowd=0: pixels changed", toggle_px is not None and toggle_px > 0,
                       f"changedPx={toggle_px} {out[-200:]}")

            first = lib.check(pipe, rep, "crowdapp.foliage place seed=3 extent=40", "tree, rock, bush > 0",
                              lambda r: r.startswith("OK") and all((lib.num(r, k) or 0) > 0 for k in ("tree", "rock", "bush")))
            time.sleep(1.0)
            foliage = lib.capture(pipe, os.path.join(tmp, "foliage.png"))
            second = lib.send_retry(pipe, "crowdapp.foliage place seed=3 extent=40")
            same = all(lib.field(first, k) == lib.field(second, k) for k in ("points", "tree", "rock", "bush"))
            rep.report("same seed places the same counts", first.startswith("OK") and same,
                       f"first: {first} second: {second}")
            lib.check(pipe, rep, "crowdapp.foliage clear", "OK cleared", lambda r: r == "OK cleared")

            if args.keep:
                os.makedirs(args.keep, exist_ok=True)
                for png in (on_a, off, foliage):
                    shutil.copy(png, args.keep)
                print(f"-- kept crowd_on_a.png, crowd_off.png, foliage.png in {args.keep}")

    lib.launch_checked(rep, APP, args.config, "crowd.status", body, args.ready_timeout, "CrowdTerrainScenario")
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
