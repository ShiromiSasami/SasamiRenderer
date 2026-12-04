"""Checks the shared Common::Math::Pcg32 (Source/Common/Math/Pcg32.h).

Checks:
  - no other `class Pcg32` / `struct Pcg32` is defined under Source/ or Sample/.
  - compiled with cl (VS 18 vcvars64), the shared class gives the same Next() / NextFloat() sequence as the two
    copies it replaced (WindFoliage: fixed increment 1442695040888963407, SurfaceSampleSet: pcg32_srandom_r(state, seq)).

Usage:
  python -I .claude/scenarios/pcg32-shared-equivalence.py
Expected: every line OK, exit code 0 (about 5 s). Temporary files go to a temp folder that is removed afterwards.
"""
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
VCVARS = r"C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"

TEST_CPP = r"""
#include <cstdint>
#include <cstdio>
// Pcg32.h belongs to the Sasami.Common module; this standalone test reads it textually.
#define SASAMI_COMMON_MODULE_INTERFACE
#include "Common/Math/Pcg32.h"

// Copies of the removed per-file classes (2026-12-01).
struct OldWindFoliage {
    uint64_t m_state = 0;
    explicit OldWindFoliage(uint32_t seed) { m_state = 0u; Next(); m_state += seed; Next(); }
    uint32_t Next() {
        const uint64_t old = m_state;
        m_state = old * 6364136223846793005ull + 1442695040888963407ull;
        const uint32_t x = static_cast<uint32_t>(((old >> 18u) ^ old) >> 27u);
        const uint32_t rot = static_cast<uint32_t>(old >> 59u);
        return (x >> rot) | (x << ((32u - rot) & 31u));
    }
    float NextFloat() { return static_cast<float>(Next() >> 8) * (1.0f / 16777216.0f); }
};
struct OldSurfaceSample {
    uint64_t m_state = 0, m_inc = 1;
    OldSurfaceSample(uint64_t s, uint64_t q) { m_state = 0; m_inc = (q << 1) | 1ULL; Next(); m_state += s; Next(); }
    uint32_t Next() {
        const uint64_t old = m_state;
        m_state = old * 6364136223846793005ULL + m_inc;
        const uint32_t x = static_cast<uint32_t>(((old >> 18u) ^ old) >> 27u);
        const uint32_t rot = static_cast<uint32_t>(old >> 59u);
        return (x >> rot) | (x << ((~rot + 1u) & 31u));
    }
    float NextFloat() { return static_cast<float>(Next() >> 8) * (1.0f / 16777216.0f); }
};

int main() {
    using SasamiEngine::Common::Math::Pcg32;
    int bad = 0;
    const uint32_t seeds[] = { 0u, 1u, 42u, 0xFFFFFFFFu, 123456789u };
    for (uint32_t seed : seeds) {
        OldWindFoliage a(seed); Pcg32 b(seed);
        for (int i = 0; i < 4096; ++i) { if (a.Next() != b.Next() || a.NextFloat() != b.NextFloat()) { ++bad; break; } }
        OldSurfaceSample c(seed, 0x5A5A1234u); Pcg32 d(seed, 0x5A5A1234u);
        for (int i = 0; i < 4096; ++i) { if (c.Next() != d.Next() || c.NextFloat() != d.NextFloat()) { ++bad; break; } }
    }
    Pcg32 r(7u);
    for (int i = 0; i < 4096; ++i) { if (r.Below(10u) >= 10u || r.NextFloat() >= 1.0f) { ++bad; break; } }
    std::printf("mismatches=%d\n", bad);
    return bad == 0 ? 0 : 1;
}
"""


def main():
    ok = True

    defs = []
    pattern = re.compile(r"^\s*(class|struct)\s+Pcg32\b")
    for top in ("Source", "Sample"):
        for dirpath, _, files in os.walk(os.path.join(ROOT, top)):
            for name in files:
                if not name.endswith((".h", ".cpp")):
                    continue
                path = os.path.join(dirpath, name)
                with open(path, encoding="utf-8", errors="replace") as f:
                    for lineno, line in enumerate(f, 1):
                        if pattern.match(line):
                            defs.append(f"{os.path.relpath(path, ROOT)}:{lineno}")
    expected = [os.path.join("Source", "Common", "Math", "Pcg32.h")]
    found = [d.rsplit(":", 1)[0] for d in defs]
    if found == expected:
        print("OK  single Pcg32 definition:", defs[0])
    else:
        print("NG  Pcg32 definitions: expected", expected, "actual", defs)
        ok = False

    with tempfile.TemporaryDirectory() as tmp:
        cpp = os.path.join(tmp, "pcg32_test.cpp")
        with open(cpp, "w", encoding="utf-8") as f:
            f.write(TEST_CPP)
        exe = os.path.join(tmp, "pcg32_test.exe")
        inc = os.path.join(ROOT, "Source")
        bat = os.path.join(tmp, "build.bat")
        with open(bat, "w", encoding="mbcs") as f:
            f.write(f'@call "{VCVARS}" >nul\r\n'
                    f'@cl /nologo /std:c++20 /O2 /W4 /WX /EHsc /I "{inc}" "{cpp}" /Fe"{exe}" /Fo"{tmp}\\\\"\r\n')
        build = subprocess.run(["cmd.exe", "/d", "/c", bat], cwd=tmp, capture_output=True, text=True,
                               encoding="mbcs", errors="replace")
        if build.returncode != 0 or not os.path.exists(exe):
            print("NG  compile test (exit", build.returncode, ")\n" + (build.stdout + build.stderr)[-2000:])
            return 1
        print("OK  compile test with /W4 /WX")
        run = subprocess.run([exe], capture_output=True, text=True)
        out = run.stdout.strip()
        if run.returncode == 0 and out == "mismatches=0":
            print("OK  sequences match the removed copies:", out)
        else:
            print("NG  sequences: expected mismatches=0 actual", out, "exit", run.returncode)
            ok = False

    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
