"""Scenario: the bundled DXC (Source/NativeTools/Compile/DXC) is 1.9.x and emits retail-signed SM 6.9 shaders.

Why: DXC 1.8.2505 marked SM 6.9 as preview (DXIL container hash = 0x02 repeated). The retail Agility SDK
runtime rejects such shaders ("unsigned or a preview shader"), so the first PSO fails (task 20261116-dx-dump-files).

Checks:
  - bin/x64/dxc.exe --version reports dxcompiler 1.9.x.
  - every build-time shader command in SasamiRenderer.vcxproj (<CustomBuild> lines running $(DxcExecutable), with -WX)
    compiles with the bundled dxc.exe at the project's RendererShaderModel.
  - none of the produced .cso has the preview hash.

  python -I .claude/scenarios/dxc-bundled-sm69.py

Prints one OK / NG line per check; exit code 0 when all pass. Outputs go to a temp folder that is removed.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

DXC = os.path.join(lib.REPO, "Source", "NativeTools", "Compile", "DXC", "bin", "x64", "dxc.exe")
NS = "{http://schemas.microsoft.com/developer/msbuild/2003}"
PREVIEW_HASH = bytes([2]) * 16


def build_commands(vcxproj):
    """[(source rel path, dxc argument string with $(...) macros left in)] from the CustomBuild items."""
    text = open(vcxproj, encoding="utf-8-sig").read()
    model = re.search(r"<RendererShaderModel>([^<]+)</RendererShaderModel>", text).group(1)
    out = []
    for item in ET.fromstring(text).iter(NS + "CustomBuild"):
        command = item.find(NS + "Command")
        if command is None or not command.text:
            continue
        for line in command.text.splitlines():
            if line.startswith('"$(DxcExecutable)"'):
                out.append((item.get("Include"), line[len('"$(DxcExecutable)"'):]))
    return model, out


def main():
    rep = lib.Reporter()
    r = subprocess.run([DXC, "--version"], capture_output=True, text=True)
    version = (r.stdout + r.stderr).strip()
    rep.report("bundled dxc.exe is 1.9.x", r.returncode == 0 and re.search(r"\b1\.9\.\d+", version), version)

    model, commands = build_commands(os.path.join(lib.REPO, "SasamiRenderer.vcxproj"))
    rep.report(f"SasamiRenderer.vcxproj has build-time shader commands (model {model})", len(commands) > 0 and model == "6_9",
               f"count={len(commands)} model={model}")

    work = tempfile.mkdtemp(prefix="dxc-sm69-", dir=os.path.join(lib.REPO, "Build", "tmp"))
    try:
        failed, preview = [], []
        for source, args in commands:
            full = os.path.join(lib.REPO, source)
            args = (args.replace("$(RendererShaderModel)", model)
                        .replace("$(ShaderSourceRoot)", os.path.join(lib.REPO, "Shaders"))
                        .replace("$(OutDir)", work + os.sep)
                        .replace("%(FullPath)", full))
            out = re.search(r'-Fo "([^"]+)"', args).group(1)
            os.makedirs(os.path.dirname(out), exist_ok=True)
            # A command-line string without a shell: Windows CreateProcess parses the quotes, nothing else runs.
            p = subprocess.run(f'"{DXC}"{args}', capture_output=True, text=True)
            if p.returncode != 0 or not os.path.isfile(out):
                failed.append(f"{source}: {(p.stdout + p.stderr).strip()[:300]}")
                continue
            with open(out, "rb") as f:
                head = f.read(20)
            if head[4:20] == PREVIEW_HASH:
                preview.append(os.path.basename(out))
        rep.report(f"all {len(commands)} build-time shader compiles pass with -WX", not failed, " | ".join(failed[:3]))
        rep.report("no .cso carries the SM preview hash (0x02 x16)", not preview, ", ".join(preview[:5]))
    finally:
        shutil.rmtree(work, ignore_errors=True)
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
