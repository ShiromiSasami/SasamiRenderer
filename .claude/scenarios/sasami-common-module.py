"""Checks the Sasami.Common module (Source/Common Math / Jobs / Tools / Profiling / Boot as SasamiCommon.lib).

Checks:
  - every header of the five folders stops with #error unless SASAMI_COMMON_MODULE_INTERFACE is defined,
    and Source/Common/Sasami.Common.ixx reads each of them inside export { }.
  - every <system header> those headers include is listed in Source/Common/SasamiCommonStd.h (the GMF).
  - no file under Source/ or Sample/ outside the five folders #includes "Common/(Math|Jobs|Tools|Profiling|Boot)/...".
  - Source/Common holds only the five folders (Graphics / Materials / Meshes / Ocean / Simulation / Effects moved to
    Source/Renderer), and no source or root project file (.vcxproj / .filters / .targets / .props) names
    "Common/<moved folder>" (or with a backslash) or "Common::<moved namespace>".
  - the five folders and the .ixx read nothing from Renderer / Application / Sample and import no other module.
  - the module .cpp files are implementation units ("module Sasami.Common;") listed in SasamiCommon.vcxproj,
    and no longer listed in SasamiRenderer.vcxproj / AppFramework.vcxproj / SasamiFeatureLibraries.targets.
  - the layer is closed, checked with cl (VS 18 vcvars64) against the built Release x64 .ifc:
      a. a TU that imports Sasami.Common and calls exported names compiles,
      b. a TU that #includes Common/Math/MathUtil.h stops with the module #error,
      c. a TU that imports Sasami.Common and calls GetCurrentThreadId (windows.h, read only in the
         module's global module fragment) does not compile: the import carries no header with it.
  - with --build: the given apps build with build-app.ps1 (default all nine apps, Release; --apps A,B; --configs Release,Debug).

Usage:
  python -I .claude/scenarios/sasami-common-module.py [--build] [--apps PBRApp,CinemaApp] [--configs Release,Debug]
Build Release x64 first (the probes read Build/bin/x64/Release/Modules/Sasami.Common.ifc).
Expected: every line OK, then PASS and exit code 0 (about 10 s without --build).
Temporary files go to a temp folder that is removed afterwards.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

REPO = lib.REPO
VCVARS = r"C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
FOLDERS = ("Math", "Jobs", "Tools", "Profiling", "Boot")
APPS = ["PBRApp", "ToonApp", "FluidApp", "CinemaApp", "CrowdApp", "WaveApp", "PerfLabApp", "RayMarchApp",
        "NeuralShaderApp"]
rep = lib.Reporter()
check = rep.report


def read(rel):
    with open(os.path.join(REPO, rel), encoding="utf-8-sig", errors="replace") as f:
        return f.read()


def sources(top):
    for root, _, files in os.walk(os.path.join(REPO, top)):
        for name in files:
            if name.endswith((".h", ".cpp", ".hpp", ".inl", ".ixx")):
                yield os.path.relpath(os.path.join(root, name), REPO).replace(os.sep, "/")


module_files = [p for p in sources("Source/Common") if p.split("/")[2] in FOLDERS]
headers = [p for p in module_files if p.endswith(".h")]
cpps = [p for p in module_files if p.endswith(".cpp")]
ixx = read("Source/Common/Sasami.Common.ixx")

unguarded = [p for p in headers if "#ifndef SASAMI_COMMON_MODULE_INTERFACE\n#error" not in read(p).replace("\r\n", "\n")]
check(f"{len(headers)} module headers stop with #error outside the module", headers and not unguarded,
      "unguarded: " + ", ".join(unguarded[:5]))
export_block = ixx[ixx.find("export {"):]
missing = [p for p in headers if f'#include "{p[len("Source/"):]}"' not in export_block]
check("Sasami.Common.ixx exports every module header", not missing, "missing: " + ", ".join(missing[:5]))

# A system header that only a module header reads would land in the module purview and, read again after the
# import, break the importer (C2011 / C2572); SasamiCommonStd.h (the GMF) must list it.
system_include = re.compile(r'^\s*#\s*include\s*<([^>]+)>', re.M)
gmf_headers = set(system_include.findall(read("Source/Common/SasamiCommonStd.h")))
unlisted_std = sorted({f"{p}: <{h}>" for p in headers for h in system_include.findall(read(p)) if h not in gmf_headers})
check("SasamiCommonStd.h lists every system header the module headers include", not unlisted_std,
      "not listed: " + ", ".join(unlisted_std[:5]))

include_pattern = re.compile(r'^\s*#\s*include\s*[<"]Common/(' + "|".join(FOLDERS) + r')/', re.M)
outside = [p for top in ("Source", "Sample") for p in sources(top)
           if p not in module_files and not p.endswith(".ixx") and include_pattern.search(read(p))]
check("no #include of the module headers outside the module", not outside, "found: " + ", ".join(outside[:5]))

# Graphics / Materials / Meshes / Ocean / Simulation / Effects moved to Source/Renderer (SasamiEngine::Renderer::*);
# Samples reach them through Source/Application/RenderTypes (task 20260829-todo143).
extra = sorted(set(os.listdir(os.path.join(REPO, "Source", "Common"))) - set(FOLDERS)
               - {"Sasami.Common.ixx", "SasamiCommonStd.h"})
check("Source/Common holds only the module", not extra, "extra: " + ", ".join(extra))
moved = re.compile(r'Common\s*(/|\\|::)\s*(Graphics|Materials|Meshes|Ocean|Simulation|Effects)\b')
projects = [f for f in os.listdir(REPO) if f.endswith((".vcxproj", ".vcxproj.filters", ".targets", ".props"))]
stale = [p for p in [p for top in ("Source", "Sample") for p in sources(top)] + projects if moved.search(read(p))]
check("no Common/<moved folder> include or Common::<moved namespace> left", not stale, "found: " + ", ".join(stale[:5]))

upward = re.compile(r'#\s*include\s*"(Renderer|Application|Sample)/|^\s*(export\s+)?import\s+(?!Sasami\.Common;)', re.M)
leaks = [p for p in module_files + ["Source/Common/Sasami.Common.ixx"] if upward.search(read(p))]
check("the module reads no upper layer and imports nothing else", not leaks, "found: " + ", ".join(leaks[:5]))

common_proj = read("SasamiCommon.vcxproj")
not_units = [p for p in cpps if not re.search(r"^module Sasami\.Common;", read(p), re.M)]
check(f"{len(cpps)} .cpp files are implementation units", cpps and not not_units, "not units: " + ", ".join(not_units))
unlisted = [p for p in cpps if p.replace("/", "\\") not in common_proj]
check("SasamiCommon.vcxproj compiles every module .cpp and the .ixx",
      not unlisted and "Source\\Common\\Sasami.Common.ixx" in common_proj, "unlisted: " + ", ".join(unlisted))
folder_item = re.compile(r"Source\\Common\\(" + "|".join(FOLDERS) + r")\\")
left = [f for f in ("SasamiRenderer.vcxproj", "SasamiRenderer.vcxproj.filters", "AppFramework.vcxproj",
                    "AppFramework.vcxproj.filters", "SasamiFeatureLibraries.targets") if folder_item.search(read(f))]
check("Renderer / AppFramework no longer list the module files", not left, "still listed in: " + ", ".join(left))
for proj in ("SasamiRenderer.vcxproj", "AppFramework.vcxproj"):
    check(f"{proj} references SasamiCommon.vcxproj", 'ProjectReference Include="SasamiCommon.vcxproj"' in read(proj),
          "missing")
check("SasamiRenderer.sln lists SasamiCommon", '"SasamiCommon.vcxproj"' in read("SasamiRenderer.sln"), "missing")

PROBES = {
    "uses_exports": ("import Sasami.Common;\n"
                     "namespace SasamiEngine::Renderer {\n"
                     "float Probe() {\n"
                     "    const float a[3] = { 1.0f, 2.0f, 3.0f };\n"
                     "    Performance::ScopedPerfTimer timer(\"probe\");\n"
                     "    DebugLog(\"probe\\n\");\n"
                     "    return Math::Dot3(a, a);\n"
                     "}\n}\n", True, None),
    "includes_header": ('#include "Common/Math/MathUtil.h"\n', False, "Sasami.Common module"),
    "gmf_not_exported": ("import Sasami.Common;\n"
                         "unsigned long Probe() { return GetCurrentThreadId(); }\n", False, "GetCurrentThreadId"),
}
ifc = os.path.join(REPO, "Build", "bin", "x64", "Release", "Modules", "Sasami.Common.ifc")
if not os.path.exists(ifc) or not os.path.exists(VCVARS):
    check("cl probes", False, f"expected {ifc} and {VCVARS} (build Release x64 first)")
else:
    tmp = tempfile.mkdtemp(prefix="sasami_common_module_")
    try:
        flags = ("/nologo /c /std:c++23 /EHsc /MD /permissive- /utf-8 /W3 /D NDEBUG /D _CONSOLE /D _UNICODE /D UNICODE "
                 "/D PLATFORM_WINDOWS=1 /D PLATFORM_LINUX=0 /D PLATFORM_MACOS=0 /D PLATFORM_ANDROID=0 "
                 "/D RHI_DIRECTX12=1 /D RHI_DIRECTX11=0 /D RHI_VULKAN=0 /D RHI_OPENGL=0 "
                 f'/I "{os.path.join(REPO, "Source")}" /reference "Sasami.Common={ifc}"')
        for name, (code, should_compile, expect_text) in PROBES.items():
            with open(os.path.join(tmp, name + ".cpp"), "w", encoding="utf-8") as f:
                f.write(code)
            bat = os.path.join(tmp, name + ".bat")
            with open(bat, "w", encoding="ascii") as f:
                f.write(f'@call "{VCVARS}" >nul\r\ncl {flags} {name}.cpp\r\n')
            r = subprocess.run(["cmd.exe", "/d", "/c", bat], cwd=tmp, capture_output=True, text=True,
                               encoding="utf-8", errors="replace", timeout=120)
            out = r.stdout + r.stderr
            if should_compile:
                check(f"probe {name} compiles", r.returncode == 0,
                      f"expected exit 0, got {r.returncode}: " + " | ".join(out.strip().splitlines()[-3:]))
            else:
                check(f"probe {name} is rejected", r.returncode != 0 and expect_text in out,
                      f"expected a failure naming '{expect_text}', got exit {r.returncode}: "
                      + " | ".join(out.strip().splitlines()[-3:]))
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

if "--build" in sys.argv:
    apps = sys.argv[sys.argv.index("--apps") + 1].split(",") if "--apps" in sys.argv else APPS
    configs = sys.argv[sys.argv.index("--configs") + 1].split(",") if "--configs" in sys.argv else ["Release"]
    for cfg in configs:
        for app in apps:
            r, errors, exists = lib.build_app(app, cfg)
            check(f"build {app} {cfg}", r.returncode == 0 and exists and not errors,
                  f"expected exit 0 / no errors, got exit={r.returncode} log={exists} errors={errors[:3]}")

sys.exit(rep.finish())
