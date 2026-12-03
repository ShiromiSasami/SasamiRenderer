#include "Application/Debug/RemoteControl/DebugLightCommands.h"

#include "Application/Debug/RemoteControl/DebugCommandRegistry.h"
#include "Application/Internal/RendererAccess.h"
#include "Application/ApplicationCore.h"
#include "Renderer/Runtime/Renderer.h"
#include "Application/Light/DirectionalLight.h"
#include "Application/Object/PointLight.h"
#include "Application/Debug/RemoteControl/DebugCommandArgs.h"

#include <cmath>
#include <map>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

namespace SasamiEngine::Application::Debug
{
    namespace
    {
        constexpr float kDegToRad = std::numbers::pi_v<float> / 180.0f;
        constexpr float kRadToDeg = 180.0f / std::numbers::pi_v<float>;
    }

    // Every setter below reads the value back from ApplicationCore after writing it, rather than
    // echoing the value the caller requested, because SetDirectionalLight may clamp or reject
    // parts of the request. Reporting the read-back keeps the remote caller from believing a
    // rejected change actually applied (same rationale as DebugRenderCommands.cpp).
    void RegisterLightCommands(DebugCommandRegistry& registry, ApplicationCore& app)
    {
        registry.Register("light.get", "current directional light state",
            [&app](const std::vector<std::string>&) -> std::string {
                const auto light = app.GetDirectionalLight();
                return "OK yawDeg=" + FormatFloat(light.yaw * kRadToDeg)
                     + " pitchDeg=" + FormatFloat(light.pitch * kRadToDeg)
                     + " yaw=" + FormatFloat(light.yaw)
                     + " pitch=" + FormatFloat(light.pitch)
                     + " intensity=" + FormatFloat(light.intensity)
                     + " distance=" + FormatFloat(light.distance)
                     + " orthoHalf=" + FormatFloat(light.orthoHalf)
                     + " nearZ=" + FormatFloat(light.nearZ)
                     + " farZ=" + FormatFloat(light.farZ)
                     + " shadowDistance=" + FormatFloat(light.shadowDistance)
                     + " depthBias=" + FormatFloat(light.depthBias)
                     + " slopeScaleBias=" + FormatFloat(light.slopeScaleBias)
                     + " normalBias=" + FormatFloat(light.normalBias)
                     + " farBiasScale=" + FormatFloat(light.farBiasScale)
                     + " contactShadow=" + std::string(light.contactShadowEnabled ? "1" : "0")
                     + " cascadeExponent=" + FormatFloat(light.cascadeDistributionExponent)
                     + " cascadeBlend=" + FormatFloat(light.cascadeBlendFraction);
            });

        // Arguments are DEGREES even though DirectionalLight stores yaw/pitch in radians, because
        // sun angles are naturally reasoned about in degrees. Camera::SetYawPitch (the analogous
        // camera command) takes radians, so both the help text and the reply echo degrees *and*
        // radians together to avoid unit mix-ups between the two commands.
        registry.Register("light.dir", "<yawDeg> <pitchDeg> - set sun direction in DEGREES (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (args.empty()) {
                    const auto light = app.GetDirectionalLight();
                    return "OK yawDeg=" + FormatFloat(light.yaw * kRadToDeg)
                         + " pitchDeg=" + FormatFloat(light.pitch * kRadToDeg)
                         + " yaw=" + FormatFloat(light.yaw)
                         + " pitch=" + FormatFloat(light.pitch);
                }
                if (args.size() != 2) {
                    return "ERR usage: light.dir <yawDeg> <pitchDeg>";
                }
                const auto yawDeg = ParseFloat(args[0]);
                const auto pitchDeg = ParseFloat(args[1]);
                if (!yawDeg || !pitchDeg) {
                    return "ERR usage: light.dir <yawDeg> <pitchDeg>";
                }

                auto light = app.GetDirectionalLight();
                light.yaw = *yawDeg * kDegToRad;
                light.pitch = *pitchDeg * kDegToRad;
                app.SetDirectionalLight(light);

                const auto readBack = app.GetDirectionalLight();
                return "OK yawDeg=" + FormatFloat(readBack.yaw * kRadToDeg)
                     + " pitchDeg=" + FormatFloat(readBack.pitch * kRadToDeg)
                     + " yaw=" + FormatFloat(readBack.yaw)
                     + " pitch=" + FormatFloat(readBack.pitch);
            });

        registry.Register("light.intensity", "<f> - set directional light intensity (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (args.empty()) {
                    return "OK intensity=" + FormatFloat(app.GetDirectionalLight().intensity);
                }
                const auto value = ParseFloat(args[0]);
                if (!value || *value < 0.0f) {
                    return "ERR intensity must be >= 0";
                }

                auto light = app.GetDirectionalLight();
                light.intensity = *value;
                app.SetDirectionalLight(light);
                return "OK intensity=" + FormatFloat(app.GetDirectionalLight().intensity);
            });

        registry.Register("light.ortho", "<f> - set shadow ortho half-size (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (args.empty()) {
                    return "OK orthoHalf=" + FormatFloat(app.GetDirectionalLight().orthoHalf);
                }
                const auto value = ParseFloat(args[0]);
                if (!value || *value <= 0.0f) {
                    return "ERR orthoHalf must be > 0";
                }

                auto light = app.GetDirectionalLight();
                light.orthoHalf = *value;
                app.SetDirectionalLight(light);
                return "OK orthoHalf=" + FormatFloat(app.GetDirectionalLight().orthoHalf);
            });

        registry.Register("light.range", "<nearZ> <farZ> - set shadow projection near/far (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (args.empty()) {
                    const auto light = app.GetDirectionalLight();
                    return "OK nearZ=" + FormatFloat(light.nearZ) + " farZ=" + FormatFloat(light.farZ);
                }
                if (args.size() != 2) {
                    return "ERR usage: light.range <nearZ> <farZ>";
                }
                const auto nearZ = ParseFloat(args[0]);
                const auto farZ = ParseFloat(args[1]);
                if (!nearZ || !farZ || *nearZ <= 0.0f || *farZ <= *nearZ) {
                    return "ERR require 0 < nearZ < farZ";
                }

                auto light = app.GetDirectionalLight();
                light.nearZ = *nearZ;
                light.farZ = *farZ;
                app.SetDirectionalLight(light);

                const auto readBack = app.GetDirectionalLight();
                return "OK nearZ=" + FormatFloat(readBack.nearZ) + " farZ=" + FormatFloat(readBack.farZ);
            });

        // Contact shadows are multiplied into the same directional visibility term as the
        // cascade lookup, so a screen-space artefact and a shadow-map artefact are
        // indistinguishable until one of them can be switched off.
        registry.Register("light.contactshadow", "<0|1> - screen-space contact shadows for the directional light (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                auto light = app.GetDirectionalLight();
                if (args.empty()) {
                    return std::string("OK contactShadow=") + (light.contactShadowEnabled ? "1" : "0");
                }
                const auto value = ParseFloat(args[0]);
                if (!value || (*value != 0.0f && *value != 1.0f)) {
                    return "ERR usage: light.contactshadow <0|1>";
                }
                light.contactShadowEnabled = (*value != 0.0f);
                app.SetDirectionalLight(light);
                return std::string("OK contactShadow=") + (light.contactShadowEnabled ? "1" : "0");
            });

        // Same choices as the editor's Shadow radio buttons (DirectionalLightDetails.cpp), so the VSM
        // paths can be reached without the UI.
        registry.Register("light.shadowmode", "<single|csm4|vsm|vsm4> - directional shadow technique (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                static const char* const kNames[] = { "single", "csm4", "vsm", "vsm4" };
                auto light = app.GetDirectionalLight();
                if (!args.empty()) {
                    uint32_t mode = 0;
                    while (mode < 4 && args[0] != kNames[mode]) ++mode;
                    if (args.size() != 1 || mode == 4) {
                        return "ERR usage: light.shadowmode <single|csm4|vsm|vsm4>";
                    }
                    light.shadowMode = static_cast<DirectionalShadowMode>(mode);
                    app.SetDirectionalLight(light);
                    light = app.GetDirectionalLight();
                }
                const uint32_t current = static_cast<uint32_t>(light.shadowMode);
                return std::string("OK shadowMode=") + (current < 4 ? kNames[current] : "unknown");
            });

        registry.Register("light.vsmblur", "<0|1> - Gaussian blur of the VSM moments (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (!args.empty()) {
                    const auto value = ParseFloat(args[0]);
                    if (args.size() != 1 || !value || (*value != 0.0f && *value != 1.0f)) {
                        return "ERR usage: light.vsmblur <0|1>";
                    }
                    app.SetVsmBlurEnabled(*value != 0.0f);
                }
                return std::string("OK vsmBlur=") + (app.GetVsmBlurEnabled() ? "1" : "0");
            });

        registry.Register("light.bias", "<depthBias> [slopeScaleBias] [normalBias] - set shadow depth bias (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (args.empty()) {
                    const auto light = app.GetDirectionalLight();
                    return "OK depthBias=" + FormatFloat(light.depthBias)
                         + " slopeScaleBias=" + FormatFloat(light.slopeScaleBias)
                         + " normalBias=" + FormatFloat(light.normalBias);
                }
                if (args.size() > 3) {
                    return "ERR usage: light.bias <depthBias> [slopeScaleBias] [normalBias]";
                }
                const auto depthBias = ParseFloat(args[0]);
                if (!depthBias) {
                    return "ERR usage: light.bias <depthBias> [slopeScaleBias] [normalBias]";
                }
                std::optional<float> slopeScaleBias;
                if (args.size() > 1) {
                    slopeScaleBias = ParseFloat(args[1]);
                    if (!slopeScaleBias) {
                        return "ERR usage: light.bias <depthBias> [slopeScaleBias] [normalBias]";
                    }
                }
                std::optional<float> normalBias;
                if (args.size() > 2) {
                    normalBias = ParseFloat(args[2]);
                    if (!normalBias) {
                        return "ERR usage: light.bias <depthBias> [slopeScaleBias] [normalBias]";
                    }
                }

                auto light = app.GetDirectionalLight();
                light.depthBias = *depthBias;
                if (slopeScaleBias) {
                    light.slopeScaleBias = *slopeScaleBias;
                }
                if (normalBias) {
                    light.normalBias = *normalBias;
                }
                app.SetDirectionalLight(light);

                const auto readBack = app.GetDirectionalLight();
                return "OK depthBias=" + FormatFloat(readBack.depthBias)
                     + " slopeScaleBias=" + FormatFloat(readBack.slopeScaleBias)
                     + " normalBias=" + FormatFloat(readBack.normalBias);
            });

        registry.Register("light.cascade", "<exponent> [blendFraction] - set cascade split exponent and blend (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (args.empty()) {
                    const auto light = app.GetDirectionalLight();
                    return "OK cascadeExponent=" + FormatFloat(light.cascadeDistributionExponent)
                         + " cascadeBlend=" + FormatFloat(light.cascadeBlendFraction);
                }
                if (args.size() > 2) {
                    return "ERR usage: light.cascade <exponent> [blendFraction]";
                }
                const auto exponent = ParseFloat(args[0]);
                if (!exponent || *exponent <= 0.0f) {
                    return "ERR exponent must be > 0";
                }
                std::optional<float> blendFraction;
                if (args.size() > 1) {
                    blendFraction = ParseFloat(args[1]);
                    if (!blendFraction || *blendFraction < 0.0f || *blendFraction > 1.0f) {
                        return "ERR blendFraction must be in 0..1";
                    }
                }

                auto light = app.GetDirectionalLight();
                light.cascadeDistributionExponent = *exponent;
                if (blendFraction) {
                    light.cascadeBlendFraction = *blendFraction;
                }
                app.SetDirectionalLight(light);

                const auto readBack = app.GetDirectionalLight();
                return "OK cascadeExponent=" + FormatFloat(readBack.cascadeDistributionExponent)
                     + " cascadeBlend=" + FormatFloat(readBack.cascadeBlendFraction);
            });

        // Point lights for checking the cube shadow path from the pipe. There is no per-light shadow
        // flag: LightSystem gives the cube shadow slots to the lights it picks each frame
        // (`render.localshadowslots`, LightSystemShadow.cpp). The proxy list follows
        // GetPointLightObjects() order, so `shadow=` is the renderer's slot for that index: in
        // importance mode that is the last rendered frame's choice, looked up by index, so after an
        // add / remove it describes the old list until the next frame is rendered.
        registry.Register("light.point",
            "add x y z [range= intensity= color=r,g,b] | list | set <i> [at=x,y,z range= intensity= color=r,g,b] | remove <i> | clear"
            " - point lights (shadow= as of the last frame, see render.localshadowslots)",
            [&app](const std::vector<std::string>& args) -> std::string {
                const std::vector<std::string> allowedKeys = { "at", "range", "intensity", "color" };

                const auto describe = [&app](size_t index, const PointLight& light) -> std::string {
                    const auto& p = light.Transform().position;
                    const float* c = light.ColorData();
                    return std::to_string(index) + " pos=" + FormatFloat(p.x) + "," + FormatFloat(p.y) + "," + FormatFloat(p.z)
                         + " range=" + FormatFloat(light.Range())
                         + " intensity=" + FormatFloat(light.Intensity())
                         + " color=" + FormatFloat(c[0]) + "," + FormatFloat(c[1]) + "," + FormatFloat(c[2])
                         + " shadow=" + std::string(Internal::RendererAccess::Get(app).GetPointShadowSlot(index) >= 0 ? "1" : "0");
                };
                // Applies at= / range= / intensity= / color=; returns an error text or "". light == nullptr only validates.
                const auto apply = [](PointLight* light, const std::map<std::string, std::string>& kv) -> std::string {
                    float v3[3] = {};
                    if (auto it = kv.find("at"); it != kv.end()) {
                        if (!ParseFloat3(it->second, v3)) {
                            return "ERR at= needs x,y,z";
                        }
                        if (light != nullptr) {
                            auto& p = light->Transform().position;
                            p.x = v3[0];
                            p.y = v3[1];
                            p.z = v3[2];
                        }
                    }
                    if (auto it = kv.find("range"); it != kv.end()) {
                        const std::optional<float> range = ParseFloat(it->second);
                        if (!range || !(*range > 0.0f)) {
                            return "ERR range= must be > 0";
                        }
                        if (light != nullptr) {
                            light->SetRange(*range);
                        }
                    }
                    if (auto it = kv.find("intensity"); it != kv.end()) {
                        const std::optional<float> intensity = ParseFloat(it->second);
                        if (!intensity || !(*intensity >= 0.0f)) {
                            return "ERR intensity= must be >= 0";
                        }
                        if (light != nullptr) {
                            light->SetIntensity(*intensity);
                        }
                    }
                    if (auto it = kv.find("color"); it != kv.end()) {
                        if (!ParseFloat3(it->second, v3) || v3[0] < 0.0f || v3[1] < 0.0f || v3[2] < 0.0f) {
                            return "ERR color= needs r,g,b >= 0";
                        }
                        if (light != nullptr) {
                            float* c = light->ColorData();
                            c[0] = v3[0];
                            c[1] = v3[1];
                            c[2] = v3[2];
                        }
                    }
                    return {};
                };
                const auto findIndex = [](const std::vector<PointLight*>& lights, const std::string& text) -> std::optional<size_t> {
                    const std::optional<int> index = ParseInt(text);
                    if (!index || *index < 0 || static_cast<size_t>(*index) >= lights.size()) {
                        return std::nullopt;
                    }
                    return static_cast<size_t>(*index);
                };

                const std::string sub = args.empty() ? "list" : args[0];
                if (sub == "list") {
                    const std::vector<PointLight*> lights = app.GetPointLightObjects();
                    std::string out = "OK count=" + std::to_string(lights.size());
                    for (size_t i = 0; i < lights.size(); ++i) {
                        out += " [" + describe(i, *lights[i]) + "]";
                    }
                    return out;
                }
                if (sub == "add") {
                    if (args.size() < 4) {
                        return "ERR usage: light.point add x y z [range= intensity= color=r,g,b]";
                    }
                    const std::optional<float> x = ParseFloat(args[1]);
                    const std::optional<float> y = ParseFloat(args[2]);
                    const std::optional<float> z = ParseFloat(args[3]);
                    if (!x || !y || !z) {
                        return "ERR x y z must be numbers";
                    }
                    std::map<std::string, std::string> kv;
                    if (!ParseKeyValues(std::vector<std::string>(args.begin() + 4, args.end()), allowedKeys, kv)) {
                        return "ERR unknown option (range= intensity= color=)";
                    }
                    kv["at"] = std::to_string(*x) + "," + std::to_string(*y) + "," + std::to_string(*z);
                    // Validate first so a bad option does not leave a half-made light behind.
                    if (std::string error = apply(nullptr, kv); !error.empty()) {
                        return error;
                    }
                    PointLight* light = app.CreatePointLightObject();
                    if (light == nullptr) {
                        return "ERR CreatePointLightObject failed";
                    }
                    apply(light, kv);
                    app.InvalidateRenderObjects();
                    const std::vector<PointLight*> lights = app.GetPointLightObjects();
                    for (size_t i = 0; i < lights.size(); ++i) {
                        if (lights[i] == light) {
                            return "OK " + describe(i, *light);
                        }
                    }
                    return "ERR created light is not listed";
                }
                if (sub == "set") {
                    const std::vector<PointLight*> lights = app.GetPointLightObjects();
                    const std::optional<size_t> index = args.size() >= 2 ? findIndex(lights, args[1]) : std::nullopt;
                    if (!index) {
                        return "ERR usage: light.point set <i> [at=x,y,z range= intensity= color=r,g,b] (count="
                             + std::to_string(lights.size()) + ")";
                    }
                    std::map<std::string, std::string> kv;
                    if (!ParseKeyValues(std::vector<std::string>(args.begin() + 2, args.end()), allowedKeys, kv)) {
                        return "ERR unknown option (at= range= intensity= color=)";
                    }
                    if (std::string error = apply(nullptr, kv); !error.empty()) {
                        return error;
                    }
                    apply(lights[*index], kv);
                    app.InvalidateRenderObjects();
                    return "OK " + describe(*index, *lights[*index]);
                }
                if (sub == "remove") {
                    const std::vector<PointLight*> lights = app.GetPointLightObjects();
                    const std::optional<size_t> index = args.size() >= 2 ? findIndex(lights, args[1]) : std::nullopt;
                    if (!index) {
                        return "ERR usage: light.point remove <i> (count=" + std::to_string(lights.size()) + ")";
                    }
                    if (!app.DeleteObject(lights[*index])) {
                        return "ERR DeleteObject failed";
                    }
                    app.InvalidateRenderObjects();
                    return "OK removed=" + std::to_string(*index) + " count=" + std::to_string(app.GetPointLightObjects().size());
                }
                if (sub == "clear") {
                    const std::vector<PointLight*> lights = app.GetPointLightObjects();
                    size_t removed = 0;
                    for (PointLight* light : lights) {
                        if (app.DeleteObject(light)) {
                            ++removed;
                        }
                    }
                    app.InvalidateRenderObjects();
                    return "OK removed=" + std::to_string(removed) + " count=" + std::to_string(app.GetPointLightObjects().size());
                }
                return "ERR unknown subcommand '" + sub + "' (add | list | set | remove | clear)";
            });

        // Fireworks (FireworkSystem, owned by ApplicationCore). Their representative lights are appended after the
        // scene's point lights each frame, so `light.point` indices are unchanged; `fireworks lights` lists them.
        // For the GI probes to follow them, keep the probes updating: `render.gibake continuous on`.
        registry.Register("fireworks",
            "[status] | launch x y z [height= color=r,g,b] | auto <interval|off> [at=x,y,z spread= height=]"
            " | set [stars= speed= life= drag= gravity= lights= intensity= range= size= gain= maxstars=] | lights | clear | selftest",
            [&app](const std::vector<std::string>& args) -> std::string {
                FireworkSystem& fw = app.Fireworks();
                const std::string sub = args.empty() ? "status" : ToLower(args[0]);
                // ParseFloat accepts "nan" / "inf"; none of these values may be one.
                const auto parseFinite = [](const std::string& text) {
                    const std::optional<float> v = ParseFloat(text);
                    return v && std::isfinite(*v) ? v : std::nullopt;
                };
                const auto status = [&fw]() {
                    const FireworkSystem::Stats s = fw.GetStats();
                    const FireworkSystem::Settings& set = fw.GetSettings();
                    return "OK shells=" + std::to_string(s.shells) + " stars=" + std::to_string(s.stars)
                         + " lights=" + std::to_string(s.lights) + " lightIntensity=" + FormatFloat(s.lightIntensity)
                         + " starBrightness=" + FormatFloat(s.starBrightness) + " auto=" + FormatFloat(fw.AutoInterval())
                         + " starCount=" + std::to_string(set.starCount) + " speed=" + FormatFloat(set.starSpeed)
                         + " life=" + FormatFloat(set.starLife) + " drag=" + FormatFloat(set.drag)
                         + " gravity=" + FormatFloat(set.gravity) + " lightsPerShell=" + std::to_string(set.lightsPerShell)
                         + " intensity=" + FormatFloat(set.shellIntensity) + " range=" + FormatFloat(set.lightRange)
                         + " size=" + FormatFloat(set.spriteSize) + " gain=" + FormatFloat(set.spriteGain)
                         + " maxStars=" + std::to_string(set.maxStars);
                };
                if (sub == "status") {
                    return status();
                }
                if (sub == "launch") {
                    if (args.size() < 4) {
                        return "ERR usage: fireworks launch x y z [height= color=r,g,b]";
                    }
                    const std::optional<float> x = parseFinite(args[1]);
                    const std::optional<float> y = parseFinite(args[2]);
                    const std::optional<float> z = parseFinite(args[3]);
                    std::map<std::string, std::string> kv;
                    if (!x || !y || !z || !ParseKeyValues(std::vector<std::string>(args.begin() + 4, args.end()), { "height", "color" }, kv)) {
                        return "ERR usage: fireworks launch x y z [height= color=r,g,b]";
                    }
                    float height = 15.0f;
                    float color[3] = { 1.0f, 0.75f, 0.45f };
                    if (auto it = kv.find("height"); it != kv.end()) {
                        const std::optional<float> h = parseFinite(it->second);
                        if (!h || *h < 0.0f) {
                            return "ERR height= must be >= 0";
                        }
                        height = *h;
                    }
                    if (auto it = kv.find("color"); it != kv.end() &&
                        (!ParseFloat3(it->second, color) || color[0] < 0.0f || color[1] < 0.0f || color[2] < 0.0f)) {
                        return "ERR color= needs r,g,b >= 0";
                    }
                    const float origin[3] = { *x, *y, *z };
                    fw.Launch(origin, height, color);
                    return status();
                }
                if (sub == "auto") {
                    if (args.size() < 2) {
                        return "ERR usage: fireworks auto <interval|off> [at=x,y,z spread= height=]";
                    }
                    const std::optional<float> interval = ToLower(args[1]) == "off" ? std::optional<float>(0.0f) : parseFinite(args[1]);
                    std::map<std::string, std::string> kv;
                    if (!interval || *interval < 0.0f ||
                        !ParseKeyValues(std::vector<std::string>(args.begin() + 2, args.end()), { "at", "spread", "height" }, kv)) {
                        return "ERR usage: fireworks auto <interval|off> [at=x,y,z spread= height=]";
                    }
                    float at[3] = { 0.0f, 0.0f, 0.0f };
                    float spread = 5.0f;
                    float height = 15.0f;
                    if (auto it = kv.find("at"); it != kv.end() && !ParseFloat3(it->second, at)) {
                        return "ERR at= needs x,y,z";
                    }
                    const std::pair<const char*, float*> options[] = { { "spread", &spread }, { "height", &height } };
                    for (const auto& [key, target] : options) {
                        if (auto it = kv.find(key); it != kv.end()) {
                            const std::optional<float> v = parseFinite(it->second);
                            if (!v || *v < 0.0f) {
                                return std::string("ERR ") + key + "= must be >= 0";
                            }
                            *target = *v;
                        }
                    }
                    fw.SetAuto(*interval, at, spread, height);
                    return status();
                }
                if (sub == "set") {
                    std::map<std::string, std::string> kv;
                    const std::vector<std::string> keys = { "stars", "speed", "life", "drag", "gravity", "lights", "intensity",
                                                            "range", "size", "gain", "maxstars" };
                    if (!ParseKeyValues(std::vector<std::string>(args.begin() + 1, args.end()), keys, kv)) {
                        return "ERR unknown option (stars= speed= life= drag= gravity= lights= intensity= range= size= gain= maxstars=)";
                    }
                    // Validate everything first so a bad value leaves the settings as they were.
                    FireworkSystem::Settings next = fw.GetSettings();
                    for (const auto& [key, text] : kv) {
                        if (key == "stars" || key == "lights" || key == "maxstars") {
                            const uint32_t maxValue = key == "lights" ? 8u : 65536u;
                            const std::optional<uint32_t> v = ParseUintInRange(text, 1u, maxValue);
                            if (!v) {
                                return "ERR " + key + "= must be 1.." + std::to_string(maxValue);
                            }
                            (key == "stars" ? next.starCount : key == "lights" ? next.lightsPerShell : next.maxStars) = *v;
                            continue;
                        }
                        const std::optional<float> v = parseFinite(text);
                        const bool positive = key == "life" || key == "range" || key == "size";
                        if (!v || *v < 0.0f || (positive && *v <= 0.0f)) {
                            return "ERR " + key + "= must be " + (positive ? "> 0" : ">= 0");
                        }
                        float& field = key == "speed" ? next.starSpeed : key == "life" ? next.starLife : key == "drag" ? next.drag
                                     : key == "gravity" ? next.gravity : key == "intensity" ? next.shellIntensity
                                     : key == "range" ? next.lightRange : key == "size" ? next.spriteSize : next.spriteGain;
                        field = *v;
                    }
                    fw.GetSettings() = next;
                    return status();
                }
                if (sub == "lights") {
                    std::vector<RenderPointLight> lights;
                    fw.AppendLights(lights);
                    std::string out = "OK count=" + std::to_string(lights.size());
                    for (size_t i = 0; i < lights.size(); ++i) {
                        const RenderPointLight& l = lights[i];
                        out += " [" + std::to_string(i) + " pos=" + FormatFloat(l.pos[0]) + "," + FormatFloat(l.pos[1]) + ","
                             + FormatFloat(l.pos[2]) + " range=" + FormatFloat(l.range) + " intensity=" + FormatFloat(l.intensity)
                             + " color=" + FormatFloat(l.color[0]) + "," + FormatFloat(l.color[1]) + "," + FormatFloat(l.color[2]) + "]";
                    }
                    return out;
                }
                if (sub == "clear") {
                    fw.Clear();
                    return status();
                }
                if (sub == "selftest") {
                    std::string report;
                    const bool ok = FireworkSystem::SelfTest(report);
                    return std::string(ok ? "OK " : "ERR ") + report;
                }
                return "ERR unknown subcommand '" + sub + "' (status | launch | auto | set | lights | clear | selftest)";
            });
    }
}
