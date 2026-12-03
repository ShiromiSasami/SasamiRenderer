"""Trains the neural directional-light specular term (`render.brdf neural`) and writes its HLSL weights.

The MLP replaces D * Vis * F of DeferredLighting_PS's directional light. Schlick's F = F0 + (1 - F0) Fc is linear
in F0, so the network predicts the two F0-independent scalars
    A = D * Vis * (1 - Fc),  B = D * Vis * Fc,   Fc = (1 - V.H)^5,   spec = F0 * A + B
in log2(1 + value) space (D spans ~0.3 .. 8e4). Shape 6 -> 32 -> 32 -> 2, ReLU. The reference terms mirror
PBR_BRDF.hlsli (DistributionGGX, V_SmithGGXCorrelated, FresnelSchlick); keep them in step.

Inputs (features(), mirrored by NeuralBrdfFeatures in PBR_NeuralBrdf.hlsli): N.L, N.V, V.H, roughness, plus the
half vector in GGX slope space, log2(1 + (tan(theta_h) / alpha)^2) / 20, and log2(alpha) / 9. With raw N.H instead
the same network missed by 59% (median relative error, F0 = 0.04; 4000 steps) against 14% with the slope term:
the GGX lobe is a smooth function of tan(theta_h) / alpha but a near-delta in N.H at low roughness.

Weights are stored row-major [out][in] per layer, the layout dx::linalg (HLSL proposal 0035, SM 6.10)
loads with MatrixLayout::RowMajor, so the same numbers can later move to a ByteAddressBuffer.

  python neural_brdf_train.py            train (~2.5 min) and rewrite Shaders/Raster/Lighting/PBR/PBR_NeuralBrdfWeights.hlsli
  python neural_brdf_train.py --out F    write to F instead
Deterministic (fixed seed, float64). Prints the validation error at the end. Run with plain python (numpy is
a user-site package, which -I hides).
"""
import argparse
import os

import numpy as np

REPO = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", ".."))
DEFAULT_OUT = os.path.join(REPO, "Shaders", "Raster", "Lighting", "PBR", "PBR_NeuralBrdfWeights.hlsli")
LAYERS = (6, 32, 32, 2)
MIN_GGX_ALPHA = 0.002025
SEED = 219
STEPS = 12000
BATCH = 8192


def reference_terms(nl, nv, nh, vh, r):
    """(A, B) of the exact directional specular, the same expressions as PBR_BRDF.hlsli."""
    a = np.maximum(r * r, MIN_GGX_ALPHA)
    a2 = a * a
    d = nh * nh * (a2 - 1.0) + 1.0
    D = a2 / (np.pi * d * d)
    lv = nl * np.sqrt(np.maximum(nv * nv * (1.0 - a2) + a2, 1e-5))
    ll = nv * np.sqrt(np.maximum(nl * nl * (1.0 - a2) + a2, 1e-5))
    vis = 0.5 / np.maximum(lv + ll, 1e-5)
    fc = (1.0 - vh) ** 5
    return D * vis * (1.0 - fc), D * vis * fc


def sample_inputs(rng, n):
    """Random (N.L, N.V, N.H, V.H, roughness) with N = +z. Half the half-vectors are GGX-distributed so the
    lobe peak (N.H ~ 1 at low roughness) is covered, the other half uniform over the hemisphere."""
    r = rng.uniform(0.0, 1.0, n)
    # V: uniform on the upper hemisphere.
    cz = rng.uniform(0.0, 1.0, n)
    phi = rng.uniform(0.0, 2.0 * np.pi, n)
    sz = np.sqrt(1.0 - cz * cz)
    v = np.stack([sz * np.cos(phi), sz * np.sin(phi), cz], axis=1)
    # H: GGX (Walter 2007 inversion) or uniform.
    alpha = np.maximum(r * r, MIN_GGX_ALPHA)
    u = rng.uniform(0.0, 1.0, n)
    cos_ggx = np.sqrt((1.0 - u) / (1.0 + (alpha * alpha - 1.0) * u))
    cos_uni = rng.uniform(0.0, 1.0, n)
    ch = np.where(rng.uniform(0.0, 1.0, n) < 0.5, cos_ggx, cos_uni)
    ph = rng.uniform(0.0, 2.0 * np.pi, n)
    sh = np.sqrt(np.maximum(1.0 - ch * ch, 0.0))
    h = np.stack([sh * np.cos(ph), sh * np.sin(ph), ch], axis=1)
    vh_signed = np.sum(v * h, axis=1)
    l = 2.0 * vh_signed[:, None] * h - v
    nl = l[:, 2]
    keep = (nl > 0.0) & (vh_signed > 0.0)
    x = np.stack([nl, v[:, 2], h[:, 2], vh_signed, r], axis=1)[keep]
    return np.clip(x, 0.0, 1.0)


def features(x):
    """Network inputs from x = (N.L, N.V, N.H, V.H, roughness)."""
    nh = x[:, 2]
    alpha = np.maximum(x[:, 4] * x[:, 4], MIN_GGX_ALPHA)
    slope = np.sqrt(np.maximum(1.0 - nh * nh, 0.0)) / np.maximum(nh, 1e-4) / alpha
    return np.stack([x[:, 0], x[:, 1], np.log2(1.0 + slope * slope) / 20.0, x[:, 3], x[:, 4],
                     np.log2(alpha) / 9.0], axis=1)


