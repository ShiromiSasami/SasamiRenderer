#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace SasamiEngine::Renderer
{
    // A 3D Gaussian Splatting scene (Kerbl et al. 2023) on the CPU, converted for this engine.
    // The INRIA .ply stores logits / log scales / an unnormalised quaternion (w,x,y,z) in a right-handed frame
    // with y down (COLMAP). Loading applies sigmoid / exp / normalisation, builds the 3D covariance
    // Sigma = R S S^T R^T and flips y into the engine's left-handed, +y up frame (Common/Math/ViewProjection.h):
    // positions and covariances are in the engine frame. The SH coefficients stay in the data frame, so
    // EvaluateGaussianSplatSh (and GaussianSplat_VS) flip the view direction back before evaluating them.
    struct GaussianSplatData
    {
        uint32_t count = 0;
        uint32_t shDegree = 0;              // 0..3; coefficients per channel = (shDegree + 1)^2
        uint32_t fileShDegree = 0;          // degree stored in the file, before the maxShDegree cut
        std::vector<float> positions;       // 3 per splat
        std::vector<float> opacities;       // 1 per splat, after the sigmoid
        std::vector<float> covariances;     // 6 per splat: xx xy xz yy yz zz
        std::vector<float> sh;              // ShCoefficients() * 3 per splat, coefficient-major (c0.rgb, c1.rgb, ...)
        float boundsMin[3] = { 0.0f, 0.0f, 0.0f };
        float boundsMax[3] = { 0.0f, 0.0f, 0.0f };

        uint32_t ShCoefficients() const { return (shDegree + 1) * (shDegree + 1); }
    };

    // Reads a binary_little_endian .ply with float properties x y z, f_dc_0..2, f_rest_* (0, 9, 24 or 45 of
    // them), opacity, scale_0..2, rot_0..3; other float properties are skipped. The vertex element must come
    // first. maxShDegree (0..3) drops the higher SH bands to save memory. Returns false with `error` set.
    bool LoadGaussianSplatPly(const std::string& path, uint32_t maxShDegree, GaussianSplatData& out, std::string& error);

    // RGB of the splat seen along `viewDir` (engine frame, from the camera to the splat, normalised):
    // the real SH of the reference implementation plus 0.5, clamped at 0. The GPU twin is GaussianSplat_VS.
    void EvaluateGaussianSplatSh(const float* coefficients, uint32_t shDegree, const float viewDir[3], float outRgb[3]);

    // Fills `order` with the splat indices sorted back to front by clip w (view depth) under the row-major
    // `viewProj` (row vectors). LSD radix sort on 32-bit keys; `scratch` is reused between calls.
    void SortGaussianSplatsBackToFront(const float* positions, uint32_t count, const float viewProj[16],
                                       std::vector<uint32_t>& order, std::vector<uint32_t>& scratch);

    // Writes small .ply files to the temp directory and checks the loader, the conversions (sigmoid, exp,
    // quaternion -> covariance, y flip, SH reorder and cut), the SH evaluation and the sort.
    // Returns "OK ..." or "ERR <first failure>".
    std::string RunGaussianSplatSelfTest();
}

namespace SasamiEngine { using namespace Renderer; }

