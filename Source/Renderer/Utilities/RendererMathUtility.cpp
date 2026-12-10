#include "Renderer/Utilities/RendererMathUtility.h"

import Sasami.Common;

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace
{
    using SasamiEngine::Common::Math::Float3;
    using SasamiEngine::Common::Math::Cross;
    using SasamiEngine::Common::Math::Dot;
    using SasamiEngine::Common::Math::Normalize;

    static float ClampFloat(float x, float minV, float maxV)
    {
        if (x < minV) return minV;
        if (x > maxV) return maxV;
        return x;
    }

    static float MaxFloat(float a, float b)
    {
        return (a > b) ? a : b;
    }

    static float RadicalInverseVdC(std::uint32_t bits)
    {
        // Van der Corput radical inverse (base-2) using bit reversal.
        // Maps integer index i to low-discrepancy value in [0,1).
        bits = (bits << 16) | (bits >> 16);
        bits = ((bits & 0x55555555u) << 1) | ((bits & 0xAAAAAAAAu) >> 1);
        bits = ((bits & 0x33333333u) << 2) | ((bits & 0xCCCCCCCCu) >> 2);
        bits = ((bits & 0x0F0F0F0Fu) << 4) | ((bits & 0xF0F0F0F0u) >> 4);
        bits = ((bits & 0x00FF00FFu) << 8) | ((bits & 0xFF00FF00u) >> 8);
        return static_cast<float>(bits) * 2.3283064365386963e-10f;
    }

    static std::array<float, 2> Hammersley(std::uint32_t i, std::uint32_t n)
    {
        // 2D Hammersley sequence:
        // xi = (i / n, radicalInverseVdC(i))
        return { static_cast<float>(i) / static_cast<float>(n), RadicalInverseVdC(i) };
    }

    static Float3 CubemapTexelDirection(std::uint32_t face,
                                        std::uint32_t x,
                                        std::uint32_t y,
                                        std::uint32_t faceSize)
    {
        // Convert cubemap texel center to normalized 3D direction.
        // s,t are face-local coordinates in [-1,1].
        const float s = ((static_cast<float>(x) + 0.5f) / static_cast<float>(faceSize)) * 2.0f - 1.0f;
        const float t = ((static_cast<float>(y) + 0.5f) / static_cast<float>(faceSize)) * 2.0f - 1.0f;

        switch (face) {
        case 0: return Normalize(Float3{ 1.0f, -t, -s }); // +X
        case 1: return Normalize(Float3{ -1.0f, -t, s }); // -X
        case 2: return Normalize(Float3{ s, 1.0f, t }); // +Y
        case 3: return Normalize(Float3{ s, -1.0f, -t }); // -Y
        case 4: return Normalize(Float3{ s, -t, 1.0f }); // +Z
        default:return Normalize(Float3{ -s, -t, -1.0f }); // -Z
        }
    }

    static Float3 SampleEquirect(const std::vector<float>& hdrPixels,
                                 std::uint32_t width,
                                 std::uint32_t height,
                                 const Float3& dir)
    {
        const float pi = 3.1415926535f;
        // Direction -> equirectangular UV mapping:
        // u = atan2(z, x) / (2*pi) + 0.5
        // v = acos(y) / pi
        const float u = std::atan2(dir.z, dir.x) / (2.0f * pi) + 0.5f;
        const float v = std::acos(ClampFloat(dir.y, -1.0f, 1.0f)) / pi;

        float fx = u * static_cast<float>(width) - 0.5f;
        float fy = v * static_cast<float>(height) - 0.5f;
        int x0 = static_cast<int>(std::floor(fx));
        int y0 = static_cast<int>(std::floor(fy));
        const float tx = fx - static_cast<float>(x0);
        const float ty = fy - static_cast<float>(y0);
        int x1 = x0 + 1;
        int y1 = y0 + 1;

        auto wrapX = [width](int x) -> int {
            int w = static_cast<int>(width);
            x %= w;
            if (x < 0) x += w;
            return x;
        };
        auto clampY = [height](int y) -> int {
            if (y < 0) return 0;
            int h = static_cast<int>(height);
            if (y >= h) return h - 1;
            return y;
        };

        x0 = wrapX(x0);
        x1 = wrapX(x1);
        y0 = clampY(y0);
        y1 = clampY(y1);

        auto fetch = [&](int x, int y) -> Float3 {
            const std::size_t idx = (static_cast<std::size_t>(y) * width + static_cast<std::size_t>(x)) * 3u;
            return { hdrPixels[idx + 0], hdrPixels[idx + 1], hdrPixels[idx + 2] };
        };

        const Float3 c00 = fetch(x0, y0);
        const Float3 c10 = fetch(x1, y0);
        const Float3 c01 = fetch(x0, y1);
        const Float3 c11 = fetch(x1, y1);

        // Bilinear filtering in equirect space.
        const Float3 c0 = c00 * (1.0f - tx) + c10 * tx;
        const Float3 c1 = c01 * (1.0f - tx) + c11 * tx;
        return c0 * (1.0f - ty) + c1 * ty;
    }

    struct EquirectMipLevel
    {
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::vector<float> pixels; // RGB, same layout as the source equirect.
    };

    static std::vector<EquirectMipLevel> BuildEquirectMipChain(const std::vector<float>& hdrPixels,
                                                               std::uint32_t width,
                                                               std::uint32_t height)
    {
        // Box-filtered (2x2 average) mip chain down to 1x1. Level 0 is the source itself.
        std::vector<EquirectMipLevel> chain;
        EquirectMipLevel base;
        base.width = width;
        base.height = height;
        base.pixels = hdrPixels;
        chain.push_back(std::move(base));
        while (chain.back().width > 1u || chain.back().height > 1u) {
            const EquirectMipLevel& src = chain.back();
            EquirectMipLevel dst;
            dst.width = (src.width > 1u) ? (src.width / 2u) : 1u;
            dst.height = (src.height > 1u) ? (src.height / 2u) : 1u;
            dst.pixels.assign(static_cast<std::size_t>(dst.width) * dst.height * 3u, 0.0f);
            for (std::uint32_t y = 0; y < dst.height; ++y) {
                const std::uint32_t sy0 = y * 2u;
                const std::uint32_t sy1 = (sy0 + 1u < src.height) ? (sy0 + 1u) : sy0;
                for (std::uint32_t x = 0; x < dst.width; ++x) {
                    const std::uint32_t sx0 = x * 2u;
                    const std::uint32_t sx1 = (sx0 + 1u < src.width) ? (sx0 + 1u) : sx0;
                    for (std::uint32_t c = 0; c < 3u; ++c) {
                        const float s00 = src.pixels[(static_cast<std::size_t>(sy0) * src.width + sx0) * 3u + c];
                        const float s10 = src.pixels[(static_cast<std::size_t>(sy0) * src.width + sx1) * 3u + c];
                        const float s01 = src.pixels[(static_cast<std::size_t>(sy1) * src.width + sx0) * 3u + c];
                        const float s11 = src.pixels[(static_cast<std::size_t>(sy1) * src.width + sx1) * 3u + c];
                        dst.pixels[(static_cast<std::size_t>(y) * dst.width + x) * 3u + c] =
                            (s00 + s10 + s01 + s11) * 0.25f;
                    }
                }
            }
            chain.push_back(std::move(dst));
        }
        return chain;
    }

    static Float3 SampleEquirectMipLevel(const EquirectMipLevel& level, float u, float v)
    {
        // Bilinear: wrap in u, clamp in v.
        const float fx = u * static_cast<float>(level.width) - 0.5f;
        const float fy = v * static_cast<float>(level.height) - 0.5f;
        const int x0 = static_cast<int>(std::floor(fx));
        const int y0 = static_cast<int>(std::floor(fy));
        const float tx = fx - static_cast<float>(x0);
        const float ty = fy - static_cast<float>(y0);

        const int w = static_cast<int>(level.width);
        const int h = static_cast<int>(level.height);
        auto wrapX = [w](int x) -> int {
            x %= w;
            if (x < 0) x += w;
            return x;
        };
        auto clampY = [h](int y) -> int {
            if (y < 0) return 0;
            if (y >= h) return h - 1;
            return y;
        };
        auto fetch = [&](int x, int y) -> Float3 {
            const std::size_t idx = (static_cast<std::size_t>(clampY(y)) * level.width +
                                     static_cast<std::size_t>(wrapX(x))) * 3u;
            return { level.pixels[idx + 0], level.pixels[idx + 1], level.pixels[idx + 2] };
        };

        const Float3 c0 = fetch(x0, y0) * (1.0f - tx) + fetch(x0 + 1, y0) * tx;
        const Float3 c1 = fetch(x0, y0 + 1) * (1.0f - tx) + fetch(x0 + 1, y0 + 1) * tx;
        return c0 * (1.0f - ty) + c1 * ty;
    }

    static Float3 SampleEquirectLod(const std::vector<EquirectMipLevel>& chain, const Float3& dir, float lod)
    {
        // Same direction -> UV mapping as SampleEquirect; trilinear blend between adjacent mip levels.
        const float pi = 3.1415926535f;
        const float u = std::atan2(dir.z, dir.x) / (2.0f * pi) + 0.5f;
        const float v = std::acos(ClampFloat(dir.y, -1.0f, 1.0f)) / pi;

        const float maxLod = static_cast<float>(chain.size() - 1u);
        lod = ClampFloat(lod, 0.0f, maxLod);
        const std::size_t lo = static_cast<std::size_t>(std::floor(lod));
        const std::size_t hi = (lo + 1u < chain.size()) ? (lo + 1u) : lo;
        const float t = lod - static_cast<float>(lo);
        const Float3 a = SampleEquirectMipLevel(chain[lo], u, v);
        if (hi == lo || t <= 0.0f) {
            return a;
        }
        const Float3 b = SampleEquirectMipLevel(chain[hi], u, v);
        return a * (1.0f - t) + b * t;
    }

    static Float3 CosineSampleHemisphere(float u1, float u2)
    {
        // Cosine-weighted hemisphere sampling:
        // r = sqrt(u1), phi = 2*pi*u2
        // (x, y, z) = (r*cos(phi), r*sin(phi), sqrt(1-u1))
        const float r = std::sqrt(u1);
        const float phi = 2.0f * 3.1415926535f * u2;
        const float x = r * std::cos(phi);
        const float y = r * std::sin(phi);
        const float z = std::sqrt(MaxFloat(0.0f, 1.0f - u1));
        return { x, y, z };
    }

    static Float3 ConcentratedCosineSampleHemisphere(float u1, float u2, float concentrationPower)
    {
        // Concentrate diffuse samples toward the normal direction:
        // u1' = pow(u1, p), p>1 -> more samples around hemisphere center.
        // This intentionally reduces grazing-direction contribution in irradiance precompute.
        const float focusedU1 = std::pow(ClampFloat(u1, 0.0f, 1.0f), MaxFloat(concentrationPower, 1.0f));
        return CosineSampleHemisphere(focusedU1, u2);
    }

    static void BuildOrthonormalBasis(const Float3& n, Float3& t, Float3& b)
    {
        // Build tangent-space basis (t, b, n).
        // Choose a non-parallel up vector to avoid degeneracy.
        const Float3 up = (std::fabs(n.y) < 0.999f) ? Float3{ 0.0f, 1.0f, 0.0f } : Float3{ 1.0f, 0.0f, 0.0f };
        t = Normalize(Cross(up, n));
        b = Cross(n, t);
    }

    static Float3 ToWorldFromLocal(const Float3& local, const Float3& n)
    {
        // Local tangent-space vector -> world-space vector:
        // world = local.x * T + local.y * B + local.z * N
        Float3 t, b;
        BuildOrthonormalBasis(n, t, b);
        return Normalize(t * local.x + b * local.y + n * local.z);
    }

    static Float3 ImportanceSampleGGX(const std::array<float, 2>& xi, float roughness, const Float3& n)
    {
        // GGX importance sample of half vector H:
        // alpha = roughness^2
        // cosTheta = sqrt((1 - xi.y) / (1 + (alpha^2 - 1) * xi.y))
        const float a = roughness * roughness;
        const float phi = 2.0f * 3.1415926535f * xi[0];
        const float cosTheta = std::sqrt((1.0f - xi[1]) / (1.0f + (a * a - 1.0f) * xi[1]));
        const float sinTheta = std::sqrt(MaxFloat(0.0f, 1.0f - cosTheta * cosTheta));

        Float3 hLocal = {
            sinTheta * std::cos(phi),
            sinTheta * std::sin(phi),
            cosTheta
        };
        return ToWorldFromLocal(hLocal, n);
    }

    static float GeometrySmithGGXCorrelated(float nDotV, float nDotL, float roughness)
    {
        // Height-correlated Smith G2 = 1 / (1 + Lambda(V) + Lambda(L)) (Heitz 2014), the same model as
        // the shaders' V_SmithGGXCorrelated (PBR_BRDF.hlsli) so the LUT's A + B is the directional albedo
        // of the BRDF the direct lights use (SpecularEnergyCompensation divides by it).
        // G2 = 2 N.L N.V / (N.L sqrt(N.V^2 (1 - a2) + a2) + N.V sqrt(N.L^2 (1 - a2) + a2)), a = roughness^2.
        const float a = roughness * roughness;
        const float a2 = a * a;
        const float lambdaV = nDotL * std::sqrt(nDotV * nDotV * (1.0f - a2) + a2);
        const float lambdaL = nDotV * std::sqrt(nDotL * nDotL * (1.0f - a2) + a2);
        return 2.0f * nDotL * nDotV / MaxFloat(lambdaV + lambdaL, 1e-6f);
    }

    static std::array<float, 2> IntegrateBrdf(float nDotV, float roughness)
    {
        const std::uint32_t sampleCount = 128;
        const Float3 v = { std::sqrt(MaxFloat(0.0f, 1.0f - nDotV * nDotV)), 0.0f, nDotV };

        float a = 0.0f;
        float b = 0.0f;
        const Float3 n = { 0.0f, 0.0f, 1.0f };
        // Sample D and evaluate G with the same roughness, or the LUT integrates a mismatched BRDF.
        roughness = MaxFloat(roughness, 0.04f);
        for (std::uint32_t i = 0; i < sampleCount; ++i) {
            const auto xi = Hammersley(i, sampleCount);
            const Float3 h = ImportanceSampleGGX(xi, roughness, n);
            const Float3 l = Normalize(h * (2.0f * Dot(v, h)) - v);

            const float nDotL = MaxFloat(l.z, 0.0f);
            const float nDotH = MaxFloat(h.z, 0.0f);
            const float vDotH = MaxFloat(Dot(v, h), 0.0f);
            if (nDotL > 0.0f) {
                const float g = GeometrySmithGGXCorrelated(MaxFloat(nDotV, 0.0f), nDotL, roughness);
                // Visibility term used by split-sum BRDF LUT.
                // gVis = (G * V.H) / (N.H * N.V)
                const float gVis = (g * vDotH) / MaxFloat(nDotH * nDotV, 1e-6f);
                // Schlick Fresnel weight split:
                // F = F0 * (1 - fc) + 1 * fc, where fc = (1 - V.H)^5
                const float fc = std::pow(1.0f - vDotH, 5.0f);
                a += (1.0f - fc) * gVis;
                b += fc * gVis;
            }
        }
        return { a / static_cast<float>(sampleCount), b / static_cast<float>(sampleCount) };
    }

    static void EvaluateRealShBasisL2(const Float3& dir, float outBasis[9])
    {
        // Real SH basis (L2, 9 coeffs) with standard normalization.
        const float x = dir.x;
        const float y = dir.y;
        const float z = dir.z;

        outBasis[0] = 0.282095f;                       // Y00
        outBasis[1] = 0.488603f * y;                   // Y1-1
        outBasis[2] = 0.488603f * z;                   // Y10
        outBasis[3] = 0.488603f * x;                   // Y11
        outBasis[4] = 1.092548f * x * y;               // Y2-2
        outBasis[5] = 1.092548f * y * z;               // Y2-1
        outBasis[6] = 0.315392f * (3.0f * z * z - 1.0f); // Y20
        outBasis[7] = 1.092548f * x * z;               // Y21
        outBasis[8] = 0.546274f * (x * x - y * y);     // Y22
    }
}

