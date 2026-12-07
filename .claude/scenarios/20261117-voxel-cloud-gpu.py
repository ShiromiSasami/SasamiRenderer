"""Scenario for the GPU voxel cloud (task 20261117-voxel-cloud-gpu).

The Nubis^3-style voxel cloud has a GPU twin of the CPU march (VoxelCloud_March.hlsli): VoxelCloudRenderPass draws
it in the frame (cloud.voxel gpu on, D3D12 only) and cloud.voxel compare marches the same camera on the CPU and on
the GPU (GpuVoxelCloudMarcher) and reports the difference. Checks:
  - --build: FluidApp builds with build-app.ps1 (--config Release|Debug).
  - --launch: FluidApp (headless, private pipe):
      cloud.voxel selftest -> OK (the CPU reference is unchanged; ComposeVoxelCloudImage was split out of it);
      the camera is put in front of a synthetic cumulus (camera.setTarget / setYawPitch, synth at=);
      cloud.voxel compare <tmp>/frame 320 180 -> OK, three PNGs, cpuCovered>0, gpuCovered within 2% of it,
        meanAbs <= MEAN_ABS_MAX, tMeanDiff <= T_MEAN_MAX (no exact match is expected: hardware trilinear + half);
      compare ... view=camera (the frame camera) -> OK, cpuCovered>0;
      cloud.voxel gpu on -> OK gpu=on gpuUploaded=1 inGraph=1, render.passes list has VoxelCloud;
      screenshot with gpu on, gpu off, screenshot again -> changedPx > FRAME_PX_MIN (the cloud is in the frame);
      gpu off with no fields stays OK; closes through WM_CLOSE, exe.log has an [Exit] line;
      --config Debug: no [D3D12] debug-layer line other than the known harmless ids.

  python -I .claude/scenarios/20261117-voxel-cloud-gpu.py [--build] [--launch] [--config Release|Debug] [--keep <dir>]

Prints one OK / NG line per check and the compare replies as "--" lines; exit code 0 when all pass. PNGs go to a
temporary folder under Build/tmp (removed at the end) or to --keep <dir>.
"""
import argparse
import os
import shutil
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

APP = "FluidApp"
MEAN_ABS_MAX = 2.0      # mean |cpu - gpu| per 8-bit channel
T_MEAN_MAX = 0.01       # mean |transmittance difference|
FRAME_PX_MIN = 2000     # pixels the cloud changes in the 1-frame screenshot


def num(reply, key):
    v = lib.num(reply, key)
    return v if v is not None else float("nan")


def make_body(out_dir):
    def body(pipe, rep):
        ok = lambda r: r.startswith("OK")  # noqa: E731
        lib.check(pipe, rep, "cloud.voxel selftest", "OK (CPU reference checks pass)", ok)
        lib.check(pipe, rep, "cloud.voxel gpu on", "ERR before a cloud exists", lambda r: r.startswith("ERR no cloud"))
        lib.check(pipe, rep, "camera.setTarget 0 22 -70", "OK", ok)
        lib.check(pipe, rep, "camera.setYawPitch 0 -0.2", "OK", ok)
        lib.check(pipe, rep, "cloud.voxel synth res=96 voxel=0.5 at=0,20,0", "OK source=synth", lambda r: r.startswith("OK source=synth"))

        prefix = os.path.join(out_dir, "frame")
        reply = lib.send_retry(pipe, f"cloud.voxel compare {prefix} 320 180")
        print("-- " + reply)
        cpu, gpu = num(reply, "cpuCovered"), num(reply, "gpuCovered")
        rep.report("compare (frame camera) -> OK", reply.startswith("OK"), reply[:300])
        rep.report("compare wrote _cpu / _gpu / _diff PNGs",
                   all(os.path.isfile(prefix + s) for s in ("_cpu.png", "_gpu.png", "_diff.png")), prefix)
        rep.report("cpuCovered > 0 and gpuCovered within 2% of it",
                   cpu > 0 and abs(gpu - cpu) <= 0.02 * cpu, f"cpu={cpu} gpu={gpu}")
        rep.report(f"meanAbs <= {MEAN_ABS_MAX}", num(reply, "meanAbs") <= MEAN_ABS_MAX, f"meanAbs={num(reply, 'meanAbs')}")
        rep.report(f"tMeanDiff <= {T_MEAN_MAX}", num(reply, "tMeanDiff") <= T_MEAN_MAX, f"tMeanDiff={num(reply, 'tMeanDiff')}")

        prefix = os.path.join(out_dir, "camera")
        reply = lib.send_retry(pipe, f"cloud.voxel compare {prefix} 320 180 view=camera")
        print("-- " + reply)
        rep.report("compare view=camera -> OK, cpuCovered > 0 (the cloud is in front of the view camera)",
                   reply.startswith("OK") and num(reply, "cpuCovered") > 0, reply[:300])

        reply = lib.check(pipe, rep, "cloud.voxel gpu on", "OK gpu=on gpuUploaded=1 inGraph=1",
                          lambda r: r.startswith("OK") and " gpu=on" in r and " gpuUploaded=1" in r and " inGraph=1" in r)
        tags, _ = lib.settled_reply(lambda c: lib.send_retry(pipe, c), "render.passes list")
        rep.report("render.passes list has VoxelCloud", "VoxelCloud" in tags, tags[:400])
        on_png = os.path.join(out_dir, "frame_gpu_on.png")
        off_png = os.path.join(out_dir, "frame_gpu_off.png")
        lib.capture(pipe, on_png)
        lib.check(pipe, rep, "cloud.voxel gpu off", "OK gpu=off", lambda r: r.startswith("OK") and " gpu=off" in r)
        lib.capture(pipe, off_png)
        _, px, out = lib.imgdiff(on_png, off_png)
        rep.report(f"screenshot gpu on vs off: changedPx > {FRAME_PX_MIN}", px is not None and px > FRAME_PX_MIN,
                   f"changedPx={px} {out.strip()[-200:]}")
        print(f"-- frame changedPx={px}")
    return body


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", action="store_true")
    ap.add_argument("--launch", action="store_true")
    ap.add_argument("--config", default="Release", choices=["Release", "Debug"])
    ap.add_argument("--ready-timeout", type=float, default=180.0)
    ap.add_argument("--keep", default="")
    args = ap.parse_args()

    rep = lib.Reporter()
    if args.build:
        proc, errors, exists = lib.build_app(APP, args.config)
        rep.report(f"build {APP} {args.config}", proc.returncode == 0 and not errors and exists,
                   f"exit={proc.returncode} errors={errors[:3]} log={exists}")
    if args.launch:
        tmp_root = os.path.join(lib.REPO, "Build", "tmp")
        os.makedirs(tmp_root, exist_ok=True)
        out_dir = os.path.abspath(args.keep) if args.keep else tempfile.mkdtemp(prefix="voxel-cloud-gpu-", dir=tmp_root)
        os.makedirs(out_dir, exist_ok=True)
        try:
            lib.launch_checked(rep, APP, args.config, "cloud.voxel status", make_body(out_dir), args.ready_timeout,
                               "VoxelCloudGpu")
            if args.config == "Debug":
                applog = lib.exe_log_path(APP, args.config)
                _, ids, unknown = lib.d3d12_lines(lib.log_since(applog, 0) if os.path.isfile(applog) else "")
                rep.report("Debug: no [D3D12] line other than the known harmless ids", not unknown,
                           f"ids={ids} first={unknown[:3]}")
        finally:
            if not args.keep:
                shutil.rmtree(out_dir, ignore_errors=True)
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
