"""Scenario for task 20261108-watercolor-w2-toon-hard (W2 wobble / dry brush fix).

Checks that only need files and dxc (no app run):
  1. Watercolor_PS.hlsl compiles with dxc ps_6_0 -WX.
  2. The wobble uses WobbleOffset (plane waves), not the old ValueNoise lookup.
  3. The dry threshold is dry * lerp(0.04, 0.35, edge) and bare pixels keep pigment (bare * 0.85).
Exit code 0 when all pass.
"""
import glob
import os
import subprocess
import sys
import tempfile

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
SHADER = os.path.join(REPO, "Shaders", "Effects", "PostProcess", "Watercolor_PS.hlsl")


def find_dxc():
    # Same order as the build (Tools/DXC/README.md): DXC_EXECUTABLE, the bundled dxc, then the SDKs.
    cands = [p for p in [os.environ.get("DXC_EXECUTABLE"),
                         os.path.join(REPO, "Tools", "DXC", "bin", "x64", "dxc.exe")] if p and os.path.exists(p)]
    cands += sorted(glob.glob(r"C:\Program Files (x86)\Windows Kits\10\bin\10.*\x64\dxc.exe"), reverse=True)
    cands += glob.glob(r"C:\VulkanSDK\*\Bin\dxc.exe")
    return cands[0] if cands else None


def main():
    ok = True

    def report(name, passed, detail=""):
        nonlocal ok
        ok &= passed
        print(f"{'OK' if passed else 'NG'} {name}" + (f" ({detail})" if detail and not passed else ""))

    dxc = find_dxc()
    if dxc is None:
        report("dxc found", False, "expected dxc.exe under Windows Kits or VulkanSDK")
    else:
        with tempfile.TemporaryDirectory() as tmp:
            out = os.path.join(tmp, "wc.cso")
            r = subprocess.run([dxc, "-nologo", "-T", "ps_6_0", "-E", "PSMain", "-WX", SHADER, "-Fo", out],
                               capture_output=True, text=True)
            report("dxc ps_6_0 -WX Watercolor_PS", r.returncode == 0 and os.path.exists(out),
                   f"rc={r.returncode} {r.stderr.strip()[:300]}")

    src = open(SHADER, encoding="utf-8").read()
    report("wobble uses WobbleOffset", "uv += WobbleOffset(" in src, "WobbleOffset call missing")
    report("wobble amplitude capped below fold-over", "min(u_wc4.x, 0.35f * cellPx)" in src, "amplitude cap missing")
    report("old value-noise wobble removed", "ValueNoise(p + float2(57.3f, 11.9f))" not in src,
           "old ValueNoise wobble still present")
    report("dry threshold lerp(0.04, 0.35, edge)", "lerp(0.04f, 0.35f, edge)" in src, "threshold rule missing")
    report("bare keeps pigment", "bare * 0.85f" in src, "bare * 0.85f missing")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
