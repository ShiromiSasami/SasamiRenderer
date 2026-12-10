"""Sparse GI probe layout (task 20260903-todo111) on PBRApp: fewer stored probes, same lighting as the dense grid.

What it checks (GlobalIlluminationSystem::ReallocProbeLayout -> IrradianceProbeGrid::SetProbeMask -> index maps after the
visibility block -> GI_GridProbeIndex in GI_SampleProbeGrid / GI_ProbeBounce / GI_ProbeUpdate_CS / DebugProbeGrid_PS):
  - optional --build: PBRApp <config> builds with no error lines
  - render.gisparse 2 / "x" answer ERR
  - render.gisparse 1: probes < gridProbes, probes > 0, probeMB smaller than the dense layout's
  - render.gisparse 0: probes == gridProbes
  - each layout bakes to the end (render.gibake probes N/N)
  - IndirectIrradiance at two cameras (Bistro roofs from above, the default start view):
    sparse vs dense mean luma within 3 %, and changedPx printed next to dense vs dense (rebake noise).
    Until 2026-12-06 the bake jittered its rays by dispatch frame, which differs per layout, so sparse vs dense
    differed per probe (roof 419400 px; start view mean luma 12 % apart in one Debug run). The jitter now advances per
    bake pass, so both layouts trace the same rays (with the frame term at 0 they differed by 747 px).
  - probe spheres (render.gi probes 1, lit view from above the roofs) differ between sparse and dense by > 1000 px; whether the
    sparse spheres sit only near geometry has to be seen in the kept PNGs (sparse_spheres / dense_spheres)
  - exe.log has "[GI] probe mask: kept" and an [Exit] line, and no "Present failed" (device removed / hung)
PBRApp saves its scene / settings / probe cache on exit; the script copies them before launch and puts them back.
Run:      python -I .claude/scenarios/gi-probe-sparse.py [--build] [--config Release|Debug] [--keep <dir>]
Expected: one OK / NG line per check, last line PASS, exit code 0.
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
VIEWS = {
    "roof": ["camera.setTarget 60 40 -40", "camera.setYawPitch 0 0.7"],
    "start": None,  # camera as loaded
}
# changedPx between two shots 1 s apart below which a view counts as settled. The start view keeps moving in every
# layout (2026-12-06 Debug: sparse 1340, dense 1303, dense2 1041 px; the curtain hem in front of the camera, by eye).
SETTLE_PX = {"roof": 100, "start": 3000}


def wait_bake(pipe, seconds):
    deadline = time.time() + seconds
    reply = ""
    while time.time() < deadline:
        reply = lib.send_retry(pipe, "render.gibake")
        probes = lib.field(reply, "probes").split("/")
        if lib.field(reply, "baked") == "1" and len(probes) == 2 and probes[0] == probes[1] and probes[0] != "0":
            # The bounce passes run after the first full pass.
            gi = lib.send_retry(pipe, "render.gi")
            if lib.field(gi, "bakePass") == lib.field(gi, "bouncePasses"):
                return True, reply
        time.sleep(0.5)
    return False, reply


def settled_shot(pipe, path, work, limit=100):
    a = lib.capture(pipe, path)
    px = None
    for _ in range(10):
        time.sleep(1.0)
        b = lib.capture(pipe, os.path.join(work, "settle.png"))
        _, px, _ = lib.imgdiff(a, b)
        shutil.copy2(b, a)
        if px is not None and px < limit:
            break
    return a, px


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", action="store_true")
    ap.add_argument("--config", default="Release")
    ap.add_argument("--bake-timeout", type=float, default=180.0)
    ap.add_argument("--keep", default=None, help="copy the captured PNGs here")
    args = ap.parse_args()
    rep = lib.Reporter()

    if args.build:
        r, errors, exists = lib.build_app(APP, args.config)
        rep.report(f"build {APP} {args.config}", r.returncode == 0 and exists and not errors,
                   f"exit={r.returncode} errors={errors[:3]}")
        if not rep.ok:
            return rep.finish()

    others = lib.app_pids(APP)
    rep.report(f"no other {APP}.exe is running", not others, f"pids {sorted(others)}")
    if not rep.ok:
        return rep.finish()

    log_path = lib.exe_log_path(APP, args.config)
    tmp_root = os.path.join(lib.REPO, "Build", "tmp")
    os.makedirs(tmp_root, exist_ok=True)
    work = tempfile.mkdtemp(prefix="gi_sparse_", dir=tmp_root)
    for name in SAVED:
        src = os.path.join(lib.REPO, name)
        if os.path.exists(src):
            shutil.copy2(src, os.path.join(work, name))
    pipe_name = f"sasami_gisparse_{os.getpid()}"
    pids = set()
    pipe = None
    shots = {}
    try:
        pids = lib.launch(APP, args.config, pipe_name)
        pipe = lib.Pipe(pipe_name, 60)
        ready, reply = lib.wait_ready(pipe, "render.gibake", 90)
        rep.report("render.gibake answers OK", ready, reply)
        if not ready:
            return rep.finish()

        ok = lambda r: r.startswith("OK")
        lib.check(pipe, rep, "render.indirect gi", "gi=1", lambda r: lib.field(r, "gi") == "1")
        lib.check(pipe, rep, "render.gibake continuous off", "continuous=0",
                  lambda r: lib.field(r, "continuous") == "0")
        for bad in ("2", "x"):
            lib.check(pipe, rep, f"render.gisparse {bad}", "ERR", lambda r: r.startswith("ERR"))
        for cmd in ("render.exposure auto off", "render.exposure 0.15", "render.gbuffer IndirectIrradiance"):
            lib.check(pipe, rep, cmd, "OK", ok)
        start_cam = lib.send_retry(pipe, "camera.get")

        sizes = {}
        layouts = [("sparse", "1"), ("dense", "0"), ("dense2", None)]
        for tag, value in layouts:
            if value is not None:
                reply = lib.send_retry(pipe, f"render.gisparse {value}")
                probes, grid_probes = lib.num(reply, "probes"), lib.num(reply, "gridProbes")
                sizes[tag] = (probes, grid_probes, lib.num(reply, "probeMB"))
                print(f"-- {tag}: {reply}")
                if value == "1":
                    rep.report("render.gisparse 1: 0 < probes < gridProbes",
                               probes is not None and grid_probes is not None and 0 < probes < grid_probes, reply)
                else:
                    rep.report("render.gisparse 0: probes == gridProbes",
                               probes is not None and probes == grid_probes, reply)
            else:
                # Dense rebake: the bake's per-frame ray jitter makes two bakes differ, the noise floor below.
                lib.check(pipe, rep, "render.gibake start", "OK", ok)
            done, reply = wait_bake(pipe, args.bake_timeout)
            rep.report(f"{tag} bake finished", done, reply)
            if not done:
                return rep.finish()
            for view, cmds in VIEWS.items():
                for cmd in (cmds or []):
                    lib.send_retry(pipe, cmd)
                if cmds is None and start_cam.startswith("OK"):
                    pos = lib.vec(start_cam, "target")
                    yaw, pitch = lib.num(start_cam, "yaw"), lib.num(start_cam, "pitch")
                    if pos and yaw is not None and pitch is not None:
                        lib.send_retry(pipe, "camera.setTarget " + " ".join(f"{v:g}" for v in pos))
                        lib.send_retry(pipe, f"camera.setYawPitch {yaw:g} {pitch:g}")
                limit = SETTLE_PX[view]
                path, px = settled_shot(pipe, os.path.join(work, f"{tag}_{view}.png"), work, limit)
                rep.report(f"{tag} {view}: frame settles (< {limit} px)", px is not None and px < limit,
                           f"changedPx={px}")
                shots[(tag, view)] = path
            if tag in ("sparse", "dense"):
                # Probe spheres (DebugProbeGrid) over the lit frame from above the roofs (the start view faces a
                # wall): the sparse layout drops the spheres in empty air. Auto exposure: the fixed 0.15 leaves the
                # lit frame black.
                for cmd in VIEWS["roof"]:
                    lib.send_retry(pipe, cmd)
                for cmd in ("render.gbuffer 0", "render.exposure auto on", "render.gi probes 1"):
                    lib.check(pipe, rep, cmd, "OK", ok)
                path, _ = settled_shot(pipe, os.path.join(work, f"{tag}_spheres.png"), work)
                shots[(tag, "spheres")] = path
                for cmd in ("render.gi probes 0", "render.exposure auto off", "render.exposure 0.15",
                            "render.gbuffer IndirectIrradiance"):
                    lib.check(pipe, rep, cmd, "OK", ok)

        if "sparse" in sizes and "dense" in sizes and None not in (sizes["sparse"][2], sizes["dense"][2]):
            rep.report("sparse probeMB < dense probeMB", sizes["sparse"][2] < sizes["dense"][2],
                       f"{sizes['sparse'][2]} vs {sizes['dense'][2]}")

        for view in VIEWS:
            s, d, d2 = shots[("sparse", view)], shots[("dense", view)], shots[("dense2", view)]
            ls, ld = lib.mean_luma([s, d], work)
            _, px_sd, _ = lib.imgdiff(s, d)
            _, px_dd, _ = lib.imgdiff(d, d2)
            print(f"-- {view}: sparse vs dense changedPx={px_sd}, dense vs dense rebake changedPx={px_dd}, "
                  f"luma {ls:.2f} / {ld:.2f}")
            rep.report(f"{view}: sparse mean luma within 3 % of dense", ld > 0 and abs(ls - ld) / ld < 0.03,
                       f"{ls:.2f} vs {ld:.2f}")
        _, px_spheres, _ = lib.imgdiff(shots[("sparse", "spheres")], shots[("dense", "spheres")])
        rep.report("probe spheres: sparse view differs from dense (> 1000 px)",
                   px_spheres is not None and px_spheres > 1000, f"changedPx={px_spheres}")
        if args.keep:
            os.makedirs(args.keep, exist_ok=True)
            for path in shots.values():
                shutil.copy2(path, args.keep)
    except (OSError, RuntimeError, ValueError, KeyError) as e:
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
                os.remove(target)
        shutil.rmtree(work, ignore_errors=True)

    log = lib.log_since(log_path, 0)
    rep.report("exe.log has the probe mask line", "[GI] probe mask: kept" in log)
    rep.report("exe.log has an [Exit] line", "[Exit]" in log)
    bad = [line for line in log.splitlines() if "Present failed" in line]
    rep.report("exe.log has no Present failed (device removed)", not bad,
               f"{len(bad)} lines, first: {bad[0]}" if bad else "")
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
