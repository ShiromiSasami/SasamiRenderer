"""Scenario for registering the debug commands through the AppModule table (task 20261022-todo053, stage 1).

Checks:
  - source: Tools/AppTools.cpp calls no Debug::Register*Commands directly; every
    Register<X>Commands(DebugCommandRegistry&, ApplicationCore&) declared under Debug/RemoteControl is a row
    of BUILT_IN_APP_MODULES exactly once; AppModule.h is in AppFramework.vcxproj / .filters.
  - --build: FluidApp builds with build-app.ps1 (with AppFramework and SasamiRenderer).
  - --launch: refuses when the exe is older than the sources or FluidApp already runs; FluidApp (headless,
    private pipe) lists in `help` every command name written as
    Register("name" in the 21 Debug*Commands.cpp files of the table; the app closes with an [Exit] line.

  python -I .claude/scenarios/app-modules-registration.py [--build] [--launch] [--config Release|Debug]

Prints one OK / NG line per check; exit code 0 when all pass. Nothing is written outside Build/tmp.
"""
import argparse
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

REPO = lib.REPO
REMOTE = "Source/Application/Debug/RemoteControl"
APP = "FluidApp"


def read(rel):
    with open(os.path.join(REPO, rel), encoding="utf-8", errors="replace") as f:
        return f.read()


def declared_modules():
    """X of every `void RegisterXCommands(DebugCommandRegistry& ...` declared in RemoteControl headers."""
    found = []
    for name in sorted(os.listdir(os.path.join(REPO, REMOTE))):
        if name.endswith(".h"):
            found += re.findall(r"void Register(\w+)Commands\(DebugCommandRegistry&", read(f"{REMOTE}/{name}"))
    return found


def table_rows(tools):
    body = re.search(r"BUILT_IN_APP_MODULES\[\]\s*=\s*\{(.*?)\};", tools, re.S)
    return re.findall(r"Debug::Register(\w+)Commands\s*\}", body.group(1)) if body else []


def check_source(rep):
    tools = read("Source/Application/Tools/AppTools.cpp")
    direct = re.findall(r"Debug::Register\w+Commands\(", tools)
    rep.report("AppTools.cpp calls no Register*Commands directly", not direct, f"found: {direct[:3]}")
    rows = table_rows(tools)
    declared = declared_modules()
    missing = [m for m in declared if m not in rows]
    doubled = sorted({m for m in rows if rows.count(m) > 1})
    rep.report(f"BUILT_IN_APP_MODULES has every declared module once ({len(declared)})",
               rows and not missing and not doubled, f"missing={missing} doubled={doubled} rows={len(rows)}")
    for proj in ("AppFramework.vcxproj", "AppFramework.vcxproj.filters"):
        rep.report(f"{proj} lists AppModule.h", "Source\\Application\\AppModule.h" in read(proj))
    return rows


def expected_commands(rows):
    names = []
    for module in rows:
        # Raises when a row has no Debug<X>Commands.cpp (moved in a later stage): update this path then.
        names += re.findall(r'\bRegister\(\s*"([^"]+)"', read(f"{REMOTE}/Debug{module}Commands.cpp"))
    return sorted(set(names))


def check_build(rep, config):
    proc, errors, exists = lib.build_app(APP, config)
    rep.report(f"build {APP} {config}", proc.returncode == 0 and not errors and exists,
               f"exit={proc.returncode} errors={errors[:3]} log={exists}")


def check_launch(rep, config, rows, ready_timeout):
    expected = expected_commands(rows)
    if not lib.check_exe_fresh(rep, APP, config):
        return

    def body(pipe, rep):
        help_text = pipe.send("help")
        listed = {m.group(1) for m in re.finditer(r"(?:^|\| )(\S+) - ", help_text)}
        absent = [n for n in expected if n not in listed]
        rep.report(f"help lists every Register(\"...\") name of the table's files ({len(expected)})",
                   expected and not absent, f"absent={absent[:10]}")

    lib.launch_checked(rep, APP, config, "debug.record status", body, ready_timeout, "AppModulesScenario")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", action="store_true")
    ap.add_argument("--launch", action="store_true")
    ap.add_argument("--config", default="Release", choices=["Release", "Debug"])
    ap.add_argument("--ready-timeout", type=float, default=180.0)
    args = ap.parse_args()

    rep = lib.Reporter()
    rows = check_source(rep)
    if args.build:
        check_build(rep, args.config)
    if args.launch:
        check_launch(rep, args.config, rows, args.ready_timeout)
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
