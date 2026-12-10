#pragma once

#include "Application/Placement/PlacementTransform.h"

#include <cstdint>
#include <functional>
#include <limits>
#include <string>
#include <vector>

namespace SasamiEngine::inline Application::Placement
{
    // Rule-based scatter in two steps, both pure data like ScatterByDensity: Poisson-disk points on
    // a rectangle of the XZ plane, then per-point rules (density map, snap to a surface, height
    // range, slope limit, tilt toward the surface normal) that keep or drop each point and turn the
    // kept ones into instance matrices for StaticModel::SetInstanceTransforms / scene.save.
    struct PlacementRect
    {
        float minX = 0.0f;
        float minZ = 0.0f;
        float maxX = 1.0f;
        float maxZ = 1.0f;
    };

    struct PlacementPoint
    {
        float x = 0.0f;
        float z = 0.0f;
    };

    // Bridson, "Fast Poisson Disk Sampling in Arbitrary Dimensions", SIGGRAPH 2007 sketches:
    // background grid of cell radius/sqrt(2), k = 30 annulus candidates per active point. Every pair
    // of returned points is at least `radius` apart and, unless maxPoints cut the run short, every
    // point of the rectangle is within 2 * radius of one. Deterministic for a given (rect, radius,
    // seed). Returns nothing for a non-positive radius or an empty rectangle; `outGridTooLarge`
    // (optional) is set when the background grid would exceed kMaxPoissonGridCells (radius too small
    // for the rect).
    constexpr uint64_t kMaxPoissonGridCells = 64ull * 1024ull * 1024ull;
    constexpr uint32_t kMaxRulePlacements = 10000000; // scene.place's default and largest maxCount
    std::vector<PlacementPoint> PoissonDiskPoints(const PlacementRect& rect, float radius, uint32_t seed,
                                                  uint32_t maxPoints, bool* outGridTooLarge = nullptr);

    struct SurfaceHit
    {
        float y = 0.0f;
        float normal[3] = { 0.0f, 1.0f, 0.0f }; // unit, facing up (normal[1] >= 0)
    };
    // Surface straight below (x, z); false when there is none.
    using SurfaceQuery = std::function<bool(float x, float z, SurfaceHit& out)>;

    struct PlacementRules
    {
        // Optional density map over the same rectangle: RGBA8, row-major, row 0 = minZ, R channel,
        // kept with probability R / 255 (same sampling as ScatterByDensity).
        const uint8_t* densityRgba = nullptr;
        uint32_t densityWidth  = 0;
        uint32_t densityHeight = 0;

        SurfaceQuery surface;  // empty = flat ground at fixedY with an up normal
        float fixedY = 0.0f;

        float heightMin = -std::numeric_limits<float>::infinity();
        float heightMax =  std::numeric_limits<float>::infinity();
        float maxSlopeRadians = 3.14159265f; // angle between the surface normal and +Y

        float alignToNormal = 0.0f; // 0 = upright (+Y), 1 = local +Y along the surface normal
        uint32_t seed = 0;
        float scaleMin = 1.0f;
        float scaleMax = 1.0f;
        bool  randomYaw = true;
    };

    struct PlacementRuleStats
    {
        uint32_t candidates = 0;
        uint32_t rejectedDensity = 0;
        uint32_t rejectedNoSurface = 0;
        uint32_t rejectedHeight = 0;
        uint32_t rejectedSlope = 0;
    };

    // Every point draws the same three random numbers (density, yaw, scale) whether or not it is
    // kept, so changing one rule does not reshuffle the yaw/scale of the points that survive.
    std::vector<PlacementMatrix> ApplyPlacementRules(const std::vector<PlacementPoint>& points, const PlacementRect& rect,
                                                     const PlacementRules& rules, PlacementRuleStats& stats);

    // Poisson spacing, determinism, every rule, and the snap path through TriangleBvh::RaycastDown.
    // Returns the number of passed checks; `failed` lists the failed ones (empty = all passed).
    int RunPlacementSelfTest(std::string& failed);
}

namespace SasamiEngine::inline Application { using namespace Placement; }
