#include "Renderer/SurfaceCache/SurfaceCacheScene.h"

#include <cmath>

namespace SasamiEngine::inline Renderer::SurfaceCache
{
    void TransformNormalToWorld(const float objectToWorld[16], const float localNormal[3], float out[3])
    {
        // Row vectors: the upper 3x3 rows r0..r2 are the images of the local axes. The cofactor
        // rows c_i map a local normal to det(M) * M^-T n; multiplying by sign(det) keeps the
        // direction when the transform mirrors.
        const float* m = objectToWorld;
        const float r0[3] = { m[0], m[1], m[2] };
        const float r1[3] = { m[4], m[5], m[6] };
        const float r2[3] = { m[8], m[9], m[10] };
        const float c0[3] = { r1[1] * r2[2] - r1[2] * r2[1], r1[2] * r2[0] - r1[0] * r2[2], r1[0] * r2[1] - r1[1] * r2[0] };
        const float c1[3] = { r2[1] * r0[2] - r2[2] * r0[1], r2[2] * r0[0] - r2[0] * r0[2], r2[0] * r0[1] - r2[1] * r0[0] };
        const float c2[3] = { r0[1] * r1[2] - r0[2] * r1[1], r0[2] * r1[0] - r0[0] * r1[2], r0[0] * r1[1] - r0[1] * r1[0] };
        const float det = r0[0] * c0[0] + r0[1] * c0[1] + r0[2] * c0[2];
        const float sign = det < 0.0f ? -1.0f : 1.0f;
        for (int k = 0; k < 3; ++k)
            out[k] = sign * (localNormal[0] * c0[k] + localNormal[1] * c1[k] + localNormal[2] * c2[k]);
        const float length = std::sqrt(out[0] * out[0] + out[1] * out[1] + out[2] * out[2]);
        for (int k = 0; k < 3; ++k)
            out[k] = length > 0.0f ? out[k] / length : 0.0f;
    }

    void WorldTriangleNormal(const MeshCardInput& input, uint32_t triangle, float out[3])
    {
        const Mesh& mesh = *input.mesh;
        const float* a = mesh.vertices[mesh.indices[triangle * 3 + 0]].position;
        const float* b = mesh.vertices[mesh.indices[triangle * 3 + 1]].position;
        const float* c = mesh.vertices[mesh.indices[triangle * 3 + 2]].position;
        const float e1[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
        const float e2[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
        const float n[3] = { e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0] };
        TransformNormalToWorld(input.objectToWorld, n, out);
    }

    bool CardTexelWorldSample(const MeshCardInput& input, const MeshCard& card, uint32_t x, uint32_t y,
                              float outPosition[3], float outNormal[3])
    {
        const size_t texel = card.TexelIndex(x, y);
        if (card.triangle[texel] == MeshCard::INVALID)
            return false;

        float local[3];
        card.TexelLocalPosition(x, y, local);
        const float* m = input.objectToWorld;
        for (int k = 0; k < 3; ++k)
            outPosition[k] = local[0] * m[k] + local[1] * m[4 + k] + local[2] * m[8 + k] + m[12 + k];

        WorldTriangleNormal(input, card.triangle[texel], outNormal);
        // The card looks into the box along -outward; the surface it captured faces it.
        float outwardLocal[3] = { 0.0f, 0.0f, 0.0f };
        outwardLocal[card.Axis()] = card.Positive() ? 1.0f : -1.0f;
        float outward[3];
        TransformNormalToWorld(input.objectToWorld, outwardLocal, outward);
        if (outNormal[0] * outward[0] + outNormal[1] * outward[1] + outNormal[2] * outward[2] < 0.0f) {
            for (int k = 0; k < 3; ++k)
                outNormal[k] = -outNormal[k];
        }
        return true;
    }

    bool CpuRayReachesSky(const std::vector<MeshCardInput>& inputs, const float origin[3], const float dir[3],
                          float maxDistance)
    {
        auto toWorld = [](const float* m, const float* p, float* out) {
            for (int k = 0; k < 3; ++k)
                out[k] = p[0] * m[k] + p[1] * m[4 + k] + p[2] * m[8 + k] + m[12 + k];
        };
        for (const MeshCardInput& input : inputs) {
            const Mesh& mesh = *input.mesh;
            for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
                float a[3], b[3], c[3];
                toWorld(input.objectToWorld, mesh.vertices[mesh.indices[i + 0]].position, a);
                toWorld(input.objectToWorld, mesh.vertices[mesh.indices[i + 1]].position, b);
                toWorld(input.objectToWorld, mesh.vertices[mesh.indices[i + 2]].position, c);
                const float e1[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
                const float e2[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
                const float p[3] = { dir[1] * e2[2] - dir[2] * e2[1], dir[2] * e2[0] - dir[0] * e2[2], dir[0] * e2[1] - dir[1] * e2[0] };
                const float det = e1[0] * p[0] + e1[1] * p[1] + e1[2] * p[2];
                if (std::fabs(det) < 1e-12f)
                    continue;
                const float invDet = 1.0f / det;
                const float s[3] = { origin[0] - a[0], origin[1] - a[1], origin[2] - a[2] };
                const float u = (s[0] * p[0] + s[1] * p[1] + s[2] * p[2]) * invDet;
                if (u < 0.0f || u > 1.0f)
                    continue;
                const float q[3] = { s[1] * e1[2] - s[2] * e1[1], s[2] * e1[0] - s[0] * e1[2], s[0] * e1[1] - s[1] * e1[0] };
                const float v = (dir[0] * q[0] + dir[1] * q[1] + dir[2] * q[2]) * invDet;
                if (v < 0.0f || u + v > 1.0f)
                    continue;
                const float t = (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]) * invDet;
                if (t > 1e-4f && t < maxDistance)
                    return false;
            }
        }
        return true;
    }
}
