"""The native mesh backends read RhiBackendMeshDrawDesc::indexSizeInBytes and RhiBackendMeshFrameDesc::enablePostProcess.

What it checks (todo069, 2026-12-06):
  - RhiTypes.h defines RhiIndexRangeFits, and each indexed native mesh draw asserts it
    (Vulkan 2, OpenGL 2, DX11 static 1, DX11 skinned 1)
  - enablePostProcess is read by Vulkan (frame UBO postParams), OpenGL (u_enablePostProcess, static + skinned)
    and DX11 (featureFlags2, static + skinned)
  - NativeMeshCommon.hlsli (shared by NativeMesh.hlsl / NativeMeshSkinned.hlsl) FrameConstants list the same members, in the same order and with
    the same float counts, as VulkanNativeMeshFrameConstants, and gate tonemap + gamma on postParams.x
    (passed to NativeShadePixel, which does the gated tonemap in NativeLighting.hlsli since todo065 G2-2)
  - the OpenGL mesh fragment shader declares u_enablePostProcess and gates tonemap + gamma on it
  - the two Vulkan mesh shaders compile to SPIR-V with DXC (VSMain vs_6_0, PSMain ps_6_0)
  - with --build: SasamiRenderer.vcxproj builds in Debug with each of the Vulkan / DX11 / OpenGL backends
    (Debug, so the asserts are compiled; the plain Debug config compiles only DX12 and skips them)
Run:      python -I .claude/scenarios/native-mesh-desc-fields.py [--build]
Expected: one OK / NG line per check, last line PASS, exit code 0 (about 2 s, --build about 1-4 min).
"""
import argparse
import os
import re
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib

BACKENDS = os.path.join(lib.REPO, "Source", "Renderer", "Backends")
SHADERS = os.path.join(lib.REPO, "Shaders")
MSBUILD_CANDIDATES = [
    r"C:\Program Files\Microsoft Visual Studio\18\Insiders\MSBuild\Current\Bin\MSBuild.exe",
    r"C:\Program Files\Microsoft Visual Studio\18\Community\MSBuild\Current\Bin\MSBuild.exe",
]


def read(*parts):
    with open(os.path.join(*parts), encoding="utf-8") as f:
        return f.read()