namespace SasamiEngine::inline Renderer
{
    namespace RendererMathUtility
    {
        void GenerateSkyCubemapFromEquirect(const std::vector<float>& hdrPixels,
                                            std::uint32_t hdrWidth,
                                            std::uint32_t hdrHeight,
                                            std::uint32_t faceSize,
                                            std::vector<std::vector<float>>& outFaces)
        {
            // Skybox conversion:
            // for each cubemap texel direction D, sample HDR equirectangular radiance L(D).
            outFaces.assign(6, std::vector<float>(static_cast<std::size_t>(faceSize) * faceSize * 4u, 0.0f));
            for (std::uint32_t face = 0; face < 6; ++face) {
                auto& dst = outFaces[face];
                for (std::uint32_t y = 0; y < faceSize; ++y) {
                    for (std::uint32_t x = 0; x < faceSize; ++x) {
                        const Float3 dir = CubemapTexelDirection(face, x, y, faceSize);
                        const Float3 c = SampleEquirect(hdrPixels, hdrWidth, hdrHeight, dir);
                        const std::size_t idx = (static_cast<std::size_t>(y) * faceSize + static_cast<std::size_t>(x)) * 4u;
                        dst[idx + 0] = c.x;
                        dst[idx + 1] = c.y;
                        dst[idx + 2] = c.z;
                        dst[idx + 3] = 1.0f;
                    }
                }
            }
        }

