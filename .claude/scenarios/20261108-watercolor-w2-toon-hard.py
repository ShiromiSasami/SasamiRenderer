"""Scenario for task 20261108-watercolor-w2-toon-hard (W2 wobble / dry brush fix).

Checks that only need files and dxc (no app run):
  1. Watercolor_PS.hlsl compiles with dxc ps_6_0 -WX.
  2. The wobble uses WobbleOffset (plane waves), not the old ValueNoise lookup.
  3. The dry brush maps hDry through the normal CDF and bares a share dry * 0.127 * edge^3 (grows
     linearly with dry), bare pixels keep pigment (bare * 0.85).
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


def share_curve_ok():
    # Bare share on a full edge for hDry ~ N(0.5, 0.127), integrated numerically with the shader's
    # formula. It must grow with dry, be visible at dry 0.5 (>= 3%) and stay below 20% at dry 1.
    import math

    def bare_share(dry, edge):
        share = dry * 0.127 * edge ** 3
        lo, hi = share * 0.6, share * 1.4 + 1e-5
        total = 0.0
        n = 4000
        for i in range(n):
            hdry = 0.5 + 0.127 * (-5.0 + 10.0 * (i + 0.5) / n)
            pdf = math.exp(-0.5 * ((hdry - 0.5) / 0.127) ** 2)
            z = (hdry - 0.5) / 0.127
            u = 0.5 + 0.5 * math.tanh(0.7978846 * (z + 0.044715 * z ** 3))
            t = min(max((u - lo) / (hi - lo), 0.0), 1.0)
            total += (1.0 - t * t * (3.0 - 2.0 * t)) * pdf
        norm = sum(math.exp(-0.5 * (-5.0 + 10.0 * (i + 0.5) / n) ** 2) for i in range(n))
        return total / norm

    s = [bare_share(d, 1.0) for d in (0.25, 0.5, 0.75, 1.0)]
    print("   full-edge bare share at dry 0.25/0.5/0.75/1: " + " / ".join(f"{v:.3f}" for v in s))
    return all(a < b for a, b in zip(s, s[1:])) and s[1] >= 0.03 and s[3] <= 0.20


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
    report("dry maps hDry through the normal CDF", "0.5f + 0.5f * tanh(0.7978846f * (z + 0.044715f * z * z * z))" in src
           and "(hDry - kDryHeightMean) / kDryHeightSd" in src
           and "kDryHeightMean   = 0.500f" in src and "kDryHeightSd     = 0.127f" in src, "CDF mapping missing")
    report("dry bare share = dry * 0.127 * edge^3",
           "saturate(u_wc4.z) * kDryMaxBareShare * edge * edge * edge" in src
           and "kDryMaxBareShare = 0.127f" in src, "share rule missing")
    report("old hDry threshold removed", "lerp(0.04f, 0.35f, edge)" not in src, "old threshold still present")
    report("bare keeps pigment", "bare * 0.85f" in src, "bare * 0.85f missing")
    report("dry share grows with dry (CPU replica)", share_curve_ok(), "share curve off")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
