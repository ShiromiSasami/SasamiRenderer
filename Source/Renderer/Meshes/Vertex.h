#pragma once

namespace SasamiEngine::inline Renderer::Meshes
{
    struct Vertex
    {
        float position[3];
        float normal[3];
        float color[4];
        float uv[2];
    };
}

namespace SasamiEngine { using namespace Renderer::Meshes; }
