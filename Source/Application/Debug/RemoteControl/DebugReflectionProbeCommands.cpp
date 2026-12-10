#include "Application/Debug/RemoteControl/DebugReflectionProbeCommands.h"
#include "Application/Internal/RendererAccess.h"

#include "Application/ApplicationCore.h"
#include "Application/Debug/RemoteControl/DebugCommandArgs.h"
#include "Application/Debug/RemoteControl/DebugCommandRegistry.h"
#include "Renderer/GI/ReflectionProbeSelfTest.h"
#include "Renderer/Runtime/Renderer.h"

#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace SasamiEngine::inline Application::Debug
{
    namespace
    {
        std::string FormatVec3(const float v[3])
        {
            return FormatFloat(v[0]) + "," + FormatFloat(v[1]) + "," + FormatFloat(v[2]);
        }

        std::string StatusLine(const RenderEngine& renderer, bool list)
        {
            const ReflectionProbeSystem& probes = renderer.GetReflectionProbes();
            const ReflectionProbeSet& set = probes.Probes();
            const ReflectionProbeCapture& capture = probes.Capture();
            size_t captured = 0;
            for (const ReflectionProbeEntry& entry : set.Entries()) {
                captured += entry.captured ? 1u : 0u;
            }
            std::ostringstream out;
            out << "OK enabled=" << (probes.IsEnabled() ? 1 : 0) << " probes=" << set.Count()
                << " captured=" << captured << " pending=" << set.PendingCount()
                << " capturing=" << (probes.IsCapturing() ? 1 : 0);
            if (capture.IsCapturing()) {
                out << " slot=" << capture.CurrentSlot() << " face=" << capture.CurrentFace();
            }
            out << " size=" << set.FaceSize() << " captures=" << capture.CaptureCount()
                << " mips=" << capture.PrefilterMipCount();
            if (list) {
                for (size_t i = 0; i < set.Count(); ++i) {
                    const ReflectionProbeEntry& e = set.Entries()[i];
                    out << " | " << i << ": slot=" << e.slot << " on=" << (e.settings.enabled ? 1 : 0)
                        << " cap=" << (e.captured ? 1 : 0) << " pos=" << FormatVec3(e.settings.position)
                        << " box=" << FormatVec3(e.settings.boxMin) << ":" << FormatVec3(e.settings.boxMax)
                        << " fade=" << FormatFloat(e.settings.fade) << " intensity=" << FormatFloat(e.settings.intensity);
                }
            }
            return out.str();
        }

        // "a,b,c,d,e,f" -> six floats.
        bool ParseFloat6(const std::string& text, float out[6])
        {
            std::stringstream stream(text);
            std::string part;
            int count = 0;
            while (std::getline(stream, part, ',')) {
                const std::optional<float> value = ParseFloat(part);
                if (!value || count >= 6) {
                    return false;
                }
                out[count++] = *value;
            }
            return count == 6;
        }

        // intensity= / fade= / on= shared by add and set. Returns "" or an ERR line.
        std::string ApplyLookKeys(const std::map<std::string, std::string>& kv, ReflectionProbeSettings& s)
        {
            if (const auto it = kv.find("intensity"); it != kv.end()) {
                const std::optional<float> value = ParseFloat(it->second);
                if (!value || *value < 0.0f) {
                    return "ERR intensity= must be >= 0";
                }
                s.intensity = *value;
            }
            if (const auto it = kv.find("fade"); it != kv.end()) {
                const std::optional<float> value = ParseFloat(it->second);
                if (!value || *value < 0.0f) {
                    return "ERR fade= must be >= 0";
                }
                s.fade = *value;
            }
            if (const auto it = kv.find("on"); it != kv.end()) {
                if (it->second != "0" && it->second != "1") {
                    return "ERR on= must be 0|1";
                }
                s.enabled = it->second == "1";
            }
            return {};
        }

        // at= / half= / box= (placement). `moved` tells whether a recapture is needed.
        std::string ApplyPlacementKeys(const std::map<std::string, std::string>& kv, ReflectionProbeSettings& s,
                                       bool& moved)
        {
            moved = false;
            if (const auto it = kv.find("at"); it != kv.end()) {
                float at[3];
                if (!ParseFloat3(it->second, at)) {
                    return "ERR at= needs x,y,z";
                }
                // Moving the capture point moves an unset box with it.
                for (int i = 0; i < 3; ++i) {
                    const float delta = at[i] - s.position[i];
                    s.position[i] = at[i];
                    if (kv.find("box") == kv.end() && kv.find("half") == kv.end()) {
                        s.boxMin[i] += delta;
                        s.boxMax[i] += delta;
                    }
                }
                moved = true;
            }
            if (const auto it = kv.find("half"); it != kv.end()) {
                float half[3];
                if (!ParseFloat3(it->second, half) || half[0] <= 0.0f || half[1] <= 0.0f || half[2] <= 0.0f) {
                    return "ERR half= needs three positive floats";
                }
                for (int i = 0; i < 3; ++i) {
                    s.boxMin[i] = s.position[i] - half[i];
                    s.boxMax[i] = s.position[i] + half[i];
                }
                moved = true;
            }
            if (const auto it = kv.find("box"); it != kv.end()) {
                float box[6] = {};
                if (!ParseFloat6(it->second, box)) {
                    return "ERR box= needs minx,miny,minz,maxx,maxy,maxz";
                }
                for (int i = 0; i < 3; ++i) {
                    if (!(box[i] < box[i + 3])) {
                        return "ERR box= min must be below max on every axis";
                    }
                    s.boxMin[i] = box[i];
                    s.boxMax[i] = box[i + 3];
                }
                moved = true;
            }
            for (int i = 0; i < 3; ++i) {
                if (s.position[i] < s.boxMin[i] || s.position[i] > s.boxMax[i]) {
                    return "ERR the capture point must lie inside the box";
                }
            }
            return {};
        }

        std::optional<size_t> ParseIndex(const std::vector<std::string>& args, size_t at, const ReflectionProbeSet& set)
        {
            if (at >= args.size()) {
                return std::nullopt;
            }
            const std::optional<int> index = ParseInt(args[at]);
            if (!index || *index < 0 || static_cast<size_t>(*index) >= set.Count()) {
                return std::nullopt;
            }
            return static_cast<size_t>(*index);
        }

        bool ParseRest(const std::vector<std::string>& args, size_t from, const std::vector<std::string>& allowed,
                       std::map<std::string, std::string>& kv)
        {
            const std::vector<std::string> rest(args.begin() + static_cast<std::ptrdiff_t>((std::min)(from, args.size())),
                                                args.end());
            return ParseKeyValues(rest, allowed, kv);
        }

        std::string Add(RenderEngine& renderer, const ApplicationCore& app, const std::vector<std::string>& args)
        {
            std::map<std::string, std::string> kv;
            if (!ParseRest(args, 1, { "at", "box", "half", "intensity", "fade", "on" }, kv)) {
                return "ERR unknown argument";
            }
            ReflectionProbeSettings s;
            const RenderCameraProxy& camera = app.GetViewCameraProxy();
            for (int i = 0; i < 3; ++i) {
                s.position[i] = camera.cameraPosition[i];
                s.boxMin[i] = s.position[i] - 10.0f;
                s.boxMax[i] = s.position[i] + 10.0f;
            }
            bool moved = false;
            std::string error = ApplyLookKeys(kv, s);
            if (error.empty()) {
                error = ApplyPlacementKeys(kv, s, moved);
            }
            if (!error.empty()) {
                return error;
            }
            const int index = renderer.GetReflectionProbes().Probes().Add(s);
            if (index < 0) {
                return "ERR all " + std::to_string(ReflectionProbeSet::MAX_PROBES) + " probes are in use";
            }
            return "OK added index=" + std::to_string(index) + " pos=" + FormatVec3(s.position) +
                   " box=" + FormatVec3(s.boxMin) + ":" + FormatVec3(s.boxMax) + " (capture queued; check status)";
        }

        std::string Set(RenderEngine& renderer, const std::vector<std::string>& args)
        {
            ReflectionProbeSet& set = renderer.GetReflectionProbes().Probes();
            const std::optional<size_t> index = ParseIndex(args, 1, set);
            if (!index) {
                return "ERR set needs a probe index (see list)";
            }
            std::map<std::string, std::string> kv;
            if (!ParseRest(args, 2, { "at", "box", "half", "intensity", "fade", "on" }, kv)) {
                return "ERR unknown argument";
            }
            ReflectionProbeSettings s = set.Entries()[*index].settings;
            bool moved = false;
            std::string error = ApplyLookKeys(kv, s);
            if (error.empty()) {
                error = ApplyPlacementKeys(kv, s, moved);
            }
            if (!error.empty()) {
                return error;
            }
            set.Update(*index, s, moved);
            return StatusLine(renderer, true);
        }
    }

    void RegisterReflectionProbeCommands(DebugCommandRegistry& registry, ApplicationCore& app)
    {
        registry.Register(
            "render.probe",
            "add [at=x,y,z] [box=minx,miny,minz,maxx,maxy,maxz | half=x,y,z] [fade= intensity= on=0|1] | "
            "set <i> [same keys] | remove <i> | clear | capture [i] | list | status | on | off | size=N | selftest "
            "- RP-1/RP-2 box reflection probes (up to 8, smallest box first; static raster capture over 6 frames "
            "each, GGX prefilter; DX12 raster)",
            [&app](const std::vector<std::string>& args) -> std::string {
                const std::string verb = args.empty() ? "status" : args[0];
                if (verb == "selftest") {
                    return RunReflectionProbeSelfTest();
                }
                if (!app.IsRendererReady()) {
                    return "ERR renderer not ready";
                }
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                ReflectionProbeSystem& probes = renderer.GetReflectionProbes();
                ReflectionProbeSet& set = probes.Probes();
                if (verb == "add") {
                    return Add(renderer, app, args);
                }
                if (verb == "set") {
                    return Set(renderer, args);
                }
                if (verb == "remove") {
                    const std::optional<size_t> index = ParseIndex(args, 1, set);
                    if (!index) {
                        return "ERR remove needs a probe index (see list)";
                    }
                    set.Remove(*index);
                    return StatusLine(renderer, true);
                }
                if (verb == "clear") {
                    set.Clear();
                    return StatusLine(renderer, false);
                }
                if (verb == "capture") {
                    if (args.size() < 2) {
                        set.QueueAll();
                    }
                    else if (const std::optional<size_t> index = ParseIndex(args, 1, set)) {
                        set.QueueCapture(*index);
                    }
                    else {
                        return "ERR capture takes no argument or a probe index";
                    }
                    return StatusLine(renderer, false);
                }
                if (verb == "list") {
                    return StatusLine(renderer, true);
                }
                for (const std::string& arg : args) {
                    if (arg == "status") {
                        continue;
                    }
                    if (const std::optional<bool> onOff = ParseOnOff(arg)) {
                        probes.SetEnabled(*onOff);
                        continue;
                    }
                    if (arg.rfind("size=", 0) == 0) {
                        const std::optional<int> size = ParseInt(arg.substr(5));
                        if (!size || *size <= 0 || !probes.SetFaceSize(static_cast<uint32_t>(*size))) {
                            return "ERR size= must be a power of two in 16..512";
                        }
                        continue;
                    }
                    return "ERR unknown argument: " + arg;
                }
                return StatusLine(renderer, false);
            });
    }
}
