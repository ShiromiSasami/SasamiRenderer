"""Skinned toon character in ToonApp: head-bone frame, skinned inverted hull, front-hair shadow march (task todo059).

What it checks:
  static (always run)
  - DeferredLighting_PS (ps_6_6), ToonOutline_VS and ToonOutlineSkinned_VS (vs_6_6) compile with dxc -WX
  runtime (skipped with --static; ToonApp <config> must be built, or pass --build)
  - exe.log: the avatar loaded as a skinned model with a head joint, and toon materials were applied
  - toon.character rejects an unknown argument and time=abc
  - sway=0 time=0: head forward ~(0,0,-1), centre ~1.45 m above the character origin (1.2, 0, -2.8)
  - sway=0 time=2.2 (target 0.5 m to the right): forward turns toward +x by more than 10 degrees, and
    forward / right / up stay orthonormal
  - toon.face / toon.hair / toon.headnormal report the same forward / right / up / centre (SetToonHeadFrame)
  - with sway=0 two captures are identical (changedPx 0); time 0 vs 2.2 differs (the skinned head moved)
  - `toon outlineWidth=0` changes the image (hull on; look at the kept PNG for the outline around the character)
  - toon.hairshadow on vs off changes the image (the front-hair march still finds hair)
  - exe.log has no DeferredLighting_PS / ToonOutline compile or PSO failure
  - PNGs go to Build/tmp/toon_head_*/ and are removed at the end (--keep <dir> copies them)
Run:      python -I .claude/scenarios/toon-head-follow.py [--static] [--build] [--config Release|Debug] [--keep <dir>]
Expected: one OK / NG line per check, last line PASS, exit code 0 (ToonApp is started and closed by the script).
"""
import argparse
import math
import os
import shutil
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

APP = "ToonApp"
SHADERS = os.path.join(lib.REPO, "Shaders")
COMPILE = [
    ("ps_6_6", "PSMain", os.path.join(SHADERS, "Raster", "Lighting", "Deferred", "DeferredLighting_PS.hlsl")),
    ("vs_6_6", "VSMain", os.path.join(SHADERS, "Raster", "Toon", "ToonOutline_VS.hlsl")),
    ("vs_6_6", "VSMain", os.path.join(SHADERS, "Raster", "Toon", "ToonOutlineSkinned_VS.hlsl")),
]
# Same camera as the other ToonApp scenarios; the character stands at (1.2, 0, -2.8) facing it.
POSE = ["app.ui hide", "camera.setTarget 0 1.5 -7.5", "camera.setYawPitch 0 0.15"]
CHARACTER = (1.2, 0.0, -2.8)


def static_checks(rep):
    dxc = lib.find_dxc()
    rep.report("dxc.exe found", dxc is not None, "set DXC_EXECUTABLE")
    for profile, entry, path in COMPILE if dxc else []:
        r = subprocess.run([dxc, "-T", profile, "-E", entry, "-WX", "-I", SHADERS, "-Fo", os.devnull, path],
                           capture_output=True, text=True)
        rep.report(f"dxc -WX {os.path.basename(path)}", r.returncode == 0, (r.stderr or r.stdout).strip()[:300])


def dot(a, b):
    return sum(x * y for x, y in zip(a, b))


def close_to(a, b, tol):
    return a is not None and len(a) == 3 and all(abs(x - y) <= tol for x, y in zip(a, b))