        void DownsampleFaceRgbaFloat(const std::vector<float>& src,
                                     std::uint32_t srcSize,
                                     std::vector<float>& outDst)
        {
            // Box-filter downsample of a single RGBA float cubemap face by half (2x2 average).
            // Used to build a mip chain from a generated base face without re-sampling the source equirect.
            const std::uint32_t dstSize = (srcSize > 1u) ? (srcSize / 2u) : 1u;
            outDst.assign(static_cast<std::size_t>(dstSize) * dstSize * 4u, 0.0f);
            for (std::uint32_t y = 0; y < dstSize; ++y) {
                const std::uint32_t sy0 = y * 2u;
                const std::uint32_t sy1 = (sy0 + 1u < srcSize) ? (sy0 + 1u) : sy0;
                for (std::uint32_t x = 0; x < dstSize; ++x) {
                    const std::uint32_t sx0 = x * 2u;
                    const std::uint32_t sx1 = (sx0 + 1u < srcSize) ? (sx0 + 1u) : sx0;
                    const std::size_t dstIdx = (static_cast<std::size_t>(y) * dstSize + x) * 4u;
                    for (std::uint32_t c = 0; c < 4u; ++c) {
                        const float s00 = src[(static_cast<std::size_t>(sy0) * srcSize + sx0) * 4u + c];
                        const float s10 = src[(static_cast<std::size_t>(sy0) * srcSize + sx1) * 4u + c];
                        const float s01 = src[(static_cast<std::size_t>(sy1) * srcSize + sx0) * 4u + c];
                        const float s11 = src[(static_cast<std::size_t>(sy1) * srcSize + sx1) * 4u + c];
                        outDst[dstIdx + c] = (s00 + s10 + s01 + s11) * 0.25f;
                    }
                }
            }
        }

