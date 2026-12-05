"""Cluster data build spread over frames (task 20260906-todo103): SceneSubmitter::StepClusterDagGpuBuild on PBRApp.

What it checks (PBRApp <config> must be built, or pass --build)
  - exe.log of this run has "[ClusterBuild] start:" and then "[ClusterBuild] ready:"
  - the ready line reports more than one call (the build was spread over frames) and its longest call is under
    --max-call-ms (default 300; the one-shot build was ~600 ms on 2026-12-05); the stage times are printed
  - the one-shot path did not take over the build before ready ("[ClusterBuild] finishing the rest at once" is
    absent; render.pagestats, which uses it, is sent only after the ready line)
  - the script sends render.meshshader 1 first (saved settings may have the cluster path off); after ready,
    render.pagestats answers OK (cluster pages exist)
Run:      python -I .claude/scenarios/cluster-build-spread.py [--build] [--config Release|Debug] [--max-call-ms N]
Expected: one OK / NG line per check, last line PASS, exit code 0 (PBRApp is started and closed by the script).
"""
import argparse
import os
import re
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

APP = "PBRApp"
READY_RE = re.compile(r"\[ClusterBuild\] ready: (\d+) call\(s\), longest ([\d.]+) ms; (.*)")


def runtime_checks(rep, config, max_call_ms):
    log_path = lib.exe_log_path(APP, config)
    pipe_name = f"sasami_clusterbuild_{os.getpid()}"
    pids = set()
    pipe = None
    try:
        pids = lib.launch(APP, config, pipe_name)
        pipe = lib.Pipe(pipe_name, 60)
        ready, reply = lib.wait_ready(pipe, "render.meshshader", 120)
        rep.report("render.meshshader answers OK", ready, reply)
        if not ready:
            return
        # The saved settings may have the cluster path off (clusterMeshShaderPath = 0); the build starts once it is on.
        lib.check(pipe, rep, "render.meshshader 1", "meshShader=1", lambda r: lib.field(r, "meshShader") == "1")

        match = None
        deadline = time.time() + 120
        while time.time() < deadline:
            match = READY_RE.search(lib.log_since(log_path, 0))
            if match:
                break
            time.sleep(1.0)
        log = lib.log_since(log_path, 0)
        start = log.find("[ClusterBuild] start:")
        rep.report("exe.log has [ClusterBuild] start:", start >= 0)
        rep.report("exe.log has [ClusterBuild] ready: after start", match is not None and match.start() > start,
                   "no ready line within 120 s")
        if match:
            calls, longest = int(match.group(1)), float(match.group(2))
            print(f"-- {match.group(0).strip()}")
            rep.report("build spread over more than one call", calls > 1, f"calls={calls}")
            rep.report(f"longest call under {max_call_ms} ms", longest < max_call_ms, f"longest={longest}")
        rep.report("the frames did not finish the build at once (EnsureClusterDagGpuBuilt)",
                   "[ClusterBuild] finishing the rest at once" not in log)

        lib.check(pipe, rep, "render.pagestats", "OK (pages built)", lambda r: r.startswith("OK"))
    except (OSError, RuntimeError, TypeError, ValueError) as e:
        rep.report("scenario ran without exceptions", False, str(e))
    finally:
        if pipe:
            pipe.close()
        lib.close(pids)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", action="store_true")
    ap.add_argument("--config", default="Release")
    ap.add_argument("--max-call-ms", type=float, default=300.0)
    args = ap.parse_args()
    rep = lib.Reporter()

    if args.build:
        r, errors, exists = lib.build_app(APP, args.config)
        rep.report(f"build {APP} {args.config}", r.returncode == 0 and exists and not errors,
                   f"exit={r.returncode} errors={errors[:3]}")
        if not rep.ok:
            return rep.finish()
    elif not lib.check_exe_fresh(rep, APP, args.config):
        return rep.finish()
    runtime_checks(rep, args.config, args.max_call_ms)
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
