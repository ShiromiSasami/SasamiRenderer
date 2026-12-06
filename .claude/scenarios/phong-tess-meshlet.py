"""Scenario for render.tessellation 2, the Phong tessellation on PhongTessMeshlet_AS/MS (task 20260829-todo165).

Compiles PhongTessMeshlet_AS/MS and Tessellation_HS with the repo's dxc (-WX), builds PBRApp Debug and Release with
build-app.ps1 (--no-build skips the builds), launches PBRApp Debug (headless, private pipe, D3D12 debug layer) and
checks, with render.meshshader 0 (with 1 the GBuffer loop draws only the dynamic-vertex items) down the Sponza
arcade (POSE):
  - render.tessellation: no argument -> tessellation=0, bad input -> ERR, 0 / 1 / 2 echo their value,
  - the tessellation 2 shot differs from the tessellation 0 shot (the tessellated scene is drawn; both
    tessellation paths drop patches 15 m or more away, so far geometry disappears),
  - tessellation 2 vs the HS/DS shot (tessellation 1): changed>8 at most MAX_CHANGED_PCT percent (the two paths
    split triangles differently: fractional_odd in hardware, a uniform lattice on the MS),
  - tessellation 2 with render.clusterdebug 1 (colour by source triangle) differs from clusterdebug 0 by at least
    MIN_DEBUG_PCT changed>8 (the AS/MS path draws: the HS/DS PS ignores clusterdebug), and tessellation 2 taken
    again stays within MAX_STABLE_PCT
    changed>8 of the first (the animated characters move between shots),
  - tessellation 0 at the end stays within MAX_STABLE_PCT of the first tessellation 0 shot,
  - the exe.log of this run has no "PhongTessMeshlet" failure line, no "debug layer UNAVAILABLE" line and only
    known harmless [D3D12] ids.
The app this script started is closed at the end. Shots go to Build/tmp/phong_tess_meshlet_scenario/ (look at
tess1.png and tess2.png side by side, and tess2_dbg1.png: one colour per source triangle).

  python .claude/scenarios/phong-tess-meshlet.py [--no-build]

Prints one OK / NG line per check; exit code 0 when all pass.
"""
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

APP = "PBRApp"
CONFIG = "Debug"
SHOT_DIR = os.path.join(lib.REPO, "Build", "tmp", "phong_tess_meshlet_scenario")
SETTLE_SECONDS = 1.5
MAX_CHANGED_PCT = 5.0
# The animated characters in the arcade move between shots, so two shots of the same setting are not
# bit-identical (2026-12-05: 0.2 % / 0.7 % changed>8 with tessellation 2 / 0).
MAX_STABLE_PCT = 1.5
# clusterdebug 1 recolours every tessellated surface, far more than the animation noise above; the HS/DS PS
# ignores it, so a fallback to HS/DS stays near MAX_STABLE_PCT.
MIN_DEBUG_PCT = 20.0
# Down the Sponza arcade (as gbuffer-fill-layout.py): columns and arches within 15 m get tessellated.
POSE = ["camera.setTarget -9 2 0", "camera.setYawPitch 1.5708 0.05"]
SHADER_DIR = os.path.join(lib.REPO, "Shaders")
SHADERS = [("Raster/Geometry/MeshShader/PhongTessMeshlet_AS.hlsl", "AS_PhongTessMeshlet", "as_6_5"),
           ("Raster/Geometry/MeshShader/PhongTessMeshlet_MS.hlsl", "MS_PhongTessMeshlet", "ms_6_5"),
           ("Raster/Geometry/Tessellation/Tessellation_HS.hlsl", "HSMain", "hs_6_0")]


def compile_shaders(rep):
    dxc = lib.find_dxc()
    ok = True
    for rel, entry, profile in SHADERS:
        out = os.path.join(SHOT_DIR, entry + ".cso")
        r = subprocess.run([dxc, "-nologo", "-WX", "-T", profile, "-E", entry, "-I", SHADER_DIR,
                            os.path.join(SHADER_DIR, rel), "-Fo", out], capture_output=True, text=True)
        ok &= rep.report(f"dxc -WX {profile} {entry}", r.returncode == 0, (r.stdout + r.stderr).strip()[-300:])
    return ok


def build(rep, config):
    r, errors, _ = lib.build_app(APP, config)
    return rep.report(f"build {APP} {config} (exit 0, no errors)", r.returncode == 0 and not errors,
                      f"exit {r.returncode} " + (errors[0] if errors else (r.stdout + r.stderr).strip()[-300:]))


