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

namespace SasamiEngine::Application::Debug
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
                   FormatFloat(sim.GetOriginZ());
        }

        std::string Apply(Renderer::SmokeVolumeSim& sim, const std::vector<std::string>& args)
        {
            std::map<std::string, std::string> keys;
            if (!Application::Debug::ParseKeyValues(args,
                    {"opacity", "density", "speed", "radius", "dissipation", "buoyancy", "size", "cells"}, keys)) {
                return "ERR usage: smoke.look [status|reset] [opacity= density= speed= radius= dissipation= buoyancy= size= cells=]";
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
            "[status|reset] [opacity= density= speed= radius= dissipation= buoyancy= size= cells=] - smoke size / density",
            [&app](const std::vector<std::string>& args) -> std::string {
                Renderer::SmokeVolumeSim& sim = Internal::RendererAccess::Get(app).GetSmokeSimMutable();
                if (args.empty() || args[0] == "status") {
                    return Status(sim);
                }
                if (args[0] == "reset") {
                    ResetSmokeLook(sim);
                    return Status(sim);
                }
                return Apply(sim, args);
            });
    }
}
