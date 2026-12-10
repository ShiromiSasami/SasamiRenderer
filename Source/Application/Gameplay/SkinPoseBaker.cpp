#include "Gameplay/SkinPoseBaker.h"

#include "ApplicationCore.h"

import Sasami.Common;

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace SasamiEngine::inline Application
{
    namespace
    {
        // Row-vector rotation about a unit axis (transpose of the column-vector Rodrigues matrix),
        // turning around the point `pivot`: p' = (p - pivot) R + pivot.
        void BuildPivotRotation(const float axis[3], float angleRad, const float pivot[3], float out[16])
        {
            const float len = std::sqrt(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
            float x = 1.0f, y = 0.0f, z = 0.0f;
            if (len > 1e-8f)
            {
                x = axis[0] / len;
                y = axis[1] / len;
                z = axis[2] / len;
            }
            const float c = std::cos(angleRad);
            const float s = std::sin(angleRad);
            const float t = 1.0f - c;

            out[0] = c + x * x * t;      out[1] = x * y * t + z * s;  out[2] = x * z * t - y * s;  out[3] = 0.0f;
            out[4] = x * y * t - z * s;  out[5] = c + y * y * t;      out[6] = y * z * t + x * s;  out[7] = 0.0f;
            out[8] = x * z * t + y * s;  out[9] = y * z * t - x * s;  out[10] = c + z * z * t;     out[11] = 0.0f;

            out[12] = pivot[0] - (pivot[0] * out[0] + pivot[1] * out[4] + pivot[2] * out[8]);
            out[13] = pivot[1] - (pivot[0] * out[1] + pivot[1] * out[5] + pivot[2] * out[9]);
            out[14] = pivot[2] - (pivot[0] * out[2] + pivot[1] * out[6] + pivot[2] * out[10]);
            out[15] = 1.0f;
        }

        bool ValidParent(int parent, int count)
        {
            return parent >= 0 && parent < count;
        }
    }

    std::vector<int> BuildParentFirstOrder(const GltfSkinRig& rig)
    {
        const int count = static_cast<int>(rig.nodes.size());
        std::vector<char> done(count, 0);
        std::vector<int> order;
        order.reserve(count);
        std::vector<int> chain;

        for (int start = 0; start < count; ++start)
        {
            if (done[start])
                continue;
            chain.clear();
            int n = start;
            while (n >= 0 && n < count && !done[n] && static_cast<int>(chain.size()) <= count)
            {
                chain.push_back(n);
                n = rig.nodes[n].parent;
            }
            for (size_t i = chain.size(); i-- > 0;)
            {
                const int node = chain[i];
                if (!done[node])
                {
                    done[node] = 1;
                    order.push_back(node);
                }
            }
        }
        return order;
    }

    void ComputePosedGlobals(const GltfSkinRig& rig, const std::vector<JointRotation>& rotations,
                             std::vector<std::array<float, 16>>& outGlobals)
    {
        const int count = static_cast<int>(rig.nodes.size());
        std::vector<std::array<float, 16>> bind(count);
        std::vector<std::array<float, 16>> posed(count);
        std::vector<char> ready(count, 0);

        const std::vector<int> order = BuildParentFirstOrder(rig);
        for (int n : order)
        {
            const GltfRigNode& node = rig.nodes[n];
            const bool hasParent = ValidParent(node.parent, count) && ready[node.parent];
            if (hasParent)
            {
                Math::Mul4x4(node.local, bind[node.parent].data(), bind[n].data());
                Math::Mul4x4(node.local, posed[node.parent].data(), posed[n].data());
            }
            else
            {
                for (int i = 0; i < 16; ++i)
                {
                    bind[n][i] = node.local[i];
                    posed[n][i] = node.local[i];
                }
            }
            ready[n] = 1;

            for (const JointRotation& r : rotations)
            {
                if (r.node != n)
                    continue;
                const float pivot[3] = { posed[n][12], posed[n][13], posed[n][14] };
                float rot[16];
                BuildPivotRotation(r.axis, r.angleRad, pivot, rot);
                float result[16];
                Math::Mul4x4(posed[n].data(), rot, result);
                for (int i = 0; i < 16; ++i)
                    posed[n][i] = result[i];
            }
        }

        outGlobals = std::move(posed);
    }

    bool SkinPrimitiveToPose(const GltfSkinRig& rig, size_t primitiveIndex,
                             const std::vector<std::array<float, 16>>& globals, Mesh& mesh, std::string& error)
    {
        if (primitiveIndex >= rig.primitives.size())
        {
            error = "primitive index out of range";
            return false;
        }
        const GltfPrimitiveInfluences& prim = rig.primitives[primitiveIndex];
        if (mesh.vertices.size() < prim.vertexCount)
        {
            error = "vertex count mismatch";
            return false;
        }
        if (globals.size() != rig.nodes.size())
        {
            error = "globals size does not match node count";
            return false;
        }
        if (prim.skin < 0)
            return true;
        if (static_cast<size_t>(prim.skin) >= rig.skins.size())
        {
            error = "skin index out of range";
            return false;
        }
        if (prim.joints.size() < prim.vertexCount * 4 || prim.weights.size() < prim.vertexCount * 4)
        {
            error = "influence arrays too short";
            return false;
        }

        const GltfRigSkin& skin = rig.skins[prim.skin];
        const size_t jointCount = skin.joints.size();
        std::vector<std::array<float, 16>> skinMatrices(jointCount);
        for (size_t j = 0; j < jointCount; ++j)
        {
            const int node = skin.joints[j];
            if (node < 0 || static_cast<size_t>(node) >= globals.size() || j >= skin.inverseBind.size())
            {
                error = "joint node index out of range";
                return false;
            }
            Math::Mul4x4(skin.inverseBind[j].data(), globals[node].data(), skinMatrices[j].data());
        }

        for (size_t v = 0; v < prim.vertexCount; ++v)
        {
            Vertex& vert = mesh.vertices[v];
            const float px = vert.position[0], py = vert.position[1], pz = vert.position[2];
            const float nx = vert.normal[0], ny = vert.normal[1], nz = vert.normal[2];
            float op[3] = { 0.0f, 0.0f, 0.0f };
            float on[3] = { 0.0f, 0.0f, 0.0f };

            for (int k = 0; k < 4; ++k)
            {
                const float w = prim.weights[v * 4 + k];
                if (w == 0.0f)
                    continue;
                const size_t j = prim.joints[v * 4 + k];
                if (j >= jointCount)
                    continue;
                const float* m = skinMatrices[j].data();
                op[0] += w * (px * m[0] + py * m[4] + pz * m[8] + m[12]);
                op[1] += w * (px * m[1] + py * m[5] + pz * m[9] + m[13]);
                op[2] += w * (px * m[2] + py * m[6] + pz * m[10] + m[14]);
                on[0] += w * (nx * m[0] + ny * m[4] + nz * m[8]);
                on[1] += w * (nx * m[1] + ny * m[5] + nz * m[9]);
                on[2] += w * (nx * m[2] + ny * m[6] + nz * m[10]);
            }

            vert.position[0] = op[0];
            vert.position[1] = op[1];
            vert.position[2] = op[2];

            const float nlen = std::sqrt(on[0] * on[0] + on[1] * on[1] + on[2] * on[2]);
            if (nlen >= 1e-8f)
            {
                vert.normal[0] = on[0] / nlen;
                vert.normal[1] = on[1] / nlen;
                vert.normal[2] = on[2] / nlen;
            }
        }
        return true;
    }

    bool SkinAllPrimitives(const GltfSkinRig& rig, const std::vector<LoadedStaticMesh>& bind,
                           const std::vector<std::array<float, 16>>& globals, std::vector<Mesh>& skinned,
                           std::string& error)
    {
        if (skinned.size() != bind.size())
        {
            error = "skinned / bind count mismatch";
            return false;
        }
        std::vector<std::string> errors(skinned.size());
        Common::JobSystem::ParallelFor(static_cast<uint32_t>(skinned.size()), [&](uint32_t i) {
            Mesh& mesh = skinned[i];
            const std::vector<Vertex>& source = bind[i].mesh.vertices;
            if (mesh.vertices.size() < source.size())
            {
                errors[i] = "skinned mesh shorter than bind";
                return;
            }
            std::copy(source.begin(), source.end(), mesh.vertices.begin());
            SkinPrimitiveToPose(rig, i, globals, mesh, errors[i]);
        });
        for (size_t i = 0; i < errors.size(); ++i)
        {
            if (!errors[i].empty())
            {
                error = "skin " + std::to_string(i) + ": " + errors[i];
                return false;
            }
        }
        return true;
    }

    bool PushDynamicMeshes(ApplicationCore& app, const std::vector<Mesh>& skinned, std::vector<size_t>& meshIndex,
                           size_t& found, size_t& duplicates)
    {
        meshIndex.resize(skinned.size(), SIZE_MAX);
        found = 0;
        duplicates = 0;
        bool allWritten = true;
        for (size_t i = 0; i < skinned.size(); ++i)
        {
            const Mesh& mesh = skinned[i];
            if (!app.SubmittedMeshHasVertexCount(meshIndex[i], mesh.vertices.size()))
            {
                meshIndex[i] = app.FindSubmittedMesh(mesh);
            }
            if (meshIndex[i] == SIZE_MAX)
            {
                allWritten = false;
                continue;
            }
            ++found;
            duplicates += std::count(meshIndex.begin(), meshIndex.begin() + i, meshIndex[i]) > 0 ? 1u : 0u;
            allWritten &= app.UpdateStaticMeshDynamicVertices(meshIndex[i], mesh.vertices.data(), mesh.vertices.size(),
                                                              0, mesh.vertices.size());
        }
        return allWritten;
    }
}