        void GenerateIrradianceCubemapFromEquirect(const std::vector<float>& hdrPixels,
                                                   std::uint32_t hdrWidth,
                                                   std::uint32_t hdrHeight,
                                                   std::uint32_t faceSize,
                                                   std::vector<std::vector<float>>& outFaces)
        {
            const std::uint32_t sampleCount = 64;
            const float diffuseConcentrationPower = 2.0f;
            const float minCosineForDiffuseSample = 0.2f;
            // Diffuse irradiance approximation:
            // E(N) ~= average L(wi), wi sampled around hemisphere about N.
            // For this renderer, diffuse IBL is intentionally center-focused:
            // - use concentrated cosine sampling
            // - skip grazing samples (near hemisphere edge)
            outFaces.assign(6, std::vector<float>(static_cast<std::size_t>(faceSize) * faceSize * 4u, 0.0f));
            for (std::uint32_t face = 0; face < 6; ++face) {
                auto& dst = outFaces[face];
                for (std::uint32_t y = 0; y < faceSize; ++y) {
                    for (std::uint32_t x = 0; x < faceSize; ++x) {
                        const Float3 n = CubemapTexelDirection(face, x, y, faceSize);
                        Float3 acc = { 0.0f, 0.0f, 0.0f };
                        std::uint32_t usedSampleCount = 0;
                        for (std::uint32_t i = 0; i < sampleCount; ++i) {
                            const auto xi = Hammersley(i, sampleCount);
                            const Float3 lLocal =
                                ConcentratedCosineSampleHemisphere(xi[0], xi[1], diffuseConcentrationPower);
                            if (lLocal.z < minCosineForDiffuseSample) {
                                continue;
                            }
                            const Float3 lWorld = ToWorldFromLocal(lLocal, n);
                            const Float3 s = SampleEquirect(hdrPixels, hdrWidth, hdrHeight, lWorld);
                            acc += s;
                            ++usedSampleCount;
                        }
                        if (usedSampleCount == 0u) {
                            const Float3 fallback = SampleEquirect(hdrPixels, hdrWidth, hdrHeight, n);
                            acc = fallback;
                        } else {
                            acc *= 1.0f / static_cast<float>(usedSampleCount);
                        }
                        const std::size_t idx = (static_cast<std::size_t>(y) * faceSize + static_cast<std::size_t>(x)) * 4u;
                        dst[idx + 0] = acc.x;
                        dst[idx + 1] = acc.y;
                        dst[idx + 2] = acc.z;
                        dst[idx + 3] = 1.0f;
                    }
                }
            }
        }