def main():
    rep = lib.Reporter()
    report = rep.report
    os.makedirs(SHOT_DIR, exist_ok=True)
    if not compile_shaders(rep):
        return rep.finish()
    if "--no-build" not in sys.argv:
        if not (build(rep, CONFIG) & build(rep, "Release")):
            return rep.finish()

    applog = lib.exe_log_path(APP, CONFIG)
    pipe_name = f"SasamiRenderer.PhongTessMeshlet.{os.getpid()}"
    started = set()
    pipe = None
    try:
        started = lib.launch(APP, CONFIG, pipe_name)
        print(f"-- launched {APP} {CONFIG} pid={sorted(started)} pipe={pipe_name}")
        pipe = lib.Pipe(pipe_name, timeout=90)
        ready, reply = lib.wait_ready(pipe, "app.ui hide", 240)
        if not report(f"pipe ready ({lib.READY_STREAK} x app.ui hide -> OK in a row)", ready, f"last reply: {reply}"):
            raise RuntimeError("pipe not ready")

        lib.check(pipe, rep, "render.tessellation", "tessellation=0 (off by default)", lambda r: r == "OK tessellation=0")
        for bad in ["render.tessellation 3", "render.tessellation on", "render.tessellation -1"]:
            lib.check(pipe, rep, bad, "ERR", lambda r: r.startswith("ERR"))
        # render.gbuffer 0: PBRApp.settings.ini can keep a G-buffer debug view from another run (2026-12-06: view 6
        # made every shot near black).
        for cmd in ["render.gbuffer 0", "render.meshshader 0", "render.clusterdebug 0"] + POSE:
            lib.check(pipe, rep, cmd, "OK", lambda r: r.startswith("OK"))

        def shot(name):
            time.sleep(SETTLE_SECONDS)
            return lib.capture(pipe, os.path.join(SHOT_DIR, name + ".png"))

        def tess(value):
            lib.check(pipe, rep, f"render.tessellation {value}", f"tessellation={value}",
                      lambda r: r == f"OK tessellation={value}")

        off_first = shot("tess0")
        tess(1)
        hw = shot("tess1")
        tess(2)
        ms = shot("tess2")
        lib.check(pipe, rep, "render.clusterdebug 1", "OK", lambda r: r.startswith("OK"))
        ms_dbg = shot("tess2_dbg1")
        lib.check(pipe, rep, "render.clusterdebug 0", "OK", lambda r: r.startswith("OK"))
        ms_again = shot("tess2_again")
        tess(0)
        off_again = shot("tess0_again")

        _, px, out = lib.imgdiff(off_first, ms)
        report("tessellation 2 vs 0 differ (the tessellated scene is drawn)", px is not None and px > 0,
               out.strip()[-300:])
        pct, px, out = lib.imgdiff(hw, ms)
        print(f"-- tessellation 2 vs 1: changed>8={pct} % changedPx={px}")
        report(f"tessellation 2 vs 1 (HS/DS): changed>8 <= {MAX_CHANGED_PCT} %",
               pct is not None and pct <= MAX_CHANGED_PCT, out.strip()[-300:])
        pct, px, out = lib.imgdiff(ms, ms_dbg)
        report(f"tessellation 2: clusterdebug 1 vs 0 changed>8 >= {MIN_DEBUG_PCT} % (the AS/MS path draws)",
               pct is not None and pct >= MIN_DEBUG_PCT, f"changedPx={px} ({pct}%)")
        pct, px, out = lib.imgdiff(ms, ms_again)
        report(f"tessellation 2 first vs again: changed>8 <= {MAX_STABLE_PCT} %",
               pct is not None and pct <= MAX_STABLE_PCT, f"changedPx={px} ({pct}%)")
        pct, px, out = lib.imgdiff(off_first, off_again)
        report(f"tessellation 0 first vs after turning it off: changed>8 <= {MAX_STABLE_PCT} %",
               pct is not None and pct <= MAX_STABLE_PCT, f"changedPx={px} ({pct}%)")
    except Exception as e:  # noqa: BLE001 - any failure is a NG line, not a traceback
        report("scenario ran", False, f"{type(e).__name__}: {e}")
    finally:
        if pipe:
            pipe.close()
        lib.close(started)

    text = lib.log_since(applog, 0)
    failures = [l for l in text.splitlines()
                if "PhongTessMeshlet" in l and ("fail" in l or "not available" in l or "not used" in l)]
    report("exe.log has no PhongTessMeshlet failure line", not failures, failures[0][:300] if failures else "")
    report("D3D12 debug layer was enabled (no 'debug layer UNAVAILABLE' line)",
           "debug layer UNAVAILABLE" not in text, "install the Graphics Tools optional feature")
    lines, ids, unknown = lib.d3d12_lines(text)
    print(f"-- [D3D12] lines this run: {len(lines)} ids={ids}")
    report("no unknown [D3D12] debug-layer ids", not unknown, unknown[0][:300] if unknown else "")
    print(f"-- shots in {SHOT_DIR}")
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
