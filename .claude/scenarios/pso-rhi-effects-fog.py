"""Ray march, volumetric cloud, volumetric fog and aerial perspective pipelines built through IRhiDevice
(todo083 phase 1, third group).

What it checks (RenderPipelineStateCacheEffects.cpp InitializeEffectPipelines,
RenderPipelineStateCacheVolumetricFog.cpp InitializeVolumetricFogPipeline, and their passes):
  - optional --build: PBRApp, CinemaApp and RayMarchApp <config> build with no error lines
  - each exe is not older than its C++ sources (lib.check_exe_fresh); otherwise NG and stop before launching
  - PBRApp starts from its defaults (lib.fresh_session), exposure fixed at 1, sun at light.dir 90 45
  - PBRApp: render.fog on march (VolumetricFog PSO, ONE / SRC_ALPHA "transmittance" blend) differs from fog off
    by more than two identical shots differ; render.fog on froxel (inject PSO with colour writes off + apply PSO)
    does too
  - PBRApp: render.cloud on (VolumetricCloud PSO, D32 depth test) looking up through the atrium differs from off
  - CinemaApp: after cinema.sky gpu 1 + cinema.time on (the GPU atmosphere sky), render.aerial reports active=1, and on (AerialPerspective PSO) differs from off
  - RayMarchApp: the ray march frame (RayMarch PSO) is not black (mean sRGB luma > 5 of 255)
  - exe.log of every run has no "CreateRhiPipelineLayout failed" / "CreateRhiGraphicsPipeline failed" /
    "RenderPipelineStateCache::Initialize failed" line
  - --config Debug: the D3D12 debug layer is on and logs only known ids (lib.KNOWN_D3D12_IDS)
Run:      python -I .claude/scenarios/pso-rhi-effects-fog.py [--build] [--config Release|Debug] [--keep <dir>]
Expected: one OK / NG line per check, last line PASS, exit code 0 (each app is started and closed by the script).
          --keep copies the PNGs to <dir> to look at them (the temp folder is removed otherwise).
"""
import argparse
import os
import shutil
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib

# Sponza corridor (same pose as pso-rhi-ssao.py) for the fog; straight up through the atrium for the clouds.
# The default sun points straight down; light.dir 90 45 lights the corridor (pso-rhi-swrt-pipelines.py).
FOG_POSE = ["camera.setTarget -9 2 0", "camera.setYawPitch 1.5708 0.05", "light.dir 90 45"]
SKY_POSE = ["camera.setTarget 0 2 0", "camera.setYawPitch 1.5708 -1.45"]
SETTLE_S = 1.5
FAIL_MARKERS = ("CreateRhiPipelineLayout failed", "CreateRhiGraphicsPipeline failed",
                "RenderPipelineStateCache::Initialize failed")


def shoot(pipe, work, name):
    time.sleep(SETTLE_S)
    return lib.capture(pipe, os.path.join(work, name))


def run_app(rep, app, config, tag, body):
    """Start app, run body(pipe), close it; then check this run's exe.log."""
    log_path = lib.exe_log_path(app, config)
    pipe_name = f"sasami_psofx_{app}_{os.getpid()}"
    pids = set()
    pipe = None
    try:
        pids = lib.launch(app, config, pipe_name)
        pipe = lib.Pipe(pipe_name, 60)
        body(pipe)
    except (OSError, RuntimeError) as e:
        rep.report(f"{tag}: scenario ran without exceptions", False, str(e))
    finally:
        if pipe:
            pipe.close()
        lib.close(pids)

    log = lib.log_since(log_path, 0)
    bad = [l for l in log.splitlines() if any(m in l for m in FAIL_MARKERS)]
    rep.report(f"{tag}: exe.log has no RHI pipeline failure", not bad, "; ".join(bad[:3]))
    if config == "Debug":
        rep.report(f"{tag}: Debug exe.log has 'D3D12 debug layer enabled.'", "D3D12 debug layer enabled." in log, log_path)
        _, ids, unknown = lib.d3d12_lines(log)
        rep.report(f"{tag}: Debug no unknown [D3D12] debug-layer ids", not unknown,
                   f"ids={ids} " + (unknown[0][:300] if unknown else ""))


