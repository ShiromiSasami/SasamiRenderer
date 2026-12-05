"""Checks the ray-traced lens flare's lens prescription and sensor calibration (task 20260915-todo084).

Reads the kLensSurfaces table and constants straight from Shaders/Effects/PostProcess/LensFlareRayTraced_VS.hlsl,
then repeats the shader's trace on the CPU (a float64 port of DeriveLens / IntersectSurface / RefractForward /
RefractBackward, not a bit-identical twin) and checks the prescription and calibration below. It re-derives the
shader's maths in Python rather than running the shader, so a wrong sign or formula in the HLSL itself is only caught
by the on-screen check in the task's 動作確認 (dxc below only proves it compiles). Grid size, ghost count, blade count
and default intensity are read from LensFlareRenderPass.h, the diaphragm radius from the PS. It checks:
  - the old screen-tuned constants (kSensorHalfSize, kDisplayScale, kMaxFieldAngleRadians, kSensorZ) are gone and the
    sensor is the physical 18 mm half width,
  - the table focuses: paraxial focal length 50 mm +- 2 and f/1.9 .. f/2.2,
  - the real (non-paraxial) on-axis bundle through the shader's diaphragm (0.72 of the stop) converges on the sensor
    the VS derives (RMS spot radius under 0.05 mm, i.e. well under one pixel of a 1920-wide frame = 0.019 mm x ~3),
  - an off-axis light's direct image lands on the light's own screen position (within 0.02 NDC), which is what ties
    the field angle to the sensor size,
  - the 24 ghost paths the pass draws include at least 3 that reach the screen, and with the PS's physical exposure
    (Fresnel product x pupil-to-sensor Jacobian x sun image / pupil area x kSunOverDisplayWhite x default intensity 2.5)
    at least 3 ghosts have a median brightness in 0.01 .. 1 of display white (visible, not blown out). Ghosts that
    nearly focus (small, bright) are allowed past white, as in a real lens.
  - both shaders compile with the repo's dxc and -WX.

  python -I .claude/scenarios/lensflare-raytraced-prescription.py

Prints one OK / NG line per check and the derived numbers; exit code 0 when all pass. Takes about 2 seconds.
"""
import math
import os
import re
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

SHADER_DIR = os.path.join(lib.REPO, "Shaders", "Effects", "PostProcess")
VS = os.path.join(SHADER_DIR, "LensFlareRayTraced_VS.hlsl")
PS = os.path.join(SHADER_DIR, "LensFlareRayTraced_PS.hlsl")
PASS_H = os.path.join(lib.REPO, "Source", "Renderer", "Passes", "PostProcess", "LensFlareRenderPass.h")
ASPECT = 16.0 / 9.0


def const(src, name):
    return float(re.search(r"static const \w+ " + name + r"\s*=\s*([-0-9.eE]+)f?u?;", src).group(1))


def const_f(src, name):
    return float(re.search(r"const float " + name + r"\s*=\s*([-0-9.eE]+)f;", src).group(1))


def parse_table(src):
    body = re.search(r"kLensSurfaces\[kSurfaceCount\] = \{(.*?)\n\};", src, re.S).group(1)
    rows = re.findall(r"\{\s*([-0-9.]+)f,\s*([-0-9.]+)f,\s*([-0-9.]+)f,\s*([-0-9.]+)f\s*\}", body)
    return [tuple(float(v) for v in r) for r in rows]  # (R, thickness, n_after, semi-aperture)


def derive(table, stop):
    z, y, u, n, stop_h, zs = 0.0, 1.0, 0.0, 1.0, 1.0, []
    for s, (r, t, n2, _) in enumerate(table):
        zs.append(z)
        if s == stop:
            stop_h = y
        c = 0.0 if abs(r) < 1e-6 else 1.0 / r
        u = (n * u - y * c * (n2 - n)) / n2
        n = n2
        y += t * u
        z += t
    f = -1.0 / u
    return zs, f, zs[-1] - y / u, table[stop][3] / abs(stop_h)


