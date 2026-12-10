#include "Renderer/Scene/LocalShadowAtlas.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace SasamiEngine::inline Renderer::Scene::LocalShadowAtlas
{
    namespace
    {
        uint32_t FloorPowerOfTwo(uint32_t v)
        {
            uint32_t p = 1u;
            while ((p << 1u) != 0u && (p << 1u) <= v)
            {
                p <<= 1u;
            }
            return p;
        }

        uint32_t BlockWidth(const Request& r, uint32_t tile) { return r.point ? tile * kPointBlockColumns : tile; }
        uint32_t BlockHeight(const Request& r, uint32_t tile) { return r.point ? tile * kPointBlockRows : tile; }

        // One shelf pass over `order`; returns how many blocks were placed (the rest get tileSize 0).
        uint32_t ShelfPack(uint32_t atlasSize,
                           const std::vector<Request>& requests,
                           const std::vector<uint32_t>& tiles,
                           const std::vector<uint32_t>& order,
                           std::vector<Placement>& out)
        {
            uint32_t placed = 0;
            uint32_t shelfX = 0;
            uint32_t shelfY = 0;
            uint32_t shelfHeight = 0;
            for (uint32_t i : order)
            {
                const uint32_t w = BlockWidth(requests[i], tiles[i]);
                const uint32_t h = BlockHeight(requests[i], tiles[i]);
                out[i] = {};
                if (w > atlasSize || h > atlasSize)
                {
                    continue;
                }
                if (shelfX + w > atlasSize)
                {
                    shelfY += shelfHeight;
                    shelfX = 0;
                    shelfHeight = 0;
                }
                // Blocks come tallest first, so a block taller than the open shelf only occurs on an empty shelf.
                if (shelfY + h > atlasSize)
                {
                    continue;
                }
                out[i] = { shelfX, shelfY, tiles[i] };
                shelfX += w;
                shelfHeight = std::max(shelfHeight, h);
                ++placed;
            }
            return placed;
        }
    }

    uint32_t DesiredTileSize(float screenRatio, uint32_t previousTileSize)
    {
        const float ratio = std::isfinite(screenRatio) ? std::clamp(screenRatio, 0.0f, 1.0f) : 1.0f;
        const float ideal = static_cast<float>(kMaxTileSize) * ratio;
        const uint32_t floored = std::clamp(FloorPowerOfTwo(static_cast<uint32_t>(ideal)), kMinTileSize, kMaxTileSize);
        if (previousTileSize >= kMinTileSize && previousTileSize <= kMaxTileSize && floored < previousTileSize &&
            ideal >= 0.8f * static_cast<float>(previousTileSize))
        {
            return previousTileSize;
        }
        return floored;
    }

    PackResult Pack(uint32_t atlasSize,
                    uint32_t minTileSize,
                    const std::vector<Request>& requests,
                    std::vector<Placement>& outPlacements)
    {
        PackResult result;
        const size_t count = requests.size();
        outPlacements.assign(count, {});
        if (count == 0)
        {
            return result;
        }

        std::vector<uint32_t> tiles(count);
        for (size_t i = 0; i < count; ++i)
        {
            tiles[i] = std::max(requests[i].tileSize, minTileSize);
        }

        std::vector<uint32_t> order(count);
        for (;;)
        {
            std::iota(order.begin(), order.end(), 0u);
            std::stable_sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) {
                const uint32_t ha = BlockHeight(requests[a], tiles[a]);
                const uint32_t hb = BlockHeight(requests[b], tiles[b]);
                if (ha != hb)
                {
                    return ha > hb;
                }
                return BlockWidth(requests[a], tiles[a]) > BlockWidth(requests[b], tiles[b]);
            });
            result.placed = ShelfPack(atlasSize, requests, tiles, order, outPlacements);
            if (result.placed == count)
            {
                return result;
            }

            const uint32_t largest = *std::max_element(tiles.begin(), tiles.end());
            if (largest <= minTileSize)
            {
                return result;   // every tile is at the minimum: the lowest-priority blocks stay unplaced
            }
            for (uint32_t& t : tiles)
            {
                if (t == largest)
                {
                    t /= 2u;
                }
            }
            ++result.shrinkSteps;
        }
    }

    void SpotBoundingSphere(const float pos[3], const float dir[3], float range, float halfAngle,
                            float outCenter[3], float& outRadius)
    {
        constexpr float kQuarterPi = 0.78539816f;
        constexpr float kHalfPi = 1.57079633f;
        float offset = 0.0f;
        if (!(halfAngle < kHalfPi))
        {
            outRadius = range;   // a hemisphere or wider: the whole influence sphere
        }
        else if (halfAngle > kQuarterPi)
        {
            offset = range * std::cos(halfAngle);
            outRadius = range * std::sin(halfAngle);
        }
        else
        {
            offset = range / (2.0f * std::cos(halfAngle));
            outRadius = offset;
        }
        for (int i = 0; i < 3; ++i)
        {
            outCenter[i] = pos[i] + dir[i] * offset;
        }
    }

    bool SelfTest(std::string& outReport)
    {
        bool ok = true;
        auto fail = [&](const std::string& what) {
            ok = false;
            outReport += "FAIL " + what + "\n";
        };

        // 9 spots + 5 points asking for the maximum all fit, as powers of two >= min, without overlap.
        {
            std::vector<Request> requests;
            for (int i = 0; i < 9; ++i) requests.push_back({ kMaxTileSize, false });
            for (int i = 0; i < 5; ++i) requests.push_back({ kMaxTileSize, true });
            std::vector<Placement> placements;
            const PackResult r = Pack(kAtlasSize, kMinTileSize, requests, placements);
            if (r.placed != requests.size())
            {
                fail("9 spots + 5 points: placed " + std::to_string(r.placed));
            }
            for (size_t i = 0; i < requests.size(); ++i)
            {
                const Placement& a = placements[i];
                if (a.tileSize < kMinTileSize || (a.tileSize & (a.tileSize - 1u)) != 0u)
                {
                    fail("tile " + std::to_string(i) + " size " + std::to_string(a.tileSize));
                    continue;
                }
                const uint32_t aw = BlockWidth(requests[i], a.tileSize);
                const uint32_t ah = BlockHeight(requests[i], a.tileSize);
                if (a.x + aw > kAtlasSize || a.y + ah > kAtlasSize)
                {
                    fail("tile " + std::to_string(i) + " outside the atlas");
                }
                for (size_t j = i + 1; j < requests.size(); ++j)
                {
                    const Placement& b = placements[j];
                    if (b.tileSize == 0u)
                    {
                        continue;
                    }
                    const uint32_t bw = BlockWidth(requests[j], b.tileSize);
                    const uint32_t bh = BlockHeight(requests[j], b.tileSize);
                    if (a.x < b.x + bw && b.x < a.x + aw && a.y < b.y + bh && b.y < a.y + ah)
                    {
                        fail("tiles " + std::to_string(i) + " and " + std::to_string(j) + " overlap");
                    }
                }
            }
            // The cap (32 spots + 16 points) also fits.
            std::vector<Request> cap;
            for (int i = 0; i < 32; ++i) cap.push_back({ kMaxTileSize, false });
            for (int i = 0; i < 16; ++i) cap.push_back({ kMaxTileSize, true });
            if (Pack(kAtlasSize, kMinTileSize, cap, placements).placed != cap.size())
            {
                fail("32 spots + 16 points do not fit");
            }
        }

        // Sizing and the downward hysteresis.
        struct SizeCase { float ratio; uint32_t previous; uint32_t expected; };
        const SizeCase sizeCases[] = {
            { 1.0f, 0u, 2048u }, { 0.0f, 0u, 64u }, { 0.3f, 0u, 512u },
            { 0.45f, 1024u, 1024u }, { 0.35f, 1024u, 512u }, { 0.9f, 512u, 1024u },
        };
        for (const SizeCase& c : sizeCases)
        {
            const uint32_t got = DesiredTileSize(c.ratio, c.previous);
            if (got != c.expected)
            {
                fail("DesiredTileSize(" + std::to_string(c.ratio) + ", " + std::to_string(c.previous) + ") = " +
                     std::to_string(got) + ", expected " + std::to_string(c.expected));
            }
        }

        // A full atlas drops the lowest-priority block only after shrinking to the minimum.
        {
            const std::vector<Request> requests = { { 128u, true }, { 128u, true }, { 128u, true } };
            std::vector<Placement> placements;
            const PackResult r = Pack(256u, 64u, requests, placements);
            if (r.placed != 2u || placements[2].tileSize != 0u || placements[0].tileSize != 64u)
            {
                fail("drop path: placed " + std::to_string(r.placed));
            }
        }

        // Cone bounds contain apex, axis tip and rim, and are tighter than the influence sphere for narrow cones.
        for (float deg : { 10.0f, 30.0f, 45.0f, 60.0f, 80.0f })
        {
            const float a = deg * 3.14159265f / 180.0f;
            const float pos[3] = { 1.0f, 2.0f, 3.0f };
            const float dir[3] = { 0.0f, 0.0f, 1.0f };
            const float range = 10.0f;
            float c[3];
            float radius = 0.0f;
            SpotBoundingSphere(pos, dir, range, a, c, radius);
            auto inside = [&](float x, float y, float z) {
                const float dx = x - c[0], dy = y - c[1], dz = z - c[2];
                return std::sqrt(dx * dx + dy * dy + dz * dz) <= radius * 1.0001f + 1e-4f;
            };
            const float rimZ = range * std::cos(a);
            const float rimR = range * std::sin(a);
            if (!inside(pos[0], pos[1], pos[2]) || !inside(pos[0], pos[1], pos[2] + range) ||
                !inside(pos[0] + rimR, pos[1], pos[2] + rimZ) || !inside(pos[0], pos[1] - rimR, pos[2] + rimZ) ||
                !(radius <= range * 1.0001f))
            {
                fail("SpotBoundingSphere " + std::to_string(deg) + " deg");
            }
        }

        if (ok)
        {
            outReport += "all passed\n";
        }
        return ok;
    }
}