def targets(x):
    a, b = reference_terms(x[:, 0], x[:, 1], x[:, 2], x[:, 3], x[:, 4])
    return np.stack([np.log2(1.0 + a), np.log2(1.0 + b)], axis=1)


def init_params(rng):
    params = []
    for k, m in zip(LAYERS[:-1], LAYERS[1:]):
        params.append([rng.normal(0.0, np.sqrt(2.0 / k), (m, k)), np.zeros(m)])
    return params


def forward(params, x):
    acts = [x]
    h = x
    for i, (w, b) in enumerate(params):
        h = h @ w.T + b
        if i + 1 < len(params):
            h = np.maximum(h, 0.0)
        acts.append(h)
    return acts


def train(rng):
    params = init_params(rng)
    m = [[np.zeros_like(p) for p in layer] for layer in params]
    v = [[np.zeros_like(p) for p in layer] for layer in params]
    beta1, beta2, eps = 0.9, 0.999, 1e-8
    for step in range(1, STEPS + 1):
        lr = 3e-3 * 0.5 * (1.0 + np.cos(np.pi * step / STEPS)) + 1e-5
        x = sample_inputs(rng, BATCH)
        y = targets(x)
        acts = forward(params, features(x))
        grad = 2.0 * (acts[-1] - y) / len(x)
        for i in reversed(range(len(params))):
            w, _ = params[i]
            gw = grad.T @ acts[i]
            gb = grad.sum(axis=0)
            if i > 0:
                grad = (grad @ w) * (acts[i] > 0.0)
            for j, g in enumerate((gw, gb)):
                m[i][j] = beta1 * m[i][j] + (1.0 - beta1) * g
                v[i][j] = beta2 * v[i][j] + (1.0 - beta2) * g * g
                mh = m[i][j] / (1.0 - beta1 ** step)
                vh = v[i][j] / (1.0 - beta2 ** step)
                params[i][j] -= lr * mh / (np.sqrt(vh) + eps)
    return params


def evaluate(params, x):
    """MLP output decoded back to (A, B), float32 like the shader."""
    p32 = [[w.astype(np.float32), b.astype(np.float32)] for w, b in params]
    y = forward(p32, features(x).astype(np.float32))[-1]
    return np.exp2(np.maximum(y, 0.0)) - 1.0


def validation_error(params, seed=SEED + 1):
    """RMSE in log2(1 + x) space and the median relative error of spec = F0 A + B at F0 = 0.04 and 1."""
    x = sample_inputs(np.random.default_rng(seed), 200000)
    rmse = float(np.sqrt(np.mean((np.log2(1.0 + evaluate(params, x)) - targets(x)) ** 2)))
    a, b = reference_terms(x[:, 0], x[:, 1], x[:, 2], x[:, 3], x[:, 4])
    pa = evaluate(params, x)
    rel = {}
    for f0 in (0.04, 1.0):
        ref = f0 * a + b
        rel[f0] = float(np.median(np.abs(f0 * pa[:, 0] + pa[:, 1] - ref) / np.maximum(ref, 1e-3)))
    return rmse, rel


def fmt(values):
    return ",\n    ".join(", ".join(f"{float(x):.9g}" for x in values[i:i + 8]) for i in range(0, len(values), 8))


def write_hlsl(params, path, rmse, rel):
    lines = [
        "// Generated by Source/NativeTools/Compile/ShaderGen/neural_brdf_train.py -- do not edit by hand.",
        "// Neural directional specular (`render.brdf neural`): MLP 6 -> 32 -> 32 -> 2, ReLU, row-major [out][in].",
        f"// Validation: log2(1+x) RMSE {rmse:.4f}, median relative error F0=0.04 {rel[0.04]:.4f}, F0=1 {rel[1.0]:.4f}.",
        "#ifndef SASAMI_PBR_NEURAL_BRDF_WEIGHTS_HLSLI",
        "#define SASAMI_PBR_NEURAL_BRDF_WEIGHTS_HLSLI",
        "",
    ]
    for i, (w, b) in enumerate(params):
        lines.append(f"static const float NEURAL_BRDF_W{i}[{w.size}] = {{\n    {fmt(w.astype(np.float32).ravel())}\n}};")
        lines.append(f"static const float NEURAL_BRDF_B{i}[{b.size}] = {{\n    {fmt(b.astype(np.float32))}\n}};")
        lines.append("")
    lines.append("#endif // SASAMI_PBR_NEURAL_BRDF_WEIGHTS_HLSLI")
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines) + "\n")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=DEFAULT_OUT)
    args = ap.parse_args()
    params = train(np.random.default_rng(SEED))
    rmse, rel = validation_error(params)
    write_hlsl(params, args.out, rmse, rel)
    print(f"wrote {args.out}")
    print(f"log2(1+x) RMSE {rmse:.4f}  median rel err F0=0.04 {rel[0.04]:.4f}  F0=1 {rel[1.0]:.4f}")


if __name__ == "__main__":
    main()
