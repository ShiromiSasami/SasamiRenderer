"""Contact shadow + toon edge pipelines built through IRhiDevice (todo083 phase 1, second group).

What it checks (RenderPipelineStateCacheContactShadow.cpp InitializeContactShadowPipelines,
ContactShadowRenderPass, ToonEdgeRenderPass):
  - optional --build: PBRApp and ToonApp <config> build with no error lines
  - each exe is not older than its C++ sources (lib.check_exe_fresh); otherwise NG and stop before launching
  - PBRApp starts (RenderPipelineStateCache::Initialize returns true, otherwise the renderer never answers the pipe)
  - render.contactshadow blur 1 -> blur=1 active=1 (the mask + blur passes run), light.contactshadow 1 / 0
  - FinalLit with SSAO off: contact shadows on (drawn by the mask / blurH / blurV PSOs) differ from off by more
    than two 'on' shots differ
  - ToonApp: toon.outline mode=both (adds the ToonEdge PSO) differs from mode=hull by more than the noise
  - PBRApp starts from its defaults (lib.fresh_session moves PBRApp.scene / .settings.ini / .gi_probe_cache.bin
    aside and puts them back), with auto exposure off and exposure 1
  - exe.log of both runs has no "CreateRhiPipelineLayout failed" / "CreateRhiGraphicsPipeline failed" /
    "RenderPipelineStateCache::Initialize failed" line
  - --config Debug: the D3D12 debug layer is on and logs only known ids at sev=2 (lib.KNOWN_D3D12_IDS)
Run:      python -I .claude/scenarios/pso-rhi-contact-shadow.py [--build] [--config Release|Debug] [--keep <dir>]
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

# Sponza corridor (same pose as pso-rhi-ssao.py): columns standing on the floor give contact shadows.
# The default sun points straight down and lights nothing in PBR_ROWS; light.dir 90 45 puts sun on the back wall,
# whose ledges get contact shadows (2026-12-06: on/off 3833 px, noise 0).
PBR_POSE = ["camera.setTarget -9 2 0", "camera.setYawPitch 1.5708 0.05", "light.dir 90 45"]
PBR_ROWS = (0, 225)
SETTLE_S = 1.5
SETTLE_TRIES = 10  # the first seconds after start change every pixel (2026-12-06: 190796 px between two shots)
SETTLED_PX = 100
FAIL_MARKERS = ("CreateRhiPipelineLayout failed", "CreateRhiGraphicsPipeline failed",
                "RenderPipelineStateCache::Initialize failed")


def shoot(pipe, work, name):
    time.sleep(SETTLE_S)
    return lib.capture(pipe, os.path.join(work, name))


def run_app(rep, app, config, work, tag, body):
    """Start app, run body(pipe), close it; then check this run's exe.log."""
    log_path = lib.exe_log_path(app, config)
    pipe_name = f"sasami_psocs_{app}_{os.getpid()}"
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


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", action="store_true")
    ap.add_argument("--config", default="Release")
    ap.add_argument("--keep", default="")
    args = ap.parse_args()
    rep = lib.Reporter()

    if args.build:
        for app in ("PBRApp", "ToonApp"):
            r, errors, exists = lib.build_app(app, args.config)
            rep.report(f"build {app} {args.config}", r.returncode == 0 and exists and not errors,
                       f"exit={r.returncode} errors={errors[:3]}")
        if not rep.ok:
            return rep.finish()
    for app in ("PBRApp", "ToonApp"):
        lib.check_exe_fresh(rep, app, args.config)
    if not rep.ok:
        return rep.finish()

    tmp_root = os.path.join(lib.REPO, "Build", "tmp")
    os.makedirs(tmp_root, exist_ok=True)
    work = tempfile.mkdtemp(prefix="pso_rhi_contact_", dir=tmp_root)

    def pbr(pipe):
        ready, reply = lib.wait_ready(pipe, "render.contactshadow", 90)
        rep.report("PBRApp: render.contactshadow answers OK (renderer initialised)", ready, reply)
        if not ready:
            return
        for cmd in PBR_POSE:
            lib.send_retry(pipe, cmd)
        # Auto exposure (the default) re-meters every shot, so two 'on' shots would differ everywhere.
        lib.check(pipe, rep, "render.exposure auto off", "auto=0", lambda r: lib.field(r, "auto") == "0")
        lib.check(pipe, rep, "render.exposure 1", "OK", lambda r: r.startswith("OK"))
        # SSAO (on by default) adds frame-to-frame noise of the same size as the contact shadows.
        lib.check(pipe, rep, "render.runtimeao 0", "runtimeAo=0", lambda r: lib.field(r, "runtimeAo") == "0")
        lib.check(pipe, rep, "light.contactshadow 1", "contactShadow=1",
                  lambda r: lib.field(r, "contactShadow") == "1")
        lib.check(pipe, rep, "render.contactshadow blur 1", "blur=1",
                  lambda r: lib.field(r, "blur") == "1")
        time.sleep(SETTLE_S)
        lib.check(pipe, rep, "render.contactshadow", "active=1 (mask + blur passes run)",
                  lambda r: lib.field(r, "active") == "1")
        # The animated bunny / glass spheres (rows ~230-280 at 984x469) change every frame; compare only the
        # rows above them, where the arches and columns get contact shadows.
        for _ in range(SETTLE_TRIES):
            on_a = shoot(pipe, work, "contact_on_a.png")
            on_b = shoot(pipe, work, "contact_on_b.png")
            _, noise_px, _ = lib.imgdiff(on_a, on_b, PBR_ROWS)
            if noise_px is not None and noise_px <= SETTLED_PX:
                break
        if not rep.report(f"PBRApp: two 'on' shots settle to <= {SETTLED_PX} px within {SETTLE_TRIES} tries",
                          noise_px is not None and noise_px <= SETTLED_PX, f"last noise changedPx={noise_px}"):
            return
        lib.check(pipe, rep, "light.contactshadow 0", "contactShadow=0",
                  lambda r: lib.field(r, "contactShadow") == "0")
        off = shoot(pipe, work, "contact_off.png")
        lib.send_retry(pipe, "light.contactshadow 1")
        pct, px, _ = lib.imgdiff(on_a, off, PBR_ROWS)
        floor = max(2 * (noise_px or 0), 200)
        rep.report(f"PBRApp FinalLit rows {PBR_ROWS}: contact shadow on (mask + blur PSOs) vs off changes more pixels than the noise",
                   noise_px is not None and px is not None and px > floor, f"noise changedPx={noise_px} on/off changedPx={px} ({pct}%) floor={floor}")

    def toon(pipe):
        ready, reply = lib.wait_ready(pipe, "toon.outline", 90)
        rep.report("ToonApp: toon.outline answers OK (renderer initialised)", ready, reply)
        if not ready:
            return
        lib.check(pipe, rep, "toon.outline mode=both", "OK", lambda r: r.startswith("OK"))
        both_a = shoot(pipe, work, "toon_both_a.png")
        both_b = shoot(pipe, work, "toon_both_b.png")
        lib.check(pipe, rep, "toon.outline mode=hull", "OK", lambda r: r.startswith("OK"))
        hull = shoot(pipe, work, "toon_hull.png")
        _, noise_px, _ = lib.imgdiff(both_a, both_b)
        pct, px, _ = lib.imgdiff(both_a, hull)
        floor = max(2 * (noise_px or 0), 200)
        rep.report("ToonApp FinalLit: mode=both (ToonEdge PSO) vs hull changes more pixels than the noise",
                   noise_px is not None and px is not None and px > floor, f"noise changedPx={noise_px} both/hull changedPx={px} ({pct}%) floor={floor}")

    try:
        # PBRApp restores the light, clouds and exposure its last run saved (12-06: cloud cover 0.8 left the arches
        # above PBR_ROWS without sun, so contact shadows had nothing to darken there); start from the defaults.
        with lib.fresh_session("PBRApp"):
            run_app(rep, "PBRApp", args.config, work, "PBRApp", pbr)
        run_app(rep, "ToonApp", args.config, work, "ToonApp", toon)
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
