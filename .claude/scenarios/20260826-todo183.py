"""Scenario for task 20260826-todo183 (passes touching resources around the render graph).

Static checks:
  - no lambda in Source/Renderer/Runtime/RendererPassServices.cpp captures `cmdList` by value. The graph can
    rotate `cmdList` to a per-node command list mid-frame (acquireNextGraphicsNode); a by-value capture keeps
    recording into the list that was current when the services were built,
  - the services named by the task (toneMapSceneColor, copySceneColorForTransmission,
    executeSoftwareDirectionalShadow, executeSoftwareReflections, executeRayTracing) capture `&cmdList`,
  - the six passes named by the task declare their resources in Setup() (Read / Write / ReadAsCopySource /
    WriteAsCopyDest), and none of them reads the raw ID3D12Resource* fields of RenderPassGBufferData /
    RenderPassAoData / RenderPassSsrData,
  - ToneMapSceneColor / CopySceneColorForTransmission issue no ResourceBarrier of their own.
With --build, build-app.ps1 -App PBRApp -Configuration Release succeeds (0 errors in its log); add
--config Debug to build Debug instead.

  python -I .claude/scenarios/20260826-todo183.py [--build] [--config Release|Debug]

Prints one OK / NG line per check; exit code 0 when all pass.
"""
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
SRC = os.path.join(REPO, "Source", "Renderer")
SERVICES_CPP = os.path.join(SRC, "Runtime", "RendererPassServices.cpp")
COMMANDS_CPP = os.path.join(SRC, "Runtime", "RendererGraphicsCommands.cpp")
# pass -> (source, declarations its Setup() must contain)
PASSES = {
    "ShadowRenderPass": (os.path.join(SRC, "Passes", "Geometry", "ShadowRenderPass.cpp"),
                         ['Write("ShadowMap")']),
    "SoftwareReflectionRenderPass": (
        os.path.join(SRC, "Passes", "Reflections", "SoftwareReflectionRenderPass.cpp"),
        ['Read("GBufferNormal")', 'Read("GBufferMaterial")', 'Read("GBufferAlbedo")',
         'Write("SoftwareReflection")']),
    "SoftwareReflectionCompositeRenderPass": (
        os.path.join(SRC, "Passes", "Reflections", "SoftwareReflectionCompositeRenderPass.cpp"),
        ['Read("SoftwareReflection")', 'Write("SceneColor")']),
    "TransparentSceneColorCopyRenderPass": (
        os.path.join(SRC, "Passes", "Transparency", "TransparentSceneColorCopyRenderPass.cpp"),
        ['ReadAsCopySource("SceneColor")', 'WriteAsCopyDest("TransmissionSceneColor")']),
    "PostProcessRenderPass": (os.path.join(SRC, "Passes", "PostProcess", "PostProcessRenderPass.cpp"),
                              ['Read("SceneColor")', 'Write("BackBuffer")']),
    "RayTracingRenderPass": (os.path.join(SRC, "Passes", "RayTracing", "RayTracingRenderPass.cpp"),
                             ['Read("SceneColor")', 'Write("SceneColor")']),
}
RAW_FIELDS = r"\b(albedoResource|normalResource|materialResource|emissiveResource|specularWorkflowResource|" \
             r"depthResource|ssaoResource|ssaoBlurResource|sceneColorResource|sceneColorCopyResource|" \
             r"reflectionResource)\b"

rep = lib.Reporter()
check = rep.report


def read(path):
    with open(path, encoding="utf-8-sig", errors="replace") as f:
        return f.read()


def function_body(text, signature):
    """Body of the function whose definition starts with `signature` (brace matched)."""
    start = text.find(signature)
    if start < 0:
        return None
    i = text.find("{", start)
    depth = 0
    for j in range(i, len(text)):
        if text[j] == "{":
            depth += 1
        elif text[j] == "}":
            depth -= 1
            if depth == 0:
                return text[i:j + 1]
    return None


services = read(SERVICES_CPP)
captures = re.findall(r"\[([^\[\]]*)\]\s*\(", services)
# Any capture element naming cmdList other than a plain `&cmdList` (`cmdList`, `cmdList = cmdList`, `=` ...).
by_value = [c for c in captures
            if any("cmdList" in e and e.strip() != "&cmdList" for e in c.split(","))]
check("RendererPassServices.cpp: no lambda captures cmdList by value", not by_value,
      f"expected none, got {by_value}")
for name in ("toneMapSceneColor", "copySceneColorForTransmission", "executeSoftwareDirectionalShadow",
             "executeSoftwareReflections", "executeRayTracing"):
    m = re.search(r"executionServices\." + name + r"\s*=\s*\[([^\]]*)\]", services)
    cap = m.group(1) if m else None
    check(f"service {name} captures &cmdList", cap is not None and "&cmdList" in cap, f"capture list {cap!r}")

for name, (path, required) in PASSES.items():
    text = read(path)
    setup = function_body(text, f"void {name}::Setup(") or ""
    missing = [d for d in required if f"builder.{d};" not in setup]
    check(f"{name}::Setup declares {', '.join(required)}", not missing, f"missing {missing}")
    raw = re.findall(RAW_FIELDS, text)
    check(f"{name} uses no raw ID3D12Resource* field", not raw, f"expected none, got {sorted(set(raw))}")

commands = read(COMMANDS_CPP)
for fn in ("ToneMapSceneColor", "CopySceneColorForTransmission"):
    body = function_body(commands, f"bool RenderEngine::{fn}(")
    check(f"{fn} has no manual ResourceBarrier", body is not None and "ResourceBarrier" not in body,
          "body missing" if body is None else "ResourceBarrier found")

if "--build" in sys.argv:
    config = sys.argv[sys.argv.index("--config") + 1] if "--config" in sys.argv else "Release"
    if config not in ("Release", "Debug"):
        sys.exit(f"--config must be Release or Debug, got {config!r}")
    r, errors, exists = lib.build_app("PBRApp", config)
    check(f"build PBRApp {config}", r.returncode == 0 and exists and not errors,
          f"exit={r.returncode} log={exists} errors={errors[:3]}")

sys.exit(rep.finish())
