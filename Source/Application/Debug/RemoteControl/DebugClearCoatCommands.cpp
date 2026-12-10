#include "Application/Debug/RemoteControl/DebugClearCoatCommands.h"

#include "Application/Debug/RemoteControl/DebugCommandArgs.h"
#include "Application/Debug/RemoteControl/DebugCommandRegistry.h"
#include "Application/Debug/RemoteControl/DebugMeshMaterialEdit.h"
#include "Application/ApplicationCore.h"
#include "Application/Object/StaticModel.h"
#include "Renderer/Scene/SurfaceMaterial.h"

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <vector>

namespace SasamiEngine::inline Application::Debug
{
    void RegisterClearCoatCommands(DebugCommandRegistry& registry, ApplicationCore& app)
    {
        registry.Register("clearcoat.apply", "strength=<0..1> [roughness=<0..1>] mesh=<i,..>|all [model=<i> | skinned=<i>] | off mesh=... - set ShadingModel::ClearCoat (a smooth dielectric layer over the base, DX12 deferred / forward) on the listed meshes, or back to Standard with off",
            [&app](const std::vector<std::string>& args) -> std::string {
                std::optional<float> strength;
                float roughness = 0.0f;
                bool off = false;
                MeshMaterialTarget target;
                const char* usage = "ERR usage: clearcoat.apply strength=<0..1> [roughness=<0..1>]|off mesh=<i,..>|all [model=<i> | skinned=<i>]";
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
                    // Both are stored in UNORM8 GBuffer channels.
                    if (key == "strength" || key == "roughness") {
                        const std::optional<float> parsed = ParseFiniteFloat(value);
                        if (!parsed || *parsed < 0.0f || *parsed > 1.0f) {
                            return "ERR " + key + " must be a number in 0..1";
                        }
                        if (key == "strength") strength = parsed; else roughness = *parsed;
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
                if (off == strength.has_value() || !target.IsComplete()) {
                    return usage;
                }

                // The coat is carried in specularWorkflow.rg, so a specular-glossiness mesh would lose its F0
                // (refused).
                auto refuse = [off](const Renderer::SurfaceMaterial& material, size_t meshIndex) -> std::string {
                    if (!off && material.workflow == Renderer::MaterialWorkflow::SpecularGlossiness) {
                        return "ERR mesh " + std::to_string(meshIndex) + " is specular-glossiness; ClearCoat needs metallic-roughness";
                    }
                    return {};
                };
                auto edit = [&](Renderer::SurfaceMaterial& material) {
                    material.shadingModel = off ? Renderer::ShadingModel::Standard : Renderer::ShadingModel::ClearCoat;
                    if (!off) {
                        material.clearCoat = *strength;
                        material.clearCoatRoughness = roughness;
                    }
                };
                size_t changed = 0;
                const std::string reply = ApplyMeshMaterials(app, target, refuse, edit, changed);
                if (reply.rfind("OK", 0) != 0) {
                    return reply;
                }
                return reply + " meshes=" + std::to_string(changed) + " mode=" + (off ? "standard" : "clearcoat");
            });

        // A car-paint-like ball: a dark red, rough dielectric base under a smooth coat, so the coat's sharp highlight and
        // the base's broad one are both visible and the difference with clearcoat.apply off is large.
        registry.Register("clearcoat.ball", "[x y z] - add a 0.25 m dark red ball (roughness 0.6) with a clear coat (strength 1, roughness 0.05) at x y z (default -0.9 0.25 -0.8, open floor in the PBRApp scene where sss.candle also stands); prints the static model index",
            [&app](const std::vector<std::string>& args) -> std::string {
                float position[3] = { -0.9f, 0.25f, -0.8f };
                if (!args.empty()) {
                    if (args.size() != 3) {
                        return "ERR usage: clearcoat.ball [x y z]";
                    }
                    for (size_t i = 0; i < 3; ++i) {
                        const std::optional<float> value = ParseFiniteFloat(args[i]);
                        if (!value) {
                            return "ERR usage: clearcoat.ball [x y z]";
                        }
                        position[i] = *value;
                    }
                }
                StaticModel* ball = app.CreateStaticModel();
                if (!ball) {
                    return "ERR model creation failed";
                }
                Renderer::SurfaceMaterial material{};
                material.baseColor[0] = 0.35f;
                material.baseColor[1] = 0.02f;
                material.baseColor[2] = 0.02f;
                material.baseColor[3] = 1.0f;
                material.roughness = 0.6f;
                material.metallic = 0.0f;
                material.occlusionStrength = 1.0f;
                material.shadingModel = Renderer::ShadingModel::ClearCoat;
                material.clearCoat = 1.0f;
                material.clearCoatRoughness = 0.05f;
                StaticModel::SphereDesc desc;
                desc.radius = 0.25f;
                desc.material = material;
                ball->AddSphere(desc);
                ball->SetTranslation(position[0], position[1], position[2]);
                app.InvalidateRenderObjects();

                const std::vector<StaticModel*> models = app.GetStaticModels();
                const size_t index = static_cast<size_t>(std::find(models.begin(), models.end(), ball) - models.begin());
                return "OK ball=" + std::to_string(index);
            });

        registry.Register("sheen.apply", "color=<r,g,b> [roughness=<0..1>] mesh=<i,..>|all [model=<i> | skinned=<i>] | off mesh=... - set ShadingModel::Sheen (a cloth-like Charlie sheen over the base, DX12 deferred / forward) on the listed meshes, or back to Standard with off",
            [&app](const std::vector<std::string>& args) -> std::string {
                std::optional<std::array<float, 3>> color;
                float roughness = 0.5f;
                bool off = false;
                MeshMaterialTarget target;
                const char* usage = "ERR usage: sheen.apply color=<r,g,b> [roughness=<0..1>]|off mesh=<i,..>|all [model=<i> | skinned=<i>]";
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
                    // Colour and roughness are stored in UNORM GBuffer channels (colour as RGB565).
                    if (key == "color") {
                        std::array<float, 3> parsed{};
                        if (!ParseFloat3(value, parsed.data()) ||
                            std::any_of(parsed.begin(), parsed.end(), [](float c) { return c < 0.0f || c > 1.0f; })) {
                            return "ERR color must be r,g,b with each in 0..1";
                        }
                        color = parsed;
                    }
                    else if (key == "roughness") {
                        const std::optional<float> parsed = ParseFiniteFloat(value);
                        if (!parsed || *parsed < 0.0f || *parsed > 1.0f) {
                            return "ERR roughness must be a number in 0..1";
                        }
                        roughness = *parsed;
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
                if (off == color.has_value() || !target.IsComplete()) {
                    return usage;
                }

                // The sheen is carried in specularWorkflow.rgb, so a specular-glossiness mesh would lose its F0 (refused).
                auto refuse = [off](const Renderer::SurfaceMaterial& material, size_t meshIndex) -> std::string {
                    if (!off && material.workflow == Renderer::MaterialWorkflow::SpecularGlossiness) {
                        return "ERR mesh " + std::to_string(meshIndex) + " is specular-glossiness; Sheen needs metallic-roughness";
                    }
                    return {};
                };
                auto edit = [&](Renderer::SurfaceMaterial& material) {
                    material.shadingModel = off ? Renderer::ShadingModel::Standard : Renderer::ShadingModel::Sheen;
                    if (!off) {
                        std::copy(color->begin(), color->end(), material.sheenColor);
                        material.sheenRoughness = roughness;
                    }
                };
                size_t changed = 0;
                const std::string reply = ApplyMeshMaterials(app, target, refuse, edit, changed);
                if (reply.rfind("OK", 0) != 0) {
                    return reply;
                }
                return reply + " meshes=" + std::to_string(changed) + " mode=" + (off ? "standard" : "sheen");
            });

        // A velvet-like ball: a dark blue, rough dielectric base under a bright sheen, so the grazing-angle rim the sheen
        // adds is visible and the difference with sheen.apply off is large.
        registry.Register("sheen.ball", "[x y z] - add a 0.25 m dark blue ball (roughness 0.8) with a sheen (colour 0.9,0.9,0.9, roughness 0.3) at x y z (default -0.9 0.25 -0.8, the spot clearcoat.ball also uses); prints the static model index",
            [&app](const std::vector<std::string>& args) -> std::string {
                float position[3] = { -0.9f, 0.25f, -0.8f };
                if (!args.empty()) {
                    if (args.size() != 3) {
                        return "ERR usage: sheen.ball [x y z]";
                    }
                    for (size_t i = 0; i < 3; ++i) {
                        const std::optional<float> value = ParseFiniteFloat(args[i]);
                        if (!value) {
                            return "ERR usage: sheen.ball [x y z]";
                        }
                        position[i] = *value;
                    }
                }
                StaticModel* ball = app.CreateStaticModel();
                if (!ball) {
                    return "ERR model creation failed";
                }
                Renderer::SurfaceMaterial material{};
                material.baseColor[0] = 0.02f;
                material.baseColor[1] = 0.03f;
                material.baseColor[2] = 0.15f;
                material.baseColor[3] = 1.0f;
                material.roughness = 0.8f;
                material.metallic = 0.0f;
                material.occlusionStrength = 1.0f;
                material.shadingModel = Renderer::ShadingModel::Sheen;
                material.sheenColor[0] = 0.9f;
                material.sheenColor[1] = 0.9f;
                material.sheenColor[2] = 0.9f;
                material.sheenRoughness = 0.3f;
                StaticModel::SphereDesc desc;
                desc.radius = 0.25f;
                desc.material = material;
                ball->AddSphere(desc);
                ball->SetTranslation(position[0], position[1], position[2]);
                app.InvalidateRenderObjects();

                const std::vector<StaticModel*> models = app.GetStaticModels();
                const size_t index = static_cast<size_t>(std::find(models.begin(), models.end(), ball) - models.begin());
                return "OK ball=" + std::to_string(index);
            });

        registry.Register("aniso.apply", "strength=<0..1> [rotation=<deg>] mesh=<i,..>|all [model=<i> | skinned=<i>] | off mesh=... - set ShadingModel::Anisotropic (GGX stretched along the UV tangent rotated by rotation, DX12 deferred / forward) on the listed meshes, or back to Standard with off",
            [&app](const std::vector<std::string>& args) -> std::string {
                std::optional<float> strength;
                float rotationDeg = 0.0f;
                bool off = false;
                MeshMaterialTarget target;
                const char* usage = "ERR usage: aniso.apply strength=<0..1> [rotation=<deg>]|off mesh=<i,..>|all [model=<i> | skinned=<i>]";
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
                    if (key == "strength") {
                        const std::optional<float> parsed = ParseFiniteFloat(value);
                        if (!parsed || *parsed < 0.0f || *parsed > 1.0f) {
                            return "ERR strength must be a number in 0..1";
                        }
                        strength = parsed;
                    }
                    else if (key == "rotation") {
                        const std::optional<float> parsed = ParseFiniteFloat(value);
                        if (!parsed) {
                            return "ERR rotation must be a finite number of degrees";
                        }
                        rotationDeg = *parsed;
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
                if (off == strength.has_value() || !target.IsComplete()) {
                    return usage;
                }

                // Strength and rotation are carried in specularWorkflow.rg, so a specular-glossiness mesh would lose its
                // F0 (refused).
                auto refuse = [off](const Renderer::SurfaceMaterial& material, size_t meshIndex) -> std::string {
                    if (!off && material.workflow == Renderer::MaterialWorkflow::SpecularGlossiness) {
                        return "ERR mesh " + std::to_string(meshIndex) + " is specular-glossiness; Anisotropic needs metallic-roughness";
                    }
                    return {};
                };
                auto edit = [&](Renderer::SurfaceMaterial& material) {
                    material.shadingModel = off ? Renderer::ShadingModel::Standard : Renderer::ShadingModel::Anisotropic;
                    if (!off) {
                        material.anisotropy = *strength;
                        material.anisotropyRotation = rotationDeg * (3.14159265f / 180.0f);
                    }
                };
                size_t changed = 0;
                const std::string reply = ApplyMeshMaterials(app, target, refuse, edit, changed);
                if (reply.rfind("OK", 0) != 0) {
                    return reply;
                }
                return reply + " meshes=" + std::to_string(changed) + " mode=" + (off ? "standard" : "anisotropic");
            });

        // A brushed-metal ball: the sphere's UV tangent runs around it, so the stretched highlight wraps the ball as a
        // ring and the difference with aniso.apply off is large.
        registry.Register("aniso.ball", "[x y z] - add a 0.25 m light grey metal ball (roughness 0.35) with anisotropy 0.8 along its UV tangent at x y z (default -0.9 0.25 -0.8, the spot clearcoat.ball also uses); prints the static model index",
            [&app](const std::vector<std::string>& args) -> std::string {
                float position[3] = { -0.9f, 0.25f, -0.8f };
                if (!args.empty()) {
                    if (args.size() != 3) {
                        return "ERR usage: aniso.ball [x y z]";
                    }
                    for (size_t i = 0; i < 3; ++i) {
                        const std::optional<float> value = ParseFiniteFloat(args[i]);
                        if (!value) {
                            return "ERR usage: aniso.ball [x y z]";
                        }
                        position[i] = *value;
                    }
                }
                StaticModel* ball = app.CreateStaticModel();
                if (!ball) {
                    return "ERR model creation failed";
                }
                Renderer::SurfaceMaterial material{};
                material.baseColor[0] = 0.8f;
                material.baseColor[1] = 0.8f;
                material.baseColor[2] = 0.82f;
                material.baseColor[3] = 1.0f;
                material.roughness = 0.35f;
                material.metallic = 1.0f;
                material.occlusionStrength = 1.0f;
                material.shadingModel = Renderer::ShadingModel::Anisotropic;
                material.anisotropy = 0.8f;
                material.anisotropyRotation = 0.0f;
                StaticModel::SphereDesc desc;
                desc.radius = 0.25f;
                desc.material = material;
                ball->AddSphere(desc);
                ball->SetTranslation(position[0], position[1], position[2]);
                app.InvalidateRenderObjects();

                const std::vector<StaticModel*> models = app.GetStaticModels();
                const size_t index = static_cast<size_t>(std::find(models.begin(), models.end(), ball) - models.begin());
                return "OK ball=" + std::to_string(index);
            });

        registry.Register("iridescence.apply", "strength=<0..1> [thickness=<0..1000 nm>] [ior=<1..3>] mesh=<i,..>|all [model=<i> | skinned=<i>] | off mesh=... - set ShadingModel::Iridescence (thin-film interference on the Fresnel term, DX12 deferred / forward) on the listed meshes, or back to Standard with off",
            [&app](const std::vector<std::string>& args) -> std::string {
                std::optional<float> strength;
                float thickness = 400.0f;
                float ior = 1.3f;
                bool off = false;
                MeshMaterialTarget target;
                const char* usage = "ERR usage: iridescence.apply strength=<0..1> [thickness=<0..1000>] [ior=<1..3>]|off mesh=<i,..>|all [model=<i> | skinned=<i>]";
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
                    if (key == "strength") {
                        const std::optional<float> parsed = ParseFiniteFloat(value);
                        if (!parsed || *parsed < 0.0f || *parsed > 1.0f) {
                            return "ERR strength must be a number in 0..1";
                        }
                        strength = parsed;
                    }
                    else if (key == "thickness") {
                        const std::optional<float> parsed = ParseFiniteFloat(value);
                        if (!parsed || *parsed < 0.0f || *parsed > 1000.0f) {
                            return "ERR thickness must be a number of nm in 0..1000";
                        }
                        thickness = *parsed;
                    }
                    else if (key == "ior") {
                        const std::optional<float> parsed = ParseFiniteFloat(value);
                        if (!parsed || *parsed < 1.0f || *parsed > 3.0f) {
                            return "ERR ior must be a number in 1..3";
                        }
                        ior = *parsed;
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
                if (off == strength.has_value() || !target.IsComplete()) {
                    return usage;
                }

                // The film parameters are carried in specularWorkflow.rgb, so a specular-glossiness mesh would lose
                // its F0 (refused).
                auto refuse = [off](const Renderer::SurfaceMaterial& material, size_t meshIndex) -> std::string {
                    if (!off && material.workflow == Renderer::MaterialWorkflow::SpecularGlossiness) {
                        return "ERR mesh " + std::to_string(meshIndex) + " is specular-glossiness; Iridescence needs metallic-roughness";
                    }
                    return {};
                };
                auto edit = [&](Renderer::SurfaceMaterial& material) {
                    material.shadingModel = off ? Renderer::ShadingModel::Standard : Renderer::ShadingModel::Iridescence;
                    if (!off) {
                        material.iridescence = *strength;
                        material.iridescenceThickness = thickness;
                        material.iridescenceIor = ior;
                    }
                };
                size_t changed = 0;
                const std::string reply = ApplyMeshMaterials(app, target, refuse, edit, changed);
                if (reply.rfind("OK", 0) != 0) {
                    return reply;
                }
                return reply + " meshes=" + std::to_string(changed) + " mode=" + (off ? "standard" : "iridescence");
            });

        // A soap-bubble-like metal ball: the film colour shifts from the centre to the rim, so the difference with
        // iridescence.apply off is large.
        registry.Register("iridescence.ball", "[x y z] - add a 0.25 m grey metal ball (roughness 0.3) under a 400 nm film of IOR 1.3 at x y z (default -0.9 0.25 -0.8, the spot clearcoat.ball also uses); prints the static model index",
            [&app](const std::vector<std::string>& args) -> std::string {
                float position[3] = { -0.9f, 0.25f, -0.8f };
                if (!args.empty()) {
                    if (args.size() != 3) {
                        return "ERR usage: iridescence.ball [x y z]";
                    }
                    for (size_t i = 0; i < 3; ++i) {
                        const std::optional<float> value = ParseFiniteFloat(args[i]);
                        if (!value) {
                            return "ERR usage: iridescence.ball [x y z]";
                        }
                        position[i] = *value;
                    }
                }
                StaticModel* ball = app.CreateStaticModel();
                if (!ball) {
                    return "ERR model creation failed";
                }
                Renderer::SurfaceMaterial material{};
                material.baseColor[0] = 0.7f;
                material.baseColor[1] = 0.7f;
                material.baseColor[2] = 0.7f;
                material.baseColor[3] = 1.0f;
                material.roughness = 0.3f;
                material.metallic = 1.0f;
                material.occlusionStrength = 1.0f;
                material.shadingModel = Renderer::ShadingModel::Iridescence;
                material.iridescence = 1.0f;
                material.iridescenceThickness = 400.0f;
                material.iridescenceIor = 1.3f;
                StaticModel::SphereDesc desc;
                desc.radius = 0.25f;
                desc.material = material;
                ball->AddSphere(desc);
                ball->SetTranslation(position[0], position[1], position[2]);
                app.InvalidateRenderObjects();

                const std::vector<StaticModel*> models = app.GetStaticModels();
                const size_t index = static_cast<size_t>(std::find(models.begin(), models.end(), ball) - models.begin());
                return "OK ball=" + std::to_string(index);
            });

        // P9 9d (render.transmission rough): change the transmission inputs of meshes that already transmit.
        registry.Register("transmission.apply", "[roughness=<0..1>] [ior=<1..3>] [thickness=<0..10 m>] mesh=<i,..>|all [model=<i> | skinned=<i>] - change roughness, IOR and volume thickness of transmissive meshes (glTF KHR_materials_transmission / ior / volume; DX12 forward)",
            [&app](const std::vector<std::string>& args) -> std::string {
                std::optional<float> roughness;
                std::optional<float> ior;
                std::optional<float> thickness;
                MeshMaterialTarget target;
                const char* usage = "ERR usage: transmission.apply [roughness=<0..1>] [ior=<1..3>] [thickness=<0..10>] mesh=<i,..>|all [model=<i> | skinned=<i>]";
                for (const std::string& arg : args) {
                    const size_t eq = arg.find('=');
                    if (eq == std::string::npos) {
                        return usage;
                    }
                    const std::string key = arg.substr(0, eq);
                    const std::string value = arg.substr(eq + 1);
                    if (key == "roughness" || key == "ior" || key == "thickness") {
                        const float lo = key == "ior" ? 1.0f : 0.0f;
                        const float hi = key == "roughness" ? 1.0f : key == "ior" ? 3.0f : 10.0f;
                        const std::optional<float> parsed = ParseFiniteFloat(value);
                        if (!parsed || *parsed < lo || *parsed > hi) {
                            return "ERR " + key + " must be a number in " + (key == "roughness" ? "0..1" : key == "ior" ? "1..3" : "0..10");
                        }
                        (key == "roughness" ? roughness : key == "ior" ? ior : thickness) = parsed;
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
                if (!(roughness || ior || thickness) || !target.IsComplete()) {
                    return usage;
                }

                // Only meshes drawn by the transparent pass (IsTransparentMaterial's threshold) read these.
                auto refuse = [](const Renderer::SurfaceMaterial& material, size_t meshIndex) -> std::string {
                    if (material.transmission <= 0.01f) {
                        return "ERR mesh " + std::to_string(meshIndex) + " has no transmission";
                    }
                    return {};
                };
                auto edit = [&](Renderer::SurfaceMaterial& material) {
                    if (roughness) material.roughness = *roughness;
                    if (ior) material.ior = *ior;
                    if (thickness) material.thickness = *thickness;
                };
                size_t changed = 0;
                const std::string reply = ApplyMeshMaterials(app, target, refuse, edit, changed);
                if (reply.rfind("OK", 0) != 0) {
                    return reply;
                }
                return reply + " meshes=" + std::to_string(changed);
            });

        // A glass ball: clear, smooth, IOR 1.5, a 0.5 m volume (its diameter) tinted green-blue, so the refracted
        // (upside-down) backdrop, the absorption and, after transmission.apply roughness=, the blur are all visible.
        registry.Register("transmission.ball", "[x y z] - add a 0.25 m glass ball (transmission 1, roughness 0.05, IOR 1.5, thickness 0.5 m, attenuation 0.55,0.85,0.75 over 0.4 m) at x y z (default -0.9 0.25 -0.8, the spot clearcoat.ball also uses); prints the static model index",
            [&app](const std::vector<std::string>& args) -> std::string {
                float position[3] = { -0.9f, 0.25f, -0.8f };
                if (!args.empty()) {
                    if (args.size() != 3) {
                        return "ERR usage: transmission.ball [x y z]";
                    }
                    for (size_t i = 0; i < 3; ++i) {
                        const std::optional<float> value = ParseFiniteFloat(args[i]);
                        if (!value) {
                            return "ERR usage: transmission.ball [x y z]";
                        }
                        position[i] = *value;
                    }
                }
                StaticModel* ball = app.CreateStaticModel();
                if (!ball) {
                    return "ERR model creation failed";
                }
                Renderer::SurfaceMaterial material{};
                material.roughness = 0.05f;
                material.metallic = 0.0f;
                material.occlusionStrength = 1.0f;
                material.transmission = 1.0f;
                material.ior = 1.5f;
                material.thickness = 0.5f;
                material.attenuationColor[0] = 0.55f;
                material.attenuationColor[1] = 0.85f;
                material.attenuationColor[2] = 0.75f;
                material.attenuationDistance = 0.4f;
                StaticModel::SphereDesc desc;
                desc.radius = 0.25f;
                desc.material = material;
                ball->AddSphere(desc);
                ball->SetTranslation(position[0], position[1], position[2]);
                app.InvalidateRenderObjects();

                const std::vector<StaticModel*> models = app.GetStaticModels();
                const size_t index = static_cast<size_t>(std::find(models.begin(), models.end(), ball) - models.begin());
                return "OK ball=" + std::to_string(index);
            });
    }
}
