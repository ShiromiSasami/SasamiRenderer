#include "Loader/GltfSkinRig.h"

#include <cmath>
#include <cstring>
#include <filesystem>

#include <rapidjson/document.h>

import Sasami.Common;
#include "Loader/ModelLoaderGlb.h"
#include "Loader/ModelLoaderGltfUtility.h"

namespace SasamiEngine::inline Application
{
    using namespace ModelLoaderGltfUtility;

    namespace
    {
        constexpr int COMPONENT_UNSIGNED_BYTE = 5121;
        constexpr int COMPONENT_UNSIGNED_SHORT = 5123;
        constexpr int COMPONENT_FLOAT = 5126;

        bool GetIndex(const rapidjson::Value& obj, const char* key, int& out)
        {
            if (!obj.IsObject() || !obj.HasMember(key) || !obj[key].IsInt())
                return false;
            out = obj[key].GetInt();
            return true;
        }

        bool ValidAccessor(int index, const std::vector<Accessor>& accessors, const std::vector<BufferView>& views,
                           const std::vector<std::vector<uint8_t>>& buffers)
        {
            if (index < 0 || static_cast<size_t>(index) >= accessors.size())
                return false;
            const Accessor& acc = accessors[index];
            if (acc.bufferView < 0 || static_cast<size_t>(acc.bufferView) >= views.size())
                return false;
            const BufferView& view = views[acc.bufferView];
            return view.buffer >= 0 && static_cast<size_t>(view.buffer) < buffers.size();
        }

        // Bounds-checked pointer to element `index` of `elemSize` bytes; nullptr when out of range.
        const uint8_t* ElementPtr(const std::vector<uint8_t>& buffer, const BufferView& view, const Accessor& acc,
                                  size_t index, size_t elemSize)
        {
            if (index >= acc.count)
                return nullptr;
            const size_t stride = view.byteStride != 0 ? view.byteStride : elemSize;
            const size_t begin = view.byteOffset + acc.byteOffset + index * stride;
            if (begin + elemSize > buffer.size())
                return nullptr;
            if (view.byteLength != 0 && acc.byteOffset + index * stride + elemSize > view.byteLength)
                return nullptr;
            return buffer.data() + begin;
        }

