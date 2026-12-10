#include "Application/Debug/RemoteControl/DebugSubsurfaceCommands.h"
#include "Application/Internal/RendererAccess.h"

#include "Application/Debug/RemoteControl/DebugCommandArgs.h"
#include "Application/Debug/RemoteControl/DebugCommandRegistry.h"
#include "Application/Debug/RemoteControl/DebugMeshMaterialEdit.h"
#include "Application/ApplicationCore.h"
#include "Application/Object/SkinnedModel.h"
#include "Application/Object/StaticModel.h"
#include "Renderer/Runtime/Renderer.h"
#include "Renderer/Scene/SurfaceMaterial.h"

#include <algorithm>
#include <iomanip>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace SasamiEngine::inline Application::Debug
{
    namespace
    {
        // Upper bound for render.sss radius=: the blur is capped at 96 px per side anyway.
        constexpr float MAX_RADIUS_METRES = 0.1f;
        constexpr const char* AVATAR_PATH = "Models/VRoidAvatarSampleD/AvatarSample_D.glb";

        std::string FormatState(const Renderer::RenderEngine& renderer)
        {
            std::ostringstream out;
            out << std::fixed << std::setprecision(4)
                << "enabled=" << (renderer.GetSubsurfaceEnabled() ? 1 : 0)
                << " radius=" << renderer.GetSubsurfaceMaxRadius()
                << " transmission=" << (renderer.GetSubsurfaceTransmission() ? 1 : 0)
                << " active=" << (renderer.IsSubsurfaceActive() ? 1 : 0);
            return out.str();
        }

        // "x y z" from args[first..first+2], or the default when none are given.
        bool ParsePosition(const std::vector<std::string>& args, size_t first, float (&out)[3])
        {
            if (args.size() == first) {
                return true;
            }
            if (args.size() != first + 3) {
                return false;
            }
            for (size_t i = 0; i < 3; ++i) {
                const std::optional<float> value = ParseFiniteFloat(args[first + i]);
                if (!value) {
                    return false;
                }
                out[i] = *value;
            }
            return true;
        }

        Renderer::SurfaceMaterial MakeMaterial(float r, float g, float b, float roughness)
        {
            Renderer::SurfaceMaterial material{};
            material.baseColor[0] = r;
            material.baseColor[1] = g;
            material.baseColor[2] = b;
            material.baseColor[3] = 1.0f;
            material.roughness = roughness;
            material.metallic = 0.0f;
            material.occlusionStrength = 1.0f;
            return material;
        }

        // Warm wax: red scatters furthest (the struct default is skin-like 1, 0.37, 0.25).
        Renderer::SurfaceMaterial MakeWaxMaterial()
        {
            Renderer::SurfaceMaterial wax = MakeMaterial(0.95f, 0.88f, 0.75f, 0.45f);
            wax.shadingModel = Renderer::ShadingModel::Subsurface;
            wax.subsurfaceRadius[0] = 1.0f;
            wax.subsurfaceRadius[1] = 0.6f;
            wax.subsurfaceRadius[2] = 0.35f;
            return wax;
        }
    }

    void RegisterSubsurfaceCommands(DebugCommandRegistry& registry, ApplicationCore& app)
    {
        registry.Register("render.sss", "[on|off] [radius=<m>] [transmission=on|off] - screen-space subsurface scattering for ShadingModel::Subsurface (DX12 deferred, final lit view only); radius is the global maximum scatter distance in metres (0 < r <= 0.1); transmission adds sun light through thin parts (thickness from the raster CSM)",
            [&app](const std::vector<std::string>& args) -> std::string {
                Renderer::RenderEngine& renderer = Internal::RendererAccess::Get(app);
                std::optional<bool> enabled;
                std::optional<float> radius;
                std::optional<bool> transmission;
                for (const std::string& arg : args) {
                    if (const std::optional<bool> onOff = ParseOnOff(arg)) {
                        enabled = onOff;
                        continue;
                    }
                    if (arg.rfind("radius=", 0) == 0) {
                        radius = ParsePositiveFloat(arg.substr(7));
                        if (!radius || *radius > MAX_RADIUS_METRES) {
                            return "ERR radius must be a number in (0, 0.1] metres";
                        }
                        continue;
                    }
                    if (arg.rfind("transmission=", 0) == 0) {
                        transmission = ParseOnOff(arg.substr(13));
                        if (!transmission) {
                            return "ERR transmission must be on or off";
                        }
                        continue;
                    }
                    return "ERR usage: render.sss [on|off] [radius=<m>] [transmission=on|off]";
                }
                if (enabled) renderer.SetSubsurfaceEnabled(*enabled);
                if (radius) renderer.SetSubsurfaceMaxRadius(*radius);
                if (transmission) renderer.SetSubsurfaceTransmission(*transmission);
                // active= is last frame's state; it follows a change on the next frame.
                return "OK " + FormatState(renderer);
            });

        registry.Register("sss.apply", "radius=r,g,b mesh=<i,..>|all [model=<i> | skinned=<i>] | off mesh=... - set ShadingModel::Subsurface with per-channel scatter radius (0..1 of render.sss radius) on the listed meshes, or back to Standard with off",
            [&app](const std::vector<std::string>& args) -> std::string {
                float radius[3] = {};
                bool radiusGiven = false;
                bool off = false;
                MeshMaterialTarget target;
                const char* usage = "ERR usage: sss.apply radius=r,g,b|off mesh=<i,..>|all [model=<i> | skinned=<i>]";
                for (const std::string& arg : args) {
                    if (arg == "off") {
                        off = true;
                        continue;
                    }
                    const size_t eq = arg.find('=');
                    if (eq == std::string::npos) {
                        return usage;
                    }
                    const std::string key = arg.substr(0, eq);
                    const std::string value = arg.substr(eq + 1);
                    if (key == "radius") {
                        // The ratios are stored in a UNORM8 GBuffer channel.
                        if (!ParseFloat3(value, radius) ||
                            std::any_of(radius, radius + 3, [](float v) { return v < 0.0f || v > 1.0f; })) {
                            return "ERR radius expects r,g,b in 0..1";
                        }
                        radiusGiven = true;
                    }
                    else if (const std::optional<std::string> result = target.ParseArg(key, value)) {
                        if (!result->empty()) {
                            return *result;
                        }
                    }
                    else {
                        return "ERR unknown key '" + key + "'";
                    }
                }
                if (off == radiusGiven || !target.IsComplete()) {
                    return usage;
                }

                // Subsurface reuses the specularWorkflow.rgb slot, so a specular-glossiness mesh would lose its F0
                // (refused).
                auto refuse = [off](const Renderer::SurfaceMaterial& material, size_t meshIndex) -> std::string {
                    if (!off && material.workflow == Renderer::MaterialWorkflow::SpecularGlossiness) {
                        return "ERR mesh " + std::to_string(meshIndex) + " is specular-glossiness; Subsurface needs metallic-roughness";
                    }
                    return {};
                };
                auto edit = [&](Renderer::SurfaceMaterial& material) {
                    material.shadingModel = off ? Renderer::ShadingModel::Standard : Renderer::ShadingModel::Subsurface;
                    if (!off) {
                        std::copy(radius, radius + 3, material.subsurfaceRadius);
                    }
                };
                size_t changed = 0;
                const std::string reply = ApplyMeshMaterials(app, target, refuse, edit, changed);
                if (reply.rfind("OK", 0) != 0) {
                    return reply;
                }
                return reply + " meshes=" + std::to_string(changed) + " mode=" + (off ? "standard" : "subsurface");
            });

        registry.Register("sss.candle", "[x y z] [blend] - add a procedural wax pillar and wax ball (ShadingModel::Subsurface) with an emissive flame at x y z (default -0.9 0 -0.8, beside the PBRApp showcase spheres); blend draws the wax as a transparent material (forward path, pre-integrated skin); prints the static model indices",
            [&app](std::vector<std::string> args) -> std::string {
                const bool blend = !args.empty() && args.back() == "blend";
                if (blend) {
                    args.pop_back();
                }
                float position[3] = { -0.9f, 0.0f, -0.8f };
                if (!ParsePosition(args, 0, position)) {
                    return "ERR usage: sss.candle [x y z] [blend]";
                }
                Renderer::SurfaceMaterial wax = MakeWaxMaterial();
                if (blend) {
                    wax.alphaMode = Renderer::AlphaMode::Blend;
                }

                constexpr float PILLAR_WIDTH = 0.3f;
                constexpr float PILLAR_HEIGHT = 0.6f;
                constexpr float BALL_RADIUS = 0.25f;
                constexpr float FLAME_RADIUS = 0.03f;

                StaticModel* pillar = app.CreateStaticModel();
                StaticModel* ball = app.CreateStaticModel();
                StaticModel* flame = app.CreateStaticModel();
                if (!pillar || !ball || !flame) {
                    for (StaticModel* model : { pillar, ball, flame }) {
                        if (model) app.DeleteObject(model);
                    }
                    return "ERR model creation failed";
                }

                StaticModel::BoxDesc pillarDesc;
                pillarDesc.width = PILLAR_WIDTH;
                pillarDesc.height = PILLAR_HEIGHT;
                pillarDesc.depth = PILLAR_WIDTH;
                pillarDesc.material = wax;
                pillar->AddBox(pillarDesc);
                pillar->SetTranslation(position[0], position[1] + PILLAR_HEIGHT * 0.5f, position[2]);

                StaticModel::SphereDesc ballDesc;
                ballDesc.radius = BALL_RADIUS;
                ballDesc.material = wax;
                ball->AddSphere(ballDesc);
                ball->SetTranslation(position[0] + 0.6f, position[1] + BALL_RADIUS, position[2]);

                Renderer::SurfaceMaterial flameMaterial = MakeMaterial(1.0f, 0.6f, 0.2f, 1.0f);
                flameMaterial.emissive[0] = 8.0f;
                flameMaterial.emissive[1] = 4.0f;
                flameMaterial.emissive[2] = 1.0f;
                StaticModel::SphereDesc flameDesc;
                flameDesc.radius = FLAME_RADIUS;
                flameDesc.slices = 12u;
                flameDesc.stacks = 8u;
                flameDesc.material = flameMaterial;
                flame->AddSphere(flameDesc);
                flame->SetTranslation(position[0], position[1] + PILLAR_HEIGHT + FLAME_RADIUS * 2.0f, position[2]);
                app.InvalidateRenderObjects();

                const std::vector<StaticModel*> models = app.GetStaticModels();
                auto indexOf = [&](const StaticModel* model) {
                    return static_cast<size_t>(std::find(models.begin(), models.end(), model) - models.begin());
                };
                std::ostringstream out;
                out << "OK pillar=" << indexOf(pillar) << " ball=" << indexOf(ball) << " flame=" << indexOf(flame);
                return out.str();
            });

        // A thin part for the sun transmission (render.sss transmission=): the candle's pillar and ball are tens of cm
        // thick, far past where the scattering profile lets light through.
        // Lying flat, so the default overhead sun shines through it onto a camera below.
        registry.Register("sss.plate", "[x y z] - add a flat 0.3 x 0.01 x 0.3 m wax plate (ShadingModel::Subsurface) centred at x y z (default -0.2 1.2 -1.6, above the floor in front of sss.candle); prints the static model index",
            [&app](const std::vector<std::string>& args) -> std::string {
                float position[3] = { -0.2f, 1.2f, -1.6f };
                if (!ParsePosition(args, 0, position)) {
                    return "ERR usage: sss.plate [x y z]";
                }
                StaticModel* plate = app.CreateStaticModel();
                if (!plate) {
                    return "ERR model creation failed";
                }
                StaticModel::BoxDesc desc;
                desc.width = 0.3f;
                desc.height = 0.01f;
                desc.depth = 0.3f;
                desc.material = MakeWaxMaterial();
                plate->AddBox(desc);
                plate->SetTranslation(position[0], position[1], position[2]);
                app.InvalidateRenderObjects();

                const std::vector<StaticModel*> models = app.GetStaticModels();
                const size_t index = static_cast<size_t>(std::find(models.begin(), models.end(), plate) - models.begin());
                return "OK plate=" + std::to_string(index);
            });

        // The avatar is loaded asynchronously (its ~54 MB of vertices would exceed the 5 s command timeout when loaded
        // in place); a call while it is loading reports the state, and the first call after it is Ready places it
        // (adopting async meshes resets the model matrix, so the translation is set then).
        struct AvatarState
        {
            StaticModel* model = nullptr;
            float position[3] = { -1.0f, 0.0f, -1.25f };
            bool placed = false;
        };
        auto avatar = std::make_shared<AvatarState>();
        registry.Register("sss.avatar", "[x y z] - load the VRoid AvatarSample_D as a static model (async; repeat the command until state=ready), then place it at x y z (default -1 0 -1.25, just behind sss.candle, facing -z); set the skin with sss.apply model=<i> mesh=..",
            [&app, avatar](const std::vector<std::string>& args) -> std::string {
                if (!ParsePosition(args, 0, avatar->position)) {
                    return "ERR usage: sss.avatar [x y z]";
                }
                const std::vector<StaticModel*> models = app.GetStaticModels();
                // The model may have been deleted (scene reload); forget it then.
                if (avatar->model && std::find(models.begin(), models.end(), avatar->model) == models.end()) {
                    avatar->model = nullptr;
                }
                if (!avatar->model) {
                    avatar->model = app.CreateStaticModel();
                    avatar->placed = false;
                    if (!avatar->model) {
                        return "ERR model creation failed";
                    }
                    if (!avatar->model->LoadModelAsync(app, AVATAR_PATH, StaticModel::ModelFormat::Gltf)) {
                        app.DeleteObject(avatar->model);
                        avatar->model = nullptr;
                        return "ERR could not queue the avatar load";
                    }
                    return "OK state=loading";
                }

                const MeshComponent::MeshLoadState state = avatar->model->GetLoadState();
                if (state == MeshComponent::MeshLoadState::Loading) {
                    return "OK state=loading";
                }
                if (state != MeshComponent::MeshLoadState::Ready) {
                    app.DeleteObject(avatar->model);
                    avatar->model = nullptr;
                    return "ERR avatar load failed";
                }
                if (!avatar->placed || !args.empty()) {
                    avatar->model->SetTranslation(avatar->position[0], avatar->position[1], avatar->position[2]);
                    avatar->placed = true;
                    app.InvalidateRenderObjects();
                }
                size_t meshCount = 0;
                while (avatar->model->GetMaterial(meshCount)) {
                    ++meshCount;
                }
                const size_t index = static_cast<size_t>(
                    std::find(models.begin(), models.end(), avatar->model) - models.begin());
                std::ostringstream out;
                out << "OK state=ready model=" << index << " meshes=" << meshCount;
                return out.str();
            });
    }
}
