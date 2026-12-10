"""Checks motion matching (Source/Renderer/Animation/MotionMatching.h) and CharacterMovement::PredictFacings.

Checks:
  - MotionMatching.cpp / MotionMatchingSelfTest.cpp and the animation sources they use compile alone with cl
    (VS 18 vcvars64, /W4 /WX) and RunMotionMatchingSelfTest reports every check ok (synthetic clips: layout,
    normalization, query transform, self query, AABB == brute force, matcher follows speed / turns,
    inertialized continuity).
  - when Build/tmp/kimodo/ex01.bvh exists (Kimodo output, not in git): RunMotionMatchingBvhReport finds every
    searchable frame with itself, AABB and brute force agree on all 200 queries, and the matcher run makes
    at least one transition with a smaller output jump than the raw frame jump.
  - with --build: PBRApp Release builds (build-app.ps1).
  - with --debug-build: PBRApp Debug builds (build-app.ps1).
  - with --launch: PBRApp Release answers `anim.mm selftest` with every check ok, `anim.mm bvh` (when the BVH
    exists) and `gameplay.selftest` with every check ok, including trajectory.facings_match_stepping.

Usage:
  python -I .claude/scenarios/motion-matching-selftest.py [--build] [--debug-build] [--launch]
Expected: every line OK, then PASS and exit code 0 (about 20 s; --build / --launch add the build and a launch).
Temporary files go to a folder under Build/tmp/ that is removed afterwards.
"""
import os
import re
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

ROOT = lib.REPO
VCVARS = r"C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
BVH = "Build/tmp/kimodo/ex01.bvh"
SOURCES = ("MotionMatching", "MotionMatchingSelfTest", "ClipSampler", "PoseModelSpace", "Inertialization",
           "SpringDamper", "BvhLoader")

MAIN_CPP = r"""
#include "Renderer/Animation/MotionMatching.h"
#include <cstdio>
#include <string>
#include <vector>
int main(int argc, char** argv)
{
    using namespace SasamiEngine::Renderer::Anim;
    std::fputs(RunMotionMatchingSelfTest().c_str(), stdout);
    if (argc > 1) {
        std::fputs("--- bvh\n", stdout);
        std::fputs(RunMotionMatchingBvhReport(std::vector<std::string>(argv + 1, argv + argc)).c_str(), stdout);
    }
    return 0;
}
"""


def selftest_ok(text, label):
    m = re.search(rf"{label} selftest: (\d+)/(\d+) passed", text)
    return bool(m) and m.group(1) == m.group(2) and int(m.group(2)) > 0 and "FAIL " not in text


def bvh_report_ok(text):
    """(passed, detail) for the RunMotionMatchingBvhReport text."""
    hits = re.search(r"selfQuery hits=(\d+)/(\d+) aabbMismatch=(\d+)/(\d+)", text)
    run = re.search(r"transitions=(\d+).*?maxOutputJump=([\d.e+-]+) maxRawJump=([\d.e+-]+)", text)
    if not hits or not run:
        return False, f"report not parsed: {text[:400]}"
    passed = (hits.group(1) == hits.group(2) and int(hits.group(2)) > 0 and hits.group(3) == "0"
              and int(run.group(1)) > 0 and float(run.group(2)) < float(run.group(3)))
    return passed, f"got: {hits.group(0)} transitions={run.group(1)} out={run.group(2)} raw={run.group(3)}"


def standalone(rep):
    tmp_root = os.path.join(ROOT, "Build", "tmp")
    os.makedirs(tmp_root, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=tmp_root) as tmp:
        cpp = os.path.join(tmp, "mm_main.cpp")
        with open(cpp, "w", encoding="utf-8") as f:
            f.write(MAIN_CPP)
        exe = os.path.join(tmp, "mm.exe")
        anim = os.path.join(ROOT, "Source", "Renderer", "Animation")
        srcs = " ".join(f'"{os.path.join(anim, s + ".cpp")}"' for s in SOURCES)
        bat = os.path.join(tmp, "build.bat")
        with open(bat, "w", encoding="mbcs") as f:
            f.write(f'@call "{VCVARS}" >nul\r\n'
                    f'@cl /nologo /std:c++latest /W4 /WX /EHsc /O2 /I "{os.path.join(ROOT, "Source")}" '
                    f'"{cpp}" {srcs} /Fe"{exe}" /Fo"{tmp}\\\\"\r\n')
        build = subprocess.run(["cmd.exe", "/d", "/c", bat], cwd=tmp, capture_output=True, text=True,
                               encoding="mbcs", errors="replace")
        if not rep.report("compile motion matching sources with /W4 /WX", build.returncode == 0 and os.path.exists(exe),
                          (build.stdout + build.stderr)[-1500:]):
            return
        bvh = os.path.join(ROOT, BVH)
        args = [exe] + ([bvh] if os.path.exists(bvh) else [])
        out = subprocess.run(args, capture_output=True, text=True, timeout=120).stdout
        selftest, _, report = out.partition("--- bvh\n")
        rep.report("mm selftest every check ok", selftest_ok(selftest, "mm"), selftest[-1500:])
        if len(args) == 1:
            print(f"SKIP {BVH} not found (Kimodo output); BVH report not checked")
            return
        passed, detail = bvh_report_ok(report)
        rep.report(f"BVH report on {BVH}: self query, AABB == brute force, smoothed transitions", passed, detail)


def app_checks(pipe, rep):
    lib.check(pipe, rep, "anim.mm selftest", "every check ok", lambda r: selftest_ok(r, "mm"))
    if os.path.exists(os.path.join(ROOT, BVH)):
        lib.check(pipe, rep, f"anim.mm bvh {BVH}", "self query / AABB / transitions", lambda r: bvh_report_ok(r)[0])
    lib.check(pipe, rep, "gameplay.selftest", "every check ok incl. facings",
              lambda r: selftest_ok(r, "gameplay") and "ok trajectory.facings_match_stepping" in r)


def main():
    rep = lib.Reporter()
    standalone(rep)
    for flag, config in (("--build", "Release"), ("--debug-build", "Debug")):
        if flag in sys.argv:
            r, errors, exists = lib.build_app("PBRApp", config)
            rep.report(f"build PBRApp {config}", r.returncode == 0 and not errors and exists,
                       f"exit={r.returncode} errors={errors[:5]} log={exists} stderr={(r.stderr or '')[-500:]}")
    if "--launch" in sys.argv and lib.check_exe_fresh(rep, "PBRApp", "Release"):
        lib.launch_checked(rep, "PBRApp", "Release", "anim.character status", app_checks, 180, "MotionMatching")
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
