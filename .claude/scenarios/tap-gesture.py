"""Checks the generic tap / drag recogniser Input::TapGesture (Source/Application/Input/TapGesture.h) and
that WindTapGesture reads it through InputSystem instead of the ImGui mouse state.

Checks:
  - TapGesture.cpp compiled alone with cl (VS 18 vcvars64, /W4 /WX) passes the cases in TEST_CPP:
    tap inside the slop, drag past it (and back: still a drag), press+release in one frame,
    release without press, cancel (neither pressed nor ended, also after a pending release),
    release + new press in one frame (restarts at the new press), began/ended last one frame only.
  - WindTapGesture.cpp no longer includes imgui.h and reads InputSystem::GetLeftTap.
  - ApplicationCore's window procedure passes WM_LBUTTONDOWN / UP to InputSystem (raw-input-less fallback).
  - InputSystem.h holds a TapGesture; AppFramework.vcxproj(.filters) list TapGesture.h / .cpp.
  - with --build: FluidApp Release and Debug build (build-app.ps1).

Usage:
  python -I .claude/scenarios/tap-gesture.py [--build]
Expected: every line OK, then PASS and exit code 0 (about 5 s, --build adds the two builds).
Temporary files go to a temp folder that is removed afterwards.
"""
import os
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

ROOT = lib.REPO
VCVARS = r"C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"

TEST_CPP = r"""
#include <cstdio>
#include "Input/TapGesture.h"
using SasamiEngine::Application::Input::TapGesture;

static int bad = 0;
#define EXPECT(c) do { if (!(c)) { std::printf("fail line %d: %s\n", __LINE__, #c); ++bad; } } while (0)

int main() {
    {   // tap: small move inside the slop, released next frame
        TapGesture g(6.0f);
        g.Press(100, 100); g.NextFrame();
        EXPECT(g.Frame().began && g.Frame().pressed && !g.Frame().ended && g.Frame().tap);
        g.Move(104, 103); g.NextFrame();
        EXPECT(!g.Frame().began && g.Frame().pressed && g.Frame().tap && g.Frame().x == 104);
        g.Release(104, 103); g.NextFrame();
        EXPECT(g.Frame().ended && !g.Frame().pressed && g.Frame().tap);
        EXPECT(g.Frame().startX == 100 && g.Frame().startY == 100);
        g.NextFrame();
        EXPECT(!g.Frame().ended && !g.Frame().began);
    }
    {   // drag: leaves the slop, comes back: still a drag
        TapGesture g(6.0f);
        g.Press(0, 0); g.Move(20, 0); g.Move(1, 0); g.Release(1, 0); g.NextFrame();
        EXPECT(g.Frame().began && g.Frame().ended && !g.Frame().tap);
    }
    {   // release far away without a move event in between
        TapGesture g(6.0f);
        g.Press(0, 0); g.NextFrame(); g.Release(50, 50); g.NextFrame();
        EXPECT(g.Frame().ended && !g.Frame().tap && g.Frame().x == 50);
    }
    {   // release / move without a press does nothing
        TapGesture g(6.0f);
        g.Move(10, 10); g.Release(10, 10); g.NextFrame();
        EXPECT(!g.Frame().began && !g.Frame().ended && !g.Frame().pressed);
    }
    {   // cancel: neither pressed nor ended, began cleared
        TapGesture g(6.0f);
        g.Press(0, 0); g.NextFrame(); g.Cancel(); g.NextFrame();
        EXPECT(!g.Frame().pressed && !g.Frame().ended);
        g.Press(0, 0); g.Cancel(); g.NextFrame();
        EXPECT(!g.Frame().began && !g.Frame().pressed && !g.Frame().ended);
        g.Release(0, 0); g.NextFrame();
        EXPECT(!g.Frame().ended);
        g.Press(0, 0); g.NextFrame(); g.Release(0, 0); g.Cancel(); g.NextFrame();
        EXPECT(!g.Frame().ended && !g.Frame().pressed);
    }
    {   // release A then press B before the next frame: B restarts, A's release is dropped
        TapGesture g(6.0f);
        g.Press(0, 0); g.NextFrame(); g.Release(0, 0); g.Press(30, 40); g.NextFrame();
        EXPECT(g.Frame().began && g.Frame().pressed && !g.Frame().ended && g.Frame().startX == 30);
    }
    std::printf("failures=%d\n", bad);
    return bad == 0 ? 0 : 1;
}
"""


def read(rel):
    with open(os.path.join(ROOT, rel), encoding="utf-8", errors="replace") as f:
        return f.read()


def main():
    rep = lib.Reporter()

    with tempfile.TemporaryDirectory() as tmp:
        cpp = os.path.join(tmp, "tap_test.cpp")
        with open(cpp, "w", encoding="utf-8") as f:
            f.write(TEST_CPP)
        exe = os.path.join(tmp, "tap_test.exe")
        inc = os.path.join(ROOT, "Source", "Application")
        src = os.path.join(inc, "Input", "TapGesture.cpp")
        bat = os.path.join(tmp, "build.bat")
        with open(bat, "w", encoding="mbcs") as f:
            f.write(f'@call "{VCVARS}" >nul\r\n'
                    f'@cl /nologo /std:c++20 /W4 /WX /EHsc /I "{inc}" "{cpp}" "{src}" /Fe"{exe}" /Fo"{tmp}\\\\"\r\n')
        build = subprocess.run(["cmd.exe", "/d", "/c", bat], cwd=tmp, capture_output=True, text=True,
                               encoding="mbcs", errors="replace")
        if rep.report("compile TapGesture test with /W4 /WX", build.returncode == 0 and os.path.exists(exe),
                      (build.stdout + build.stderr)[-1500:]):
            run = subprocess.run([exe], capture_output=True, text=True)
            out = run.stdout.strip()
            rep.report("TapGesture cases", run.returncode == 0 and out.endswith("failures=0"),
                       f"expected failures=0, got: {out}")

    wind = read("Source/Application/Input/WindTapGesture.cpp")
    rep.report("WindTapGesture.cpp does not include imgui.h", '"imgui.h"' not in wind)
    rep.report("WindTapGesture.cpp reads InputSystem::GetLeftTap", "GetLeftTap()" in wind)
    rep.report("InputSystem.h holds a TapGesture", "TapGesture m_leftTap;" in read("Source/Application/Input/InputSystem.h"))
    core = read("Source/Application/ApplicationCore.cpp")
    rep.report("ApplicationCore forwards WM_LBUTTONDOWN / UP to InputSystem",
               "case WM_LBUTTONDOWN:" in core and "case WM_LBUTTONUP:" in core)
    for proj in ("AppFramework.vcxproj", "AppFramework.vcxproj.filters"):
        text = read(proj)
        rep.report(f"{proj} lists TapGesture.h / .cpp",
                   "Input\\TapGesture.h" in text and "Input\\TapGesture.cpp" in text)

    if "--build" in sys.argv:
        for config in ("Release", "Debug"):
            r, errors, exists = lib.build_app("FluidApp", config)
            rep.report(f"build FluidApp {config}", r.returncode == 0 and not errors,
                       f"exit={r.returncode} errors={errors[:5]} log={exists}")

    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
