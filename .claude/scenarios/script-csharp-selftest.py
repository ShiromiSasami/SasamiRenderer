"""C# scripting in ScriptApp (task 20260922-todo221): .NET 11 started through hostfxr, C++ -> C# call and
C# -> C++ log callback.

Checks:
  - --build: ScriptApp builds with build-app.ps1 (--config Release|Debug), no error lines, no "warning C" / LNK4098;
    nethost.dll and ScriptApp.Managed\\ScriptApp.Managed.dll + .runtimeconfig.json sit next to the exe, and the dll
    is not older than the C# sources.
  - launch (always): ScriptApp answers script.selftest with
    `OK script add(2,3)=5 ping log="ping 7"`; this run's exe.log has "ScriptApp: .NET runtime ready" and
    "[Script] C# ready (.NET 11."; the app closes through WM_CLOSE and the log has an [Exit] line.

  python -I .claude/scenarios/script-csharp-selftest.py [--build] [--config Release|Debug]

Prints one OK / NG line per check; exit code 0 when all pass. Writes only the build log in Build/tmp.
"""
import argparse
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

APP = "ScriptApp"


def check_build(rep, config):
    proc, errors, exists = lib.build_app(APP, config)
    rep.report(f"build {APP} {config}", proc.returncode == 0 and not errors and exists,
               f"exit={proc.returncode} errors={errors[:3]} log={exists}")
    text = lib.build_log_text(APP, config)
    warnings, compiled = lib.build_warnings(text)
    lnk = [l.strip() for l in text.splitlines() if "LNK4098" in l]
    rep.report(f"build {APP} {config} has no warning C / LNK4098 (compiled={compiled})",
               exists and not warnings and not lnk, f"warnings: {(warnings + lnk)[:3]}")


def check_outputs(rep, config):
    exe_dir = os.path.dirname(lib.exe_path(APP, config))
    for rel in ("nethost.dll", "ScriptApp.Managed/ScriptApp.Managed.dll",
                "ScriptApp.Managed/ScriptApp.Managed.runtimeconfig.json"):
        rep.report(f"{rel} next to the exe", os.path.isfile(os.path.join(exe_dir, rel)), exe_dir)


def body(pipe, rep):
    # app.ready answers OK as soon as the pipe is up; script.selftest exists once OnInit registered it. A reply from
    # RunSelfTest ("OK script" / "ERR script not started: <reason>") is final, so a .NET failure shows at once.
    reply = ""
    deadline = time.time() + 60
    while time.time() < deadline:
        reply = lib.send_retry(pipe, "script.selftest")
        if reply.startswith(("OK script", "ERR script")):
            break
        time.sleep(1.0)
    rep.report('script.selftest -> add(2,3)=5 and ping log="ping 7"',
               reply == 'OK script add(2,3)=5 ping log="ping 7"', f"reply: {reply}")


def check_managed_fresh(rep, config):
    """The C# dll must not be older than its .cs / .csproj (newest_source covers only the C++ side)."""
    dll = os.path.join(os.path.dirname(lib.exe_path(APP, config)), "ScriptApp.Managed", "ScriptApp.Managed.dll")
    if not os.path.isfile(dll):
        return
    managed = os.path.join(lib.REPO, "Sample", APP, "Managed")
    newest = max(os.path.getmtime(os.path.join(managed, n)) for n in os.listdir(managed)
                 if n.endswith((".cs", ".csproj")))
    rep.report("ScriptApp.Managed.dll is newer than the C# sources (else run with --build)",
               os.path.getmtime(dll) >= newest)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", action="store_true")
    ap.add_argument("--config", default="Release", choices=["Release", "Debug"])
    ap.add_argument("--ready-timeout", type=float, default=120.0)
    args = ap.parse_args()

    rep = lib.Reporter()
    if args.build:
        check_build(rep, args.config)
    check_outputs(rep, args.config)
    check_managed_fresh(rep, args.config)
    if lib.check_exe_fresh(rep, APP, args.config):
        lib.launch_checked(rep, APP, args.config, "app.ready", body, args.ready_timeout, "ScriptSelftest")
        # The app recreates <exe>.log at every launch, so the whole file is this run.
        text = lib.log_since(lib.exe_log_path(APP, args.config), 0)
        rep.report("exe.log: ScriptApp: .NET runtime ready", "ScriptApp: .NET runtime ready" in text,
                   "runtime failed line: " + next((l for l in text.splitlines() if ".NET runtime failed" in l), "none"))
        rep.report("exe.log: [Script] C# ready (.NET 11.", "[Script] C# ready (.NET 11." in text)
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
