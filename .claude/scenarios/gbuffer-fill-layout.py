"""GBuffer fill on its own small root layout (todo182: GBUFFER_MATERIAL_SLOTS, RenderPipelineStateCache.cpp
"GBuffer-fill layout", GBufferRenderPass.cpp, RendererDrawCallbacks.cpp).

What it checks:
  - optional --build: PBRApp <config> builds with no error lines
  - PBRApp starts (RenderPipelineStateCache::Initialize returns true, otherwise the renderer never answers the pipe)
  - for each GBuffer PSO family -- plain (vertex path pinned: meshshader / tessellation / prepass 0, cull none),`render.prepass 1` (prepass + EQUAL), `render.cull gbuffer=material`
    (cull variants), `render.tessellation 1` (tessellation GBuffer PSO) -- the Albedo and FinalLit views
    are neither black nor white (mean luma 5..250)
  - the prepass and cull=material Albedo shots stay within 3% changed pixels of the plain one
    (same surfaces; a wrong binding index would swap or drop material textures)
  - exe.log has no "CreateRhiPipelineLayout failed" / "CreateRhiGraphicsPipeline failed" /
    "RenderPipelineStateCache::Initialize failed" / "CreateGraphicsPipelineState(" failure line
  - --config Debug: the D3D12 debug layer is on and logs only known ids (lib.KNOWN_D3D12_IDS); an unbound
    root parameter or a PSO / root signature mismatch shows up here. The open SWRT reflection id=527 sev=1
    (task 20261202-swrt-reflection-barrier-527) is printed, not failed (lib.drop_swrt_527)
  - since 2026-12-07 (todo083) the vertex GBuffer / prepass / EQUAL PSOs and their cull variants are built
    through IRhiDevice; a failed base GBuffer PSO stops the app at start, a failed optional one logs
    "CreateRhiGraphicsPipeline failed"
  - since 2026-12-07 (todo083) the main command list is created / reset with no initial PSO (the old
    CookTorranceGGX PSO is gone); a pass that draws without binding its own PSO shows up in the Debug run
  - not checked: the size of the root signature or any timing difference
Run:      python -I .claude/scenarios/gbuffer-fill-layout.py [--build] [--config Release|Debug] [--keep <dir>]
Expected: one OK / NG line per check, last line PASS, exit code 0 (PBRApp is started and closed by the script).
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
# Sponza corridor (same pose as pso-rhi-deferred-lighting.py).
POSE = ["camera.setTarget -9 2 0", "camera.setYawPitch 1.5708 0.05"]
SETTLE_S = 1.5
FAIL_MARKERS = ("CreateRhiPipelineLayout failed", "CreateRhiGraphicsPipeline failed",
                "RenderPipelineStateCache::Initialize failed", "CreateGraphicsPipelineState(",
                "CreateCullVariants(")
# (label, commands to enter the mode, expected reply prefix of each command)
# plain pins the vertex path: with render.meshshader 1 static opaque items go through the cluster path
# and the drawItems loop only draws dynamic-vertex items (RendererDrawCallbacks.cpp vertexGBuffer).
MODES = [
    ("plain", [("render.meshshader 0", "OK meshShader=0"), ("render.tessellation 0", "OK tessellation=0"),
               ("render.prepass 0", "OK prepass=0"), ("render.cull gbuffer=none", "OK gbuffer=none")]),
    ("prepass", [("render.prepass 1", "OK prepass=1")]),
    ("cull_material", [("render.prepass 0", "OK prepass=0"), ("render.cull gbuffer=material", "OK gbuffer=material")]),
    ("tessellation", [("render.cull gbuffer=none", "OK gbuffer=none"), ("render.tessellation 1", "OK tessellation=1")]),
]
MAX_CHANGED_PCT = 3.0


def shoot(pipe, rep, work, view, name):
    lib.check(pipe, rep, f"render.gbuffer {view}", f"gbufferView=<i> ({view})",
              lambda r: r.startswith("OK") and r.rstrip().endswith(f"({view})"))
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
        r, errors, exists = lib.build_app(APP, args.config)
        rep.report(f"build {APP} {args.config}", r.returncode == 0 and exists and not errors,
                   f"exit={r.returncode} errors={errors[:3]}")
        if not rep.ok:
            return rep.finish()

    log_path = lib.exe_log_path(APP, args.config)
    tmp_root = os.path.join(lib.REPO, "Build", "tmp")
    os.makedirs(tmp_root, exist_ok=True)
    work = tempfile.mkdtemp(prefix="gbuffer_fill_layout_", dir=tmp_root)
    pipe_name = f"sasami_gbufferlayout_{os.getpid()}"
    pids = set()
    pipe = None
    try:
        pids = lib.launch(APP, args.config, pipe_name)
        pipe = lib.Pipe(pipe_name, 60)
        ready, reply = lib.wait_ready(pipe, "render.gbuffer list", 90)
        rep.report("render.gbuffer list answers OK (renderer initialised)", ready, reply)
        if not ready:
            raise RuntimeError("renderer did not answer the pipe")
        for cmd in POSE:
            lib.send_retry(pipe, cmd)
        # Saved settings restore these two; put them back after the run.
        initial = {cmd: lib.send_retry(pipe, cmd).rpartition("=")[2].strip()
                   for cmd in ("render.meshshader", "render.tessellation")}

        albedo = {}
        for label, commands in MODES:
            for cmd, prefix in commands:
                lib.check(pipe, rep, cmd, prefix, lambda r, p=prefix: r.startswith(p))
            albedo[label] = shoot(pipe, rep, work, "Albedo", f"{label}_albedo.png")
            lit = shoot(pipe, rep, work, "FinalLit", f"{label}_finallit.png")
            for view, luma in zip(("Albedo", "FinalLit"), lib.mean_luma([albedo[label], lit], work)):
                rep.report(f"{label}: {view} is neither black nor white (mean luma 5..250)",
                           5.0 < luma < 250.0, f"luma={luma}")
        for cmd, value in initial.items():
            if value in ("0", "1"):
                lib.send_retry(pipe, f"{cmd} {value}")

        for label in ("prepass", "cull_material"):
            pct, px, _ = lib.imgdiff(albedo["plain"], albedo[label])
            rep.report(f"{label} Albedo within {MAX_CHANGED_PCT}% changed pixels of plain",
                       pct is not None and pct <= MAX_CHANGED_PCT, f"changedPx={px} ({pct}%)")

        if args.keep:
            os.makedirs(args.keep, exist_ok=True)
            for name in os.listdir(work):
                if name.endswith(".png"):
                    shutil.copy2(os.path.join(work, name), args.keep)
    except (OSError, RuntimeError, ValueError, IndexError) as e:
        rep.report("scenario ran without exceptions", False, str(e))
    finally:
        if pipe:
            pipe.close()
        lib.close(pids)
        shutil.rmtree(work, ignore_errors=True)

    log = lib.log_since(log_path, 0)
    bad = [l for l in log.splitlines() if any(m in l for m in FAIL_MARKERS)]
    rep.report("exe.log has no pipeline / layout failure", not bad, "; ".join(bad[:3]))
    if args.config == "Debug":
        rep.report("Debug exe.log has 'D3D12 debug layer enabled.'", "D3D12 debug layer enabled." in log, log_path)
        _, ids, unknown = lib.d3d12_lines(log)
        # The scenario keeps PBRApp's saved settings, which can have SWRT reflections on.
        unknown = lib.drop_swrt_527(unknown)
        rep.report("Debug no unknown [D3D12] debug-layer ids", not unknown,
                   f"ids={ids} " + (unknown[0][:300] if unknown else ""))
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