        void ComposeNodeLocal(const rapidjson::Value& node, float out[16])
        {
            Identity(out);
            if (node.HasMember("matrix") && node["matrix"].IsArray() && node["matrix"].Size() == 16)
            {
                float m[16];
                if (ReadVec(node["matrix"], m, 16))
                {
                    std::memcpy(out, m, sizeof(m));
                    return;
                }
            }

            float t[3] = { 0.0f, 0.0f, 0.0f };
            float q[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
            float s[3] = { 1.0f, 1.0f, 1.0f };
            if (node.HasMember("translation"))
                ReadVec(node["translation"], t, 3);
            if (node.HasMember("rotation"))
                ReadVec(node["rotation"], q, 4);
            if (node.HasMember("scale"))
                ReadVec(node["scale"], s, 3);

            float T[16], R[16], S[16], SR[16];
            BuildTranslation(t, T);
            BuildRotationFromQuat(q, R);
            BuildScale(s, S);
            Math::Mul4x4(S, R, SR);
            Math::Mul4x4(SR, T, out);
        }

        void ReadNodes(const rapidjson::Document& doc, GltfSkinRig& out)
        {
            if (!doc.HasMember("nodes") || !doc["nodes"].IsArray())
                return;
            const auto& nodes = doc["nodes"];
            out.nodes.resize(nodes.Size());
            for (rapidjson::SizeType i = 0; i < nodes.Size(); ++i)
            {
                const auto& node = nodes[i];
                if (!node.IsObject())
                    continue;
                GltfRigNode& dst = out.nodes[i];
                if (node.HasMember("name") && node["name"].IsString())
                    dst.name = node["name"].GetString();
                ComposeNodeLocal(node, dst.local);
            }
            for (rapidjson::SizeType i = 0; i < nodes.Size(); ++i)
            {
                const auto& node = nodes[i];
                if (!node.IsObject() || !node.HasMember("children") || !node["children"].IsArray())
                    continue;
                for (const auto& child : node["children"].GetArray())
                {
                    if (!child.IsInt())
                        continue;
                    const int c = child.GetInt();
                    if (c >= 0 && static_cast<size_t>(c) < out.nodes.size())
                        out.nodes[c].parent = static_cast<int>(i);
                }
            }
        }

        void ReadSkins(const rapidjson::Document& doc, const std::vector<std::vector<uint8_t>>& buffers,
                       const std::vector<BufferView>& views, const std::vector<Accessor>& accessors, GltfSkinRig& out)
        {
            if (!doc.HasMember("skins") || !doc["skins"].IsArray())
                return;
            const auto& skins = doc["skins"];
            out.skins.resize(skins.Size());
            for (rapidjson::SizeType i = 0; i < skins.Size(); ++i)
            {
                const auto& skin = skins[i];
                if (!skin.IsObject())
                    continue;
                GltfRigSkin& dst = out.skins[i];
                if (skin.HasMember("joints") && skin["joints"].IsArray())
                {
                    for (const auto& j : skin["joints"].GetArray())
                        dst.joints.push_back(j.IsInt() ? j.GetInt() : -1);
                }

                dst.inverseBind.resize(dst.joints.size());
                for (auto& m : dst.inverseBind)
                {
                    Identity(m.data());
                }

                int ibmIndex = -1;
                if (!GetIndex(skin, "inverseBindMatrices", ibmIndex) ||
                    !ValidAccessor(ibmIndex, accessors, views, buffers))
                    continue;
                const Accessor& acc = accessors[ibmIndex];
                if (acc.componentType != COMPONENT_FLOAT || acc.type != "MAT4")
                    continue;
                const BufferView& view = views[acc.bufferView];
                const std::vector<uint8_t>& buffer = buffers[view.buffer];
                for (size_t j = 0; j < dst.joints.size(); ++j)
                {
                    const uint8_t* p = ElementPtr(buffer, view, acc, j, sizeof(float) * 16);
                    if (p)
                        std::memcpy(dst.inverseBind[j].data(), p, sizeof(float) * 16);
                }
            }
        }

        float ReadWeight(const uint8_t* p, int componentType)
        {
            if (componentType == COMPONENT_FLOAT)
            {
                float f;
                std::memcpy(&f, p, sizeof(f));
                return f;
            }
            if (componentType == COMPONENT_UNSIGNED_SHORT)
            {
                uint16_t v;
                std::memcpy(&v, p, sizeof(v));
                return static_cast<float>(v) / 65535.0f;
            }
            return static_cast<float>(*p) / 255.0f;
        }

        bool IsJointType(int componentType)
        {
            return componentType == COMPONENT_UNSIGNED_BYTE || componentType == COMPONENT_UNSIGNED_SHORT;
        }

        bool IsWeightType(int componentType)
        {
            return componentType == COMPONENT_FLOAT || IsJointType(componentType);
        }

        void FillInfluences(const rapidjson::Value& attributes, const std::vector<std::vector<uint8_t>>& buffers,
                            const std::vector<BufferView>& views, const std::vector<Accessor>& accessors,
                            size_t jointCount, GltfPrimitiveInfluences& prim)
        {
            int jointsIndex = -1;
            int weightsIndex = -1;
            if (!GetIndex(attributes, "JOINTS_0", jointsIndex) || !GetIndex(attributes, "WEIGHTS_0", weightsIndex) ||
                !ValidAccessor(jointsIndex, accessors, views, buffers) ||
                !ValidAccessor(weightsIndex, accessors, views, buffers))
                return;

            const Accessor& jacc = accessors[jointsIndex];
            const Accessor& wacc = accessors[weightsIndex];
            if (!IsJointType(jacc.componentType) || !IsWeightType(wacc.componentType) ||
                jacc.type != "VEC4" || wacc.type != "VEC4")
                return;

            const BufferView& jview = views[jacc.bufferView];
            const BufferView& wview = views[wacc.bufferView];
            const std::vector<uint8_t>& jbuf = buffers[jview.buffer];
            const std::vector<uint8_t>& wbuf = buffers[wview.buffer];
            const size_t jcomp = ComponentSize(jacc.componentType);
            const size_t wcomp = ComponentSize(wacc.componentType);

            for (size_t v = 0; v < prim.vertexCount; ++v)
            {
                const uint8_t* jp = ElementPtr(jbuf, jview, jacc, v, jcomp * 4);
                const uint8_t* wp = ElementPtr(wbuf, wview, wacc, v, wcomp * 4);
                if (!jp || !wp)
                    continue;

                uint16_t j[4];
                float w[4];
                for (int c = 0; c < 4; ++c)
                {
                    if (jacc.componentType == COMPONENT_UNSIGNED_SHORT)
                    {
                        uint16_t value;
                        std::memcpy(&value, jp + c * jcomp, sizeof(value));
                        j[c] = value;
                    }
                    else
                    {
                        j[c] = jp[c * jcomp];
                    }
                    w[c] = ReadWeight(wp + c * wcomp, wacc.componentType);
                    if (!(w[c] > 0.0f))
                        w[c] = 0.0f;
                    if (j[c] >= jointCount)
                    {
                        j[c] = 0;
                        w[c] = 0.0f;
                    }
                }

                const float sum = w[0] + w[1] + w[2] + w[3];
                if (sum <= 1e-8f)
                {
                    for (int c = 0; c < 4; ++c)
                    {
                        j[c] = 0;
                        w[c] = 0.0f;
                    }
                    w[0] = 1.0f;
                }
                else
                {
                    const float inv = 1.0f / sum;
                    for (int c = 0; c < 4; ++c)
                        w[c] *= inv;
                }

                for (int c = 0; c < 4; ++c)
                {
                    prim.joints[v * 4 + c] = j[c];
                    prim.weights[v * 4 + c] = w[c];
                }
            }
        }

        std::vector<int> BuildMeshSkinTable(const rapidjson::Document& doc, size_t meshCount, size_t skinCount)
        {
            std::vector<int> meshSkin(meshCount, -1);
            std::vector<bool> seen(meshCount, false);
            if (!doc.HasMember("nodes") || !doc["nodes"].IsArray())
                return meshSkin;
            for (const auto& node : doc["nodes"].GetArray())
            {
                int mesh = -1;
                if (!GetIndex(node, "mesh", mesh) || mesh < 0 || static_cast<size_t>(mesh) >= meshCount ||
                    seen[mesh])
                    continue;
                seen[mesh] = true;
                int skin = -1;
                if (GetIndex(node, "skin", skin) && skin >= 0 && static_cast<size_t>(skin) < skinCount)
                    meshSkin[mesh] = skin;
            }
            return meshSkin;
        }

        void ReadPrimitives(const rapidjson::Document& doc, const std::vector<std::vector<uint8_t>>& buffers,
                            const std::vector<BufferView>& views, const std::vector<Accessor>& accessors,
                            GltfSkinRig& out)
        {
            if (!doc.HasMember("meshes") || !doc["meshes"].IsArray())
                return;
            const auto& meshes = doc["meshes"];
            const std::vector<int> meshSkin = BuildMeshSkinTable(doc, meshes.Size(), out.skins.size());

            for (rapidjson::SizeType m = 0; m < meshes.Size(); ++m)
            {
                const auto& mesh = meshes[m];
                if (!mesh.IsObject() || !mesh.HasMember("primitives") || !mesh["primitives"].IsArray())
                    continue;
                for (const auto& primitive : mesh["primitives"].GetArray())
                {
                    if (!primitive.IsObject() || !primitive.HasMember("attributes") ||
                        !primitive["attributes"].IsObject())
                        continue;
                    const auto& attributes = primitive["attributes"];

                    int posIndex = -1;
                    if (!GetIndex(attributes, "POSITION", posIndex) ||
                        !ValidAccessor(posIndex, accessors, views, buffers))
                        continue;

                    GltfPrimitiveInfluences prim;
                    prim.vertexCount = accessors[posIndex].count;
                    prim.skin = meshSkin[m];
                    prim.joints.assign(prim.vertexCount * 4, 0);
                    prim.weights.assign(prim.vertexCount * 4, 0.0f);

                    if (prim.skin >= 0)
                    {
                        FillInfluences(attributes, buffers, views, accessors,
                                       out.skins[prim.skin].joints.size(), prim);
                    }
                    out.primitives.push_back(std::move(prim));
                }
            }
        }
    }

