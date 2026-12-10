"""Checks the SSAO shaders generated from .sir sources for all four backends (task 20261005-todo076).

Shaders/Effects/AmbientOcclusion/SSAO/{SSAO,SSAO_Blur,SSAO_DepthMips}.sir -> Source/NativeTools/Compile/ShaderGen/ssao_shadergen.py
-> SSAO_PS.hlsl / SSAO_Blur_PS.hlsl (DX12, DX11, Vulkan) and Source/Renderer/Backends/OpenGL/Generated/*.glsl.inl.
  - the generator's GLSL spelling rules on a few fixed lines (MulVM, frac / lerp, static const, multi-line table),
  - a fresh generation into a temp folder matches the committed files byte for byte (nobody edited the outputs),
  - both HLSL files compile with dxc ps_6_0 -WX and fxc ps_5_0 -WX, both GLSL bodies pass glslangValidator,
  - OpenGLShaderSources.cpp takes kOpenGLSsaoFS / kOpenGLSsaoBlurFS / kOpenGLSsaoDepthMipsFS from the generated .inl (no hand copy left).
With --launch (add --build to build PBRApp Release_OpenGL first) it also runs 20261005-todo075.py (GL SSAO on/off
image diff, about 1 minute) and checks that PBRApp's Release_OpenGL exe.log has no "BuildGlProgram: SSAO" failure.

  python -I .claude/scenarios/ssao-shadergen.py [--build] [--launch]

Prints one OK / NG line per check; exit code 0 when all pass (static part about 5 seconds).
"""
import argparse
import glob
import os
import re
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

GEN = os.path.join(lib.REPO, "Source", "NativeTools", "Compile", "ShaderGen", "ssao_shadergen.py")
SSAO_DIR = os.path.join(lib.REPO, "Shaders", "Effects", "AmbientOcclusion", "SSAO")
GL_DIR = os.path.join(lib.REPO, "Source", "Renderer", "Backends", "OpenGL")
SIRS = {"SSAO.sir": ("SSAO_PS.hlsl", "SsaoFS.glsl.inl"), "SSAO_Blur.sir": ("SSAO_Blur_PS.hlsl", "SsaoBlurFS.glsl.inl"),
        "SSAO_DepthMips.sir": ("SSAO_DepthMips_PS.hlsl", "SsaoDepthMipsFS.glsl.inl")}


def read_bytes(path):
    with open(path, "rb") as f:
        return f.read().replace(b"\r\n", b"\n")  # git may check the outputs out with CRLF


def glsl_body(inl_path):
    text = read_bytes(inl_path).decode("utf-8")
    return text.split('R"GLSL(\n', 1)[1].rsplit(')GLSL"', 1)[0]


