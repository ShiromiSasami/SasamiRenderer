"""Checks the Source/NativeTools/Compile/{DXC,ShaderGen,Build} layout (task 20261201-nativetools-compile-move).

Checks:
  - the old folders Source/NativeTools/{DXC,ShaderGen,Build} are gone and the new ones exist, including the
    untracked bundled DXC binaries (Compile/DXC/bin/x64/dxcompiler.dll, dxil.dll, dxc.exe).
  - no text file still names the old paths (walks the tree, so gitignored files count too; skips .git, .jj, x64, Build,
    Assets, Libraries, .vs, .idea, .claude/tasks, .claude/archive, Docs/articles, whose edits follow the article
    skill, and .claude/scenarios/LEARNINGS.md, which names the old path on purpose to tell readers to translate it).
  - Compile/Build/check-layer-dependencies.ps1 exits 0.
  - every root *.vcxproj lists the same Source/ and Shaders/ items as its .vcxproj.filters (Shaders/ added by task
    20261204-vcxproj-filters-shader-items; wildcard items and Libraries/packages.config are left out).
  - ssao_shadergen.py (repo root found from its new depth) regenerates the committed SSAO blur shaders unchanged.
Builds are not run here; use 20261129-feature-namespaces.py --debug-app PBRApp for those.

Usage: python -I .claude/scenarios/nativetools-compile-layout.py   (exit code 0 when every check passes)
"""
import glob
import os
import re
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

REPO = lib.REPO
TOOLS = os.path.join(REPO, "Source", "NativeTools")
OLD = re.compile(rb'NativeTools[/\\]+(?:DXC|ShaderGen|Build)\b|L"NativeTools" / L"(?:DXC|ShaderGen|Build)"'
                 rb'|"NativeTools", "(?:DXC|ShaderGen|Build)"')
SKIP_TOP = {".git", ".jj", "x64", "Build", "Assets", "Libraries", ".vs", ".idea"}
SKIP_REL = {os.path.join(".claude", "tasks"), os.path.join(".claude", "archive"), os.path.join("Docs", "articles"),
            os.path.join(".claude", "scenarios", "LEARNINGS.md")}
TEXT_EXT = {".md", ".py", ".ps1", ".sh", ".bat", ".cpp", ".h", ".hlsl", ".hlsli", ".inl", ".sir", ".props",
            ".targets", ".vcxproj", ".filters", ".sln", ".json", ".toml", ".yml", ".yaml", ".txt", ".ini", ""}

rep = lib.Reporter()
check = rep.report

for name in ("DXC", "ShaderGen", "Build"):
    check(f"old folder NativeTools/{name} removed", not os.path.exists(os.path.join(TOOLS, name)))
for rel in ("DXC/inc/dxcapi.h", "DXC/bin/x64/dxcompiler.dll", "DXC/bin/x64/dxil.dll", "DXC/bin/x64/dxc.exe",
            "ShaderGen/ssao_shadergen.py", "Build/build-app.ps1", "Build/check-layer-dependencies.ps1"):
    check(f"Compile/{rel} exists", os.path.isfile(os.path.join(TOOLS, "Compile", rel)))

hits = []
for root, dirs, files in os.walk(REPO):
    rel_root = os.path.relpath(root, REPO)
    if rel_root == ".":
        dirs[:] = [d for d in dirs if d not in SKIP_TOP]
    dirs[:] = [d for d in dirs if os.path.normpath(os.path.join(rel_root, d)) not in SKIP_REL]
    for f in files:
        if os.path.splitext(f)[1].lower() not in TEXT_EXT and not f.startswith("."):
            continue
        if os.path.normpath(os.path.join(rel_root, f)) in SKIP_REL:
            continue
        path = os.path.join(root, f)
        with open(path, "rb") as fh:
            if OLD.search(fh.read()):
                hits.append(os.path.relpath(path, REPO))
check("no old NativeTools/{DXC,ShaderGen,Build} paths", not hits, ", ".join(hits[:10]))

layer = subprocess.run(lib.POWERSHELL + [os.path.join(TOOLS, "Compile", "Build", "check-layer-dependencies.ps1")],
                       cwd=REPO, capture_output=True, text=True, errors="replace")
check("check-layer-dependencies.ps1 exits 0", layer.returncode == 0,
      f"exit {layer.returncode}: {(layer.stdout + layer.stderr).strip()[-300:]}")

ITEM = re.compile(r'<(?!Filter\b)(\w+) Include="([^"]+)"')
for proj in sorted(glob.glob(os.path.join(REPO, "*.vcxproj"))):
    filters = proj + ".filters"
    if not os.path.exists(filters):
        continue
    with open(proj, encoding="utf-8-sig") as a, open(filters, encoding="utf-8-sig") as b:
        items = [set(ITEM.findall(t)) for t in (a.read(), b.read())]
    diff = sorted({i for i in items[0] ^ items[1] if i[1].startswith(("Source\\", "Shaders\\")) and "*" not in i[1]})
    check(f"{os.path.basename(proj)} Source/Shaders items match its .filters", not diff, str(diff[:5]))

os.makedirs(os.path.join(REPO, "Build", "tmp"), exist_ok=True)
tmp = tempfile.mkdtemp(prefix="compile-layout-", dir=os.path.join(REPO, "Build", "tmp"))
try:
    sir = os.path.join(REPO, "Shaders", "Effects", "AmbientOcclusion", "SSAO", "SSAO_Blur.sir")
    gen = subprocess.run([sys.executable, "-I", os.path.join(TOOLS, "Compile", "ShaderGen", "ssao_shadergen.py"),
                          sir, "--out-dir", tmp], cwd=REPO, capture_output=True, text=True, errors="replace")
    check("ssao_shadergen.py runs", gen.returncode == 0, gen.stderr.strip()[-300:])
    for rel in (os.path.join("Shaders", "Effects", "AmbientOcclusion", "SSAO", "SSAO_Blur_PS.hlsl"),
                os.path.join("Source", "Renderer", "Backends", "OpenGL", "Generated", "SsaoBlurFS.glsl.inl")):
        fresh, committed = (os.path.join(root, rel) for root in (tmp, REPO))
        same = os.path.exists(fresh) and (open(fresh, "rb").read().replace(b"\r\n", b"\n") ==
                                          open(committed, "rb").read().replace(b"\r\n", b"\n"))
        check(f"regenerated {rel} matches the committed file", same)
finally:
    shutil.rmtree(tmp, ignore_errors=True)

sys.exit(rep.finish())
