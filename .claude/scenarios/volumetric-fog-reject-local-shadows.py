"""Scenario for the froxel fog's history clamp and shadowed / culled local lights (task
20261205-volumetric-fog-history-and-punctual: VF-1c-2 reject, VF-2b localshadows, VF-2c cull).

Checks:
  - --build: PBRApp builds with build-app.ps1 (--config Release|Debug).
  - --launch: PBRApp from a fresh session (headless, private pipe), Sponza corridor, one shadowed point light and
    one spot light:
      render.fog on froxel density=0.08 local=3 -> reply has reject=1 localshadows=1 cull=1; reject=x -> ERR;
      two shots with everything on (noise floor of the temporal jitter);
      (auto exposure off; differences are imgdiff changed>8 percent, noise floor = two shots with everything on)
      VF-2b: localshadows=0 vs on -> changed>8 > max(MIN_CHANGED_PCT, 3 x noise floor);
      VF-2c: cull=0 vs a cull=1 shot just before -> changed>8 <= that threshold (culling only skips work);
      VF-1c-2: the point light is moved by MOVE and shot at once, for reject=1 and reject=0; the shot is compared
        with the converged image at the new position: reject=1 differs less than reject=0 (shorter ghost trail);
      cost: render.gputime VolumetricFog (median of 5) with all on, reject=0, localshadows=0, cull=0, and with
        EXTRA_LIGHTS more small point lights for cull=1 / cull=0, printed as `-- gpu` lines (not judged).
  Images go to Build/tmp/volumetric_fog_reject/ (or --keep <dir>) and are left there to look at.

  python -I .claude/scenarios/volumetric-fog-reject-local-shadows.py [--build] [--launch] [--config Release|Debug] [--keep <dir>]

Prints one OK / NG line per check; exit code 0 when all pass. Nothing is written outside Build/tmp unless --keep
(the PBRApp session files are moved aside and restored by lib.fresh_session).
"""
import argparse
import os
import re
import statistics
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

APP = "PBRApp"
# Sponza corridor looking +x along the pillars (as in 20260917-todo083.py).
# Auto exposure off: it trails a brightness change for seconds and would swamp the fog differences.
POSE = ["render.exposure auto off", "render.localshadowslots order", "camera.setTarget -9 2 0", "camera.setYawPitch 1.5708 0.05"]
POINT_AT = "-4,3,0"
MOVE_AT = "4,3,0"
POINT_OPTS = "range=20 intensity=40 color=1,0.85,0.6"
SPOT_ADD = "light.spot add 0 6 2 pitch=-60 outer=35 inner=25 range=15 intensity=60 color=0.6,0.8,1"
FOG_ON = "render.fog on froxel density=0.08 local=3 temporal=1 reject=1 localshadows=1 cull=1"
SETTLE_SECONDS = 2.0
WARMUP_SECONDS = 10.0
MIN_CHANGED_PCT = 1.0   # imgdiff changed>8 percent; its changedPx counts any difference and is ~100% here
EXTRA_LIGHTS = 24


def ok(r):
    return r.startswith("OK")


def fog_ms(pipe):
    values = []
    for _ in range(5):
        m = re.search(r"VolumetricFog_\d+=([0-9.]+)", lib.send_retry(pipe, "render.gputime"))
        if m:
            values.append(float(m.group(1)))
        time.sleep(0.3)
    return statistics.median(values) if values else None


