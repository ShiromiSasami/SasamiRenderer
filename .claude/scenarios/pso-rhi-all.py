"""Run the whole todo083 phase-1 check set in one go (builds, then every pso-rhi-* scenario).

Each phase-1 group of todo083 changes RenderPipelineStateCache, so the verification re-runs the same list every time:
  - build PBRApp in Release_DX11 / Release_Vulkan / Release_OpenGL (Release and Debug are built by --build below)
  - pso-rhi-<name>.py --build [--config Debug] --keep Build/tmp/pso_rhi_all/<name>_<cfg> for every scenario in
    SCENARIOS, Release and Debug ("--build" also builds the other apps a scenario starts: ToonApp / CinemaApp /
    RayMarchApp / FluidApp, so a stale exe cannot fail with "RenderPipelineStateCache::Initialize failed")
  - pso-rhi-contact-shadow-backends.py (DX11 / Vulkan / OpenGL start without an RHI pipeline failure)
Run:      python -u -I .claude/scenarios/pso-rhi-all.py [--only deferred-lighting,ssao] [--configs Release,Debug]
Expected: one OK / NG line per step (with seconds), last line PASS, exit code 0. Takes about 10-15 minutes;
          run it in the background with stdout sent to a file (-u so lines show up as they finish).
          Each step's output is in Build/tmp/pso_rhi_all/<step>.txt, its PNGs in Build/tmp/pso_rhi_all/<step>/.
"""
import argparse
import os
import shutil
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib

SCENARIOS = ["ssao", "contact-shadow", "effects-fog", "vsm-blur", "deferred-lighting", "postprocess", "shadow", "sky",
             "wire-toon", "transparent", "tessellation", "swrt-ao-denoise", "smoke-sim",
             "particles", "fluid-water", "reflection-probe", "water-fog", "atmosphere-sky",
             "cluster-gpu-cull", "gi-probe-bake", "swrt-pipelines"]
CONFIGS = ["Release", "Debug"]
OTHER_BACKENDS = ["Release_DX11", "Release_Vulkan", "Release_OpenGL"]
STEP_TIMEOUT_S = 1500  # one child scenario including its builds; a hung pipe read must not stall the rest


def run_step(rep, name, cmd, out_dir):
    start = time.time()
    path = os.path.join(out_dir, f"{name}.txt")
    with open(path, "w", encoding="utf-8") as f:
        try:
            rc = subprocess.run(cmd, cwd=lib.REPO, stdout=f, stderr=subprocess.STDOUT, text=True, errors="replace",
                                timeout=STEP_TIMEOUT_S).returncode
        except subprocess.TimeoutExpired:
            rc = "timeout"
    with open(path, encoding="utf-8", errors="replace") as f:
        lines = [l.strip() for l in f if l.strip()]
    last = lines[-1] if lines else ""
    ng = [l for l in lines if l.startswith("NG ")]
    rep.report(f"{name} ({time.time() - start:.0f} s)", rc == 0 and last == "PASS",
               f"exit={rc} last={last} " + "; ".join(ng[:3]))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--only", default="", help="comma list out of " + ",".join(SCENARIOS))
    ap.add_argument("--configs", default=",".join(CONFIGS))
    ap.add_argument("--skip-backends", action="store_true")
    args = ap.parse_args()
    names = [n for n in args.only.split(",") if n] or SCENARIOS
    configs = [c for c in args.configs.split(",") if c]
    if any(n not in SCENARIOS for n in names):
        ap.error(f"--only takes names out of {SCENARIOS}")
    if not configs or any(c not in CONFIGS for c in configs):
        ap.error(f"--configs takes a non-empty list out of {CONFIGS}")
    rep = lib.Reporter()
    out_dir = os.path.join(lib.REPO, "Build", "tmp", "pso_rhi_all")
    os.makedirs(out_dir, exist_ok=True)
    here = os.path.dirname(os.path.abspath(__file__))

    built = []
    if not args.skip_backends:
        for cfg in OTHER_BACKENDS:
            start = time.time()
            r, errors, exists = lib.build_app("PBRApp", cfg)
            ok = rep.report(f"build PBRApp {cfg} ({time.time() - start:.0f} s)",
                            r.returncode == 0 and exists and not errors,
                            f"exit={r.returncode} errors={errors[:3]} out={(r.stdout + r.stderr).strip()[-300:]}")
            if ok:
                built.append(cfg)

    for cfg in configs:
        for n in names:
            keep = os.path.join(out_dir, f"{n}_{cfg}")
            shutil.rmtree(keep, ignore_errors=True)  # no PNG from an earlier run may pass for this one
            cmd = [sys.executable, "-I", os.path.join(here, f"pso-rhi-{n}.py"), "--build", "--config", cfg,
                   "--keep", keep]
            run_step(rep, f"{n}_{cfg}", cmd, out_dir)

    # Start only the backends built in this run, so a stale exe cannot pass.
    if built:
        keep = os.path.join(out_dir, "backends")
        shutil.rmtree(keep, ignore_errors=True)
        run_step(rep, "contact-shadow-backends",
                 [sys.executable, "-I", os.path.join(here, "pso-rhi-contact-shadow-backends.py"),
                  "--configs", ",".join(built), "--keep", keep], out_dir)
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