def check_spelling(rep):
    sys.path.insert(0, os.path.dirname(GEN))
    import ssao_shadergen as gen
    cases = [
        (["    const float4 c = MulVM(float4(p, 1.0), u_cameraPV);"], ["    vec4 c = (u_cameraPV * vec4(p, 1.0));"]),
        (["    return lerp(a, frac(b), rsqrt(c));"], ["    return mix(a, fract(b), inversesqrt(c));"]),
        (["static const float PI = 3.0;"], ["const float PI = 3.0;"]),
        (["CONST_ARRAY float3 t[2] =", "{", "    float3(1.0, 0.0, 0.0),", "    float3(0.0, 1.0, 0.0)", "};"],
         ["const vec3 t[2] =", "vec3[2](", "    vec3(1.0, 0.0, 0.0),", "    vec3(0.0, 1.0, 0.0)", ");"]),
        (["    CONST_ARRAY float k[2] = { 0.5, 1.0 };"], ["    float k[2] = float[2](0.5, 1.0);"]),
        (["    CONST_ARRAY float3 o[1] = { float3(1.0, 0.0, 0.0) };"], ["    vec3 o[1] = vec3[1](vec3(1.0, 0.0, 0.0));"]),
        (["    const uint2 p = uint2(x) & 3u;"], ["    uvec2 p = uvec2(x) & 3u;"]),
    ]
    for src, want in cases:
        got = gen.code_glsl(src)
        rep.report(f"GLSL spelling of {src[0].strip()!r}", got == want, f"got {got}")
    got = gen.code_hlsl(["CONST_ARRAY float3 t[2] =", "LOOP"])
    rep.report("HLSL spelling of CONST_ARRAY table / LOOP", got == ["static const float3 t[2] =", "[loop]"], f"got {got}")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--build", action="store_true", help="build PBRApp Release_OpenGL before --launch")
    parser.add_argument("--launch", action="store_true", help="run the GL SSAO runtime scenario too")
    args = parser.parse_args()
    rep = lib.Reporter()

    check_spelling(rep)

    tmp = tempfile.mkdtemp(prefix="ssao_shadergen_")
    try:
        for sir, (hlsl, inl) in SIRS.items():
            r = subprocess.run([sys.executable, "-I", GEN, os.path.join(SSAO_DIR, sir), "--out-dir", tmp],
                               cwd=lib.REPO, capture_output=True, text=True, errors="replace")
            if not rep.report(f"ssao_shadergen.py {sir} runs", r.returncode == 0, r.stderr.strip()[-300:]):
                continue
            for committed, rel in ((os.path.join(SSAO_DIR, hlsl), os.path.relpath(os.path.join(SSAO_DIR, hlsl), lib.REPO)),
                                   (os.path.join(GL_DIR, "Generated", inl), os.path.relpath(os.path.join(GL_DIR, "Generated", inl), lib.REPO))):
                fresh = os.path.join(tmp, rel)
                same = os.path.exists(committed) and os.path.exists(fresh) and read_bytes(committed) == read_bytes(fresh)
                rep.report(f"{os.path.basename(committed)} matches a fresh generation from {sir}", same,
                           "edit the .sir and rerun ssao_shadergen.py")

        dxc = lib.find_dxc()
        fxc = sorted(glob.glob(r"C:\Program Files (x86)\Windows Kits\10\bin\10.*\x64\fxc.exe"), reverse=True)
        glslang = sorted(glob.glob(r"C:\VulkanSDK\*\Bin\glslangValidator.exe"), reverse=True)
        shader_root = os.path.join(lib.REPO, "Shaders")
        for hlsl, _ in SIRS.values():
            path = os.path.join(SSAO_DIR, hlsl)
            for name, exe, profile in (("dxc", dxc, "ps_6_0"), ("fxc", fxc[0] if fxc else None, "ps_5_0")):
                if not exe:
                    rep.report(f"{name} found for {hlsl}", False, "not installed")
                    continue
                out = os.path.join(tmp, f"{hlsl}.{name}.cso")
                r = subprocess.run([exe, "-nologo", "-E", "PSMain", "-T", profile, "-WX", "-I", shader_root, "-Fo", out, path],
                                   capture_output=True, text=True, errors="replace")
                rep.report(f"{name} {profile} -WX compiles {hlsl}", r.returncode == 0, (r.stderr or r.stdout).strip()[-400:])
        for _, inl in SIRS.values():
            if not glslang:
                rep.report(f"glslangValidator found for {inl}", False, "VulkanSDK not installed")
                continue
            frag = os.path.join(tmp, inl.replace(".glsl.inl", ".frag"))
            with open(frag, "w", encoding="utf-8", newline="\n") as f:
                f.write(glsl_body(os.path.join(GL_DIR, "Generated", inl)))
            r = subprocess.run([glslang[0], frag], capture_output=True, text=True, errors="replace")
            rep.report(f"glslangValidator accepts {inl} (GLSL 330)", r.returncode == 0, r.stdout.strip()[-400:])
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

    with open(os.path.join(GL_DIR, "OpenGLShaderSources.cpp"), encoding="utf-8") as f:
        sources = f.read()
    for var, (_, inl) in zip(("kOpenGLSsaoFS", "kOpenGLSsaoBlurFS", "kOpenGLSsaoDepthMipsFS"), SIRS.values()):
        included = re.search(var + r' =\s*\n#include "Renderer/Backends/OpenGL/Generated/' + re.escape(inl) + '"', sources)
        rep.report(f"{var} comes from Generated/{inl}", included is not None)
        rep.report(f"no hand-written {var} left", (var + ' = R"GLSL(') not in sources)

    if args.launch:
        if args.build:
            r, errors, _ = lib.build_app("PBRApp", "Release_OpenGL")
            rep.report("build PBRApp Release_OpenGL", r.returncode == 0 and not errors, f"exit={r.returncode} errors={errors[:3]}")
        if lib.check_exe_fresh(rep, "PBRApp", "Release_OpenGL"):
            r = subprocess.run([sys.executable, "-I", os.path.join(os.path.dirname(os.path.abspath(__file__)), "20261005-todo075.py")],
                               cwd=lib.REPO, capture_output=True, text=True, errors="replace")
            print("  " + "\n  ".join(r.stdout.strip().splitlines()))
            rep.report("20261005-todo075.py (GL SSAO on/off image diff) passes", r.returncode == 0, r.stderr.strip()[-300:])
            log = lib.log_since(lib.exe_log_path("PBRApp", "Release_OpenGL"), 0)
            failures = [l for l in log.splitlines() if re.search(r"BuildGlProgram: SSAO( blur)? .+ failed", l)]
            rep.report("exe.log has no 'BuildGlProgram: SSAO ... failed'", log != "" and not failures, "; ".join(failures[:3]) or "empty log")
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