def dot(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def add(a, b, k=1.0):
    return (a[0] + b[0] * k, a[1] + b[1] * k, a[2] + b[2] * k)


def norm(a):
    m = math.sqrt(dot(a, a))
    return (a[0] / m, a[1] / m, a[2] / m)


def refract(i, nrm, eta):
    ni = dot(nrm, i)
    k = 1.0 - eta * eta * (1.0 - ni * ni)
    if k < 0.0:
        return None
    return add((i[0] * eta, i[1] * eta, i[2] * eta), nrm, -(eta * ni + math.sqrt(k)))


def reflect(i, nrm):
    return add(i, nrm, -2.0 * dot(nrm, i))


def intersect(o, d, r, z):
    if abs(r) < 1e-6:
        if abs(d[2]) < 1e-6:
            return None
        t = (z - o[2]) / d[2]
        if t < 1e-4:
            return None
        return add(o, d, t), (0.0, 0.0, -math.copysign(1.0, d[2]))
    c = (0.0, 0.0, z + r)
    oc = add(o, c, -1.0)
    b = dot(oc, d)
    disc = b * b - (dot(oc, oc) - r * r)
    if disc < 0.0:
        return None
    sq = math.sqrt(disc)
    ts = [t for t in (-b - sq, -b + sq) if t > 1e-4]
    if not ts:
        return None
    p = add(o, d, min(ts))
    nrm = norm(add(p, c, -1.0))
    if dot(nrm, d) > 0.0:
        nrm = (-nrm[0], -nrm[1], -nrm[2])
    return p, nrm


def schlick(cos_t, n1, n2):
    r0 = ((n1 - n2) / (n1 + n2)) ** 2
    x = min(max(1.0 - cos_t, 0.0), 1.0)
    return r0 + (1.0 - r0) * x ** 5


class Ray:
    def __init__(self, o, d):
        self.o, self.d, self.n, self.i, self.stop = o, d, 1.0, 1.0, (0.0, 0.0)


def cross(ray, table, zs, s, stop):
    hit = intersect(ray.o, ray.d, table[s][0], zs[s])
    if hit is None:
        ray.i = 0.0
        return None
    p, nrm = hit
    if math.hypot(p[0], p[1]) > table[s][3]:
        ray.i = 0.0
    if s == stop:
        ray.stop = (p[0], p[1])
    return p, nrm


def bend(ray, p, nrm, n_next):
    d = refract(ray.d, nrm, ray.n / n_next)
    ray.d = norm(d if d is not None else reflect(ray.d, nrm))
    ray.o, ray.n = p, n_next


def trace(table, zs, stop, sensor_z, entry, direction, pair):
    """pair None: the direct image. pair (i, j): the ghost reflecting at j then i, as the VS does."""
    ray = Ray((entry[0], entry[1], -2.0), direction)
    last = len(table)
    j_end = last if pair is None else pair[1]
    for s in range(0, j_end):
        h = cross(ray, table, zs, s, stop)
        if h is None:
            return None
        bend(ray, h[0], h[1], table[s][2])
    if pair is not None:
        i, j = pair
        h = cross(ray, table, zs, j, stop)
        if h is None:
            return None
        ray.i *= schlick(abs(dot(h[1], ray.d)), ray.n, table[j][2])
        ray.d, ray.o = reflect(ray.d, h[1]), h[0]
        for s in range(j - 1, i, -1):
            h = cross(ray, table, zs, s, stop)
            if h is None:
                return None
            bend(ray, h[0], h[1], 1.0 if s == 0 else table[s - 1][2])
        h = cross(ray, table, zs, i, stop)
        if h is None:
            return None
        ray.i *= schlick(abs(dot(h[1], ray.d)), ray.n, 1.0 if i == 0 else table[i - 1][2])
        ray.d, ray.o = reflect(ray.d, h[1]), h[0]
        for s in range(i + 1, last):
            h = cross(ray, table, zs, s, stop)
            if h is None:
                return None
            bend(ray, h[0], h[1], table[s][2])
    t = (sensor_z - ray.o[2]) / ray.d[2]
    hit = add(ray.o, ray.d, t)
    return (hit[0], hit[1]), ray.i, ray.stop


def ghost_pairs(n, count):
    pairs = [(i, j) for i in range(n) for j in range(i + 1, n)]
    return pairs[:count]


def main():
    rep = lib.Reporter()
    vs = open(VS, encoding="utf-8").read()
    ps = open(PS, encoding="utf-8").read()
    pass_h = open(PASS_H, encoding="utf-8").read()
    # What the pass draws by default, read from where it is defined so the checks follow it.
    GHOST_PATHS = int(re.search(r"kGhostPathCount = (\d+)u;", pass_h).group(1))
    GRID = int(re.search(r"kGridResolution = (\d+)u;", pass_h).group(1))
    BLADES = int(re.search(r"int m_bladeCount = (\d+);", pass_h).group(1))
    INTENSITY = float(re.search(r"float m_intensity = ([0-9.]+)f;", pass_h).group(1))
    STOP_SHAPE = const_f(ps, "apertureShapeRadius")

    stale = [n for n in ("kSensorHalfSize", "kDisplayScale", "kMaxFieldAngleRadians", "kSensorZ") if n in vs + ps]
    rep.report("screen-tuned constants removed", not stale, f"still present: {stale}")
    half_w = const(vs, "kSensorHalfWidth")
    rep.report("sensor half width is full-frame 18 mm", half_w == 18.0, f"expected 18, got {half_w}")

    table = parse_table(vs)
    stop = int(const(vs, "kApertureStopIndex"))
    rep.report("table has kSurfaceCount rows", len(table) == int(const(vs, "kSurfaceCount")),
               f"rows {len(table)}")
    zs, f, sensor_z, ep = derive(table, stop)
    fnum = f / (2.0 * ep)
    print(f"  derived: f={f:.2f} mm  f/{fnum:.2f}  sensorZ={sensor_z:.2f} mm  EP radius={ep:.2f} mm")
    rep.report("paraxial focal length 50 +- 2 mm", abs(f - 50.0) <= 2.0, f"expected 50 +- 2, got {f:.2f}")
    rep.report("f-number 1.9 .. 2.2", 1.9 <= fnum <= 2.2, f"got {fnum:.2f}")

    half = (half_w, half_w / ASPECT)

    def direct_bundle(light_ndc):
        tan_f = (-light_ndc[0] * half[0] / f, -light_ndc[1] * half[1] / f)
        d = norm((tan_f[0], tan_f[1], 1.0))
        pts = []
        steps = 41
        for a in range(steps):
            for b in range(steps):
                e = ((a / (steps - 1) * 2 - 1) * table[0][3], (b / (steps - 1) * 2 - 1) * table[0][3])
                r = trace(table, zs, stop, sensor_z, e, d, None)
                if r and r[1] > 0.0 and math.hypot(*r[2]) <= STOP_SHAPE * table[stop][3]:
                    pts.append(r[0])
        return pts

    pts = direct_bundle((0.0, 0.0))
    rms = math.sqrt(sum(p[0] ** 2 + p[1] ** 2 for p in pts) / max(len(pts), 1))
    print(f"  on-axis: {len(pts)} rays through the diaphragm, RMS spot radius {rms * 1000:.1f} um")
    rep.report("on-axis bundle focuses on the derived sensor (RMS < 0.05 mm)", pts and rms < 0.05,
               f"expected < 0.05 mm, got {rms:.4f} mm from {len(pts)} rays")

    light = (0.5, 0.3)
    pts = direct_bundle(light)
    cx = sum(p[0] for p in pts) / max(len(pts), 1)
    cy = sum(p[1] for p in pts) / max(len(pts), 1)
    shown = (-cx / half[0], -cy / half[1])
    err = math.hypot(shown[0] - light[0], shown[1] - light[1])
    print(f"  light at NDC {light}: direct image at NDC ({shown[0]:.4f}, {shown[1]:.4f})")
    rep.report("off-axis direct image lands on the light (within 0.02 NDC)", pts and err < 0.02,
               f"expected {light}, got ({shown[0]:.4f}, {shown[1]:.4f})")

    tan_f = (-light[0] * half[0] / f, -light[1] * half[1] / f)
    d = norm((tan_f[0], tan_f[1], 1.0))
    # Per-quad display brightness, as the PS computes it per pixel: R1*R2 * (entry area / sensor area)
    # * (sun image area / open pupil area) * kSunOverDisplayWhite * the pass's default intensity 2.5.
    sun_over_pupil = (f * math.tan(const(vs, "kSunAngularRadius")) / ep) ** 2
    open_frac = 0.5 * BLADES * STOP_SHAPE ** 2 * math.sin(2 * math.pi / BLADES) / math.pi
    scale = sun_over_pupil / open_frac * const_f(ps, "kSunOverDisplayWhite") * INTENSITY
    step = 2.0 * table[0][3] / (GRID - 1)
    lit = []
    for pair in ghost_pairs(len(table), GHOST_PATHS):
        grid = {}
        for a in range(GRID):
            for b in range(GRID):
                e = ((a / (GRID - 1) * 2 - 1) * table[0][3], (b / (GRID - 1) * 2 - 1) * table[0][3])
                r = trace(table, zs, stop, sensor_z, e, d, pair)
                if r and r[1] > 1e-7 and math.hypot(*r[2]) <= STOP_SHAPE * table[stop][3]:
                    grid[(a, b)] = r
        quads = []
        for (a, b), r in grid.items():
            c = [grid.get(k) for k in ((a, b), (a + 1, b), (a + 1, b + 1), (a, b + 1))]
            if None in c:
                continue
            area = 0.5 * abs(sum(c[k][0][0] * c[(k + 1) % 4][0][1] - c[(k + 1) % 4][0][0] * c[k][0][1] for k in range(4)))
            centre = (-sum(q[0][0] for q in c) / 4 / half[0], -sum(q[0][1] for q in c) / 4 / half[1])
            if abs(centre[0]) <= 1 and abs(centre[1]) <= 1:
                quads.append(sum(q[1] for q in c) / 4 * step * step / max(area, 1e-12) * scale)
        if quads:
            quads.sort()
            lit.append((pair, len(quads), quads[len(quads) // 2], quads[-1]))
    for pair, n, med, peak in lit:
        print(f"  ghost {pair}: {n} quads on screen, brightness median {med:.3g} peak {peak:.3g}")
    rep.report("at least 3 of the 24 ghosts reach the screen", len(lit) >= 3, f"got {len(lit)}")
    shown = [m for _, _, m, _ in lit if 0.01 <= m <= 1.0]
    rep.report("physical exposure: at least 3 ghosts visible but not white (median 0.01 .. 1)", len(shown) >= 3,
               f"got {len(shown)}")

    dxc = lib.find_dxc()
    if not rep.report("dxc found", dxc is not None, "no dxc.exe"):
        sys.exit(rep.finish())
    with tempfile.TemporaryDirectory() as tmp:
        for path, entry, profile in ((VS, "VSMain", "vs_6_0"), (PS, "PSMain", "ps_6_0")):
            r = subprocess.run([dxc, "-nologo", "-WX", "-T", profile, "-E", entry, path,
                                "-Fo", os.path.join(tmp, entry + ".cso")], capture_output=True, text=True)
            rep.report(f"dxc -WX {profile} {os.path.basename(path)}", r.returncode == 0,
                       (r.stdout + r.stderr).strip()[-300:])
    sys.exit(rep.finish())


if __name__ == "__main__":
    main()
