#ifndef SASAMI_PBR_NEURAL_BRDF_HLSLI
#define SASAMI_PBR_NEURAL_BRDF_HLSLI

// Neural directional specular (`render.brdf neural`, LightCB u_lightCounts.w bit 16; task 20260804-todo219).
// A small MLP trained offline (Source/NativeTools/Compile/ShaderGen/neural_brdf_train.py) stands in for D * Vis * F of the
// exact terms in PBR_BRDF.hlsli. It predicts A = D Vis (1 - Fc) and B = D Vis Fc in log2(1 + x) space; Schlick is
// linear in F0, so spec = F0 * A + B.
//
// Evaluated with plain HLSL arithmetic so it runs on every shader model. Each layer is y = W x + b with W row-major
// [out][in], the thread-scope shape of dx::linalg::MultiplyAdd (HLSL proposal 0035, SM 6.10 preview, which
// supersedes Cooperative Vectors): NeuralMulAdd* is the one place to swap for
//   Matrix<ComponentType::F32, M, K, MatrixUse::A, MatrixScope::Thread>::Load<MatrixLayout::RowMajor>(buf, offset, K * 4)
// once the weights live in a ByteAddressBuffer. Not done yet: SM 6.10 needs the preview Agility SDK / DXC.

#include "Raster/Lighting/PBR/PBR_BRDF.hlsli"
#include "Raster/Lighting/PBR/PBR_NeuralBrdfWeights.hlsli"

static const int BRDF_NEURAL = 16;

// Same inputs as features() in neural_brdf_train.py: N.L, N.V, GGX slope-space half vector, V.H, roughness, log2 alpha.
void NeuralBrdfFeatures(float NdotL, float NdotV, float NdotH, float VdotH, float roughness, out float x[6])
{
    const float alpha = max(roughness * roughness, MIN_GGX_ALPHA);
    const float slope = sqrt(max(1.0 - NdotH * NdotH, 0.0)) / max(NdotH, 1e-4) / alpha;
    x[0] = NdotL;
    x[1] = NdotV;
    x[2] = log2(1.0 + slope * slope) / 20.0;
    x[3] = VdotH;
    x[4] = roughness;
    x[5] = log2(alpha) / 9.0;
}

// Hidden layers: y = max(W x + b, 0).
void NeuralMulAddRelu6x32(float x[6], out float y[32])
{
    [unroll] for (int o = 0; o < 32; ++o) {
        float s = NEURAL_BRDF_B0[o];
        [unroll] for (int i = 0; i < 6; ++i) {
            s += NEURAL_BRDF_W0[o * 6 + i] * x[i];
        }
        y[o] = max(s, 0.0);
    }
}

void NeuralMulAddRelu32x32(float x[32], out float y[32])
{
    [unroll] for (int o = 0; o < 32; ++o) {
        float s = NEURAL_BRDF_B1[o];
        [unroll] for (int i = 0; i < 32; ++i) {
            s += NEURAL_BRDF_W1[o * 32 + i] * x[i];
        }
        y[o] = max(s, 0.0);
    }
}

float2 NeuralMulAdd32x2(float x[32])
{
    float2 y = float2(NEURAL_BRDF_B2[0], NEURAL_BRDF_B2[1]);
    [unroll] for (int i = 0; i < 32; ++i) {
        y += float2(NEURAL_BRDF_W2[i], NEURAL_BRDF_W2[32 + i]) * x[i];
    }
    return y;
}

// (A, B) with spec = F0 * A + B, the MLP's stand-in for D * Vis * FresnelSchlick(V.H, F0).
float2 NeuralDirectSpecularTerms(float NdotL, float NdotV, float NdotH, float VdotH, float roughness)
{
    float x[6];
    NeuralBrdfFeatures(NdotL, NdotV, NdotH, VdotH, roughness, x);
    float h0[32];
    NeuralMulAddRelu6x32(x, h0);
    float h1[32];
    NeuralMulAddRelu32x32(h0, h1);
    return exp2(max(NeuralMulAdd32x2(h1), 0.0)) - 1.0;
}

#endif // SASAMI_PBR_NEURAL_BRDF_HLSLI