def runtime_checks(rep, config, keep):
    ok = lambda r: r.startswith("OK")  # noqa: E731
    err = lambda r: r.startswith("ERR")  # noqa: E731
    log_path = lib.exe_log_path(APP, config)
    log_start = lib.log_size(log_path)
    tmp_root = os.path.join(lib.REPO, "Build", "tmp")
    os.makedirs(tmp_root, exist_ok=True)
    work = tempfile.mkdtemp(prefix="toon_head_", dir=tmp_root)
    pipe_name = f"sasami_toon_head_{os.getpid()}"
    pids = set()
    pipe = None
    try:
        pids = lib.launch(APP, config, pipe_name)
        pipe = lib.Pipe(pipe_name, 60)
        ready, reply = lib.wait_ready(pipe, "app.ui hide", 180)
        rep.report("pipe ready (app.ui hide)", ready, reply)
        if not ready:
            return
        for cmd in POSE:
            lib.send_retry(pipe, cmd)

        log = lib.log_since(log_path, log_start)
        rep.report("exe.log: skinned avatar loaded with a head joint",
                   "ToonCharacter: skinned avatar loaded, head joint" in log and "head frame stays fixed" not in log)
        rep.report("exe.log: toon materials applied", "ToonCharacter: toon materials applied to" in log)

        lib.check(pipe, rep, "toon.character bogus", "unknown argument rejected", err)
        lib.check(pipe, rep, "toon.character time=abc", "time=abc rejected", err)

        def frame(t):
            lib.send_retry(pipe, f"toon.character sway=0 time={t}")
            time.sleep(0.5)  # the new target reaches the pose one frame later and the frame the one after
            return lib.send_retry(pipe, "toon.character")

        rest = frame(0)
        rep.report("toon.character answers OK with sway=0", ok(rest) and lib.num(rest, "sway") == 0, rest)
        fwd0 = lib.vec(rest, "forward")
        center0 = lib.vec(rest, "center")
        rep.report("time 0: forward ~(0,0,-1)", close_to(fwd0, (0.0, 0.0, -1.0), 0.05), f"forward={fwd0}")
        rep.report("time 0: centre ~1.45 m above the character origin",
                   close_to(center0, (CHARACTER[0], CHARACTER[1] + 1.45, CHARACTER[2]), 0.1), f"center={center0}")

        turned = frame(2.2)
        fwd1, right1, up1 = (lib.vec(turned, k) for k in ("forward", "right", "up"))
        center1 = lib.vec(turned, "center")
        angle = math.degrees(math.acos(max(-1.0, min(1.0, dot(fwd0, fwd1))))) if fwd0 and fwd1 else None
        rep.report("time 2.2: forward turns toward +x by > 10 deg",
                   angle is not None and angle > 10.0 and fwd1[0] > 0.0, f"angle={angle} forward={fwd1}")
        ortho = fwd1 and right1 and up1 and max(abs(dot(fwd1, right1)), abs(dot(fwd1, up1)),
                                                abs(dot(right1, up1))) < 1e-3
        rep.report("time 2.2: forward / right / up orthonormal", bool(ortho), f"right={right1} up={up1}")

        face = lib.send_retry(pipe, "toon.face")
        hair = lib.send_retry(pipe, "toon.hair")
        head = lib.send_retry(pipe, "toon.headnormal")
        rep.report("toon.face forward / right follow the head",
                   close_to(lib.vec(face, "forward"), fwd1, 1e-3) and close_to(lib.vec(face, "right"), right1, 1e-3),
                   face)
        rep.report("toon.hair up follows the head", close_to(lib.vec(hair, "up"), up1, 1e-3), hair)
        rep.report("toon.headnormal centre follows the head", close_to(lib.vec(head, "center"), center1, 1e-3), head)

        def shoot(name):
            time.sleep(0.8)
            return lib.capture(pipe, os.path.join(work, name))

        frame(0)
        a = shoot("rest_a.png")
        b = shoot("rest_b.png")
        _, px, _ = lib.imgdiff(a, b)
        rep.report("sway=0: two captures are identical (changedPx 0)", px == 0, f"changedPx={px}")
        frame(2.2)
        c = shoot("turned.png")
        _, px, _ = lib.imgdiff(a, c)
        rep.report("time 0 vs 2.2: the skinned head moved (changedPx > 0)", px is not None and px > 0, f"changedPx={px}")

        width = lib.num(lib.send_retry(pipe, "toon"), "outlineWidth")
        rep.report("toon prints outlineWidth", width is not None)
        if width is not None:
            lib.check(pipe, rep, "toon outlineWidth=0", "OK", ok)
            d = shoot("no_outline.png")
            lib.send_retry(pipe, f"toon outlineWidth={width}")
            _, px, _ = lib.imgdiff(c, d)
            rep.report("outlineWidth 0 changes the image (changedPx > 0)", px is not None and px > 0, f"changedPx={px}")

        lib.check(pipe, rep, "toon.hairshadow on", "OK", ok)
        e = shoot("hairshadow_on.png")
        lib.check(pipe, rep, "toon.hairshadow off", "OK", ok)
        f = shoot("hairshadow_off.png")
        _, px, _ = lib.imgdiff(e, f)
        rep.report("toon.hairshadow on vs off changes the image (changedPx > 0)", px is not None and px > 0,
                   f"changedPx={px}")

        if keep:
            os.makedirs(keep, exist_ok=True)
            for name in os.listdir(work):
                if name.endswith(".png"):
                    shutil.copy2(os.path.join(work, name), keep)
    except (OSError, RuntimeError, TypeError, ValueError) as e:
        rep.report("scenario ran without exceptions", False, str(e))
    finally:
        if pipe:
            pipe.close()
        lib.close(pids)
        shutil.rmtree(work, ignore_errors=True)

    log = lib.log_since(log_path, log_start)
    bad = [l for l in log.splitlines()
           if ("DeferredLighting_PS" in l or "ToonOutline" in l) and ("fail" in l.lower() or "error" in l.lower())]
    rep.report("exe.log has no DeferredLighting_PS / ToonOutline failure", not bad, "; ".join(bad[:3]))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--static", action="store_true")
    ap.add_argument("--build", action="store_true")
    ap.add_argument("--config", default="Release")
    ap.add_argument("--keep", default="")
    args = ap.parse_args()
    rep = lib.Reporter()

    static_checks(rep)
    if args.static:
        return rep.finish()
    if args.build:
        r, errors, exists = lib.build_app(APP, args.config)
        rep.report(f"build {APP} {args.config}", r.returncode == 0 and exists and not errors,
                   f"exit={r.returncode} errors={errors[:3]}")
        if not rep.ok:
            return rep.finish()
    elif not lib.check_exe_fresh(rep, APP, args.config):
        return rep.finish()
    runtime_checks(rep, args.config, args.keep)
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