    namespace
    {
        void ReadFloat(const rapidjson::Value& obj, const char* key, float& out)
        {
            if (obj.HasMember(key) && obj[key].IsNumber())
                out = obj[key].GetFloat();
        }

        void ReadXyz(const rapidjson::Value& obj, const char* key, Gameplay::Vec3& out)
        {
            if (!obj.HasMember(key) || !obj[key].IsObject())
                return;
            ReadFloat(obj[key], "x", out.x);
            ReadFloat(obj[key], "y", out.y);
            ReadFloat(obj[key], "z", out.z);
        }

        void ReadInts(const rapidjson::Value& obj, const char* key, std::vector<int>& out)
        {
            if (!obj.HasMember(key) || !obj[key].IsArray())
                return;
            for (const auto& v : obj[key].GetArray())
            {
                if (v.IsInt())
                    out.push_back(v.GetInt());
            }
        }

        // VRM 0.x spring bones. The JSON spells the stiffness key "stiffiness". Node indices are checked
        // by SpringBoneSolver::Init.
        void ReadVrmSprings(const rapidjson::Document& doc, GltfSkinRig& out)
        {
            if (!doc.HasMember("extensions") || !doc["extensions"].IsObject())
                return;
            const auto& ext = doc["extensions"];
            if (!ext.HasMember("VRM") || !ext["VRM"].IsObject())
                return;
            const auto& vrm = ext["VRM"];
            if (!vrm.HasMember("secondaryAnimation") || !vrm["secondaryAnimation"].IsObject())
                return;
            const auto& secondary = vrm["secondaryAnimation"];

            if (secondary.HasMember("colliderGroups") && secondary["colliderGroups"].IsArray())
            {
                for (const auto& src : secondary["colliderGroups"].GetArray())
                {
                    Gameplay::SpringBoneColliderGroup group;
                    if (src.IsObject())
                    {
                        GetIndex(src, "node", group.node);
                        if (src.HasMember("colliders") && src["colliders"].IsArray())
                        {
                            for (const auto& c : src["colliders"].GetArray())
                            {
                                if (!c.IsObject())
                                    continue;
                                Gameplay::SpringBoneSphere sphere;
                                ReadXyz(c, "offset", sphere.offset);
                                ReadFloat(c, "radius", sphere.radius);
                                group.spheres.push_back(sphere);
                            }
                        }
                    }
                    // Kept even when empty so that bone groups' indices stay aligned.
                    out.springs.colliderGroups.push_back(std::move(group));
                }
            }

            if (secondary.HasMember("boneGroups") && secondary["boneGroups"].IsArray())
            {
                for (const auto& src : secondary["boneGroups"].GetArray())
                {
                    if (!src.IsObject())
                        continue;
                    Gameplay::SpringBoneGroup group;
                    ReadFloat(src, "stiffiness", group.stiffness);
                    ReadFloat(src, "dragForce", group.drag);
                    ReadFloat(src, "gravityPower", group.gravityPower);
                    ReadXyz(src, "gravityDir", group.gravityDir);
                    ReadFloat(src, "hitRadius", group.hitRadius);
                    ReadInts(src, "bones", group.roots);
                    ReadInts(src, "colliderGroups", group.colliderGroups);
                    if (!group.roots.empty())
                        out.springs.groups.push_back(std::move(group));
                }
            }
        }
    }

