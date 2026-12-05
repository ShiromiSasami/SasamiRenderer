#include "RockFoamBuffer.h"

#include "Application/Debug/RemoteControl/DebugCommandArgs.h"
#include "Application/RenderTypes/Ocean.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <optional>

namespace SasamiEngine::Sample::Wave
{
    using namespace Application::Ocean;

    float RockWaterlineDistance(const FlipRock& rock, float x, float y, float z)
    {
        const float dx = x - rock.center[0];
        const float dz = z - rock.center[2];
        // Above the equator the cut shrinks with the dome; below it the rock is a vertical wall.
        const float t = (y - rock.center[1]) / (std::max)(rock.radius[1], 1e-4f);
        const float s = t > 0.0f ? std::sqrt((std::max)(1.0f - t * t, 0.0f)) : 1.0f;
        const float ax = rock.radius[0] * s;
        const float az = rock.radius[2] * s;
        if (ax < 1e-3f || az < 1e-3f) {
            return std::sqrt(dx * dx + dz * dz);   // over the top: distance to the summit column
        }
        const float k = std::sqrt((dx / ax) * (dx / ax) + (dz / az) * (dz / az));
        return (k - 1.0f) * (std::min)(ax, az);
    }

    void RockFoamBuffer::Update(const Mesh& mesh, const std::vector<float>& jacobian, uint32_t side, float cellSize,
        const std::vector<FlipRock>& rocks, float dt)
    {
        const auto start = std::chrono::steady_clock::now();
        const size_t count = size_t(side) * side;
        if (mesh.vertices.size() != count || jacobian.size() != count) {
            return;
        }
        if (m_foam.size() != count) {
            m_foam.assign(count, 0.0f);
        }
        if (dt > 0.0f) {
            const RockFoamSettings& s = m_settings;
            const float range = (std::max)(s.range, 1e-3f);
            const float heightScale = (std::max)(s.heightScale, 1e-3f);
            // Inject: rock proximity (1 at the outline, 0 at `range`) squared, times the wave activity.
            if (!rocks.empty()) {
                for (size_t i = 0; i < count; ++i) {
                    const float* p = mesh.vertices[i].position;
                    float d = 1e9f;
                    for (const FlipRock& rock : rocks) {
                        d = (std::min)(d, RockWaterlineDistance(rock, p[0], p[1], p[2]));
                    }
                    const float proximity = std::clamp(1.0f - d / range, 0.0f, 1.0f);
                    if (proximity <= 0.0f) {
                        continue;
                    }
                    const float activity = std::clamp(p[1] / heightScale + (1.0f - jacobian[i]), 0.0f, 1.0f);
                    m_foam[i] = (std::min)(1.0f, m_foam[i] + s.injectRate * dt * proximity * proximity * activity);
                }
            }
            // Blur: explicit diffusion, 5-point Laplacian, mirrored edges. Each step keeps alpha <= 0.24 (stable); the
            // frame is split into up to kMaxBlurSteps steps so small cells or long frames still get the full D * dt.
            constexpr uint32_t kMaxBlurSteps = 16;
            const float total = (std::max)(s.diffusion * dt / (std::max)(cellSize * cellSize, 1e-6f), 0.0f);
            const uint32_t blurSteps = (std::min)(kMaxBlurSteps, static_cast<uint32_t>(std::ceil(total / 0.24f)));
            const float alpha = blurSteps > 0 ? (std::min)(total / static_cast<float>(blurSteps), 0.24f) : 0.0f;
            m_scratch.resize(count);
            for (uint32_t step = 0; step < blurSteps; ++step) {
                for (uint32_t z = 0; z < side; ++z) {
                    const uint32_t zm = z > 0 ? z - 1 : z;
                    const uint32_t zp = z + 1 < side ? z + 1 : z;
                    for (uint32_t x = 0; x < side; ++x) {
                        const uint32_t xm = x > 0 ? x - 1 : x;
                        const uint32_t xp = x + 1 < side ? x + 1 : x;
                        const float c = m_foam[z * side + x];
                        const float sum = m_foam[z * side + xm] + m_foam[z * side + xp] + m_foam[zm * side + x] + m_foam[zp * side + x];
                        m_scratch[z * side + x] = c + alpha * (sum - 4.0f * c);
                    }
                }
                m_foam.swap(m_scratch);
            }
            // Fade.
            const float fade = std::exp(-dt / (std::max)(s.decay, 1e-3f));
            for (float& f : m_foam) {
                f *= fade;
            }
        }

        RockFoamStats stats;
        stats.cells = static_cast<uint32_t>(count);
        double sum = 0.0;
        for (const float f : m_foam) {
            stats.maxFoam = (std::max)(stats.maxFoam, f);
            stats.foamCells += f > 0.5f ? 1u : 0u;
            sum += f;
        }
        stats.meanFoam = static_cast<float>(sum / (std::max)(count, size_t(1)));
        stats.updateMs = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - start).count();
        m_stats = stats;
    }

    std::string RockFoamBuffer::ApplySettings(const std::vector<std::string>& args)
    {
        // All or nothing: a bad argument leaves every setting as it was.
        RockFoamSettings next = m_settings;
        for (const std::string& arg : args) {
            const size_t eq = arg.find('=');
            if (eq == std::string::npos) {
                return "ERR expected key=value, got " + arg;
            }
            const std::string key = arg.substr(0, eq);
            const std::optional<float> parsed = Application::Debug::ParseFiniteFloat(arg.substr(eq + 1));
            if (!parsed) {
                return "ERR bad " + key;
            }
            const float f = *parsed;
            if (key == "on") {
                next.enabled = f != 0.0f;
            } else if (key == "range") {
                next.range = (std::max)(f, 0.01f);
            } else if (key == "height") {
                next.heightScale = (std::max)(f, 0.01f);
            } else if (key == "inject") {
                next.injectRate = (std::max)(f, 0.0f);
            } else if (key == "diffuse") {
                next.diffusion = (std::max)(f, 0.0f);
            } else if (key == "decay") {
                next.decay = (std::max)(f, 0.01f);
            } else {
                return "ERR unknown key " + key;
            }
        }
        m_settings = next;
        return "";
    }

    std::string RockFoamBuffer::StatusLine() const
    {
        char buf[320];
        std::snprintf(buf, sizeof(buf),
            "OK on=%d range=%.2f height=%.2f inject=%.2f diffuse=%.2f decay=%.2f cells=%u foamCells=%u maxFoam=%.3f "
            "meanFoam=%.5f updateMs=%.3f",
            m_settings.enabled ? 1 : 0, m_settings.range, m_settings.heightScale, m_settings.injectRate,
            m_settings.diffusion, m_settings.decay, m_stats.cells, m_stats.foamCells, m_stats.maxFoam, m_stats.meanFoam,
            m_stats.updateMs);
        return buf;
    }

    uint32_t RunRockFoamSelfTest(std::vector<std::string>* failures, uint32_t* total)
    {
        uint32_t passed = 0;
        uint32_t checks = 0;
        auto check = [&](bool ok, const std::string& name) {
            ++checks;
            if (ok) {
                ++passed;
            } else if (failures) {
                failures->push_back("rockfoam " + name);
            }
        };

        // A flat 33 x 33 patch, 0.5 m cells centred on one rock shaped like WaveApp's rock A.
        constexpr uint32_t side = 33;
        constexpr float cell = 0.5f;
        FlipRock rock;
        rock.center[1] = -2.0f;
        rock.radius[0] = 1.5f;
        rock.radius[1] = 2.8f;
        rock.radius[2] = 2.0f;
        const std::vector<FlipRock> rocks{ rock };
        auto indexAt = [](float x, float z) {
            const uint32_t xi = static_cast<uint32_t>(std::lround(x / cell)) + side / 2;
            const uint32_t zi = static_cast<uint32_t>(std::lround(z / cell)) + side / 2;
            return size_t(zi) * side + xi;
        };
        Mesh mesh;
        mesh.vertices.assign(size_t(side) * side, Vertex{});
        auto setSurface = [&mesh](float height) {
            for (uint32_t z = 0; z < side; ++z) {
                for (uint32_t x = 0; x < side; ++x) {
                    float* p = mesh.vertices[size_t(z) * side + x].position;
                    p[0] = (static_cast<float>(x) - side / 2) * cell;
                    p[1] = height;
                    p[2] = (static_cast<float>(z) - side / 2) * cell;
                }
            }
        };
        std::vector<float> flatJ(size_t(side) * side, 1.0f);
        auto run = [&](RockFoamBuffer& buffer, const std::vector<float>& j, float seconds, float dt) {
            for (float t = 0.0f; t < seconds - 0.5f * dt; t += dt) {
                buffer.Update(mesh, j, side, cell, rocks, dt);
            }
        };

        // 1. Distance: 1 m beyond the shorter axis at the equator; negative at the centre.
        const float d = RockWaterlineDistance(rock, 2.5f, rock.center[1], 0.0f);
        check(std::fabs(d - 1.0f) < 1e-4f && RockWaterlineDistance(rock, 0.0f, 0.0f, 0.0f) < 0.0f, "distance");

        // 2. Still water (height 0, J = 1) never foams.
        RockFoamBuffer still;
        setSurface(0.0f);
        run(still, flatJ, 1.0f, 1.0f / 60.0f);
        check(still.Stats().maxFoam == 0.0f, "still water stays clear");

        // 3. A crest at the rock for 1 s foams next to it and not far away.
        RockFoamBuffer crest;
        setSurface(crest.Settings().heightScale);
        run(crest, flatJ, 1.0f, 1.0f / 60.0f);
        const std::vector<float> afterCrest = crest.Foam();
        check(afterCrest[indexAt(1.0f, 0.0f)] > 0.5f, "crest foams at the rock");
        check(afterCrest[indexAt(8.0f, 0.0f)] < 0.01f, "far cell stays clear");

        // 4. The blur carries foam past the source: x = 2.5 is beyond `range` of the outline at that height.
        const float dOut = RockWaterlineDistance(rock, 2.5f, crest.Settings().heightScale, 0.0f);
        RockFoamBuffer sharp;
        sharp.MutableSettings().diffusion = 0.0f;
        run(sharp, flatJ, 1.0f, 1.0f / 60.0f);
        check(dOut > crest.Settings().range && sharp.Foam()[indexAt(2.5f, 0.0f)] == 0.0f &&
            afterCrest[indexAt(2.5f, 0.0f)] > 1e-4f, "blur spreads past the source");

        // 5. A compressed patch (J = 0.2) at rest height also foams.
        RockFoamBuffer folded;
        setSurface(0.0f);
        run(folded, std::vector<float>(size_t(side) * side, 0.2f), 0.5f, 1.0f / 60.0f);
        check(folded.Foam()[indexAt(1.0f, 0.0f)] > 0.2f, "Jacobian source");

        // 6. dt = 0 changes nothing.
        const std::vector<float> before = crest.Foam();
        crest.Update(mesh, flatJ, side, cell, rocks, 0.0f);
        check(crest.Foam() == before, "dt=0 keeps the buffer");

        // 7. Without a source, 5 decay times leave less than 1% (exp(-5) = 0.0067; the blur never raises the max).
        run(crest, flatJ, 5.0f * crest.Settings().decay, 1.0f / 30.0f);
        check(crest.Stats().maxFoam < 0.01f, "decay");

        // 8. ApplyExtraFoam with zeros gives the mesh's own colours bit for bit (the off path), ones give foam colour.
        OceanSurfaceMesh ocean;
        OceanSurfaceSettings os;
        os.resolution = 16;
        os.size = 8.0f;
        ocean.Configure(os, nullptr);
        ocean.Update(GerstnerWaveSet::MakeDefault(), 1.0f, 0.1f);
        std::vector<float> colours;
        for (const Vertex& v : ocean.GetMesh().vertices) {
            colours.insert(colours.end(), v.color, v.color + 3);
        }
        const size_t n = ocean.GetMesh().vertices.size();
        ocean.ApplyExtraFoam(std::vector<float>(n, 0.0f));
        bool same = ocean.Jacobian().size() == n;
        for (size_t i = 0; i < n && same; ++i) {
            for (int c = 0; c < 3; ++c) {
                same = same && ocean.GetMesh().vertices[i].color[c] == colours[i * 3 + c];
            }
        }
        ocean.ApplyExtraFoam(std::vector<float>(n, 1.0f));
        const float* white = ocean.GetMesh().vertices[0].color;
        check(same && std::fabs(white[0] - os.foamColor[0]) < 1e-5f, "ApplyExtraFoam off = mesh colours");

        if (total) {
            *total = checks;
        }
        return passed;
    }
}
