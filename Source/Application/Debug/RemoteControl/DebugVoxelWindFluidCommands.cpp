#include "Application/Debug/RemoteControl/DebugVoxelWindFluidCommands.h"
#include "Application/Tools/AppTools.h"
#include "Application/Debug/DebugOverlays.h"

#include "Application/ApplicationCore.h"
#include "Application/Debug/RemoteControl/DebugCommandArgs.h"
#include "Application/Debug/RemoteControl/DebugCommandRegistry.h"
#include "Application/Debug/VoxelWindFluidLink.h"

#include <cmath>

namespace SasamiEngine::inline Application
{
    namespace Debug
    {
        void RegisterVoxelWindFluidCommands(DebugCommandRegistry& registry, ApplicationCore& app)
        {
            registry.Register("fluid.voxelwind",
                "[on|off] [scale=S] | status - add the projected voxel wind of voxel.wind.overlay (project mode) to the smoke and water fog wind (on by default; steady field only, no gusts)",
                [&app](const std::vector<std::string>& args) -> std::string {
                    const char* usage = "ERR usage: fluid.voxelwind [on|off] [scale=S] | status";
                    VoxelWindFluidLink& link = Tools::GetDebugOverlays(app).GetVoxelWindFluidLink();
                    for (const std::string& raw : args) {
                        const std::string arg = ToLower(raw);
                        if (arg == "on" || arg == "1") {
                            link.SetEnabled(true);
                        } else if (arg == "off" || arg == "0") {
                            link.SetEnabled(false);
                        } else if (arg == "status") {
                            continue;
                        } else if (arg.rfind("scale=", 0) == 0) {
                            const auto value = ParseFloat(arg.substr(6));
                            if (!value || !std::isfinite(*value) || *value < 0.0f) {
                                return usage;
                            }
                            link.SetScale(*value);
                        } else {
                            return usage;
                        }
                    }
                    return link.Status();
                });
        }
    }
}
