"""Scenario: the crash handler writes <exe>.dmp and a [Crash] line (task 20261205-crash-handler-minidump).

Checks:
  - source: RunApplication calls CrashHandler::Install(), and app.crash is registered.
  - --build: <app> builds with build-app.ps1.
  - --launch: for each kind (av, stack) <app> starts headless on a private pipe, waits for app.ready ready=1, gets
    app.crash <kind>, and is gone within 30 s; this run's exe.log has
    "[Crash] code=0xC0000005 ... written=1" (av) / "code=0xC00000FD ... written=1" (stack), the line names
    <exe>.dmp, and that .dmp was written by this run, starts with "MDMP" and is larger than 4 KB; cdb (Windows SDK
    debuggers or the WinDbg package) opens it with the exe's PDB and the exception stack (.ecxr; kn) names
    RegisterAppCommands (av) / OverflowStack (stack).

  python -I .claude/scenarios/crash-handler-minidump.py [--build] [--launch] [--app PBRApp] [--config Release|Debug]

Prints one OK / NG line per check; exit code 0 when all pass. The app writes <exe>.dmp next to its exe (Build/bin,
not committed); the scenario deletes its own dumps and puts back a dump that was there before.
"""
import argparse
import functools
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

CODES = {"av": "0xC0000005", "stack": "0xC00000FD"}
# A function from DebugAppCommands.cpp that cdb must show on the exception stack (needs the exe's PDB).
STACK_SYMBOLS = {"av": "RegisterAppCommands", "stack": "OverflowStack"}


def check_source(rep):
    with open(os.path.join(lib.REPO, "Source/Application/ApplicationEntryPoint.h"), encoding="utf-8") as f:
        rep.report("RunApplication installs the crash handler", "CrashHandler::Install();" in f.read())
    with open(os.path.join(lib.REPO, "Source/Application/Debug/RemoteControl/DebugAppCommands.cpp"), encoding="utf-8") as f:
        rep.report("app.crash is registered", 'registry.Register("app.crash"' in f.read())


def wait_running(pipe, seconds):
    """app.ready answers OK ready=0 during boot; wait for ready=1. Returns (ready, last reply)."""
    deadline = time.time() + seconds
    reply = ""
    while time.time() < deadline:
        reply = lib.send_retry(pipe, "app.ready")
        if lib.field(reply, "ready") == "1":
            return True, reply
        time.sleep(1.0)
    return False, reply


def check_crash(rep, app, config, kind, ready_timeout):
    """Crash once. A <exe>.dmp left by an earlier crash is moved aside first and put back at the end."""
    dump = lib.exe_path(app, config) + ".dmp"
    saved = dump + ".scenario-saved"
    if os.path.exists(dump):
        os.replace(dump, saved)
    try:
        run_crash(rep, app, config, kind, ready_timeout, dump)
    finally:
        if os.path.exists(dump):
            os.remove(dump)
        if os.path.exists(saved):
            os.replace(saved, dump)


def run_crash(rep, app, config, kind, ready_timeout, dump):
    pipe_name = f"SasamiRenderer.CrashHandler.{os.getpid()}.{kind}"
    exe = lib.exe_path(app, config)
    applog = lib.exe_log_path(app, config)
    start = time.time()
    pipe = None
    sent = False
    try:
        lib.launch(app, config, pipe_name)
        pipe = lib.Pipe(pipe_name, timeout=60)
        ready, reply = wait_running(pipe, ready_timeout)
        if rep.report(f"[{kind}] app reached Running (app.ready -> ready=1)", ready, f"last reply: {reply}"):
            sent = True
            try:
                reply = pipe.send(f"app.crash {kind}")
            except OSError as e:
                reply = f"pipe closed ({e})"
            rep.report(f"[{kind}] app.crash {kind} got no OK reply", not reply.startswith("OK"), reply)
    except Exception as e:  # noqa: BLE001 - any failure is a NG line, not a traceback
        rep.report(f"[{kind}] launch checks ran", False, f"{type(e).__name__}: {e}")
    finally:
        if pipe:
            try:
                pipe.close()
            except OSError:
                pass
        # Wait for the crash to end the process; close whatever is left so the next kind starts alone.
        deadline = time.time() + (30 if sent else 0)
        while time.time() < deadline and lib.exe_pids(exe):
            time.sleep(1.0)
        left = lib.exe_pids(exe)
        if left:
            lib.close_exe(exe)
    if not sent:
        return
    rep.report(f"[{kind}] {app} exited after the crash", not left, f"pids left: {left}")

    text = lib.log_since(applog, 0) if os.path.isfile(applog) and os.path.getmtime(applog) >= start - 1.0 else ""
    line = next((l for l in text.splitlines() if l.startswith("[Crash]")), "")
    rep.report(f"[{kind}] exe.log has a [Crash] line with code={CODES[kind]} written=1",
               f"code={CODES[kind]}" in line and "written=1" in line, f"line: {line or '(none)'}")
    rep.report(f"[{kind}] the [Crash] line names {os.path.basename(dump)}",
               line.endswith("error=0x00000000") and os.path.basename(dump) in line, f"line: {line or '(none)'}")
    fresh = os.path.isfile(dump) and os.path.getmtime(dump) >= start - 1.0
    head, size = b"", 0
    if fresh:
        size = os.path.getsize(dump)
        with open(dump, "rb") as f:
            head = f.read(4)
    rep.report(f"[{kind}] {os.path.basename(dump)} written by this run (MDMP, > 4 KB)",
               fresh and head == b"MDMP" and size > 4096, f"fresh={fresh} head={head!r} size={size}")
    if fresh:
        check_stack(rep, kind, dump, os.path.dirname(exe))


