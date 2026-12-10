#include "Application/Debug/RemoteControl/DebugAppCommands.h"

#include "Application/Debug/RemoteControl/DebugCommandRegistry.h"
#include "Application/ApplicationCore.h"
#include "Application/UI/ImGuiCoordinator.h"
#include "Application/UI/UIRemote.h"

#include <cstdlib>
#include <string>
#include <vector>

namespace SasamiEngine::inline Application::Debug
{
    namespace
    {
        volatile bool g_keepRecursing = true;

        // Never returns while g_keepRecursing holds; the page-sized local keeps each frame on the stack.
        int OverflowStack(int depth)
        {
            if (!g_keepRecursing) {
                return depth;
            }
            volatile char pad[4096];
            pad[0] = static_cast<char>(depth);
            return OverflowStack(depth + 1) + pad[0];
        }
    }

    void RegisterAppCommands(DebugCommandRegistry& registry, ApplicationCore& app)
    {
        // Checks the crash handler (Application/CrashHandler.h): the app dies without replying and leaves
        // <exe>.dmp and a [Crash] line in <exe>.log.
        registry.Register("app.crash", "<av|stack> - crash on purpose (access violation / stack overflow) to test the crash dump",
            [](const std::vector<std::string>& args) -> std::string {
                if (args.size() != 1 || (args[0] != "av" && args[0] != "stack")) {
                    return "ERR usage: app.crash <av|stack>";
                }
                if (args[0] == "av") {
                    *static_cast<volatile int*>(nullptr) = 0;
                } else {
                    OverflowStack(0);
                }
                return "ERR still running";
            });

        registry.Register("app.fixeddt", "[seconds|off] - get/set a fixed frame delta (0/off = wall clock)",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (!args.empty()) {
                    if (args[0] == "off") {
                        app.SetFixedDeltaTime(0.0f);
                    } else {
                        char* end = nullptr;
                        const float seconds = std::strtof(args[0].c_str(), &end);
                        if (end == args[0].c_str() || *end != '\0' || seconds < 0.0f) {
                            return "ERR usage: app.fixeddt <seconds|off>";
                        }
                        app.SetFixedDeltaTime(seconds);
                    }
                }
                return "OK fixedDt=" + std::to_string(app.GetFixedDeltaTime());
            });

        registry.Register("app.ui", "[show|hide] - get/set whether the UI is drawn into the image",
            [](const std::vector<std::string>& args) -> std::string {
                ImGuiCoordinator& ui = ImGuiCoordinator::Instance();
                if (!args.empty()) {
                    if (args[0] == "show") {
                        ui.SetDrawVisible(true);
                    } else if (args[0] == "hide") {
                        ui.SetDrawVisible(false);
                    } else {
                        return "ERR usage: app.ui <show|hide>";
                    }
                }
                return std::string("OK ui=") + (ui.IsDrawVisible() ? "show" : "hide");
            });

        // Remote UI (Application/UI/UIRemote.h): RemoteView builds the panels' parts in the browser from ui.list.
        registry.Register("ui.remote", "[on|off] - get/set the remote UI: panels are written out as JSON (ui.list) and edited with ui.set instead of being drawn; the view is maximized",
            [](const std::vector<std::string>& args) -> std::string {
                if (!args.empty()) {
                    if (args[0] == "on" || args[0] == "1") {
                        UI::Remote::SetEnabled(true);
                    } else if (args[0] == "off" || args[0] == "0") {
                        UI::Remote::SetEnabled(false);
                    } else {
                        return "ERR usage: ui.remote <on|off>";
                    }
                }
                return std::string("OK remote=") + (UI::Remote::IsEnabled() ? "on" : "off");
            });

        registry.Register("ui.list", "the panels' parts as one line of JSON (needs ui.remote on; empty until the next frame)",
            [](const std::vector<std::string>&) -> std::string {
                if (!UI::Remote::IsEnabled()) {
                    return "ERR ui.remote is off";
                }
                return "OK " + UI::Remote::LastJson();
            });

        registry.Register("ui.set", "<id> <value...> - edit a part from ui.list (numbers for sliders / colors, 0|1 for checks, anything to click); applied next frame",
            [](const std::vector<std::string>& args) -> std::string {
                if (args.size() < 2) {
                    return "ERR usage: ui.set <id> <value...>";
                }
                std::string value;
                for (size_t i = 1; i < args.size(); ++i) {
                    if (i > 1) value += ' ';
                    value += args[i];
                }
                return UI::Remote::QueueEdit(args[0], value) ? "OK queued" : "ERR unknown id: " + args[0];
            });

        // Polled by Source/NativeTools/Debug/golden.ps1 to settle a view for N frames instead of sleeping.
        registry.Register("app.frame", "scene frames rendered since boot handed off",
            [&app](const std::vector<std::string>&) -> std::string {
                return "OK frame=" + std::to_string(app.GetSceneFrameCount());
            });

        // render.get answers as soon as the scene exists, but deferred boot tasks (IBL, GI,
        // BVH) are still landing then; captures must wait for Running.
        registry.Register("app.ready", "1 once boot reached the Running phase",
            [&app](const std::vector<std::string>&) -> std::string {
                return std::string("OK ready=") + (app.IsBootRunning() ? "1" : "0");
            });
    }
}
