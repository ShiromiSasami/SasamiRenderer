#include "FluidWindCommands.h"
#include "Application/Tools/AppTools.h"
#include "Application/Internal/RendererAccess.h"
#include "ApplicationCore.h"
#include "Application/Debug/RemoteControl/DebugCommandArgs.h"
#include "Application/Debug/RemoteControl/DebugCommandRegistry.h"
#include "Renderer/Passes/Fluid/FluidDebugParticlesRenderPass.h"
#include "Renderer/Passes/Lighting/VolumetricFogRenderPass.h"
#include "Renderer/Runtime/Renderer.h"
#include "Application/Input/WindTapGesture.h"

#include <cmath>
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

        std::string Vec3(const float v[3])
        {
            return FormatFloat(v[0]) + "," + FormatFloat(v[1]) + "," + FormatFloat(v[2]);
        }

        bool ParseFloats(const std::vector<std::string>& args, size_t first, size_t count, float* out)
        {
            if (args.size() < first + count) {
                return false;
            }
            for (size_t i = 0; i < count; ++i) {
                const std::optional<float> v = ParseFloat(args[first + i]);
                if (!v || !std::isfinite(*v)) {
                    return false;
                }
                out[i] = *v;
            }
            return true;
        }

        std::string Add(Renderer::DynamicWindSources& winds, const std::vector<std::string>& args)
        {
            Renderer::DynamicWindSource source;
            if (!ParseFloats(args, 1, 3, source.position) || !ParseFloats(args, 4, 3, source.velocity)) {
                return "ERR usage: fluid.wind add x y z vx vy vz [r=R] [life=L]";
            }
            std::map<std::string, std::string> keys;
            const std::vector<std::string> rest(args.begin() + 7, args.end());
            if (!Application::Debug::ParseKeyValues(rest, {"r", "life"}, keys)) {
                return "ERR unknown option (r= life=)";
            }
            if (keys.count("r")) {
                const std::optional<float> r = ParseFloat(keys["r"]);
                if (!r || !std::isfinite(*r) || !(*r > 0.0f)) {
                    return "ERR r must be > 0";
                }
                source.radius = *r;
            }
            if (keys.count("life")) {
                const std::optional<float> life = ParseFloat(keys["life"]);
                if (!life) {
                    return "ERR bad life";
                }
                source.lifetime = *life;
            }
            const uint32_t id = winds.Add(source);
            return "OK id=" + std::to_string(id) + " count=" + std::to_string(winds.Sources().size());
        }

        std::string List(const Renderer::DynamicWindSources& winds)
        {
            std::string out = "OK count=" + std::to_string(winds.Sources().size());
            for (const Renderer::DynamicWindSource& s : winds.Sources()) {
                out += "\nid=" + std::to_string(s.id) + " pos=" + Vec3(s.position) + " r=" + FormatFloat(s.radius) +
                       " vel=" + Vec3(s.velocity) + " life=" + FormatFloat(s.lifetime) + " age=" + FormatFloat(s.age) +
                       " env=" + FormatFloat(Renderer::DynamicWindSources::Envelope(s));
            }
            return out;
        }
    }

    const char* SetWaterFogEnabled(Application::ApplicationCore& app, bool enabled)
    {
        Renderer::Settings::WaterFogSettings settings = app.GetWaterFogSettings();
        settings.enabled = enabled;
        app.SetWaterFogSettings(settings);
        if (!enabled) {
            return "";
        }
        Renderer::VolumetricFogSettings fog = app.GetVolumetricFogSettings();
        if (fog.enabled) {
            return "";
        }
        fog.enabled = true;
        fog.density = 0.0f;
        app.SetVolumetricFogSettings(fog);
        return " (VolumetricFog was off: enabled it with density=0)";
    }

    void RegisterFluidWindCommands(Application::ApplicationCore& app)
    {
        Application::Debug::DebugCommandRegistry* registry = Tools::GetDebugCommandRegistry(app);
        if (!registry) {
            return;
        }
        registry->Register("fluid.fog",
            "[on|off|status] [density= height= rate= tau= wind= noise= res= jacobi=] - fog sheet on the water"
            " (2D stable fluid driven by the smoke ambient wind + fluid.wind sources, added to the VolumetricFog medium:"
            " density * d * exp(-(y - h) / height))",
            [&app](const std::vector<std::string>& args) -> std::string {
                std::string note;
                std::vector<std::string> keyArgs;
                std::optional<bool> toggle;
                for (const std::string& arg : args) {
                    if (arg == "on" || arg == "off") {
                        toggle = (arg == "on");
                    } else if (arg != "status") {
                        keyArgs.push_back(arg);
                    }
                }
                std::map<std::string, std::string> keys;
                if (!Application::Debug::ParseKeyValues(keyArgs, {"density", "height", "rate", "tau", "wind", "noise", "res", "jacobi"}, keys)) {
                    return "ERR usage: fluid.fog [on|off|status] [density= height= rate= tau= wind= noise= res= jacobi=]";
                }
                Renderer::Settings::WaterFogSettings settings = app.GetWaterFogSettings();
                const struct { const char* name; float* value; float minValue; } floats[] = {
                    {"density", &settings.density, 0.0f}, {"height", &settings.height, 0.01f}, {"rate", &settings.rate, 0.0f},
                    {"tau", &settings.tau, 0.05f}, {"wind", &settings.windTau, 0.01f}, {"noise", &settings.noise, 0.0f},
                };
                for (const auto& f : floats) {
                    if (keys.count(f.name)) {
                        const std::optional<float> v = ParseFloat(keys[f.name]);
                        if (!v || *v < f.minValue) {
                            return std::string("ERR ") + f.name + " must be >= " + FormatFloat(f.minValue);
                        }
                        *f.value = *v;
                    }
                }
                for (const char* name : {"res", "jacobi"}) {
                    if (keys.count(name)) {
                        const std::optional<int> v = Application::Debug::ParseInt(keys[name]);
                        if (!v || *v < 0) {
                            return std::string("ERR ") + name + " must be >= 0";
                        }
                        (std::string(name) == "res" ? settings.res : settings.jacobi) = static_cast<uint32_t>(*v);
                    }
                }
                app.SetWaterFogSettings(settings);
                if (toggle) {
                    note = SetWaterFogEnabled(app, *toggle);
                }
                const Renderer::Settings::WaterFogSettings s = app.GetWaterFogSettings();
                const Renderer::Settings::WaterFogStats stats = app.GetWaterFogStats();
                const Renderer::VolumetricFogSettings fog = app.GetVolumetricFogSettings();
                std::string out = std::string("OK fog=") + (s.enabled ? "on" : "off") + " density=" + FormatFloat(s.density) +
                    " height=" + FormatFloat(s.height) + " rate=" + FormatFloat(s.rate) + " tau=" + FormatFloat(s.tau) +
                    " wind=" + FormatFloat(s.windTau) + " noise=" + FormatFloat(s.noise) + " res=" + std::to_string(s.res) +
                    " jacobi=" + std::to_string(s.jacobi) + " grid=" + std::to_string(stats.countX) + "x" +
                    std::to_string(stats.countZ) + " cell=" + FormatFloat(stats.cellSize) + " steps=" + std::to_string(stats.steps) +
                    " fogPass=" + (fog.enabled ? "on" : "off") + (fog.froxel ? " froxel" : " march") + note;
                const std::string error = app.GetWaterFogError();
                if (!error.empty()) {
                    out += " error=" + error;
                }
                return out;
            });
        registry->Register("fluid.current",
            "[on|off] [gain=G] [tau=T] | sample x z - wind-driven current of the water heightfield"
            " (target = 3% x gain x (smoke ambient wind + fluid.wind sources), relaxed with tau; ripples are carried along it)",
            [&app](const std::vector<std::string>& args) -> std::string {
                Renderer::RenderEngine& renderer = Internal::RendererAccess::Get(app);
                if (!args.empty() && args[0] == "sample") {
                    float xz[2];
                    if (!ParseFloats(args, 1, 2, xz)) {
                        return "ERR usage: fluid.current sample x z";
                    }
                    float ambient[3];
                    renderer.GetSmokeWindVelocity(ambient);
                    const float p[3] = { xz[0], app.GetFluidSurfaceHeight(), xz[1] };
                    float current[2];
                    const float scale = renderer.GetFluidCurrentSettings().enabled ? renderer.GetFluidCurrentScale() : 0.0f;
                    Renderer::FluidHeightfieldSim::TargetCurrent(renderer.GetDynamicWind(), ambient, scale, p, current);
                    return "OK target=" + FormatFloat(current[0]) + "," + FormatFloat(current[1]) + " (CPU target, not the relaxed GPU field)";
                }
                Renderer::FluidHeightfieldSim::CurrentSettings settings = renderer.GetFluidCurrentSettings();
                std::vector<std::string> keyArgs;
                for (const std::string& arg : args) {
                    if (arg == "on" || arg == "off") {
                        settings.enabled = (arg == "on");
                    } else {
                        keyArgs.push_back(arg);
                    }
                }
                std::map<std::string, std::string> keys;
                if (!Application::Debug::ParseKeyValues(keyArgs, {"gain", "tau"}, keys)) {
                    return "ERR usage: fluid.current [on|off] [gain=G] [tau=T] | sample x z";
                }
                if (keys.count("gain")) {
                    const std::optional<float> v = ParseFloat(keys["gain"]);
                    if (!v || *v < 0.0f) {
                        return "ERR gain must be >= 0";
                    }
                    settings.gain = *v;
                }
                if (keys.count("tau")) {
                    const std::optional<float> v = ParseFloat(keys["tau"]);
                    if (!v || *v <= 0.0f) {
                        return "ERR tau must be > 0";
                    }
                    settings.tau = *v;
                }
                renderer.SetFluidCurrentSettings(settings);
                const auto& s = renderer.GetFluidCurrentSettings();
                return std::string("OK current=") + (s.enabled ? "on" : "off") + " gain=" + FormatFloat(s.gain) +
                       " tau=" + FormatFloat(s.tau) + " scale=" + FormatFloat(renderer.GetFluidCurrentScale());
            });
        registry->Register("fluid.windwave",
            "[on|off] [gain=G] [gust=K] | sample x z - wind pressure on the water heightfield"
            " (equivalent height -gain * p / (rho_w g); p = 0.5 rho_a max(-w_y,0)^2 + gust * rho_a |w_xz|^2 * noise)",
            [&app](const std::vector<std::string>& args) -> std::string {
                Renderer::RenderEngine& renderer = Internal::RendererAccess::Get(app);
                Renderer::FluidHeightfieldSim::WindWaveSettings settings = renderer.GetFluidWindWaveSettings();
                if (!args.empty() && args[0] == "sample") {
                    float xz[2];
                    if (!ParseFloats(args, 1, 2, xz)) {
                        return "ERR usage: fluid.windwave sample x z";
                    }
                    float ambient[3];
                    renderer.GetSmokeWindVelocity(ambient);
                    const float p[3] = { xz[0], app.GetFluidSurfaceHeight(), xz[1] };
                    const float h = Renderer::FluidHeightfieldSim::WindPressureHeight(renderer.GetDynamicWind(), ambient, settings, p);
                    return "OK meanHeight=" + FormatFloat(h) + " m (steady dent, gusts left out; CPU)";
                }
                std::vector<std::string> keyArgs;
                for (const std::string& arg : args) {
                    if (arg == "on" || arg == "off") {
                        settings.enabled = (arg == "on");
                    } else {
                        keyArgs.push_back(arg);
                    }
                }
                std::map<std::string, std::string> keys;
                if (!Application::Debug::ParseKeyValues(keyArgs, {"gain", "gust"}, keys)) {
                    return "ERR usage: fluid.windwave [on|off] [gain=G] [gust=K] | sample x z";
                }
                for (const char* name : {"gain", "gust"}) {
                    if (keys.count(name)) {
                        const std::optional<float> v = ParseFloat(keys[name]);
                        if (!v || *v < 0.0f) {
                            return std::string("ERR ") + name + " must be >= 0";
                        }
                        (std::string(name) == "gain" ? settings.gain : settings.gust) = *v;
                    }
                }
                renderer.SetFluidWindWaveSettings(settings);
                const auto& s = renderer.GetFluidWindWaveSettings();
                return std::string("OK windwave=") + (s.enabled ? "on" : "off") + " gain=" + FormatFloat(s.gain) +
                       " gust=" + FormatFloat(s.gust);
            });
        registry->Register("fluid.water",
            "[status] [speed=C] [damping=D] [surface=0|1] [height=Y] - surface pass on/off, rest height (m), wave speed (m/s, > 0) and damping (amplitude kept per 1/60 s, 0..1) of the"
            " water heightfield, plus the substep plan of the last update (substeps, Courant number, capHits = updates"
            " that the 16-substep cap shortened, truncated = simulated time dropped by it)",
            [&app](const std::vector<std::string>& args) -> std::string {
                Renderer::RenderEngine& renderer = Internal::RendererAccess::Get(app);
                std::vector<std::string> keyArgs;
                for (const std::string& arg : args) {
                    if (arg != "status") {
                        keyArgs.push_back(arg);
                    }
                }
                std::map<std::string, std::string> keys;
                if (!Application::Debug::ParseKeyValues(keyArgs, {"speed", "damping", "surface", "height"}, keys)) {
                    return "ERR usage: fluid.water [status] [speed=C] [damping=D] [surface=0|1] [height=Y]";
                }
                // surface= toggles the FluidSurface pass and height= moves the rest surface, so the water
                // can be A/B'd against the floor without rebuilding the app.
                if (keys.count("surface") && keys["surface"] != "0" && keys["surface"] != "1") {
                    return "ERR surface must be 0 or 1";
                }
                std::optional<float> height;
                if (keys.count("height")) {
                    height = Application::Debug::ParseFiniteFloat(keys["height"]);
                    if (!height) {
                        return "ERR height must be a finite number";
                    }
                }
                // Validate every value before applying any: the setters silently replace out-of-range values
                // with their defaults.
                std::optional<float> speed;
                std::optional<float> damping;
                if (keys.count("speed")) {
                    speed = ParseFloat(keys["speed"]);
                    if (!speed || !(*speed > 0.0f)) {
                        return "ERR speed must be > 0";
                    }
                }
                if (keys.count("damping")) {
                    damping = ParseFloat(keys["damping"]);
                    if (!damping || !(*damping >= 0.0f && *damping <= 1.0f)) {
                        return "ERR damping must be in [0, 1]";
                    }
                }
                if (speed) {
                    renderer.SetFluidWaveSpeed(*speed);
                }
                if (damping) {
                    renderer.SetFluidDamping(*damping);
                }
                if (keys.count("surface")) {
                    app.SetFluidSurfaceEnabled(keys["surface"] == "1");
                }
                if (height) {
                    app.SetFluidSurfaceHeight(*height);
                }
                const Renderer::FluidHeightfieldSim::SubstepStats& st = renderer.GetFluidSubstepStats();
                const float cell = renderer.GetFluidCellSize();
                const float waveSpeed = renderer.GetFluidWaveSpeed();
                const float courant = cell > 0.0f ? waveSpeed * st.lastSubDt / cell : 0.0f;
                return std::string("OK sim=") + (renderer.GetFluidSimEnabled() ? "on" : "off") +
                       " surface=" + (app.GetFluidSurfaceEnabled() ? "1" : "0") +
                       " height=" + FormatFloat(app.GetFluidSurfaceHeight()) +
                       " speed=" + FormatFloat(waveSpeed) + " damping=" + FormatFloat(renderer.GetFluidDamping()) +
                       " cell=" + FormatFloat(cell) + " substeps=" + std::to_string(st.lastSubsteps) +
                       " maxSubsteps=" + std::to_string(st.maxSubsteps) + " dt=" + FormatFloat(st.lastDt) +
                       " subDt=" + FormatFloat(st.lastSubDt) + " simulated=" + FormatFloat(st.lastSimulatedDt) +
                       " truncated=" + FormatFloat(st.lastTruncatedSec) + " courant=" + FormatFloat(courant) +
                       " updates=" + std::to_string(st.updates) + " capHits=" + std::to_string(st.capHits) +
                       " totalTruncated=" + FormatFloat(static_cast<float>(st.totalTruncatedSec));
            });
        registry->Register("fluid.debugparticles",
            "[on|off|status] [size=S] [vrange=V] [hrange=H] [hscale=K] [mode=velocity|height] - one sphere per water"
            " heightfield cell at its simulated height (x hscale), radius size x cell, coloured blue/white/red by"
            " vertical velocity (+-vrange m/s) or height (+-hrange m)",
            [&app](const std::vector<std::string>& args) -> std::string {
                Renderer::RenderEngine& renderer = Internal::RendererAccess::Get(app);
                Renderer::FluidDebugParticlesRenderPass* pass = renderer.GetFluidDebugParticlesRenderPass();
                if (!pass || !pass->IsInitialized()) {
                    return "ERR debug particle pass not initialized (DX12 only)";
                }
                std::optional<bool> enable;
                std::vector<std::string> keyArgs;
                for (const std::string& arg : args) {
                    if (arg == "on") {
                        enable = true;
                    } else if (arg == "off") {
                        enable = false;
                    } else if (arg != "status") {
                        keyArgs.push_back(arg);
                    }
                }
                std::map<std::string, std::string> keys;
                if (!Application::Debug::ParseKeyValues(keyArgs, {"size", "vrange", "hrange", "hscale", "mode"}, keys)) {
                    return "ERR usage: fluid.debugparticles [on|off|status] [size=S] [vrange=V] [hrange=H] [hscale=K]"
                           " [mode=velocity|height]";
                }
                // Parse everything before applying anything, so a bad value leaves the settings unchanged.
                std::map<std::string, float> values;
                for (const char* key : {"size", "vrange", "hrange", "hscale"}) {
                    if (!keys.count(key)) {
                        continue;
                    }
                    const std::optional<float> v = ParseFloat(keys[key]);
                    if (!v || !std::isfinite(*v) || !(*v > 0.0f)) {
                        return std::string("ERR ") + key + " must be a number > 0";
                    }
                    values[key] = *v;
                }
                std::optional<Renderer::FluidDebugParticlesRenderPass::ColorMode> mode;
                if (keys.count("mode")) {
                    if (keys["mode"] == "velocity") {
                        mode = Renderer::FluidDebugParticlesRenderPass::ColorMode::Velocity;
                    } else if (keys["mode"] == "height") {
                        mode = Renderer::FluidDebugParticlesRenderPass::ColorMode::Height;
                    } else {
                        return "ERR mode must be velocity or height";
                    }
                }
                if (values.count("size")) pass->SetRadiusScale(values["size"]);
                if (values.count("vrange")) pass->SetVelocityRange(values["vrange"]);
                if (values.count("hrange")) pass->SetHeightRange(values["hrange"]);
                if (values.count("hscale")) pass->SetHeightScale(values["hscale"]);
                if (mode) pass->SetColorMode(*mode);
                if (enable) renderer.SetFluidDebugParticlesEnabled(*enable);
                const uint32_t cells = renderer.GetFluidCountX() * renderer.GetFluidCountZ();
                return std::string("OK enabled=") + (renderer.GetFluidDebugParticlesEnabled() ? "1" : "0") +
                       " mode=" + (pass->GetColorMode() == Renderer::FluidDebugParticlesRenderPass::ColorMode::Height
                                       ? "height" : "velocity") +
                       " size=" + FormatFloat(pass->GetRadiusScale()) +
                       " vrange=" + FormatFloat(pass->GetVelocityRange()) +
                       " hrange=" + FormatFloat(pass->GetHeightRange()) +
                       " hscale=" + FormatFloat(pass->GetHeightScale()) +
                       " cells=" + std::to_string(cells) + " grid=" + std::to_string(renderer.GetFluidCountX()) + "x" +
                       std::to_string(renderer.GetFluidCountZ());
            });
        registry->Register("fluid.wind",
            "add x y z vx vy vz [r=R] [life=L] | list | remove <id> | clear | sample x y z | pick cx cy | selftest"
            " - run-time wind sources (life <= 0 = permanent); smoke follows them",
            [&app](const std::vector<std::string>& args) -> std::string {
                Renderer::DynamicWindSources& winds = Internal::RendererAccess::Get(app).GetDynamicWind();
                const std::string sub = args.empty() ? "list" : args[0];
                if (sub == "add") {
                    return Add(winds, args);
                }
                if (sub == "list") {
                    return List(winds);
                }
                if (sub == "remove") {
                    const std::optional<int> id = args.size() > 1 ? Application::Debug::ParseInt(args[1]) : std::nullopt;
                    if (!id) {
                        return "ERR usage: fluid.wind remove <id>";
                    }
                    return winds.Remove(static_cast<uint32_t>(*id)) ? "OK removed" : "ERR no source with that id";
                }
                if (sub == "clear") {
                    winds.Clear();
                    return "OK cleared";
                }
                if (sub == "sample") {
                    float p[3];
                    if (!ParseFloats(args, 1, 3, p)) {
                        return "ERR usage: fluid.wind sample x y z";
                    }
                    float v[3];
                    float w = 0.0f;
                    winds.Sample(p, v, w);
                    return "OK vel=" + Vec3(v) + " weight=" + FormatFloat(w);
                }
                if (sub == "pick") {
                    float xy[2];
                    if (!ParseFloats(args, 1, 2, xy)) {
                        return "ERR usage: fluid.wind pick <clientX> <clientY>";
                    }
                    float p[3];
                    float dir[3];
                    const Input::WindTapHit hit = Input::ResolveWindTapPoint(app, xy[0], xy[1], 0.4f, p, dir);
                    if (hit == Input::WindTapHit::None) {
                        return "ERR no valid view";
                    }
                    return std::string("OK hit=") + ToString(hit) + " pos=" + Vec3(p) + " tapDir=" + Vec3(dir) +
                           " (lift 0.4, as the Tap to blow default)";
                }
                if (sub == "selftest") {
                    return Renderer::DynamicWindSources::SelfTest();
                }
                return "ERR unknown subcommand " + sub;
            });
    }
}
