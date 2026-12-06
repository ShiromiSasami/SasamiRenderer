#include "FoliagePanel.h"
#include "CrowdTerrain.h"
#include "FoliagePlacement.h"

#include "ApplicationCore.h"
#include "Application/Debug/RemoteControl/DebugCommandArgs.h"
#include "Application/RenderTypes/Materials.h"
#include "Object/StaticModel.h"
import Sasami.Common;
#include "UI/UIVolume.h"
#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include "Application/UI/UIButton.h"
#include "Application/UI/UIParts.h"
#include "Application/UI/UIText.h"
#include "Application/UI/UILayout.h"

namespace SasamiEngine::Sample::Crowd
{
    namespace
    {
        enum class FoliageShape { Cone, Sphere, Box };

        struct FoliageSpecies
        {
            const char* name;
            FoliageShape shape;
            float size;            // cone base radius (height 3x), sphere radius, box edge
            float color[3];
            FoliageSpeciesSpacing spacing;
            float maxSlopeDegrees;
            float heightBand[2];   // altitude mask as fractions of the terrain's height range
            float alignToNormal;
            float scaleMin;
            float scaleMax;
        };

        // Trees claim the most room and avoid steep ground and the hilltops; rocks follow the slope;
        // bushes fill in but stay out of the lowest hollows.
        const FoliageSpecies kSpecies[] = {
            { "tree", FoliageShape::Cone,   1.4f, { 0.10f, 0.28f, 0.10f }, { 6.0f, 1.0f }, 25.0f, { 0.0f, 0.8f }, 0.0f, 0.8f, 1.3f },
            { "rock", FoliageShape::Box,    0.9f, { 0.42f, 0.40f, 0.38f }, { 2.5f, 1.0f }, 90.0f, { 0.0f, 1.0f }, 1.0f, 0.5f, 1.2f },
            { "bush", FoliageShape::Sphere, 0.5f, { 0.22f, 0.40f, 0.14f }, { 1.2f, 4.0f }, 35.0f, { 0.1f, 1.0f }, 0.0f, 0.7f, 1.3f },
        };

        SurfaceMaterial MakeMaterial(const float color[3])
        {
            SurfaceMaterial material{};
            material.baseColor[0] = color[0];
            material.baseColor[1] = color[1];
            material.baseColor[2] = color[2];
            material.baseColor[3] = 1.0f;
            material.roughness = 0.85f;
            material.metallic = 0.0f;
            material.reflectionStrength = 0.0f;
            material.occlusionStrength = 1.0f;
            return material;
        }

        // Cone standing on y = 0 (no base cap: it sits on the ground). Clockwise seen from outside,
        // the same order as CreateSphereMesh (upper vertex, then the lower ring left to right).
        Mesh MakeConeMesh(float radius, float height, uint32_t segments)
        {
            Mesh mesh;
            mesh.vertices.clear();
            mesh.indices.clear();
            const float slope = radius / height;
            auto normalAt = [slope](float theta, float out[3]) {
                const float inv = 1.0f / std::sqrt(1.0f + slope * slope);
                out[0] = std::sin(theta) * inv;
                out[1] = slope * inv;
                out[2] = std::cos(theta) * inv;
            };
            constexpr float kTwoPi = 6.28318530718f;
            for (uint32_t i = 0; i < segments; ++i) {
                const float t0 = kTwoPi * static_cast<float>(i) / static_cast<float>(segments);
                const float t1 = kTwoPi * static_cast<float>(i + 1) / static_cast<float>(segments);
                Vertex apex{}, a{}, b{};
                apex.position[1] = height;
                normalAt(0.5f * (t0 + t1), apex.normal);
                a.position[0] = std::sin(t0) * radius;
                a.position[2] = std::cos(t0) * radius;
                normalAt(t0, a.normal);
                b.position[0] = std::sin(t1) * radius;
                b.position[2] = std::cos(t1) * radius;
                normalAt(t1, b.normal);
                for (Vertex* v : { &apex, &a, &b }) {
                    v->color[0] = v->color[1] = v->color[2] = v->color[3] = 1.0f;
                }
                const uint32_t base = static_cast<uint32_t>(mesh.vertices.size());
                mesh.vertices.insert(mesh.vertices.end(), { apex, a, b });
                mesh.indices.insert(mesh.indices.end(), { base, base + 1, base + 2 });
            }
            return mesh;
        }