@functools.lru_cache(maxsize=1)
def find_cdb():
    """cdb.exe from the Windows SDK debuggers, else the one inside the WinDbg (Store) package; None if neither."""
    sdk = r"C:\Program Files (x86)\Windows Kits\10\Debuggers\x64\cdb.exe"
    if os.path.isfile(sdk):
        return sdk
    try:
        proc = subprocess.run(["powershell.exe", "-NoProfile", "-Command", "(Get-AppxPackage Microsoft.WinDbg).InstallLocation"],
                              capture_output=True, text=True, timeout=30)
    except (OSError, subprocess.TimeoutExpired):
        return None
    path = os.path.join(proc.stdout.strip(), "amd64", "cdb.exe") if proc.stdout.strip() else ""
    return path if os.path.isfile(path) else None


def check_stack(rep, kind, dump, symbol_dir):
    """Open the dump in cdb with the exe's PDB and look for the crashing function on the exception stack."""
    cdb = find_cdb()
    if not cdb:
        rep.report(f"[{kind}] cdb found to read the dump's stack", False, "install WinDbg or the SDK debuggers")
        return
    try:
        out = subprocess.run([cdb, "-z", dump, "-y", symbol_dir, "-c", ".ecxr;kn 40;q"],
                             capture_output=True, text=True, errors="replace", timeout=120).stdout
    except (OSError, subprocess.TimeoutExpired) as e:
        rep.report(f"[{kind}] cdb read the dump", False, f"{type(e).__name__}: {e}")
        return
    # .ecxr prints "... exception context" when the dump has none; kn would then show the writer's stack instead.
    rep.report(f"[{kind}] cdb .ecxr found the exception context", "exception context" not in out.lower(),
               next((l for l in out.splitlines() if "exception context" in l.lower()), ""))
    frames = [l for l in out.splitlines() if l[:3].strip().isalnum() and "`" in l]
    rep.report(f"[{kind}] cdb stack of the exception names {STACK_SYMBOLS[kind]}",
               any(STACK_SYMBOLS[kind] in l for l in frames), "frames: " + " | ".join(frames[:6]))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", action="store_true")
    ap.add_argument("--launch", action="store_true")
    ap.add_argument("--app", default="PBRApp")
    ap.add_argument("--config", default="Release", choices=["Release", "Debug"])
    ap.add_argument("--ready-timeout", type=float, default=180.0)
    args = ap.parse_args()

    rep = lib.Reporter()
    check_source(rep)
    if args.build:
        proc, errors, exists = lib.build_app(args.app, args.config)
        rep.report(f"build {args.app} {args.config}", proc.returncode == 0 and not errors and exists,
                   f"exit={proc.returncode} errors={errors[:3]} log={exists}")
    if args.launch:
        if lib.exe_pids(lib.exe_path(args.app, args.config)):
            rep.report(f"no {args.app} {args.config} running before the launch", False, "close it first")
        else:
            for kind in ("av", "stack"):
                check_crash(rep, args.app, args.config, kind, args.ready_timeout)
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