    int GltfSkinRig::FindNode(const std::string& name) const
    {
        for (size_t i = 0; i < nodes.size(); ++i)
        {
            if (nodes[i].name == name)
                return static_cast<int>(i);
        }
        return -1;
    }

    bool ReadGltfSkinRig(const std::string& path, GltfSkinRig& out, std::string& error)
    {
        out = {};
        error.clear();

        std::vector<uint8_t> fileBytes;
        if (!ReadFileBytes(std::filesystem::path(path), fileBytes) || fileBytes.empty())
        {
            error = "read failed";
            return false;
        }

        const bool isGlb = fileBytes.size() >= 4 && fileBytes[0] == 'g' && fileBytes[1] == 'l' &&
                           fileBytes[2] == 'T' && fileBytes[3] == 'F';
        std::string jsonText;
        std::vector<uint8_t> glbBin;
        if (isGlb)
        {
            if (!ParseGlbContainer(fileBytes, jsonText, glbBin))
            {
                error = "bad glb container";
                return false;
            }
        }
        else
        {
            jsonText.assign(fileBytes.begin(), fileBytes.end());
        }

        rapidjson::Document doc;
        doc.Parse(jsonText.c_str());
        if (doc.HasParseError() || !doc.IsObject())
        {
            error = "bad json";
            return false;
        }

        std::vector<std::vector<uint8_t>> buffers;
        std::vector<BufferView> views;
        std::vector<Accessor> accessors;
        ParseBuffersViewsAccessors(doc, std::filesystem::path(path).parent_path(), isGlb, glbBin,
                                   buffers, views, accessors);

        ReadNodes(doc, out);
        ReadSkins(doc, buffers, views, accessors, out);
        ReadPrimitives(doc, buffers, views, accessors, out);
        ReadVrmSprings(doc, out);

        if (out.primitives.empty())
        {
            error = "no primitives";
            return false;
        }
        return true;
    }
}