        void AddSpeciesMesh(StaticModel& model, const FoliageSpecies& species)
        {
            const SurfaceMaterial material = MakeMaterial(species.color);
            switch (species.shape) {
            case FoliageShape::Cone:
                model.AddStaticMesh(MakeConeMesh(species.size, 3.0f * species.size, 12), material);
                break;
            case FoliageShape::Sphere: {
                StaticModel::SphereDesc desc{};
                desc.radius = species.size;
                desc.slices = 12;
                desc.stacks = 6;
                desc.material = material;
                model.AddSphere(desc);
                break;
            }
            case FoliageShape::Box: {
                StaticModel::BoxDesc desc{};
                desc.width = desc.height = desc.depth = species.size;
                desc.material = material;
                model.AddBox(desc);
                break;
            }
            }
        }
    }

    void FoliagePanel::DropStaleModels(ApplicationCore& app)
    {
        const std::vector<StaticModel*> live = app.GetStaticModels();
        m_models.erase(std::remove_if(m_models.begin(), m_models.end(), [&live](StaticModel* model) {
            return std::find(live.begin(), live.end(), model) == live.end();
        }), m_models.end());
    }

    void FoliagePanel::Clear(ApplicationCore& app)
    {
        DropStaleModels(app);
        for (StaticModel* model : m_models) {
            app.DeleteObject(model);
        }
        m_models.clear();
    }

    std::string FoliagePanel::Place(ApplicationCore& app)
    {
        if (!m_terrain || m_terrain->Resolution() < 2) {
            return "ERR no terrain";
        }
        const auto start = Common::Performance::ScopedPerfTimer::Now();

        float minDistance = kSpecies[0].spacing.minDistance;
        std::vector<FoliageSpeciesSpacing> spacing;
        for (const FoliageSpecies& s : kSpecies) {
            spacing.push_back(s.spacing);
            minDistance = (std::min)(minDistance, s.spacing.minDistance);
        }
        const uint32_t seed = static_cast<uint32_t>(m_seed);
        const Application::Placement::PlacementRect rect{ -m_halfExtent, -m_halfExtent, m_halfExtent, m_halfExtent };
        bool gridTooLarge = false;
        const std::vector<PlacementPoint> points = Application::Placement::PoissonDiskPoints(
            rect, minDistance, seed, Application::Placement::kMaxRulePlacements, &gridTooLarge);
        if (gridTooLarge) {
            return "ERR extent too large for the Poisson grid";
        }
        Clear(app);
        const std::vector<std::vector<PlacementPoint>> perSpecies = AssignFoliageSpecies(points, spacing, seed);

        const CrowdTerrain& terrain = *m_terrain;
        std::string reply = "OK points=" + std::to_string(points.size());
        for (size_t s = 0; s < std::size(kSpecies); ++s) {
            const FoliageSpecies& species = kSpecies[s];
            Application::Placement::PlacementRules rules{};
            rules.surface = [&terrain](float x, float z, Application::Placement::SurfaceHit& out) {
                if (!terrain.Contains(x, z)) {
                    return false;
                }
                out.y = terrain.HeightAt(x, z);
                terrain.NormalAt(x, z, out.normal);
                return true;
            };
            rules.maxSlopeRadians = species.maxSlopeDegrees * (3.14159265f / 180.0f);
            const float range = terrain.MaxHeight() - terrain.MinHeight();
            rules.heightMin = terrain.MinHeight() + species.heightBand[0] * range;
            rules.heightMax = terrain.MinHeight() + species.heightBand[1] * range;
            rules.alignToNormal = species.alignToNormal;
            rules.seed = seed + static_cast<uint32_t>(s) + 1u;
            rules.scaleMin = species.scaleMin;
            rules.scaleMax = species.scaleMax;
            Application::Placement::PlacementRuleStats stats{};
            std::vector<Application::Placement::PlacementMatrix> matrices =
                Application::Placement::ApplyPlacementRules(perSpecies[s], rect, rules, stats);
            reply += std::string(" ") + species.name + "=" + std::to_string(matrices.size());
            if (matrices.empty()) {
                continue;
            }
            StaticModel* model = app.CreateStaticModel();
            if (!model) {
                return "ERR could not create model object";
            }
            AddSpeciesMesh(*model, species);
            model->SetInstanceTransforms(std::vector<StaticModel::InstanceTransform>(matrices.begin(), matrices.end()));
            m_models.push_back(model);
        }
        char ms[32];
        std::snprintf(ms, sizeof(ms), " ms=%.1f", Common::Performance::MillisecondsSince(start));
        return reply + ms;
    }

