#pragma once

#include <string>

namespace SasamiEngine::Renderer::SurfaceCache
{
    // CPU checks of BuildMeshCards on procedural meshes (a unit cube, a scaled and rotated cube, a
    // flat plane, a cube with a hidden cube inside). Returns "OK checks=N ..." or "FAIL <check> ...".
    std::string RunSurfaceCacheSelfTest();
}

namespace SasamiEngine { using namespace Renderer; }