        void GenerateDiffuseShCoefficientsFromEquirect(const std::vector<float>& hdrPixels,
                                                       std::uint32_t hdrWidth,
                                                       std::uint32_t hdrHeight,
                                                       float outCoefficients[9][3])
        {
            for (int i = 0; i < 9; ++i) {
                outCoefficients[i][0] = 0.0f;
                outCoefficients[i][1] = 0.0f;
                outCoefficients[i][2] = 0.0f;
            }

            if (hdrWidth == 0 || hdrHeight == 0 ||
                hdrPixels.size() != static_cast<size_t>(hdrWidth) * hdrHeight * 3u) {
                return;
            }

            const float pi = 3.1415926535f;
            const float dTheta = pi / static_cast<float>(hdrHeight);
            const float dPhi = (2.0f * pi) / static_cast<float>(hdrWidth);

            for (std::uint32_t y = 0; y < hdrHeight; ++y) {
                const float theta = (static_cast<float>(y) + 0.5f) * dTheta;
                const float sinTheta = std::sin(theta);
                const float cosTheta = std::cos(theta);

                for (std::uint32_t x = 0; x < hdrWidth; ++x) {
                    const float phi = (static_cast<float>(x) + 0.5f) * dPhi - pi;
                    const Float3 dir = {
                        std::cos(phi) * sinTheta,
                        cosTheta,
                        std::sin(phi) * sinTheta
                    };

                    float shBasis[9];
                    EvaluateRealShBasisL2(dir, shBasis);

                    const size_t src = (static_cast<size_t>(y) * hdrWidth + static_cast<size_t>(x)) * 3u;
                    const float c0 = hdrPixels[src + 0];
                    const float c1 = hdrPixels[src + 1];
                    const float c2 = hdrPixels[src + 2];
                    const float dOmega = sinTheta * dTheta * dPhi;

                    for (int i = 0; i < 9; ++i) {
                        const float w = shBasis[i] * dOmega;
                        outCoefficients[i][0] += c0 * w;
                        outCoefficients[i][1] += c1 * w;
                        outCoefficients[i][2] += c2 * w;
                    }
                }
            }
        }