    std::string FoliagePanel::Command(ApplicationCore& app, const std::vector<std::string>& args)
    {
        constexpr const char* USAGE = "ERR usage: crowdapp.foliage selftest | place [seed=N] [extent=E] | clear";
        if (args.empty()) {
            return USAGE;
        }
        if (args[0] == "selftest" && args.size() == 1) {
            std::string failed;
            const int passed = RunFoliageSelfTest(failed);
            return failed.empty() ? "OK checks=" + std::to_string(passed) : "ERR failed=" + failed;
        }
        if (args[0] == "clear" && args.size() == 1) {
            Clear(app);
            return "OK cleared";
        }
        if (args[0] != "place") {
            return USAGE;
        }
        std::map<std::string, std::string> values;
        const std::vector<std::string> options(args.begin() + 1, args.end());
        if (!Application::Debug::ParseKeyValues(options, { "seed", "extent" }, values)) {
            return USAGE;
        }
        int seed = m_seed;
        float extent = m_halfExtent;
        if (values.count("seed")) {
            const std::optional<int> parsed = Application::Debug::ParseInt(values["seed"]);
            if (!parsed || *parsed < 0) {
                return USAGE;
            }
            seed = *parsed;
        }
        if (values.count("extent")) {
            const std::optional<float> parsed = Application::Debug::ParsePositiveFloat(values["extent"]);
            if (!parsed || *parsed > 200.0f) {
                return "ERR extent must be in (0, 200]";
            }
            extent = *parsed;
        }
        m_seed = seed;
        m_halfExtent = extent;
        m_lastResult = Place(app);
        return m_lastResult;
    }

    void FoliagePanel::Draw(ApplicationCore& app)
    {
        DropStaleModels(app);
        UI::TextDisabled("Trees, rocks and bushes on the terrain: one Poisson set, per-species spacing.");
        UI::Volume("Half Extent (m)", &m_halfExtent, 5.0f, 200.0f, "%.1f");
        UI::InputInt("Seed", &m_seed);
        m_seed = (std::max)(m_seed, 0);
        if (UI::Button("Place Foliage")) {
            m_lastResult = Place(app);
        }
        if (!m_models.empty()) {
            ImGui::SameLine();
            if (UI::Button("Clear Foliage")) {
                Clear(app);
                m_lastResult = "cleared";
            }
        }
        for (const FoliageSpecies& s : kSpecies) {
            UI::TextDisabled("%s: min distance %.1f m, weight %.0f, slope <= %.0f deg, height %.0f-%.0f%%", s.name,
                             s.spacing.minDistance, s.spacing.weight, s.maxSlopeDegrees,
                             100.0f * s.heightBand[0], 100.0f * s.heightBand[1]);
        }
        if (!m_lastResult.empty()) {
            UI::TextDisabled("%s", m_lastResult.c_str());
        }
    }
}
