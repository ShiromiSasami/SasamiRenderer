#pragma once

#include <string>

namespace SasamiEngine::inline Renderer::Lightmap
{
    // CPU checks of UnwrapLightmapAtlas + BakeLightmapTexels on procedural meshes (a unit cube, a
    // scaled and rotated cube, a subdivided plane). Returns "OK checks=N ..." or "FAIL <check> ...".
    std::string RunLightmapSelfTest();
}
