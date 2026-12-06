#include "InstancePlacementPanel.h"
#include "CrowdTerrain.h"

#include "ApplicationCore.h"
#include "Application/Placement/InstanceScatter.h"
#include "Application/Placement/SplinePlacement.h"
#include "Object/StaticModel.h"
import Sasami.Common;
#include "UI/UIVolume.h"
#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>
#include "Application/UI/UIParts.h"
#include "Application/UI/UIButton.h"
#include "Application/UI/UIText.h"
#include "Application/UI/UILayout.h"

namespace SasamiEngine::Sample::Crowd
{
    namespace
    {
        struct PlaceableModel
        {
            const char* label;
            const char* path;
            StaticModel::ModelFormat format;
            float uniformScale;
        };

        // Bunny.obj is ~0.15 m tall, so it is scaled to roughly knee height.
        const PlaceableModel kModels[] = {
            { "Bunny (obj)", "Models/Bunny.obj", StaticModel::ModelFormat::Obj, 3.0f },
            { "Fox (gltf, static)", "Models/Fox/Fox.gltf", StaticModel::ModelFormat::Gltf, 0.01f },
        };

        float HashToUnit(uint32_t x)
        {
            x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
            return static_cast<float>(x & 0xFFFFFFu) / 16777215.0f;
        }

        // Bilinear value noise on an 8-texel lattice.
        float ValueNoise(uint32_t x, uint32_t y, uint32_t seed)
        {
            const uint32_t cell = 8;
            const uint32_t cx = x / cell, cy = y / cell;
            const float fx = static_cast<float>(x % cell) / cell, fy = static_cast<float>(y % cell) / cell;
            auto at = [seed](uint32_t i, uint32_t j) { return HashToUnit(i * 73856093u ^ j * 19349663u ^ seed * 83492791u); };
            const float a = at(cx, cy), b = at(cx + 1, cy), c = at(cx, cy + 1), d = at(cx + 1, cy + 1);
            const float top = a + (b - a) * fx, bottom = c + (d - c) * fx;
            return top + (bottom - top) * fy;
        }

        std::vector<uint8_t> MakeDensityImage(uint32_t size, uint32_t seed)
        {
            std::vector<uint8_t> rgba(static_cast<size_t>(size) * size * 4u, 0u);
            const float half = 0.5f * static_cast<float>(size);
            for (uint32_t y = 0; y < size; ++y) {
                for (uint32_t x = 0; x < size; ++x) {
                    const float dx = (static_cast<float>(x) + 0.5f - half) / half;
                    const float dy = (static_cast<float>(y) + 0.5f - half) / half;
                    const float radial = std::clamp(1.0f - std::sqrt(dx * dx + dy * dy), 0.0f, 1.0f);
                    const float noise = ValueNoise(x, y, seed);
                    const float density = std::clamp(radial * (0.25f + 1.5f * noise), 0.0f, 1.0f);
                    rgba[(static_cast<size_t>(y) * size + x) * 4u] = static_cast<uint8_t>(density * 255.0f + 0.5f);
                }
            }
            return rgba;
        }
    }

    void InstancePlacementPanel::DropStaleModels(ApplicationCore& app)
    {
        const std::vector<StaticModel*> live = app.GetStaticModels();
        m_models.erase(std::remove_if(m_models.begin(), m_models.end(), [&live](StaticModel* model) {
            return std::find(live.begin(), live.end(), model) == live.end();
        }), m_models.end());
    }

    void InstancePlacementPanel::ClearPlaced(ApplicationCore& app)
    {
        DropStaleModels(app);
        for (StaticModel* model : m_models) {
            app.DeleteObject(model);
        }
        m_models.clear();
        m_lastResult = "cleared";
    }

