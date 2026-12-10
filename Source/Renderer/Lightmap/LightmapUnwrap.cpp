#include "Renderer/Lightmap/LightmapUnwrap.h"

#include "xatlas/xatlas.h"

#include <memory>
#include <sstream>

namespace SasamiEngine::inline Renderer::Lightmap
{
    namespace
    {
        struct AtlasDeleter
        {
            void operator()(xatlas::Atlas* atlas) const { xatlas::Destroy(atlas); }
        };

        void TransformPoint(const float m[16], const float p[3], float out[3])
        {
            for (int c = 0; c < 3; ++c)
                out[c] = p[0] * m[c] + p[1] * m[4 + c] + p[2] * m[8 + c] + m[12 + c];
        }

        // Direction only; the normals are a chart-seam hint for xatlas, so the upper 3x3 is enough
        // (non-uniform scale bends them slightly, which only moves the seams).
        void TransformDirection(const float m[16], const float d[3], float out[3])
        {
            for (int c = 0; c < 3; ++c)
                out[c] = d[0] * m[c] + d[1] * m[4 + c] + d[2] * m[8 + c];
        }

        void SetError(std::string* outError, const std::string& text)
        {
            if (outError)
                *outError = text;
        }
    }

    bool UnwrapLightmapAtlas(const std::vector<LightmapUnwrapInput>& inputs,
                             const LightmapUnwrapSettings& settings,
                             LightmapAtlasLayout& outLayout,
                             std::string* outError)
    {
        outLayout = {};
        if (inputs.empty()) {
            SetError(outError, "no meshes");
            return false;
        }

        std::unique_ptr<xatlas::Atlas, AtlasDeleter> atlas(xatlas::Create());
        std::vector<float> positions;
        std::vector<float> normals;
        for (size_t meshIndex = 0; meshIndex < inputs.size(); ++meshIndex) {
            const LightmapUnwrapInput& input = inputs[meshIndex];
            const Mesh* mesh = input.mesh;
            if (!mesh || mesh->vertices.empty() || mesh->indices.empty() || mesh->indices.size() % 3 != 0) {
                std::ostringstream text;
                text << "mesh " << meshIndex << " is not an indexed triangle list";
                SetError(outError, text.str());
                return false;
            }

            const size_t vertexCount = mesh->vertices.size();
            positions.resize(vertexCount * 3);
            normals.resize(vertexCount * 3);
            for (size_t v = 0; v < vertexCount; ++v) {
                TransformPoint(input.objectToWorld, mesh->vertices[v].position, &positions[v * 3]);
                TransformDirection(input.objectToWorld, mesh->vertices[v].normal, &normals[v * 3]);
            }

            xatlas::MeshDecl decl;
            decl.vertexPositionData = positions.data();
            decl.vertexPositionStride = sizeof(float) * 3;
            decl.vertexNormalData = normals.data();
            decl.vertexNormalStride = sizeof(float) * 3;
            decl.vertexCount = static_cast<uint32_t>(vertexCount);
            decl.indexData = mesh->indices.data();
            decl.indexCount = static_cast<uint32_t>(mesh->indices.size());
            decl.indexFormat = xatlas::IndexFormat::UInt32;

            // AddMesh copies the arrays, so positions/normals can be reused for the next mesh.
            const xatlas::AddMeshError error = xatlas::AddMesh(atlas.get(), decl, static_cast<uint32_t>(inputs.size()));
            if (error != xatlas::AddMeshError::Success) {
                std::ostringstream text;
                text << "xatlas rejected mesh " << meshIndex << " (error " << static_cast<int>(error) << ")";
                SetError(outError, text.str());
                return false;
            }
        }

        xatlas::ChartOptions chartOptions;
        chartOptions.maxIterations = settings.chartIterations > 0 ? settings.chartIterations : 1;

        xatlas::PackOptions packOptions;
        packOptions.padding = settings.padding;
        packOptions.texelsPerUnit = settings.texelsPerUnit;
        // A fixed resolution together with texelsPerUnit would split the result into several
        // pages; one page is all this stage supports, so the resolution only steers the estimate.
        packOptions.resolution = settings.texelsPerUnit > 0.0f ? 0u : settings.resolution;
        packOptions.maxChartSize = settings.maxChartSize;
        packOptions.bilinear = true;
        packOptions.bruteForce = settings.bruteForcePack;

        xatlas::Generate(atlas.get(), chartOptions, packOptions);

        if (atlas->width == 0 || atlas->height == 0) {
            SetError(outError, "xatlas produced an empty atlas");
            return false;
        }
        if (atlas->atlasCount > 1) {
            std::ostringstream text;
            text << "xatlas needed " << atlas->atlasCount << " pages; lower tpu or raise res";
            SetError(outError, text.str());
            return false;
        }
        if (atlas->meshCount != inputs.size()) {
            SetError(outError, "xatlas mesh count mismatch");
            return false;
        }

        outLayout.width = atlas->width;
        outLayout.height = atlas->height;
        outLayout.texelsPerUnit = atlas->texelsPerUnit;
        outLayout.utilization = atlas->utilization ? atlas->utilization[0] : 0.0f;
        outLayout.chartCount = atlas->chartCount;
        outLayout.meshes.resize(inputs.size());

        const float invWidth = 1.0f / static_cast<float>(atlas->width);
        const float invHeight = 1.0f / static_cast<float>(atlas->height);
        for (uint32_t meshIndex = 0; meshIndex < atlas->meshCount; ++meshIndex) {
            const xatlas::Mesh& source = atlas->meshes[meshIndex];
            LightmapMeshLayout& layout = outLayout.meshes[meshIndex];
            layout.chartCount = source.chartCount;
            layout.sourceVertex.resize(source.vertexCount);
            layout.uv2.resize(static_cast<size_t>(source.vertexCount) * 2);
            for (uint32_t v = 0; v < source.vertexCount; ++v) {
                const xatlas::Vertex& vertex = source.vertexArray[v];
                layout.sourceVertex[v] = vertex.xref;
                // Faces xatlas could not chart (degenerate) keep uv (0,0) and atlasIndex -1; the
                // bake skips them because their UV triangle has no area.
                layout.uv2[v * 2 + 0] = vertex.uv[0] * invWidth;
                layout.uv2[v * 2 + 1] = vertex.uv[1] * invHeight;
            }
            layout.indices.assign(source.indexArray, source.indexArray + source.indexCount);
        }
        return true;
    }

    Mesh BuildLightmapVertexOrder(const Mesh& source, const LightmapMeshLayout& layout)
    {
        Mesh result;
        result.vertices.resize(layout.sourceVertex.size());
        for (size_t v = 0; v < layout.sourceVertex.size(); ++v)
            result.vertices[v] = source.vertices[layout.sourceVertex[v]];
        result.indices = layout.indices;
        return result;
    }
}
