#include "Application/Debug/RemoteControl/DebugStylizedPbrCommands.h"
#include "Application/Internal/RendererAccess.h"

#include "Application/Debug/RemoteControl/DebugCommandArgs.h"
#include "Application/Debug/RemoteControl/DebugCommandRegistry.h"
#include "Application/ApplicationCore.h"
#include "Application/Object/StaticModel.h"
#include "Renderer/Runtime/Renderer.h"
#include "Renderer/Scene/LightSystem.h"
#include "Renderer/Scene/SurfaceMaterial.h"

#include <algorithm>
#include <iomanip>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace SasamiEngine::inline Application::Debug
{
    namespace
    {
        using StylizedPbrSettings = Renderer::LightSystem::StylizedPbrSettings;

        std::string FormatSettings(const StylizedPbrSettings& s)
        {
            std::ostringstream out;
            out << std::fixed << std::setprecision(4);
            out << "threshold=" << s.terminatorThreshold
                << " softness=" << s.terminatorSoftness
                << " rampBlend=" << s.rampBlend
                << " shadowColor=" << s.shadowColor[0] << ',' << s.shadowColor[1] << ',' << s.shadowColor[2]
                << " rimStrength=" << s.rimStrength
                << " rimPower=" << s.rimPower
                << " outline=" << (s.outline ? 1 : 0);
            return out.str();
        }

        std::string FormatGrade(const Renderer::ColorGradingSettings& g)
        {
            std::ostringstream out;
            out << std::fixed << std::setprecision(4);
            out << "grade=" << (g.enabled ? "on" : "off")
                << " slope=" << g.slope[0] << ',' << g.slope[1] << ',' << g.slope[2]
                << " offset=" << g.offset[0] << ',' << g.offset[1] << ',' << g.offset[2]
                << " power=" << g.power[0] << ',' << g.power[1] << ',' << g.power[2]
                << " saturation=" << g.saturation;
            return out.str();
        }

        std::string FormatSky(const Renderer::Effects::SkyGradientSettings& g)
        {
            std::ostringstream out;
            out << std::fixed << std::setprecision(4);
            out << "sky=" << (g.enabled ? "on" : "off")
                << " zenith=" << g.zenith[0] << ',' << g.zenith[1] << ',' << g.zenith[2]
                << " horizon=" << g.horizon[0] << ',' << g.horizon[1] << ',' << g.horizon[2]
                << " ground=" << g.ground[0] << ',' << g.ground[1] << ',' << g.ground[2]
                << " blend=" << g.blend;
            return out.str();
        }

        float* FindScalarField(StylizedPbrSettings& s, const std::string& key)
        {
            if (key == "threshold") return &s.terminatorThreshold;
            if (key == "softness") return &s.terminatorSoftness;
            if (key == "rampBlend") return &s.rampBlend;
            if (key == "rimStrength") return &s.rimStrength;
            if (key == "rimPower") return &s.rimPower;
            return nullptr;
        }
    }

    void RegisterStylizedPbrCommands(DebugCommandRegistry& registry, ApplicationCore& app)
    {
        registry.Register("stylized.grade", "[on|off] [slope=r,g,b] [offset=r,g,b] [power=r,g,b] [saturation=f] | reset - ASC CDL colour grade after the tone curve (ToneMap_PS, SDR only); every argument is checked before any is applied",
            [&app](const std::vector<std::string>& args) -> std::string {
                Renderer::RenderEngine& renderer = Internal::RendererAccess::Get(app);
                Renderer::ColorGradingSettings grade = renderer.GetColorGradingSettings();
                if (args.size() == 1 && args[0] == "reset") {
                    grade = Renderer::ColorGradingSettings{};
                }
                else {
                    for (const std::string& arg : args) {
                        if (const std::optional<bool> onOff = ParseOnOff(arg)) {
                            grade.enabled = *onOff;
                            continue;
                        }
                        const size_t eq = arg.find('=');
                        const std::string key = eq == std::string::npos ? arg : arg.substr(0, eq);
                        const std::string valueText = eq == std::string::npos ? std::string() : arg.substr(eq + 1);
                        float* triple = key == "slope" ? grade.slope : key == "offset" ? grade.offset
                                      : key == "power" ? grade.power : nullptr;
                        if (triple) {
                            float v[3];
                            if (!ParseFloat3(valueText, v)) {
                                return "ERR " + key + " expects r,g,b numbers, got '" + valueText + "'";
                            }
                            for (int i = 0; i < 3; ++i) {
                                // Ranges keep the CDL well defined: slope >= 0, |offset| <= 1, power > 0.
                                triple[i] = key == "slope" ? (std::clamp)(v[i], 0.0f, 4.0f)
                                          : key == "offset" ? (std::clamp)(v[i], -1.0f, 1.0f)
                                          : (std::clamp)(v[i], 0.1f, 4.0f);
                            }
                            continue;
                        }
                        if (key == "saturation") {
                            const std::optional<float> value = ParseFiniteFloat(valueText);
                            if (!value) {
                                return "ERR saturation expects a number, got '" + valueText + "'";
                            }
                            grade.saturation = (std::clamp)(*value, 0.0f, 4.0f);
                            continue;
                        }
                        return "ERR unknown argument '" + arg + "' (on|off slope= offset= power= saturation= | reset)";
                    }
                }
                renderer.SetColorGradingSettings(grade);
                return "OK " + FormatGrade(renderer.GetColorGradingSettings());
            });

        registry.Register("stylized.sky", "[on|off] [zenith=r,g,b] [horizon=r,g,b] [ground=r,g,b] [blend=f] | reset - pull the HDR skybox (panorama or GPU atmosphere cube) toward a zenith / horizon / ground gradient; every argument is checked before any is applied",
            [&app](const std::vector<std::string>& args) -> std::string {
                Renderer::RenderEngine& renderer = Internal::RendererAccess::Get(app);
                Renderer::Effects::SkyGradientSettings sky = renderer.GetSkyGradientSettings();
                if (args.size() == 1 && args[0] == "reset") {
                    sky = Renderer::Effects::SkyGradientSettings{};
                }
                else {
                    for (const std::string& arg : args) {
                        if (const std::optional<bool> onOff = ParseOnOff(arg)) {
                            sky.enabled = *onOff;
                            continue;
                        }
                        const size_t eq = arg.find('=');
                        const std::string key = eq == std::string::npos ? arg : arg.substr(0, eq);
                        const std::string valueText = eq == std::string::npos ? std::string() : arg.substr(eq + 1);
                        float* colour = key == "zenith" ? sky.zenith : key == "horizon" ? sky.horizon
                                      : key == "ground" ? sky.ground : nullptr;
                        if (colour) {
                            float v[3];
                            if (!ParseFloat3(valueText, v)) {
                                return "ERR " + key + " expects r,g,b numbers, got '" + valueText + "'";
                            }
                            for (int i = 0; i < 3; ++i) {
                                colour[i] = (std::clamp)(v[i], 0.0f, 64.0f);
                            }
                            continue;
                        }
                        if (key == "blend") {
                            const std::optional<float> value = ParseFiniteFloat(valueText);
                            if (!value) {
                                return "ERR blend expects a number, got '" + valueText + "'";
                            }
                            sky.blend = (std::clamp)(*value, 0.0f, 1.0f);
                            continue;
                        }
                        return "ERR unknown argument '" + arg + "' (on|off zenith= horizon= ground= blend= | reset)";
                    }
                }
                renderer.SetSkyGradientSettings(sky);
                return "OK " + FormatSky(renderer.GetSkyGradientSettings());
            });

        registry.Register("stylized", "[key=value ...] | preset <default|pbr> - print or set the global ShadingModel::StylizedPbr settings (threshold= softness= rampBlend= shadowColor=r,g,b rimStrength= rimPower= outline=0|1; preset pbr zeroes the stylization so it shades like Standard; outline draws the toon.outline screen-space lines on StylizedPbr pixels)",
            [&app](const std::vector<std::string>& args) -> std::string {
                Renderer::RenderEngine& renderer = Internal::RendererAccess::Get(app);
                StylizedPbrSettings settings = renderer.GetStylizedPbrSettings();

                if (args.empty()) {
                    return "OK " + FormatSettings(settings);
                }

                if (args[0] == "preset") {
                    if (args.size() != 2) {
                        return "ERR usage: stylized preset <default|pbr>";
                    }
                    StylizedPbrSettings preset{};
                    if (args[1] == "pbr") {
                        preset.rampBlend = 0.0f;
                        preset.shadowColor[0] = preset.shadowColor[1] = preset.shadowColor[2] = 0.0f;
                        preset.rimStrength = 0.0f;
                    }
                    else if (args[1] != "default") {
                        return "ERR unknown preset '" + args[1] + "' (default|pbr)";
                    }
                    renderer.SetStylizedPbrSettings(preset);
                    return "OK preset=" + args[1] + " " + FormatSettings(renderer.GetStylizedPbrSettings());
                }

                for (const std::string& arg : args) {
                    const size_t eq = arg.find('=');
                    if (eq == std::string::npos || eq == 0) {
                        return "ERR expected key=value, got '" + arg + "'";
                    }
                    const std::string key = arg.substr(0, eq);
                    const std::string valueText = arg.substr(eq + 1);

                    if (key == "shadowColor") {
                        if (!ParseFloat3(valueText, settings.shadowColor)) {
                            return "ERR shadowColor expects r,g,b numbers, got '" + valueText + "'";
                        }
                        continue;
                    }
                    if (key == "outline") {
                        if (valueText != "0" && valueText != "1") {
                            return "ERR outline expects 0 or 1, got '" + valueText + "'";
                        }
                        settings.outline = valueText == "1";
                        continue;
                    }
                    float* field = FindScalarField(settings, key);
                    if (!field) {
                        return "ERR unknown key '" + key + "'";
                    }
                    const std::optional<float> value = ParseFiniteFloat(valueText);
                    if (!value) {
                        return "ERR not a number: '" + valueText + "' for " + key;
                    }
                    *field = *value;
                }

                renderer.SetStylizedPbrSettings(settings);
                return "OK " + FormatSettings(renderer.GetStylizedPbrSettings());
            });

        registry.Register("stylized.apply", "[all|off] - switch every mesh of every static model to ShadingModel::StylizedPbr (all, default) or back to Standard (off)",
            [&app](const std::vector<std::string>& args) -> std::string {
                bool stylized = true;
                if (args.size() > 1) {
                    return "ERR usage: stylized.apply [all|off]";
                }
                if (!args.empty()) {
                    if (args[0] == "all") {
                        stylized = true;
                    }
                    else if (args[0] == "off") {
                        stylized = false;
                    }
                    else {
                        return "ERR usage: stylized.apply [all|off]";
                    }
                }

                const Renderer::ShadingModel target = stylized ? Renderer::ShadingModel::StylizedPbr : Renderer::ShadingModel::Standard;
                size_t modelCount = 0;
                size_t meshCount = 0;
                for (StaticModel* model : app.GetStaticModels()) {
                    if (!model) {
                        continue;
                    }
                    ++modelCount;
                    for (size_t meshIndex = 0;; ++meshIndex) {
                        const Renderer::SurfaceMaterial* current = model->GetMaterial(meshIndex);
                        if (!current) {
                            break;
                        }
                        Renderer::SurfaceMaterial material = *current;
                        material.shadingModel = target;
                        if (model->SetMaterial(meshIndex, material)) {
                            ++meshCount;
                        }
                    }
                }
                // SetMaterial only edits the component; proxies are rebuilt from it on the next sync.
                app.InvalidateRenderObjects();

                std::ostringstream out;
                out << "OK models=" << modelCount << " meshes=" << meshCount
                    << " mode=" << (stylized ? "stylized" : "standard");
                return out.str();
            });
    }
}