def diff_above_noise(rep, name, base_a, base_b, other):
    _, noise_px, _ = lib.imgdiff(base_a, base_b)
    pct, px, _ = lib.imgdiff(base_a, other)
    floor = max(2 * (noise_px or 0), 200)
    rep.report(name, noise_px is not None and px is not None and px > floor,
               f"noise changedPx={noise_px} changedPx={px} ({pct}%) floor={floor}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", action="store_true")
    ap.add_argument("--config", default="Release")
    ap.add_argument("--keep", default="")
    args = ap.parse_args()
    rep = lib.Reporter()

    if args.build:
        for app in ("PBRApp", "CinemaApp", "RayMarchApp"):
            r, errors, exists = lib.build_app(app, args.config)
            rep.report(f"build {app} {args.config}", r.returncode == 0 and exists and not errors,
                       f"exit={r.returncode} errors={errors[:3]}")
        if not rep.ok:
            return rep.finish()
    for app in ("PBRApp", "CinemaApp", "RayMarchApp"):
        lib.check_exe_fresh(rep, app, args.config)
    if not rep.ok:
        return rep.finish()

    tmp_root = os.path.join(lib.REPO, "Build", "tmp")
    os.makedirs(tmp_root, exist_ok=True)
    work = tempfile.mkdtemp(prefix="pso_rhi_effects_", dir=tmp_root)

    def pbr(pipe):
        ready, reply = lib.wait_ready(pipe, "render.fog status", 90)
        rep.report("PBRApp: render.fog answers OK (renderer initialised)", ready, reply)
        if not ready:
            return
        # Auto exposure (on by default) re-adapts between shots, so the noise floor covered the whole frame.
        lib.check(pipe, rep, "render.exposure auto off", "auto=0", lambda r: lib.field(r, "auto") == "0")
        lib.check(pipe, rep, "render.exposure 1", "OK", lambda r: r.startswith("OK"))
        for cmd in FOG_POSE:
            lib.send_retry(pipe, cmd)
        # The default session re-bakes GI for the new sun; shots taken during the bake differ everywhere.
        if not lib.wait_gi_baked(pipe, rep, 120):
            return
        lib.check(pipe, rep, "render.fog off", "enabled=0", lambda r: lib.field(r, "enabled") == "0")
        off_a = shoot(pipe, work, "fog_off_a.png")
        off_b = shoot(pipe, work, "fog_off_b.png")
        lib.check(pipe, rep, "render.fog on march density=0.05", "enabled=1 mode=march",
                  lambda r: lib.field(r, "enabled") == "1" and lib.field(r, "mode") == "march")
        march = shoot(pipe, work, "fog_march.png")
        lib.check(pipe, rep, "render.fog on froxel", "enabled=1 mode=froxel",
                  lambda r: lib.field(r, "enabled") == "1" and lib.field(r, "mode") == "froxel")
        froxel = shoot(pipe, work, "fog_froxel.png")
        lib.send_retry(pipe, "render.fog off")
        diff_above_noise(rep, "PBRApp: fog march (VolumetricFog PSO) vs off changes more pixels than the noise",
                         off_a, off_b, march)
        diff_above_noise(rep, "PBRApp: fog froxel (inject + apply PSOs) vs off changes more pixels than the noise",
                         off_a, off_b, froxel)

        for cmd in SKY_POSE:
            lib.send_retry(pipe, cmd)
        lib.check(pipe, rep, "render.cloud off", "enabled=0", lambda r: lib.field(r, "enabled") == "0")
        sky_a = shoot(pipe, work, "cloud_off_a.png")
        sky_b = shoot(pipe, work, "cloud_off_b.png")
        lib.check(pipe, rep, "render.cloud on cover=0.8 density=1", "enabled=1",
                  lambda r: lib.field(r, "enabled") == "1")
        cloud = shoot(pipe, work, "cloud_on.png")
        diff_above_noise(rep, "PBRApp: clouds on (VolumetricCloud PSO) vs off changes more pixels than the noise",
                         sky_a, sky_b, cloud)

    def cinema(pipe):
        ready, reply = lib.wait_ready(pipe, "render.aerial status", 90)
        rep.report("CinemaApp: render.aerial answers OK (renderer initialised)", ready, reply)
        if not ready:
            return
        # Aerial perspective needs the GPU atmosphere sky, which CinemaApp only drives while the day cycle runs.
        lib.check(pipe, rep, "cinema.sky gpu 1", "OK", lambda r: r.startswith("OK"))
        lib.check(pipe, rep, "cinema.time on", "OK", lambda r: r.startswith("OK"))
        # active also needs the froxel volume, which the next rendered frames create: poll instead of one fixed wait.
        deadline = time.time() + 20
        reply = lib.send_retry(pipe, "render.aerial on")
        while lib.field(reply, "active") != "1" and time.time() < deadline:
            time.sleep(0.5)
            reply = lib.send_retry(pipe, "render.aerial status")
        rep.report("render.aerial on -> active=1 within 20 s", lib.field(reply, "active") == "1", f"got: {reply[:400]}")
        on_a = shoot(pipe, work, "aerial_on_a.png")
        on_b = shoot(pipe, work, "aerial_on_b.png")
        lib.check(pipe, rep, "render.aerial off", "enabled=0", lambda r: lib.field(r, "enabled") == "0")
        off = shoot(pipe, work, "aerial_off.png")
        lib.send_retry(pipe, "render.aerial on")
        diff_above_noise(rep, "CinemaApp: aerial on (AerialPerspective PSO) vs off changes more pixels than the noise",
                         on_a, on_b, off)

    def raymarch(pipe):
        ready, reply = lib.wait_ready(pipe, "camera.get", 90)
        rep.report("RayMarchApp: camera.get answers OK", ready, reply)
        if not ready:
            return
        frame = shoot(pipe, work, "raymarch.png")
        luma = lib.mean_luma([frame], work)
        value = luma[0] if luma else None
        rep.report("RayMarchApp: ray march frame (RayMarch PSO) is not black", value is not None and value > 5.0,
                   f"mean luma={value}")

    try:
        with lib.fresh_session("PBRApp"):  # a saved scene with the sun at intensity 0 made every sky shot black
            run_app(rep, "PBRApp", args.config, "PBRApp", pbr)
        run_app(rep, "CinemaApp", args.config, "CinemaApp", cinema)
        run_app(rep, "RayMarchApp", args.config, "RayMarchApp", raymarch)
        if args.keep:
            os.makedirs(args.keep, exist_ok=True)
            for name in os.listdir(work):
                if name.endswith(".png"):
                    shutil.copy2(os.path.join(work, name), args.keep)
    finally:
        shutil.rmtree(work, ignore_errors=True)
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