    void InstancePlacementPanel::Place(ApplicationCore& app, Layout layout)
    {
        const PlaceableModel& source = kModels[m_modelIndex];
        std::vector<StaticModel::InstanceTransform> transforms;
        const auto placeStart = Common::Performance::ScopedPerfTimer::Now();
        if (layout == Layout::Scatter) {
            const uint32_t imageSize = 128;
            const std::vector<uint8_t> image = MakeDensityImage(imageSize, static_cast<uint32_t>(m_seed));
            Application::DensityScatterDesc desc{};
            desc.rgba = image.data();
            desc.width = imageSize;
            desc.height = imageSize;
            desc.minX = -m_halfExtent;
            desc.minZ = -m_halfExtent;
            desc.maxX = m_halfExtent;
            desc.maxZ = m_halfExtent;
            desc.count = static_cast<uint32_t>(m_count);
            desc.seed = static_cast<uint32_t>(m_seed);
            desc.scaleMin = m_scaleMin;
            desc.scaleMax = m_scaleMax;
            Application::DensityScatterResult result = Application::ScatterByDensity(desc);
            transforms.assign(result.transforms.begin(), result.transforms.end());
        } else {
            // An S-curve across the ground; spacing and width set how many copies it carries.
            Application::SplinePlacementDesc desc{};
            const float e = m_halfExtent;
            desc.points = { { -e, -0.6f * e }, { -0.4f * e, 0.5f * e }, { 0.2f * e, -0.4f * e }, { 0.8f * e, 0.6f * e } };
            desc.spacing = m_spacing;
            desc.width = m_width;
            desc.seed = static_cast<uint32_t>(m_seed);
            desc.scaleMin = m_scaleMin;
            desc.scaleMax = m_scaleMax;
            desc.yawJitter = 0.3f;
            Application::SplinePlacementResult result = Application::PlaceAlongSpline(desc);
            transforms.assign(result.transforms.begin(), result.transforms.end());
        }
        if (m_terrain) {
            for (StaticModel::InstanceTransform& t : transforms) {
                t[13] += m_terrain->HeightAt(t[12], t[14]); // row 3 is the translation
            }
        }
        const double placeMs = Common::Performance::MillisecondsSince(placeStart);
        if (transforms.empty()) {
            m_lastResult = "ERR no placement produced";
            return;
        }

        StaticModel* model = app.CreateStaticModel();
        if (!model) {
            m_lastResult = "ERR could not create model object";
            return;
        }
        if (!model->LoadModel(source.path, source.format, source.uniformScale)) {
            app.DeleteObject(model);
            m_lastResult = std::string("ERR could not load ") + source.path;
            return;
        }
        model->SetTranslation(0.0f, 0.0f, 0.0f);
        const size_t placed = transforms.size();
        model->SetInstanceTransforms(std::move(transforms));
        m_models.push_back(model);

        char text[160];
        std::snprintf(text, sizeof(text), "OK %zu instances of %s (placeMs %.1f)", placed, source.label, placeMs);
        m_lastResult = text;
    }

    void InstancePlacementPanel::Draw(ApplicationCore& app)
    {
        DropStaleModels(app);
        UI::TextDisabled("One StaticModel, many instance transforms (scene.scatter / scene.spline).");

        if (app.IsRendererReady()) {
            bool meshShader = app.GetUseMeshShader();
            if (UI::Checkbox("Mesh Shader Path (clusters)", &meshShader)) {
                app.SetUseMeshShader(meshShader);
            }
        }

        const char* labels[std::size(kModels)];
        for (size_t i = 0; i < std::size(kModels); ++i) {
            labels[i] = kModels[i].label;
        }
        UI::Combo("Model", &m_modelIndex, labels, static_cast<int>(std::size(kModels)));
        UI::Volume("Half Extent (m)", &m_halfExtent, 2.0f, 200.0f, "%.1f");
        UI::Volume("Scale Min", &m_scaleMin, 0.1f, 4.0f);
        UI::Volume("Scale Max", &m_scaleMax, 0.1f, 4.0f);
        m_scaleMax = (std::max)(m_scaleMax, m_scaleMin);
        UI::InputInt("Seed", &m_seed);

        UI::Separator();
        UI::SliderInt("Scatter Count", &m_count, 100, 100000);
        if (UI::Button("Scatter (density map)")) {
            Place(app, Layout::Scatter);
        }

        UI::Separator();
        UI::Volume("Spline Spacing (m)", &m_spacing, 0.1f, 5.0f);
        UI::Volume("Spline Width (m)", &m_width, 0.0f, 10.0f);
        if (UI::Button("Place Along Spline")) {
            Place(app, Layout::Spline);
        }

        UI::Separator();
        size_t total = 0;
        for (const StaticModel* model : m_models) {
            total += model->GetInstanceTransforms().size();
        }
        UI::Text("Placed: %zu models, %zu instances", m_models.size(), total);
        if (!m_models.empty() && UI::Button("Clear Placed")) {
            ClearPlaced(app);
        }
        if (!m_lastResult.empty()) {
            UI::TextDisabled("%s", m_lastResult.c_str());
        }
    }
}