        void GeneratePrefilterCubemapFromEquirect(const std::vector<float>& hdrPixels,
                                                  std::uint32_t hdrWidth,
                                                  std::uint32_t hdrHeight,
                                                  std::uint32_t baseFaceSize,
                                                  std::uint32_t mipLevels,
                                                  std::vector<std::vector<float>>& outSubresources)
        {
            outSubresources.assign(static_cast<std::size_t>(mipLevels) * 6u, {});
            const std::uint32_t sampleCount = 128;
            // Specular prefilter (split-sum first term):
            // prefiltered(R, roughness) ~= sum L(wi) * (N.wi) / sum (N.wi)
            // wi are generated via GGX importance sampling per roughness(mip).
            // Source mip selection from the sample PDF to suppress aliasing/fireflies:
            // Colbert & Krivanek 2007, "GPU-Based Importance Sampling" (GPU Gems 3 ch.20); Karis 2013 (UE4 notes).
            // lod = 0.5*log2(omegaS/omegaP) + 1, omegaS = 1/(N*pdf), omegaP = base texel solid angle.
            const float pi = 3.1415926535f;
            const std::vector<EquirectMipLevel> sourceMips = BuildEquirectMipChain(hdrPixels, hdrWidth, hdrHeight);
            const float texelSolidAngleBase =
                (2.0f * pi / static_cast<float>(hdrWidth)) * (pi / static_cast<float>(hdrHeight));
            for (std::uint32_t face = 0; face < 6; ++face) {
                for (std::uint32_t mip = 0; mip < mipLevels; ++mip) {
                    const std::uint32_t size = (baseFaceSize >> mip) > 0 ? (baseFaceSize >> mip) : 1u;
                    auto& dst = outSubresources[mip + face * mipLevels];
                    dst.resize(static_cast<std::size_t>(size) * size * 4u, 0.0f);
                    const float roughness = (mipLevels > 1) ? static_cast<float>(mip) / static_cast<float>(mipLevels - 1) : 0.0f;

                    for (std::uint32_t y = 0; y < size; ++y) {
                        for (std::uint32_t x = 0; x < size; ++x) {
                            const Float3 r = CubemapTexelDirection(face, x, y, size);
                            const Float3 v = r;
                            Float3 acc = { 0.0f, 0.0f, 0.0f };
                            float weight = 0.0f;
                            const float ggxRoughness = MaxFloat(roughness, 0.04f);
                            const float ggxAlpha = ggxRoughness * ggxRoughness;
                            for (std::uint32_t i = 0; i < sampleCount; ++i) {
                                const auto xi = Hammersley(i, sampleCount);
                                const Float3 h = ImportanceSampleGGX(xi, ggxRoughness, r);
                                const float vDotH = MaxFloat(Dot(v, h), 0.0f);
                                const Float3 l = Normalize(h * (2.0f * vDotH) - v);
                                const float nDotL = MaxFloat(Dot(r, l), 0.0f);
                                if (nDotL > 0.0f) {
                                    const float nDotH = MaxFloat(Dot(r, h), 0.0f);
                                    const float a2 = ggxAlpha * ggxAlpha;
                                    const float denom = nDotH * nDotH * (a2 - 1.0f) + 1.0f;
                                    const float d = a2 / MaxFloat(pi * denom * denom, 1e-12f);
                                    const float pdf = d * nDotH / MaxFloat(4.0f * vDotH, 1e-6f);
                                    const float omegaS = 1.0f / (static_cast<float>(sampleCount) * MaxFloat(pdf, 1e-12f));
                                    const float sinPolar = std::sqrt(MaxFloat(0.0f, 1.0f - l.y * l.y));
                                    const float omegaP = texelSolidAngleBase * MaxFloat(sinPolar, 1e-4f);
                                    const float lod = 0.5f * std::log2(omegaS / omegaP) + 1.0f;
                                    const Float3 s = SampleEquirectLod(sourceMips, l, lod);
                                    acc += s * nDotL;
                                    weight += nDotL;
                                }
                            }
                            if (weight > 1e-6f) {
                                acc *= 1.0f / weight;
                            }

                            const std::size_t idx = (static_cast<std::size_t>(y) * size + static_cast<std::size_t>(x)) * 4u;
                            dst[idx + 0] = acc.x;
                            dst[idx + 1] = acc.y;
                            dst[idx + 2] = acc.z;
                            dst[idx + 3] = 1.0f;
                        }
                    }
                }
            }
        }

        void GenerateBrdfLut(std::uint32_t width,
                             std::uint32_t height,
                             std::vector<float>& outPixels)
        {
            // BRDF integration LUT (split-sum second term):
            // stores (A, B) such that specIBL ~= prefilteredEnv * (F0 * A + B)
            outPixels.assign(static_cast<std::size_t>(width) * height * 4u, 0.0f);
            for (std::uint32_t y = 0; y < height; ++y) {
                const float roughness = (static_cast<float>(y) + 0.5f) / static_cast<float>(height);
                for (std::uint32_t x = 0; x < width; ++x) {
                    const float nDotV = (static_cast<float>(x) + 0.5f) / static_cast<float>(width);
                    const auto brdf = IntegrateBrdf(nDotV, roughness);
                    const std::size_t idx = (static_cast<std::size_t>(y) * width + static_cast<std::size_t>(x)) * 4u;
                    outPixels[idx + 0] = brdf[0];
                    outPixels[idx + 1] = brdf[1];
                    outPixels[idx + 2] = 0.0f;
                    outPixels[idx + 3] = 1.0f;
                }
            }
        }
    }
}
