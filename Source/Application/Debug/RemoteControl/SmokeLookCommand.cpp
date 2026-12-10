#include "SmokeLookCommand.h"
#include "Application/Tools/AppTools.h"
#include "Application/Internal/RendererAccess.h"
#include "Application/Debug/SmokeLookControls.h"
#include "ApplicationCore.h"
#include "Application/Debug/RemoteControl/DebugCommandArgs.h"
#include "Application/Debug/RemoteControl/DebugCommandRegistry.h"
#include "Renderer/Fluid/SmokeVolumeSim.h"
#include "Renderer/Runtime/Renderer.h"

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace SasamiEngine::inline Application::Debug
{
    namespace
    {
        using Application::Debug::FormatFloat;
        using Application::Debug::ParseFloat;

        std::string Status(const Renderer::SmokeVolumeSim& sim)
        {
            return "OK opacity=" + FormatFloat(sim.GetRenderOpacity()) +
                   " density=" + FormatFloat(sim.GetEmitterDensity()) +
                   " speed=" + FormatFloat(sim.GetEmitterVelocity()) +
                   " radius=" + FormatFloat(sim.GetEmitterRadius()) +
                   " dissipation=" + FormatFloat(sim.GetDissipation()) +
                   " buoyancy=" + FormatFloat(sim.GetBuoyancy()) +
                   " size=" + FormatFloat(GetSmokeBoxSize(sim)) +
                   " cells=" + std::to_string(sim.GetCountX()) +
                   " origin=" + FormatFloat(sim.GetOriginX()) + "," + FormatFloat(sim.GetOriginY()) + "," +
                   FormatFloat(sim.GetOriginZ()) +
                   " fog=" + FormatFloat(sim.GetRenderFogLook()) +
                   " buoyancyMode=" + std::to_string(static_cast<uint32_t>(sim.GetBuoyancyMode())) +
                   " alpha=" + FormatFloat(sim.GetDensityWeight()) +
                   " beta=" + FormatFloat(sim.GetTemperatureBuoyancy()) +
                   " emitterY=" + FormatFloat(sim.GetEmitterY());
        }

        // Where the smoke mass sits vertically: total density, density-weighted mean height above the
        // box floor as a fraction of the box height, and the share of the mass in the bottom quarter
        // of the cells. A rising plume reads meanY high; ground fog reads it low with low near 1.
        // Blocking GPU readback (SmokeVolumeSim::ReadbackDensity), for checks only.
        std::string Profile(Renderer::SmokeVolumeSim& sim)
        {
            std::vector<float> density;
            if (!sim.ReadbackDensity(density)) {
                return "ERR smoke density readback failed (smoke sim not running / not allocated?)";
            }
            const size_t cx = sim.GetCountX();
            const size_t cy = sim.GetCountY();
            const size_t cz = sim.GetCountZ();
            if (density.size() != cx * cy * cz || cy == 0u) {
                return "ERR smoke grid is being resized, try again next frame";
            }
            const size_t lowRows = (cy + 3u) / 4u;
            double mass = 0.0;
            double weightedY = 0.0;
            double lowMass = 0.0;
            for (size_t z = 0; z < cz; ++z) {
                for (size_t y = 0; y < cy; ++y) {
                    const float* row = density.data() + y * cx + z * cx * cy;
                    double rowMass = 0.0;
                    for (size_t x = 0; x < cx; ++x) {
                        rowMass += row[x] > 0.0f ? row[x] : 0.0f;
                    }
                    mass += rowMass;
                    weightedY += rowMass * (static_cast<double>(y) + 0.5) / static_cast<double>(cy);
                    if (y < lowRows) {
                        lowMass += rowMass;
                    }
                }
            }
            const double meanY = mass > 0.0 ? weightedY / mass : 0.0;
            const double lowFrac = mass > 0.0 ? lowMass / mass : 0.0;
            return "OK mass=" + FormatFloat(static_cast<float>(mass)) +
                   " meanY=" + FormatFloat(static_cast<float>(meanY)) +
                   " low=" + FormatFloat(static_cast<float>(lowFrac));
        }

        std::string Apply(Renderer::SmokeVolumeSim& sim, const std::vector<std::string>& args)
        {
            std::map<std::string, std::string> keys;
            if (!Application::Debug::ParseKeyValues(args,
                    {"opacity", "density", "speed", "radius", "dissipation", "buoyancy", "size", "cells", "fog"}, keys)) {
                return "ERR usage: smoke.look [status|reset|fog] [opacity= density= speed= radius= dissipation= buoyancy= size= cells= fog=]";
            }
            // Parse everything first so a bad value changes nothing.
            std::map<std::string, float> values;
            for (const auto& [key, text] : keys) {
                const std::optional<float> v = ParseFloat(text);
                if (!v || *v < 0.0f) {
                    return "ERR " + key + " must be a number >= 0";
                }
                values[key] = *v;
            }
            if (values.count("opacity")) {
                sim.SetRenderOpacity(values["opacity"]);
            }
            if (values.count("density") || values.count("speed")) {
                sim.SetEmitterStrength(values.count("density") ? values["density"] : sim.GetEmitterDensity(),
                                       values.count("speed") ? values["speed"] : sim.GetEmitterVelocity());
            }
            if (values.count("radius")) {
                sim.SetEmitter(sim.GetEmitterX(), sim.GetEmitterY(), sim.GetEmitterZ(), values["radius"]);
            }
            if (values.count("fog")) {
                sim.SetRenderFogLook(values["fog"]);
            }
            if (values.count("dissipation")) {
                sim.SetDissipation(values["dissipation"]);
            }
            if (values.count("buoyancy")) {
                sim.SetBuoyancy(values["buoyancy"]);
            }
            if (values.count("size") || values.count("cells")) {
                const float size = values.count("size") ? values["size"] : GetSmokeBoxSize(sim);
                const unsigned cells = values.count("cells") ? static_cast<unsigned>(values["cells"] + 0.5f)
                                                             : sim.GetCountX();
                SetSmokeBox(sim, size, cells);
            }
            return Status(sim);
        }
    }

    void RegisterSmokeLookCommand(Application::ApplicationCore& app)
    {
        Application::Debug::DebugCommandRegistry* registry = Tools::GetDebugCommandRegistry(app);
        if (!registry) {
            return;
        }
        registry->Register("smoke.look",
            "[status|reset|fog|profile] [opacity= density= speed= radius= dissipation= buoyancy= size= cells= fog=] - smoke size / density; fog = ground fog preset, profile = mass height",
            [&app](const std::vector<std::string>& args) -> std::string {
                Renderer::SmokeVolumeSim& sim = Internal::RendererAccess::Get(app).GetSmokeSimMutable();
                if (args.empty() || args[0] == "status") {
                    return Status(sim);
                }
                if (args[0] == "reset") {
                    ResetSmokeLook(sim);
                    return Status(sim);
                }
                if (args[0] == "fog") {
                    ApplyGroundFogPreset(sim);
                    return Status(sim);
                }
                if (args[0] == "profile") {
                    return Profile(sim);
                }
                return Apply(sim, args);
            });
    }
}
