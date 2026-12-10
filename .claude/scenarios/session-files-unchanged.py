"""Run another scenario and check that PBRApp's session files at the repo root are the same before and after
(sasami_lib.keep_session puts back what the app saved on close, e.g. render.exposure 1 / render.gbuffer).

What it checks:
  - PBRApp is not running (it would save its own files on close)
  - the inner scenario started PBRApp (a PBRApp.exe.log under Build/bin/x64 was written during the run)
  - PBRApp.scene / PBRApp.settings.ini / PBRApp.gi_probe_cache.bin: same bytes (or still missing) after the run
  - no Build/keep/session_backup_PBRApp_* folder was added by the run
  The inner scenario's own result is printed as a "--" line and not judged, unless --require-pass is given.
Run:      python -I .claude/scenarios/session-files-unchanged.py [--require-pass] [scenario.py [its args...]]
          (default: pso-rhi-postprocess.py, which sends render.exposure 1)
Expected: one OK / NG line per check, last line PASS, exit code 0.
"""
import glob
import hashlib
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib

HERE = os.path.dirname(os.path.abspath(__file__))
BACKUPS = os.path.join(lib.REPO, "Build", "keep", "session_backup_PBRApp_*")


def digests():
    out = {}
    for name in lib.PBRAPP_SESSION_FILES:
        p = os.path.join(lib.REPO, name)
        if os.path.isfile(p):
            with open(p, "rb") as f:
                out[name] = hashlib.sha256(f.read()).hexdigest()[:16]
        else:
            out[name] = None
    return out


def main():
    rep = lib.Reporter()
    args = sys.argv[1:]
    require_pass = args[:1] == ["--require-pass"]
    args = args[1:] if require_pass else args
    args = args or ["pso-rhi-postprocess.py"]
    if not rep.report("PBRApp not already running", not lib.app_pids("PBRApp"), "close it first"):
        return rep.finish()
    before, backups_before = digests(), set(glob.glob(BACKUPS))
    start = time.time()
    r = subprocess.run([sys.executable, "-I", os.path.join(HERE, args[0])] + args[1:], cwd=lib.REPO,
                       capture_output=True, text=True, errors="replace")
    tail = r.stdout.strip().splitlines()[-1:] or [r.stderr.strip()[-200:]]
    if require_pass:
        rep.report(f"{args[0]} passed (exit 0)", r.returncode == 0, f"exit={r.returncode} last line: {tail[0]}")
    else:
        print(f"-- {args[0]} exit={r.returncode} last line: {tail[0]}")
    # Unchanged files prove nothing when PBRApp never ran: some PBRApp.exe.log must be written during the run.
    logs = glob.glob(os.path.join(lib.REPO, "Build", "bin", "x64", "**", "PBRApp.exe.log"), recursive=True)
    rep.report(f"{args[0]} started PBRApp (a PBRApp.exe.log written during the run)",
               any(os.path.getmtime(p) >= start for p in logs), f"logs={logs}")
    # PBRApp saves on close, so compare only once no instance is left.
    deadline = time.time() + 30
    while lib.app_pids("PBRApp") and time.time() < deadline:
        time.sleep(1.0)
    if not rep.report("no PBRApp left after the run", not lib.app_pids("PBRApp"), str(lib.app_pids("PBRApp"))):
        return rep.finish()
    after = digests()
    for name in lib.PBRAPP_SESSION_FILES:
        rep.report(f"{name} unchanged after {args[0]}", before[name] == after[name],
                   f"before={before[name]} after={after[name]}")
    added = set(glob.glob(BACKUPS)) - backups_before
    rep.report("no session_backup_PBRApp_* folder left", not added, str(sorted(added)))
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
