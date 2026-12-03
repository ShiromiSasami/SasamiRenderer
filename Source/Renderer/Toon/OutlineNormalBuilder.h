#pragma once

#include <array>
#include <string>
#include <vector>

#include "Renderer/Structures/Mesh.h"

namespace SasamiEngine::Renderer
{
    // Smooth normals for the inverted-hull toon outline. A mesh with hard edges stores one vertex per
    // (position, face normal), so pushing each copy along its own normal tears the hull open at every
    // crease and the outline breaks there. This welds vertices by position and gives every copy the same
    // angle-weighted average of the incident face normals (Thuermer & Wuethrich 1998), the "smoothed
    // normal baked for the outline" used by UnityChanToonShader / Guilty Gear Xrd style pipelines.
    // Positions are welded on a grid of `weldTolerance` (object units); degenerate triangles are skipped.
// Face normals are oriented by their corners' shading normals, so the winding convention does not matter.
    // Returns one unit normal per vertex; a vertex whose welded sum is zero keeps its own normal.
    std::vector<std::array<float, 3>> BuildOutlineNormals(const Mesh& mesh, float weldTolerance = 1e-5f);

    // CPU check: a split-normal cube must get the same outline normal on all copies of a corner.
    // Returns "ok checks=N" or "FAIL ...".
    std::string RunOutlineNormalSelfTest();
}

// Same reason as the Foundation headers: the directive sits on
// SasamiEngine so that anything nested under it finds these names by enclosing-namespace lookup.
namespace SasamiEngine { using namespace Renderer; }
