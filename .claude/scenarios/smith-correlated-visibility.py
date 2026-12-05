"""Checks that every GGX specular uses the height-correlated Smith term (task 20261017-todo064, M8).

  - source: SWRT_Common GGX_V and OceanSurface_PS return the correlated V = 0.5 / (lambdaV + lambdaL) (the
    return expression is matched), GI_ProbeTracing calls GGX_V instead of its own copy, the SWRT / GI callers use
    F * D * Vis with no / max(4 N.L N.V, 0.001) left, and the CPU BRDF LUT (RendererMathUtility.cpp IntegrateBrdf)
    uses G2 = 2 N.L N.V / (lambdaV + lambdaL) instead of the uncorrelated Schlick-Smith G1 * G1,
  - those closed forms equal Heitz's G2 = 1 / (1 + Lambda(V) + Lambda(L)) and V = G2 / (4 N.L N.V) on a grid,
  - dxc -WX compiles SWRT_Reflection_CS, SWRT_ReSTIR_Shade_CS, GI_ProbeUpdate_CS and OceanSurface_PS,
  - --build: PBRApp Release builds (RendererMathUtility.cpp is in SasamiRenderer).

  python -I .claude/scenarios/smith-correlated-visibility.py [--build]

Prints one OK / NG line per check; exit code 0 when all pass. Temporary .cso files go to a temp folder.
"""
import math
import os
import re
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

SHADER_DIR = os.path.join(lib.REPO, "Shaders")
SHADERS = [("RayTracing/SWRT/SWRT_Reflection_CS.hlsl", "CS_Reflection", "cs_6_6"),
           ("RayTracing/SWRT/SWRT_ReSTIR_Shade_CS.hlsl", "CS_ReSTIR_Shade", "cs_6_6"),
           ("RayTracing/GI/GI_ProbeUpdate_CS.hlsl", "CS_ProbeUpdate", "cs_6_6"),
           ("Fluid/OceanSurface_PS.hlsl", "PSMain", "ps_6_6")]


def read(rel):
    with open(os.path.join(lib.REPO, rel), encoding="utf-8") as f:
        return f.read()


def check_sources(rep):
    swrt = read("Shaders/RayTracing/SWRT/SWRT_Common.hlsli")
    gi = read("Shaders/RayTracing/GI/GI_ProbeTracing.hlsli")
    ocean = read("Shaders/Fluid/OceanSurface_PS.hlsl")
    lut = read("Source/Renderer/Utilities/RendererMathUtility.cpp")
    callers = {rel: read(rel) for rel in ("Shaders/RayTracing/GI/GI_ProbeTracing.hlsli",
                                          "Shaders/RayTracing/SWRT/SWRT_Reflection_Shading.hlsli",
                                          "Shaders/RayTracing/SWRT/SWRT_ReSTIR_Shading.hlsli")}

    def body(text, signature):
        """Text of the function starting at signature, up to the first line that is a lone '}'."""
        i = text.find(signature)
        return text[i:text.find("\n}", i)] if i >= 0 else ""

    lam = (r"lambdaV = NdotL \* sqrt\(max\(NdotV \* NdotV \* \(1\.0f - a2\) \+ a2, 1e-5f\)\);\s*"
           r"(const )?float lambdaL = NdotV \* sqrt\(max\(NdotL \* NdotL \* \(1\.0f - a2\) \+ a2, 1e-5f\)\);\s*"
           r"return 0\.5f / max\(lambdaV \+ lambdaL, 1e-5f\);")
    rep.report("SWRT_Common GGX_V returns correlated V = 0.5/(lambdaV+lambdaL)",
               re.search(lam, body(swrt, "float GGX_V(")) and "(r * r) / 8" not in swrt)
    rep.report("OceanSurface_PS SmithGgxCorrelatedVisibility returns 0.5/(lambdaV+lambdaL)",
               re.search(lam, body(ocean, "float SmithGgxCorrelatedVisibility(")) and "SchlickGgxVisibility" not in ocean)
    rep.report("GI_ProbeTracing has no own Schlick-Smith (uses GGX_V)", "GGX_V_GI" not in gi and "(r * r) / 8" not in gi)
    for rel, text in callers.items():
        uses = len(re.findall(r"GGX_V\(", text))
        divided = re.findall(r"Vis\) / max\(4\.0f", text)
        rep.report(f"{rel}: {uses} GGX_V uses, specular = F * D * Vis without / 4 NL NV",
                   uses > 0 and not divided, f"{len(divided)} divided")
    rep.report("BRDF LUT G = 2 NL NV / (lambdaV + lambdaL)",
               re.search(r"return 2\.0f \* nDotL \* nDotV / MaxFloat\(lambdaV \+ lambdaL, 1e-6f\);",
                         body(lut, "static float GeometrySmithGGXCorrelated("))
               and "GeometrySchlickGGX" not in lut
               and "GeometrySmithGGXCorrelated(MaxFloat(nDotV, 0.0f), nDotL, roughness)" in lut)


def check_formula(rep):
    worst_g = worst_v = 0.0
    for r in (0.05, 0.2, 0.5, 0.8, 1.0):
        a2 = (r * r) ** 2
        for nv in (0.05, 0.3, 0.7, 1.0):
            for nl in (0.05, 0.4, 0.9, 1.0):
                lam_v = nl * math.sqrt(nv * nv * (1 - a2) + a2)
                lam_l = nv * math.sqrt(nl * nl * (1 - a2) + a2)
                g_shader = 2 * nl * nv / (lam_v + lam_l)

                def heitz_lambda(c):
                    tan2 = (1 - c * c) / (c * c)
                    return (-1 + math.sqrt(1 + a2 * tan2)) / 2
                g_heitz = 1 / (1 + heitz_lambda(nv) + heitz_lambda(nl))
                worst_g = max(worst_g, abs(g_shader - g_heitz))
                worst_v = max(worst_v, abs(g_shader / (4 * nl * nv) - 0.5 / (lam_v + lam_l)))
    rep.report("G2 closed form == Heitz 1/(1+LambdaV+LambdaL)", worst_g < 1e-9, f"max err {worst_g:.3g}")
    rep.report("G2/(4 NL NV) == V_SmithGGXCorrelated", worst_v < 1e-9, f"max err {worst_v:.3g}")


def check_dxc(rep, out_dir):
    dxc = lib.find_dxc()
    if not rep.report("dxc found", dxc is not None):
        return
    for rel, entry, profile in SHADERS:
        r = subprocess.run([dxc, "-nologo", "-WX", "-T", profile, "-E", entry, "-I", SHADER_DIR,
                            os.path.join(SHADER_DIR, rel), "-Fo", os.path.join(out_dir, entry + ".cso")],
                           capture_output=True, text=True, errors="replace", timeout=120)
        rep.report(f"dxc -WX {profile} {rel}", r.returncode == 0, (r.stdout + r.stderr).strip()[-300:])


def main():
    rep = lib.Reporter()
    check_sources(rep)
    check_formula(rep)
    with tempfile.TemporaryDirectory() as tmp:
        check_dxc(rep, tmp)
    if "--build" in sys.argv:
        r, errors, _ = lib.build_app("PBRApp", "Release")
        rep.report("build PBRApp Release (exit 0, no errors)", r.returncode == 0 and not errors,
                   f"exit {r.returncode} " + (errors[0] if errors else ""))
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