def body_factory(work):
    def shot(pipe, name, settle=SETTLE_SECONDS):
        time.sleep(settle)
        return lib.capture(pipe, os.path.join(work, name + ".png"))

    def body(pipe, rep):
        for cmd in POSE + ["light.point clear", "light.spot clear"]:
            lib.check(pipe, rep, cmd, "OK", ok)
        lib.check(pipe, rep, f"light.point add {POINT_AT.replace(',', ' ')} {POINT_OPTS}", "OK", ok)
        lib.check(pipe, rep, SPOT_ADD, "OK", ok)
        r = lib.check(pipe, rep, FOG_ON, "enabled=1 mode=froxel reject=1 localshadows=1 cull=1",
                      lambda r: ok(r) and lib.field(r, "enabled") == "1" and lib.field(r, "mode") == "froxel"
                      and lib.field(r, "reject") == "1" and lib.field(r, "localshadows") == "1"
                      and lib.field(r, "cull") == "1")
        lib.check(pipe, rep, "render.fog reject=x", "ERR", lambda r: r.startswith("ERR"))
        time.sleep(1.0)
        lib.check(pipe, rep, "light.point list", "point light 0 holds a shadow slot (shadow=1)",
                  lambda r: re.search(r"\[0 [^\]]*shadow=1", r) is not None)

        # Right after launch the scene still changes for a few seconds (objects and their shading); wait it out.
        on_a = shot(pipe, "on_a", WARMUP_SECONDS)
        on_b = shot(pipe, "on_b", 0.5)
        noise, _, _ = lib.imgdiff(on_a, on_b)
        need = max(MIN_CHANGED_PCT, 3 * (noise or 0.0))
        print(f"-- noise floor changed>8={noise}% (threshold {need}%)")

        # VF-2b: the local lights' shadow maps in the fog.
        lib.check(pipe, rep, "render.fog localshadows=0", "localshadows=0", lambda r: lib.field(r, "localshadows") == "0")
        noshadow = shot(pipe, "localshadows_off")
        pct, _, _ = lib.imgdiff(on_a, noshadow)
        print(f"-- localshadows on vs off changed>8={pct}%")
        rep.report(f"localshadows on vs off: changed>8 > {need}%", noise is not None and pct is not None and pct > need,
                   f"pct={pct} noise={noise}")
        lib.check(pipe, rep, "render.fog localshadows=1", "localshadows=1", lambda r: lib.field(r, "localshadows") == "1")

        # VF-2c: the column light list only skips lights out of range, so the image must not change.
        cull_on = shot(pipe, "cull_on")
        lib.check(pipe, rep, "render.fog cull=0", "cull=0", lambda r: lib.field(r, "cull") == "0")
        nocull = shot(pipe, "cull_off")
        pct, _, _ = lib.imgdiff(cull_on, nocull)
        print(f"-- cull on vs off changed>8={pct}%")
        rep.report(f"cull on vs off: changed>8 <= {need}% (same image)", pct is not None and pct <= need,
                   f"pct={pct} noise={noise}")
        lib.check(pipe, rep, "render.fog cull=1", "cull=1", lambda r: lib.field(r, "cull") == "1")

        # VF-1c-2: ghost of a moved light. Reference = converged image with the light at MOVE_AT.
        lib.check(pipe, rep, f"light.point set 0 at={MOVE_AT}", "OK", ok)
        moved_ref = shot(pipe, "moved_converged", 3.0)
        ghost = {}
        for reject in ("1", "0"):
            lib.check(pipe, rep, f"render.fog reject={reject}", f"reject={reject}", lambda r: lib.field(r, "reject") == reject)
            lib.check(pipe, rep, f"light.point set 0 at={POINT_AT}", "OK", ok)
            time.sleep(3.0)
            lib.check(pipe, rep, f"light.point set 0 at={MOVE_AT}", "OK", ok)
            path = lib.capture(pipe, os.path.join(work, f"moved_now_reject{reject}.png"))
            pct, px, _ = lib.imgdiff(moved_ref, path)
            ghost[reject] = pct
            print(f"-- reject={reject}: right after the move vs converged changed>8={pct}%")
        rep.report("reject=1 leaves a smaller ghost than reject=0 (changed>8 vs converged)",
                   ghost["1"] is not None and ghost["0"] is not None and ghost["1"] < ghost["0"],
                   f"reject1={ghost['1']} reject0={ghost['0']}")
        lib.check(pipe, rep, "render.fog reject=1", "reject=1", lambda r: lib.field(r, "reject") == "1")

        # Cost (not judged: GPU timings vary with the machine).
        gpu = {"all on": fog_ms(pipe)}
        for key in ("reject", "localshadows", "cull"):
            lib.send_retry(pipe, f"render.fog {key}=0")
            time.sleep(0.5)
            gpu[f"{key}=0"] = fog_ms(pipe)
            lib.send_retry(pipe, f"render.fog {key}=1")
        for i in range(EXTRA_LIGHTS):
            x = -12.0 + i * 1.0
            z = -3.0 if i % 2 else 3.0
            lib.send_retry(pipe, f"light.point add {x} 1.5 {z} range=3 intensity=5 color=1,0.5,0.3")
        time.sleep(1.0)
        gpu[f"+{EXTRA_LIGHTS} lights cull=1"] = fog_ms(pipe)
        lib.send_retry(pipe, "render.fog cull=0")
        time.sleep(0.5)
        gpu[f"+{EXTRA_LIGHTS} lights cull=0"] = fog_ms(pipe)
        lib.send_retry(pipe, "render.fog cull=1")
        shot(pipe, "many_lights")
        for name, ms in gpu.items():
            print(f"-- gpu VolumetricFog ms {name}: {ms}")
        rep.report("render.gputime lists VolumetricFog", all(v is not None for v in gpu.values()), f"{gpu}")

        lib.send_retry(pipe, "light.point clear")
        lib.send_retry(pipe, "light.spot clear")
        lib.check(pipe, rep, "render.fog off", "enabled=0", lambda r: lib.field(r, "enabled") == "0")
    return body


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", action="store_true")
    ap.add_argument("--launch", action="store_true")
    ap.add_argument("--config", default="Release", choices=["Release", "Debug"])
    ap.add_argument("--keep", default="")
    ap.add_argument("--ready-timeout", type=float, default=180.0)
    args = ap.parse_args()

    rep = lib.Reporter()
    if args.build:
        proc, errors, exists = lib.build_app(APP, args.config)
        rep.report(f"build {APP} {args.config}", proc.returncode == 0 and not errors and exists,
                   f"exit={proc.returncode} errors={errors[:3]} log={exists}")
    if args.launch:
        work = os.path.abspath(args.keep) if args.keep else os.path.join(lib.REPO, "Build", "tmp", "volumetric_fog_reject")
        os.makedirs(work, exist_ok=True)
        try:
            with lib.fresh_session(APP):
                lib.launch_checked(rep, APP, args.config, "app.ui hide", body_factory(work), args.ready_timeout,
                                   "FogReject")
        except RuntimeError as e:
            rep.report("PBRApp session files kept", False, str(e))
        print(f"-- images in {work}")
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
