"""3D Gaussian Splatting: `splat` command, .ply loading and the GaussianSplats pass (task 20261111-gaussian-splat-load).

Launches PBRApp (default Release, headless, private pipe, session files moved aside by lib.fresh_session), then:
splat selftest passes; a synthetic INRIA-layout .ply (degree-3 SH, written to a temp folder) loads through
`splat load` + polling `splat info` (count, SH degree, bounds, pass in the graph); the order gets sorted;
render.gputime lists GaussianSplats with a time; sh=0 cuts the SH; a missing file and bad arguments give ERR;
`splat off` empties it. With --ply <scene.ply> (a trained scene, e.g. INRIA's) it also loads that file, prints
count / loadMs / uploadMs / sortMs / GPU ms, looks down at its bounds from above and saves on / off screenshots
under Build/tmp/; it checks only that they differ, the look itself is for the eye.

  python -I .claude/scenarios/gaussian-splat-load.py [--config Release|Debug] [--build] [--ply PATH]

Prints one OK / NG line per check; exit code 0 when all pass.
"""
import argparse
import math
import os
import re
import shutil
import struct
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402
from sasami_lib import field, num, vec  # noqa: E402

APP = "PBRApp"
GRID = 16   # GRID^3 splats


def write_ply(path, grid):
    """INRIA property order with normals and 45 f_rest; a cube of small splats around (0, 1, 0)."""
    names = ["x", "y", "z", "nx", "ny", "nz", "f_dc_0", "f_dc_1", "f_dc_2"] + [f"f_rest_{i}" for i in range(45)] + \
        ["opacity", "scale_0", "scale_1", "scale_2", "rot_0", "rot_1", "rot_2", "rot_3"]
    header = "ply\nformat binary_little_endian 1.0\nelement vertex %d\n" % grid ** 3
    header += "".join(f"property float {n}\n" for n in names) + "end_header\n"
    with open(path, "wb") as f:
        f.write(header.encode("ascii"))
        for i in range(grid ** 3):
            x, y, z = i % grid, (i // grid) % grid, i // (grid * grid)
            p = [(x / (grid - 1) - 0.5) * 2, -(1 + (y / (grid - 1) - 0.5) * 2), (z / (grid - 1) - 0.5) * 2]
            dc = [x / grid * 3 - 1.5, y / grid * 3 - 1.5, z / grid * 3 - 1.5]
            rest = [0.05 * ((i + k) % 7 - 3) for k in range(45)]
            values = p + [0, 0, 0] + dc + rest + [2.0, math.log(0.05), math.log(0.03), math.log(0.02), 1, 0.1, 0.2, 0.3]
            f.write(struct.pack("<%df" % len(values), *values))


def wait_loaded(pipe, seconds):
    deadline = time.time() + seconds
    r = ""
    while time.time() < deadline:
        r = lib.send_retry(pipe, "splat info")
        if field(r, "state") != "loading":
            return r
        time.sleep(0.5)
    return r


def gpu_ms(pipe):
    r = lib.send_retry(pipe, "render.gputime")
    m = re.search(r"GaussianSplats_\d+=([0-9.]+)", r)
    return (float(m.group(1)) if m else None), r


def body(pipe, rep, work, real_ply):
    def check(cmd, name, predicate):
        return lib.check(pipe, rep, cmd, name, predicate)

    ok = lambda r: r.startswith("OK")
    st = check("splat selftest", "selftest passes", lambda r: r.startswith("OK checks="))
    print(f"-- {st}")
    check("splat info", "empty at start", lambda r: ok(r) and field(r, "state") == "empty")
    check("splat load", "load without a path: usage", lambda r: r.startswith("ERR usage"))
    check("splat bogus", "unknown subcommand: usage", lambda r: r.startswith("ERR usage"))
    check(f"splat load {work}/x.ply sh=4", "sh out of range", lambda r: r == "ERR sh must be 0..3")

    missing = os.path.join(work, "missing.ply")
    check(f"splat load {missing}", "missing file: load starts", ok)
    r = wait_loaded(pipe, 30)
    rep.report("missing file: info reports cannot open", r.startswith("ERR") and "cannot open" in r, f"got: {r[:300]}")

    ply = os.path.join(work, "synthetic splats.ply")   # a space in the path on purpose
    write_ply(ply, GRID)
    count = GRID ** 3
    check(f"splat load {ply}", "synthetic: load starts", ok)
    r = wait_loaded(pipe, 60)
    rep.report("synthetic: loaded with SH 3, in the graph",
               ok(r) and field(r, "state") == "loaded" and num(r, "count") == count and num(r, "sh") == 3
               and num(r, "fileSh") == 3 and num(r, "inGraph") == 1, f"got: {r[:400]}")
    bounds = field(r, "bounds").split("..")
    lo, hi = (vec(f"b={bounds[0]}", "b"), vec(f"b={bounds[1]}", "b")) if len(bounds) == 2 else (None, None)
    rep.report("synthetic: bounds are the y-flipped cube (y 0..2)",
               lo and hi and abs(lo[1]) < 1e-3 and abs(hi[1] - 2) < 1e-3 and abs(lo[0] + 1) < 1e-3,
               f"bounds={field(r, 'bounds')}")
    time.sleep(1.0)
    r = check("splat info", "synthetic: sorted at least once", lambda r: ok(r) and num(r, "sorts") >= 1)
    ms, raw = gpu_ms(pipe)
    rep.report("render.gputime lists GaussianSplats", ms is not None, f"got: {raw[:300]}")
    print(f"-- synthetic count={count} loadMs={field(r, 'loadMs')} uploadMs={field(r, 'uploadMs')} "
          f"sortMs={field(r, 'sortMs')} gpuMs={ms}")

    check(f"splat load {ply} sh=0", "sh=0: load starts", ok)
    r = wait_loaded(pipe, 60)
    rep.report("sh=0: loaded with SH 0 (file has 3)", ok(r) and num(r, "sh") == 0 and num(r, "fileSh") == 3,
               f"got: {r[:300]}")

    if real_ply:
        check(f"splat load {real_ply}", "real scene: load starts", ok)
        r = wait_loaded(pipe, 600)
        rep.report("real scene: loaded", ok(r) and field(r, "state") == "loaded", f"got: {r[:400]}")
        time.sleep(2.0)
        r = lib.send_retry(pipe, "splat info")
        ms, _ = gpu_ms(pipe)
        print(f"-- real count={field(r, 'count')} sh={field(r, 'sh')} loadMs={field(r, 'loadMs')} "
              f"uploadMs={field(r, 'uploadMs')} sortMs={field(r, 'sortMs')} gpuMs={ms} bounds={field(r, 'bounds')}")
        bounds = field(r, "bounds").split("..")
        if len(bounds) == 2:
            # Look straight down at the bounds from above: PBRApp's courtyard is open to the sky, while a side
            # view from the default camera hits the Sponza walls. Pitch 1.5 rad looks down.
            lo, hi = vec(f"b={bounds[0]}", "b"), vec(f"b={bounds[1]}", "b")
            center = [(a + b) / 2 for a, b in zip(lo, hi)]
            extent = max(b - a for a, b in zip(lo, hi))
            lib.send_retry(pipe, f"camera.setTarget {center[0]} {hi[1] + 1.2 * extent} {center[2]}")
            lib.send_retry(pipe, "camera.setYawPitch 0 1.5")
            time.sleep(1.0)
        stamp = time.strftime('%Y%m%d_%H%M%S')
        shot = os.path.join(lib.REPO, "Build", "tmp", f"gaussian_splat_{stamp}_on.png")
        lib.capture(pipe, shot)
        check("splat off", "real scene: off", lambda r: ok(r) and field(r, "state") == "empty")
        time.sleep(1.0)
        shot_off = os.path.join(lib.REPO, "Build", "tmp", f"gaussian_splat_{stamp}_off.png")
        lib.capture(pipe, shot_off)
        changed, px, raw = lib.imgdiff(shot, shot_off)
        rep.report("real scene: the splats change the image (on vs off)", bool(px), raw.strip()[:200])
        print(f"-- screenshots (look by eye): {shot} / {shot_off} changed>8={changed}% px={px}")

    check("splat off", "off: empty again", lambda r: ok(r) and field(r, "state") == "empty")
    check("splat info", "off: info stays empty", lambda r: ok(r) and field(r, "state") == "empty")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--config", default="Release", choices=["Release", "Debug"])
    ap.add_argument("--build", action="store_true")
    ap.add_argument("--ply", default="", help="a trained scene .ply to load and measure (optional)")
    ap.add_argument("--ready-timeout", type=float, default=180.0)
    args = ap.parse_args()

    rep = lib.Reporter()
    if args.build:
        r, errors, _ = lib.build_app(APP, args.config)
        rep.report(f"{APP} {args.config} builds", r.returncode == 0 and not errors, "; ".join(errors[:3]))
    if not lib.check_exe_fresh(rep, APP, args.config):
        return rep.finish()
    tmp_root = os.path.join(lib.REPO, "Build", "tmp")
    os.makedirs(tmp_root, exist_ok=True)
    work = tempfile.mkdtemp(prefix="gaussian_splat_", dir=tmp_root)
    try:
        with lib.fresh_session(APP):
            lib.launch_checked(rep, APP, args.config, "splat info",
                               lambda pipe, r: body(pipe, r, work, args.ply), args.ready_timeout, "SplatScenario")
    except RuntimeError as e:
        rep.report("session files handled", False, str(e))
    finally:
        shutil.rmtree(work, ignore_errors=True)
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
