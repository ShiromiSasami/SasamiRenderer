"""Nsight Graphics GPU Trace from the command line (Source/NativeTools/Debug/nsight-gputrace.ps1, ngfx.exe).

What it checks:
  - nsight-gputrace.ps1 exits 0 (exit 2 = GPU performance counters are admin-only on this PC; the NG line says so)
  - a .ngfx-gputrace file was written to the work folder
  - with auto export, at least one file besides the trace and logs was written (the export layout is not checked yet)
  - no <app>.exe launched by the trace is left running (closed with lib.close otherwise)
Run:      python -I .claude/scenarios/nsight-gputrace.py [--app PBRApp] [--config Release] [--keep <dir>]
Expected: one OK / NG line per check, last line PASS, exit code 0 (about 1-2 min; the app is started by ngfx).
          The work folder Build/tmp/nsight_scn_* is removed unless --keep copies it to <dir> first.
"""
import argparse
import os
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib

SCRIPT = os.path.join(lib.REPO, "Source", "NativeTools", "Debug", "nsight-gputrace.ps1")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--app", default="PBRApp")
    ap.add_argument("--config", default="Release")
    ap.add_argument("--keep", default="")
    a = ap.parse_args()

    rep = lib.Reporter()
    tmp_root = os.path.join(lib.REPO, "Build", "tmp")
    os.makedirs(tmp_root, exist_ok=True)
    work = tempfile.mkdtemp(prefix="nsight_scn_", dir=tmp_root)
    # Only processes of this exe that appear during the run are closed (another instance started meanwhile
    # by hand would be closed too; there is no PID from ngfx to tell them apart).
    exe = lib.exe_path(a.app, a.config)
    before = set(lib.exe_pids(exe))
    left = set()
    try:
        p = subprocess.run(lib.POWERSHELL + [SCRIPT, "-App", a.app, "-Configuration", a.config, "-OutDir", work],
                           capture_output=True, text=True, timeout=420)
        out = (p.stdout + p.stderr).strip()
        detail = out.splitlines()[-1] if out else f"exit {p.returncode}"
        rep.report("nsight-gputrace.ps1 exits 0", p.returncode == 0, f"exit {p.returncode}: {detail}")
        files = [os.path.join(d, f) for d, _, fs in os.walk(work) for f in fs]
        traces = [f for f in files if f.endswith(".ngfx-gputrace")]
        rep.report(".ngfx-gputrace written", traces, f"files: {[os.path.relpath(f, work) for f in files]}")
        # The export layout has not been seen yet; this only shows ngfx wrote something besides the trace.
        exported = [f for f in files if not f.endswith((".ngfx-gputrace", ".log"))]
        rep.report("files besides the trace and logs (auto export)", exported, "only the trace and logs")
        left = set(lib.exe_pids(exe)) - before
        rep.report(f"no {a.app}.exe left running", not left, f"pids {sorted(left)}")
        if a.keep:
            shutil.copytree(work, a.keep, dirs_exist_ok=True)
    except (OSError, subprocess.SubprocessError) as e:
        rep.report("ran without exceptions", False, str(e))
        left = set(lib.exe_pids(exe)) - before
    finally:
        lib.close(left)
        shutil.rmtree(work, ignore_errors=True)
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
