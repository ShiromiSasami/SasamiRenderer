#include "Application/Debug/RemoteControl/DebugDecalCommands.h"
#include "Application/Internal/RendererAccess.h"

#include "Application/ApplicationCore.h"
#include "Application/Debug/RemoteControl/DebugCommandArgs.h"
#include "Application/Debug/RemoteControl/DebugCommandRegistry.h"
#include "Renderer/Passes/Geometry/DeferredDecalRenderPass.h"
#include "Renderer/Runtime/Renderer.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace SasamiEngine::inline Application::Debug
{
    namespace
    {
        constexpr float kDegToRad = 3.14159265f / 180.0f;
        const char* const kUsage =
            "ERR usage: render.decal [off|deferred|clustered|list|clear] | render.decal add pos=x,y,z size=x,y,z "
            "[yaw=deg pitch=deg shape=paint|dent color=r,g,b opacity=0..1 rough=0..1 metal=0..1 normal=>=0]";

        std::string FormatVec3(const float v[3])
        {
            return FormatFloat(v[0]) + "," + FormatFloat(v[1]) + "," + FormatFloat(v[2]);
        }

        std::string StatusLine(RenderEngine& renderer, bool list)
        {
            DeferredDecalRenderPass* pass = renderer.GetDeferredDecalRenderPass();
            const std::vector<std::string> tags = renderer.GetRenderPassTags();
            std::ostringstream out;
            out << "OK mode=" << renderer.GetDecalMode() << " count=" << (pass ? pass->GetDecals().size() : 0u)
                << " max=" << DeferredDecalRenderPass::kMaxDecals
                << " inGraph=" << (std::find(tags.begin(), tags.end(), "DeferredDecal") != tags.end() ? 1 : 0);
            // Clustered binning of the last frame: decals on screen, summed screen tiles and depth bins.
            const ClusteredDecalStats stats = renderer.GetClusteredDecalStats();
            out << " clusteredDecals=" << stats.decals << " clusteredTiles=" << stats.tiles
                << " clusteredBins=" << stats.bins;
            if (list && pass) {
                const std::vector<DecalDesc>& decals = pass->GetDecals();
                for (size_t i = 0; i < decals.size(); ++i) {
                    const DecalDesc& d = decals[i];
                    out << " | " << i << ": pos=" << FormatVec3(d.position) << " size=" << FormatVec3(d.size)
                        << " shape=" << (d.shape == 0 ? "paint" : "dent") << " color=" << FormatVec3(d.color)
                        << " opacity=" << FormatFloat(d.opacity);
                }
            }
            return out.str();
        }

        // Finite float in [lo, hi].
        bool ParseInRange(const std::string& text, float lo, float hi, float& out)
        {
            const std::optional<float> value = ParseFloat(text);
            if (!value || !std::isfinite(*value) || *value < lo || *value > hi) {
                return false;
            }
            out = *value;
            return true;
        }

        std::string AddDecal(RenderEngine& renderer, const std::vector<std::string>& args)
        {
            DeferredDecalRenderPass* pass = renderer.GetDeferredDecalRenderPass();
            if (!pass) {
                return "ERR decal pass missing";
            }
            std::map<std::string, std::string> kv;
            const std::vector<std::string> keys = {
                "pos", "size", "yaw", "pitch", "shape", "color", "opacity", "rough", "metal", "normal" };
            if (!ParseKeyValues(std::vector<std::string>(args.begin() + 1, args.end()), keys, kv) ||
                !kv.count("pos") || !kv.count("size")) {
                return kUsage;
            }
            DecalDesc d;
            if (!ParseFloat3(kv["pos"], d.position)) return "ERR bad pos: " + kv["pos"];
            if (!ParseFloat3(kv["size"], d.size) || d.size[0] <= 0.0f || d.size[1] <= 0.0f || d.size[2] <= 0.0f) {
                return "ERR bad size (three values > 0): " + kv["size"];
            }
            float degrees = 0.0f;
            if (kv.count("yaw")) {
                if (!ParseInRange(kv["yaw"], -360.0f, 360.0f, degrees)) return "ERR bad yaw: " + kv["yaw"];
                d.yaw = degrees * kDegToRad;
            }
            if (kv.count("pitch")) {
                if (!ParseInRange(kv["pitch"], -180.0f, 180.0f, degrees)) return "ERR bad pitch: " + kv["pitch"];
                d.pitch = degrees * kDegToRad;
            }
            if (kv.count("shape")) {
                if (kv["shape"] == "paint") d.shape = 0;
                else if (kv["shape"] == "dent") d.shape = 1;
                else return "ERR bad shape (paint|dent): " + kv["shape"];
            }
            if (kv.count("color")) {
                if (!ParseFloat3(kv["color"], d.color) || d.color[0] < 0.0f || d.color[1] < 0.0f || d.color[2] < 0.0f ||
                    d.color[0] > 1.0f || d.color[1] > 1.0f || d.color[2] > 1.0f) {
                    return "ERR bad color (three values 0..1): " + kv["color"];
                }
            }
            if (kv.count("opacity") && !ParseInRange(kv["opacity"], 0.0f, 1.0f, d.opacity)) return "ERR bad opacity: " + kv["opacity"];
            if (kv.count("rough") && !ParseInRange(kv["rough"], 0.0f, 1.0f, d.roughness)) return "ERR bad rough: " + kv["rough"];
            if (kv.count("metal") && !ParseInRange(kv["metal"], 0.0f, 1.0f, d.metallic)) return "ERR bad metal: " + kv["metal"];
            if (kv.count("normal") && !ParseInRange(kv["normal"], 0.0f, 8.0f, d.normalStrength)) return "ERR bad normal: " + kv["normal"];
            if (!pass->AddDecal(d)) {
                return "ERR decal limit reached (" + std::to_string(DeferredDecalRenderPass::kMaxDecals) + ")";
            }
            return StatusLine(renderer, false);
        }
    }

    void RegisterDecalCommands(DebugCommandRegistry& registry, ApplicationCore& app)
    {
        registry.Register("render.decal",
            "[off|deferred|clustered|list|clear] | add pos=x,y,z size=x,y,z [yaw= pitch= (deg) shape=paint|dent color=r,g,b opacity= rough= metal= normal=] - "
            "decals projected along the box's local +Y (deferred: GBuffer only; clustered: blended in the vertex-path "
            "GBuffer and forward / OIT shaders, so it reaches translucent surfaces; both DX12 only)",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                if (args.empty()) {
                    return StatusLine(renderer, false);
                }
                const std::string& sub = args[0];
                if (sub == "add") {
                    return AddDecal(renderer, args);
                }
                if (args.size() != 1) {
                    return kUsage;
                }
                if (sub == "off" || sub == "0") {
                    renderer.SetDecalMode(0);
                } else if (sub == "deferred" || sub == "1") {
                    renderer.SetDecalMode(1);
                } else if (sub == "clustered" || sub == "2") {
                    renderer.SetDecalMode(2);
                } else if (sub == "clear") {
                    if (DeferredDecalRenderPass* pass = renderer.GetDeferredDecalRenderPass()) {
                        pass->ClearDecals();
                    }
                } else if (sub != "list") {
                    return kUsage;
                }
                return StatusLine(renderer, sub == "list");
            });
    }
}