def struct_members(text, name):
    m = re.search(r"struct\s+" + name + r"\s*\{(.*?)\};", text, re.S)
    if not m:
        return None
    # (name, float count): C++ "float x[N];" -> N, HLSL "float4 x;" -> 4, "float4x4 x;" -> 16. Comparing the
    # counts in order also compares the byte offsets, since every member is a 16-byte multiple of floats.
    body = re.sub(r"//[^\n]*", "", m.group(1))
    members = []
    for type_name, name, count in re.findall(r"(\w+)\s+(\w+)\s*(?:\[(\d+)\])?\s*;", body):
        dims = re.fullmatch(r"float(\d)?(?:x(\d))?", type_name)
        floats = int(dims.group(1) or 1) * int(dims.group(2) or 1) if dims else -1
        members.append((name, floats * int(count or 1)))
    return members


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", action="store_true")
    args = ap.parse_args()
    rep = lib.Reporter()

    rhi = read(lib.REPO, "Source", "Renderer", "RHI", "RhiTypes.h")
    rep.report("RhiTypes.h defines RhiIndexRangeFits", "inline bool RhiIndexRangeFits(" in rhi)

    asserts = {
        ("Vulkan", "VulkanGraphicsDevice.cpp"): 2,
        ("OpenGL", "OpenGLGraphicsDeviceMesh.cpp"): 2,
        ("DirectX11", "Dx11GraphicsDeviceMesh.cpp"): 1,
        ("DirectX11", "Dx11GraphicsDeviceSkinnedMesh.cpp"): 1,
    }
    for (folder, name), want in asserts.items():
        got = read(BACKENDS, folder, name).count("assert(RhiIndexRangeFits(draw.indexCount, draw.index32Bit, draw.indexSizeInBytes))")
        rep.report(f"{name}: indexed draws assert RhiIndexRangeFits", got == want, f"expected {want}, got {got}")

    reads = {
        ("Vulkan", "VulkanGraphicsDevice.cpp"): 1,
        ("OpenGL", "OpenGLGraphicsDeviceMesh.cpp"): 2,
        ("DirectX11", "Dx11GraphicsDeviceMesh.cpp"): 1,
        ("DirectX11", "Dx11GraphicsDeviceSkinnedMesh.cpp"): 1,
    }
    for (folder, name), want in reads.items():
        got = read(BACKENDS, folder, name).count("desc.enablePostProcess ?")
        rep.report(f"{name}: reads desc.enablePostProcess", got == want, f"expected {want}, got {got}")

    cpp_members = struct_members(read(BACKENDS, "Vulkan", "VulkanGraphicsDeviceUtils.h"), "VulkanNativeMeshFrameConstants")
    rep.report("VulkanNativeMeshFrameConstants ends with postParams",
               bool(cpp_members) and cpp_members[-1] == ("postParams", 4), str(cpp_members))
    # Since 2026-12-09 (todo065) NativeMesh.hlsl and NativeMeshSkinned.hlsl both take FrameConstants and PSMain
    # from NativeMeshCommon.hlsli, so there is one copy to check.
    for name in ("NativeMeshCommon.hlsli",):
        hlsl = read(SHADERS, "Backend", "Native", name)
        members = struct_members(hlsl, "FrameConstants")
        rep.report(f"{name}: FrameConstants matches the C++ struct", members == cpp_members,
                   f"expected {cpp_members}, got {members}")
        # Since 20261017-todo065 (G2-2) the gate lives in NativeLighting.hlsli's NativeShadePixel, whose
        # postProcess argument the shader fills from postParams.x (checked once for the header below).
        passed = re.search(r"NativeShadePixel\([^;]*g_frame\.postParams\.x > 0\.5f, g_frame\.aoParams\.w\);", hlsl)
        rep.report(f"{name}: passes postParams.x to NativeShadePixel's postProcess", passed is not None)
        rep.report(f"{name}: no tonemap / gamma of its own",
                   "NativeTonemap(" not in hlsl and "lit = pow(" not in hlsl)

    lighting = read(SHADERS, "Native", "NativeLighting.hlsli")
    gated = re.search(r"bool postProcess, float exposure\)\s*\{.*?if \(postProcess\) \{\s*lit = NativeTonemap\([^;]*;\s*"
                      r"lit = pow\([^;]*;\s*\}", lighting, re.S) is not None
    rep.report("NativeLighting.hlsli: NativeShadePixel gates tonemap + gamma on postProcess", gated)

    glsl = read(BACKENDS, "OpenGL", "OpenGLShaderSources.cpp")
    rep.report("OpenGL mesh shader declares u_enablePostProcess", "uniform float u_enablePostProcess;" in glsl)
    gated = re.search(r"if \(u_enablePostProcess > 0\.5\) \{\s*lit = nativeTonemap\(lit\);\s*"
                      r"lit = pow\([^;]*;\s*\}", glsl) is not None
    rep.report("OpenGL mesh shader gates tonemap + gamma on u_enablePostProcess", gated)
    rep.report("OpenGL mesh shader has no tonemap / gamma outside the gate",
               glsl.count("nativeTonemap(lit)") == 1 and glsl.count("lit = pow(") == 1)

    dxc = lib.find_dxc()
    rep.report("dxc.exe found", dxc is not None, str(dxc))
    if dxc:
        with tempfile.TemporaryDirectory() as tmp:
            for name in ("NativeMesh.hlsl", "NativeMeshSkinned.hlsl"):
                for entry, profile in (("VSMain", "vs_6_0"), ("PSMain", "ps_6_0")):
                    out = os.path.join(tmp, f"{name}_{entry}.spv")
                    p = subprocess.run([dxc, "-nologo", "-spirv", "-T", profile, "-E", entry, "-I", SHADERS,
                                        "-Fo", out, os.path.join(SHADERS, "Backend", "Native", name)],
                                       capture_output=True, text=True)
                    rep.report(f"dxc -spirv {name} {entry}", p.returncode == 0, (p.stderr or "").strip()[:300])

    if args.build:
        msbuild = next((p for p in MSBUILD_CANDIDATES if os.path.exists(p)), None)
        rep.report("VS 18 MSBuild found", msbuild is not None)
        if msbuild:
            for flag in ("EnableVulkanBackend", "EnableDirectX11Backend", "EnableOpenGLBackend"):
                p = subprocess.run([msbuild, os.path.join(lib.REPO, "SasamiRenderer.vcxproj"), "/p:Configuration=Debug",
                                    "/p:Platform=x64", f"/p:{flag}=true", "/m", "/v:m", "/nologo"],
                                   capture_output=True, text=True, errors="replace")
                errors = [l.strip() for l in p.stdout.splitlines() if " error " in l][:3]
                rep.report(f"SasamiRenderer Debug {flag}=true builds", p.returncode == 0,
                           f"exit={p.returncode} {errors}")

    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
