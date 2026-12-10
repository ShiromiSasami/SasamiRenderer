"""Depth-only shadow PSOs built through IRhiDevice (todo083 phase 1, shadow group: Shadow / ShadowD16 / ShadowVSM and
the render.cull back / front variants of Shadow and ShadowD16).

What it checks (RenderPipelineStateCache.cpp "Shadow / ShadowD16 / ShadowVSM are built through IRhiDevice",
RendererDrawCallbacks.cpp shadow draw loop, DebugRenderCommands.cpp render.cull / render.shadowcasters):
  - optional --build: PBRApp <config> builds with no error lines
  - the exe is not older than its C++ sources (lib.check_exe_fresh); otherwise NG and stop before launching
  - PBRApp starts (RenderPipelineStateCache::Initialize returns true, otherwise the renderer never answers the pipe)
  - vertex path pinned (render.meshshader 0 / render.tessellation 0) so static casters use these PSOs
  - FinalLit with CSM4: casters on (Shadow PSO) differs from render.shadowcasters 0 by more than the noise
    (two 'on' shots); the same for render.cull shadow=back / front / material and for VSM4 (ShadowVSM).
    The cull shots only show that the shadow survives a cull switch: at this pose they were pixel-identical to
    shadow=none (2026-12-05), so they do not prove which cull variant was bound.
  - exe.log has no "CreateRhiGraphicsPipeline failed" / "CreateRhiPipelineLayout failed" /
    "RenderPipelineStateCache::Initialize failed" line
  - --config Debug: the D3D12 debug layer is on and logs only known ids at sev=2 (lib.KNOWN_D3D12_IDS); the open
    SWRT reflection id=527 sev=1 (task 20261202-swrt-reflection-barrier-527) is printed, not failed
ShadowD16 (spot / point maps) is drawn by .claude/scenarios/20260917-todo083.py (point-light cube shadow).
ShadowAlphaMask / ShadowAlphaMaskD16 (also IRhiDevice since 2026-12-07) draw Sponza's alphaMode MASK primitives
(materials 0 / 3 / 20; material 0 spans the whole building). A failed creation of either stops the app at start.
ShadowAlphaMask is drawn in the CSM4 shots here, so --config Debug checks its layout / format against the debug layer.
ShadowAlphaMaskD16 is drawn only by 20260917-todo083.py, which runs Release, so no Debug run binds it.
No shot isolates the clipped MASK shadow itself.
The skinned shadow group (SkinnedShadow / D16 / their cull variants / SkinnedShadowAlphaMask(D16), IRhiDevice since
2026-12-07, RenderPipelineStateCacheSkinned.cpp) draws PBRApp's running Fox in every CSM4 shot here: a failed
base creation stops the app at start (a failed cull variant only logs and falls back to the cull-none base, caught
by the exe.log check), and --config Debug checks the 68-byte skinned layout (JOINTS_ R8G8B8A8_UINT) against
the debug layer. No shot isolates the Fox's own shadow, and the Fox has no MASK material.
Run:      python -I .claude/scenarios/pso-rhi-shadow.py [--build] [--config Release|Debug] [--keep <dir>]
Expected: one OK / NG line per check, last line PASS, exit code 0 (the app is started and closed by the script).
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

# Sponza corridor (same pose as pso-rhi-vsm-blur.py): sun shadows of the arches fall on the floor.
PBR_POSE = ["camera.setTarget -9 2 0", "camera.setYawPitch 1.5708 0.05"]
PBR_ROWS = (0, 225)
SETTLE_S = 1.5
FAIL_MARKERS = ("CreateRhiGraphicsPipeline failed", "CreateRhiPipelineLayout failed",
                "RenderPipelineStateCache::Initialize failed")
CULL_MODES = ("back", "front", "material")


def shoot(pipe, work, name):
    time.sleep(SETTLE_S)
    return lib.capture(pipe, os.path.join(work, name))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", action="store_true")
    ap.add_argument("--config", default="Release", choices=["Debug", "Release"])
    ap.add_argument("--keep", default="")
    args = ap.parse_args()
    rep = lib.Reporter()

    if args.build:
        r, errors, exists = lib.build_app("PBRApp", args.config)
        rep.report(f"build PBRApp {args.config}", r.returncode == 0 and exists and not errors,
                   f"exit={r.returncode} errors={errors[:3]}")
        if not rep.ok:
            return rep.finish()
    if not lib.check_exe_fresh(rep, "PBRApp", args.config):
        return rep.finish()

    tmp_root = os.path.join(lib.REPO, "Build", "tmp")
    os.makedirs(tmp_root, exist_ok=True)
    work = tempfile.mkdtemp(prefix="pso_rhi_shadow_", dir=tmp_root)

    def casters(pipe, on):
        value = "1" if on else "0"
        lib.check(pipe, rep, f"render.shadowcasters {value}", f"shadowCasters={value}",
                  lambda r: lib.field(r, "shadowCasters") == value)

    def body(pipe):
        ready, reply = lib.wait_ready(pipe, "render.shadowcasters", 90)
        rep.report("PBRApp: render.shadowcasters answers OK (renderer initialised)", ready, reply)
        if not ready:
            return
        lib.check(pipe, rep, "render.cull shadow=sideways", "ERR", lambda r: r.startswith("ERR"))
        for cmd, expect in (("render.meshshader 0", "OK meshShader=0"), ("render.tessellation 0", "OK tessellation=0")):
            lib.check(pipe, rep, cmd, expect, lambda r, e=expect: r.startswith(e))
        for cmd in PBR_POSE:
            lib.send_retry(pipe, cmd)
        # SSAO and contact shadows add frame noise / darken the same places; keep only the sun shadow map.
        lib.check(pipe, rep, "render.runtimeao 0", "runtimeAo=0", lambda r: lib.field(r, "runtimeAo") == "0")
        lib.check(pipe, rep, "light.contactshadow 0", "contactShadow=0",
                  lambda r: lib.field(r, "contactShadow") == "0")
        lib.check(pipe, rep, "light.shadowmode csm4", "shadowMode=csm4", lambda r: lib.field(r, "shadowMode") == "csm4")
        lib.check(pipe, rep, "render.cull shadow=none", "shadow=none", lambda r: lib.field(r, "shadow") == "none")

        casters(pipe, True)
        on_a = shoot(pipe, work, "csm4_on_a.png")
        on_b = shoot(pipe, work, "csm4_on_b.png")
        casters(pipe, False)
        off = shoot(pipe, work, "csm4_off.png")
        casters(pipe, True)
        # Shot after 'off': if Sponza was still streaming in for on_a / on_b, on_c differs from on_a and the
        # noise floor rises instead of a missing shadow passing as a change.
        on_c = shoot(pipe, work, "csm4_on_c.png")
        culled = {}
        for mode in CULL_MODES:
            lib.check(pipe, rep, f"render.cull shadow={mode}", f"shadow={mode}",
                      lambda r, m=mode: lib.field(r, "shadow") == m)
            culled[mode] = shoot(pipe, work, f"csm4_cull_{mode}.png")
        lib.check(pipe, rep, "render.cull shadow=none", "shadow=none", lambda r: lib.field(r, "shadow") == "none")

        lib.check(pipe, rep, "light.shadowmode vsm4", "shadowMode=vsm4", lambda r: lib.field(r, "shadowMode") == "vsm4")
        vsm_on = shoot(pipe, work, "vsm4_on.png")
        casters(pipe, False)
        vsm_off = shoot(pipe, work, "vsm4_off.png")
        casters(pipe, True)
        lib.send_retry(pipe, "light.shadowmode csm4")

        noises = [lib.imgdiff(on_a, x, PBR_ROWS)[1] for x in (on_b, on_c)]
        noise_px = None if None in noises else max(noises)
        floor = max(2 * (noise_px or 0), 200)
        rep.report("noise floor measured (csm4 on_a vs on_b / on_c)", noise_px is not None,
                   f"noise changedPx={noise_px} floor={floor}")

        def differs(label, shot, base):
            pct, px, _ = lib.imgdiff(shot, base, PBR_ROWS)
            rep.report(f"FinalLit rows {PBR_ROWS}: {label} changes more pixels than the noise",
                       noise_px is not None and px is not None and px > floor,
                       f"changedPx={px} ({pct}%) floor={floor}")

        differs("CSM4 casters on (Shadow PSO) vs off", on_c, off)
        for mode in CULL_MODES:
            differs(f"CSM4 render.cull shadow={mode} still casts (vs casters off)", culled[mode], off)
        differs("VSM4 casters on (ShadowVSM PSO) vs off", vsm_on, vsm_off)

    log_path = lib.exe_log_path("PBRApp", args.config)
    pipe_name = f"sasami_psoshadow_{os.getpid()}"
    pids = set()
    pipe = None
    try:
        try:
            pids = lib.launch("PBRApp", args.config, pipe_name)
            pipe = lib.Pipe(pipe_name, 60)
            body(pipe)
        except (OSError, RuntimeError) as e:
            rep.report("scenario ran without exceptions", False, str(e))
        finally:
            if pipe:
                pipe.close()
            lib.close(pids)

        log = lib.log_since(log_path, 0)
        bad = [l for l in log.splitlines() if any(m in l for m in FAIL_MARKERS)]
        rep.report("exe.log of this run was read", bool(log), log_path)
        rep.report("exe.log has no RHI pipeline failure", bool(log) and not bad, "; ".join(bad[:3]))
        if args.config == "Debug":
            rep.report("Debug exe.log has 'D3D12 debug layer enabled.'", "D3D12 debug layer enabled." in log, log_path)
            _, ids, unknown = lib.d3d12_lines(log)
            # The scenario keeps PBRApp's saved settings, which can have SWRT reflections on.
            unknown = lib.drop_swrt_527(unknown)
            rep.report("Debug no unknown [D3D12] debug-layer ids", not unknown,
                       f"ids={ids} " + (unknown[0][:300] if unknown else ""))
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
