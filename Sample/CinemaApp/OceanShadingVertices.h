#pragma once

#include "Application/RenderTypes/Meshes.h"
#include "Application/RenderTypes/Ocean.h"

#include <vector>

namespace SasamiEngine::Sample::Cinema
{
    // Copies the ocean mesh's vertices for OceanSurfaceRenderPass and replaces the colour with the shader's
    // inputs (OceanSurface_VS): r = foam 0..1, g = water depth to the sea bed under the displaced vertex (m),
    // b = height above restLevel (m). Positions, normals and uvs are kept.
    void PackOceanShadingVertices(const Mesh& mesh, const std::vector<float>& foam, Application::Ocean::SeaBedFunction seaBed,
                                  float restLevel, std::vector<Vertex>& out);
}
