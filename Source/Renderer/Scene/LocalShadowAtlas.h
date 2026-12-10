#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace SasamiEngine::inline Renderer::Scene
{
    // Spot / point light shadow atlas planning (task 20261204-local-shadow-atlas). Pure CPU code, checked by
    // `render.localshadowatlas selftest`; ShadowMapManager owns the texture and LightSystem renders into it.
    //
    // Prior art (engine manuals): Godot's positional shadow atlas hands larger cells to lights that cover more of
    // the screen and moves a light down a size when its quadrant is full; Unity HDRP renders every punctual shadow
    // into one fixed atlas and, with Dynamic Rescale, shrinks the maps that do not fit instead of dropping them.
    // Here: one kAtlasSize^2 D16 texture, square power-of-two tiles (a point light takes a 3 x 2 block of six face
    // tiles), sized by the light's angular size on screen, shelf-packed tallest first. When they do not fit, every
    // tile of the largest size is halved and the packing retried, down to kMinTileSize; only what still does not fit
    // at that size goes unshadowed (and is reported, see Pack).
    namespace LocalShadowAtlas
    {
        constexpr uint32_t kAtlasSize = 8192u;
        constexpr uint32_t kMaxTileSize = 2048u;
        constexpr uint32_t kMinTileSize = 64u;
        constexpr uint32_t kPointBlockColumns = 3u;
        constexpr uint32_t kPointBlockRows = 2u;

        struct Request
        {
            uint32_t tileSize = 0;   // power of two
            bool point = false;      // six face tiles in a 3 x 2 block, face f at (f % 3, f / 3)
        };

        struct Placement
        {
            uint32_t x = 0;
            uint32_t y = 0;
            uint32_t tileSize = 0;   // 0 = did not fit even at the minimum size
        };

        struct PackResult
        {
            uint32_t placed = 0;
            uint32_t shrinkSteps = 0;   // how many times the largest tiles were halved
        };

        // Tile size for a light whose bounding sphere subtends screenRatio = radius / distance (1 with the camera
        // inside it): kMaxTileSize x ratio rounded down to a power of two, clamped to [kMinTileSize, kMaxTileSize].
        // A light keeps previousTileSize until the ideal size falls below 0.8 x previous, so a light sitting on a
        // power-of-two boundary does not switch resolution every frame. previousTileSize 0 = no history.
        uint32_t DesiredTileSize(float screenRatio, uint32_t previousTileSize);

        // Places requests (in priority order; equal sizes keep that order) into an atlasSize^2 atlas. Tiles that
        // do not fit are halved largest first, never below minTileSize. outPlacements has one entry per request.
        PackResult Pack(uint32_t atlasSize,
                        uint32_t minTileSize,
                        const std::vector<Request>& requests,
                        std::vector<Placement>& outPlacements);

        // Bounding sphere of a spot cone (apex pos, unit dir, length range, half angle), as in Wronski 2016
        // "Cull that cone": wide cones use the cap circle, narrow ones the sphere through apex and cap rim.
        void SpotBoundingSphere(const float pos[3], const float dir[3], float range, float halfAngle,
                                float outCenter[3], float& outRadius);

        // Packing, sizing and cone bounds checks. Returns true when all pass; outReport lists the failures.
        bool SelfTest(std::string& outReport);
    }
}

namespace SasamiEngine::inline Renderer { using namespace Scene; }
