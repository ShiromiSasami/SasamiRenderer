#include "Application/Debug/RemoteControl/DebugSceneCommands.h"

#include "Application/Debug/RemoteControl/DebugCommandRegistry.h"
#include "Application/ApplicationCore.h"
#include "Application/ApplicationResourcePaths.h"
#include "Application/Loader/AssetLoader.h"
#include "Application/Object/StaticModel.h"
#include "Application/Gameplay/TriangleBvh.h"
#include "Application/Placement/InstanceScatter.h"
#include "Application/Placement/RuleScatter.h"
#include "Application/Placement/SplinePlacement.h"
#include "Application/Object/Camera.h"
#include "Application/Object/PointLight.h"
#include "Application/Object/SpotLight.h"
#include "Application/Debug/RemoteControl/DebugCommandArgs.h"
import Sasami.Common;

#include <charconv>
#include <optional>
#include <string>
#include <vector>

namespace SasamiEngine::inline Application::Debug
{
    namespace
    {
        std::optional<StaticModel::ModelFormat> ParseModelFormatArg(const std::string& text)
        {
            if (text == "obj") {
                return StaticModel::ModelFormat::Obj;
            }
            if (text == "fbx") {
                return StaticModel::ModelFormat::Fbx;
            }
            if (text == "gltf") {
                return StaticModel::ModelFormat::Gltf;
            }
            return std::nullopt;
        }

        // The tail shared by the placement commands: one model object at the origin carrying every
        // generated placement, which scene.save then writes out as an [instance] section.
        std::string SpawnInstancedModel(ApplicationCore& app, const std::string& path, StaticModel::ModelFormat format,
                                        float uniformScale, std::vector<StaticModel::InstanceTransform> transforms)
        {
            StaticModel* model = app.CreateStaticModel();
            if (!model) {
                return "ERR could not create model object";
            }
            if (!model->LoadModel(path, format, uniformScale)) {
                app.DeleteObject(model);
                return "ERR could not load model " + path;
            }
            model->SetTranslation(0.0f, 0.0f, 0.0f);
            model->SetInstanceTransforms(std::move(transforms));
            return {};
        }

    }

    void RegisterSceneCommands(DebugCommandRegistry& registry, ApplicationCore& app)
    {
        registry.Register("ping", "connectivity check", [](const std::vector<std::string>&) {
            return std::string("pong");
        });

        registry.Register("math.viewproj", "selftest - shared view/projection builders vs the old hand-written matrices",
            [](const std::vector<std::string>& args) -> std::string {
                if (args.size() != 1 || args[0] != "selftest") {
                    return "ERR usage: math.viewproj selftest";
                }
                std::string failed;
                const int passed = Math::RunViewProjectionSelfTest(failed);
                return (failed.empty() ? "OK checks=" : "ERR checks=") + std::to_string(passed) +
                       (failed.empty() ? "" : " failed=" + failed);
            });

        registry.Register("camera.get", "current fly-camera position, pan scale, and orientation (yaw/pitch in radians)",
            [&app](const std::vector<std::string>&) -> std::string {
                const Camera* camera = app.GetViewCamera();
                if (camera == nullptr) {
                    return "ERR no active camera";
                }
                const auto& transform = camera->Transform();
                return "OK target=" + FormatFloat(transform.position.x)
                     + "," + FormatFloat(transform.position.y)
                     + "," + FormatFloat(transform.position.z)
                     + " yaw=" + FormatFloat(transform.rotation.yaw)
                     + " pitch=" + FormatFloat(transform.rotation.pitch)
                     + " panScale=" + FormatFloat(camera->Distance())
                     + " view=" + EngineViewKindName(app.GetActiveView().kind);
            });

        registry.Register("camera.setTarget", "<x> <y> <z> - set fly-camera position (legacy command name)",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (args.size() != 3) {
                    return "ERR usage: camera.setTarget <x> <y> <z>";
                }
                Camera* camera = app.GetViewCamera();
                if (camera == nullptr) {
                    return "ERR no active camera";
                }
                const auto x = ParseFloat(args[0]);
                const auto y = ParseFloat(args[1]);
                const auto z = ParseFloat(args[2]);
                if (!x || !y || !z) {
                    return "ERR arguments must be numbers";
                }
                camera->SetTarget(*x, *y, *z);
                return "OK";
            });

        registry.Register("camera.setYawPitch", "<yaw-rad> <pitch-rad> - set camera orientation (radians, not degrees)",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (args.size() != 2) {
                    return "ERR usage: camera.setYawPitch <yaw-rad> <pitch-rad>";
                }
                Camera* camera = app.GetViewCamera();
                if (camera == nullptr) {
                    return "ERR no active camera";
                }
                const auto yaw = ParseFloat(args[0]);
                const auto pitch = ParseFloat(args[1]);
                if (!yaw || !pitch) {
                    return "ERR arguments must be numbers";
                }
                camera->SetYawPitch(*yaw, *pitch);
                return "OK";
            });

        // Camera is a fly camera: Transform().position is the eye position and there is no
        // target-minus-forward orbit calculation. The legacy `distance` field only scales
        // shift-drag panning, so expose that actual behavior instead of claiming this moves
        // the camera. Keep the command name for script compatibility.
        registry.Register("camera.setDistance", "<d> - set shift-drag pan-speed scale (legacy name; not orbit distance)",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (args.size() != 1) {
                    return "ERR usage: camera.setDistance <d>";
                }
                Camera* camera = app.GetViewCamera();
                if (camera == nullptr) {
                    return "ERR no active camera";
                }
                const auto distance = ParseFloat(args[0]);
                if (!distance) {
                    return "ERR argument must be a number";
                }
                camera->SetDistance(*distance);
                return "OK panScale=" + FormatFloat(camera->Distance());
            });

        registry.Register("light.spot.list", "positions and cone angles of every spot light",
            [&app](const std::vector<std::string>&) -> std::string {
                const std::vector<SpotLight*> lights = app.GetSpotLightObjects();
                if (lights.empty()) {
                    return "OK count=0";
                }
                std::string out = "OK count=" + std::to_string(lights.size());
                for (size_t i = 0; i < lights.size(); ++i) {
                    const SpotLight* light = lights[i];
                    if (light == nullptr) {
                        continue;
                    }
                    const auto& transform = light->Transform();
                    out += " [" + std::to_string(i)
                         + " pos=" + FormatFloat(transform.position.x)
                         + "," + FormatFloat(transform.position.y)
                         + "," + FormatFloat(transform.position.z)
                         + " yaw=" + FormatFloat(transform.rotation.yaw)
                         + " pitch=" + FormatFloat(transform.rotation.pitch)
                         + " range=" + FormatFloat(light->Range())
                         + " inner=" + FormatFloat(light->InnerAngle())
                         + " outer=" + FormatFloat(light->OuterAngle())
                         + " intensity=" + FormatFloat(light->Intensity())
                         + " radius=" + FormatFloat(light->SourceRadius())
                         + "]";
                }
                return out;
            });

        registry.Register("scene.save", "<path> - write the scene to disk",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (args.empty()) {
                    return "ERR usage: scene.save <path>";
                }
                return app.SaveScene(JoinFrom(args, 0)) ? "OK" : "ERR save failed";
            });

        registry.Register("scene.load", "<path> - load a scene from disk",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (args.empty()) {
                    return "ERR usage: scene.load <path>";
                }
                return app.LoadScene(JoinFrom(args, 0)) ? "OK" : "ERR load failed";
            });

        registry.Register("scene.models", "list static model indices with their translations (first 64)",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (!args.empty()) {
                    return "ERR usage: scene.models";
                }
                const std::vector<StaticModel*> models = app.GetStaticModels();
                std::string out = "OK count=" + std::to_string(models.size());
                constexpr size_t MAX_LISTED = 64;
                for (size_t i = 0; i < models.size() && i < MAX_LISTED; ++i) {
                    if (models[i] == nullptr) {
                        continue;
                    }
                    const Vector3 pos = models[i]->GetModelTranslation();
                    out += " " + std::to_string(i) + ":" + FormatFloat(pos.x) + "," + FormatFloat(pos.y) + "," + FormatFloat(pos.z);
                }
                if (models.size() > MAX_LISTED) {
                    out += " ...";
                }
                return out;
            });

        registry.Register("scene.objects",
            "list cameras, static models and point / spot lights as id:kind:parent:worldX,worldY,worldZ (first 64)",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (!args.empty()) {
                    return "ERR usage: scene.objects";
                }
                std::vector<std::pair<const SObject*, const char*>> objects;
                for (const Camera* o : app.GetCameraObjects()) objects.emplace_back(o, "camera");
                for (const StaticModel* o : app.GetStaticModels()) objects.emplace_back(o, "model");
                for (const PointLight* o : app.GetPointLightObjects()) objects.emplace_back(o, "point");
                for (const SpotLight* o : app.GetSpotLightObjects()) objects.emplace_back(o, "spot");
                std::string out = "OK count=" + std::to_string(objects.size());
                constexpr size_t MAX_LISTED = 64;
                for (size_t i = 0; i < objects.size() && i < MAX_LISTED; ++i) {
                    float world[16];
                    app.ComputeWorldMatrix(*objects[i].first, world);
                    out += " " + std::to_string(objects[i].first->GetId()) + ":" + objects[i].second + ":" +
                           std::to_string(objects[i].first->GetParentId()) + ":" +
                           FormatFloat(world[12]) + "," + FormatFloat(world[13]) + "," + FormatFloat(world[14]);
                }
                if (objects.size() > MAX_LISTED) {
                    out += " ...";
                }
                return out;
            });

        registry.Register("scene.parent", "<childId> <parentId|0> - set an object's parent by id (0 makes it a root)",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (args.size() != 2) {
                    return "ERR usage: scene.parent <childId> <parentId|0>";
                }
                uint64_t ids[2] = {};
                for (size_t i = 0; i < 2; ++i) {
                    const char* end = args[i].data() + args[i].size();
                    const auto [ptr, ec] = std::from_chars(args[i].data(), end, ids[i]);
                    if (ec != std::errc() || ptr != end) {
                        return "ERR not an id: " + args[i];
                    }
                }
                SObject* child = app.FindObjectById(ids[0]);
                SObject* parent = app.FindObjectById(ids[1]);
                if (!child || (ids[1] != 0 && !parent)) {
                    return "ERR no object with that id";
                }
                if (!app.SetObjectParent(child, parent)) {
                    return "ERR would make the object its own ancestor";
                }
                return "OK child=" + std::to_string(ids[0]) + " parent=" + std::to_string(ids[1]);
            });

        registry.Register("scene.move",
            "<staticModelIndex> <dx> <dy> <dz> - translate a static model by a delta (index as in scene.models); the render proxy rebuilds on the"
            " next frame, so issue voxel.update in a later command",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (args.size() != 4) {
                    return "ERR usage: scene.move <staticModelIndex> <dx> <dy> <dz>";
                }
                const auto index = ParseFloat(args[0]);
                const auto dx = ParseFloat(args[1]);
                const auto dy = ParseFloat(args[2]);
                const auto dz = ParseFloat(args[3]);
                if (!index || !dx || !dy || !dz) {
                    return "ERR arguments must be numbers";
                }
                const std::vector<StaticModel*> models = app.GetStaticModels();
                if (*index < 0.0f || *index >= static_cast<float>(models.size()) || models[static_cast<size_t>(*index)] == nullptr) {
                    return "ERR model index out of range (count=" + std::to_string(models.size()) + ")";
                }
                StaticModel* model = models[static_cast<size_t>(*index)];
                const Vector3 pos = model->GetModelTranslation();
                const float x = pos.x + *dx;
                const float y = pos.y + *dy;
                const float z = pos.z + *dz;
                model->SetTranslation(x, y, z);
                app.InvalidateRenderObjects();
                return "OK model=" + std::to_string(static_cast<size_t>(*index))
                     + " pos=" + FormatFloat(x) + "," + FormatFloat(y) + "," + FormatFloat(z);
            });

        registry.Register("scene.scatter",
            "<model> <obj|gltf|fbx> <density-image> <count> <minX> <minZ> <maxX> <maxZ> [y] [seed] [scaleMin] [scaleMax] [uniformScale]"
            " - place <count> instances of a model by density-map rejection sampling (R channel; image top = minZ); scene.save bakes them",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (args.size() < 8) {
                    return "ERR usage: scene.scatter <model> <obj|gltf|fbx> <density-image> <count> <minX> <minZ> <maxX> <maxZ>"
                           " [y] [seed] [scaleMin] [scaleMax] [uniformScale]";
                }

                std::optional<float> numbers[10];
                for (size_t i = 3; i < args.size() && i < 13; ++i) {
                    numbers[i - 3] = ParseFloat(args[i]);
                    if (!numbers[i - 3]) {
                        return "ERR not a number: " + args[i];
                    }
                }
                const auto optional = [&](size_t i, float fallback) { return numbers[i] ? *numbers[i] : fallback; };

                const float count = *numbers[0];
                if (count < 1.0f || count > 1.0e7f) {
                    return "ERR count must be in [1, 10000000]";
                }

                const std::optional<StaticModel::ModelFormat> format = ParseModelFormatArg(args[1]);
                if (!format) {
                    return "ERR format must be obj, gltf or fbx";
                }

                std::vector<uint8_t> pixels;
                UINT width = 0;
                UINT height = 0;
                if (!AssetLoader::LoadRgba8ViaWIC(ApplicationResourcePaths::ResolveAssetPathWide(args[2]), pixels, width, height)) {
                    return "ERR could not load density image " + args[2];
                }

                DensityScatterDesc desc{};
                desc.rgba     = pixels.data();
                desc.width    = width;
                desc.height   = height;
                desc.minX     = *numbers[1];
                desc.minZ     = *numbers[2];
                desc.maxX     = *numbers[3];
                desc.maxZ     = *numbers[4];
                desc.y        = optional(5, 0.0f);
                desc.count    = static_cast<uint32_t>(count);
                desc.seed     = static_cast<uint32_t>(optional(6, 0.0f));
                desc.scaleMin = optional(7, 1.0f);
                desc.scaleMax = optional(8, desc.scaleMin);
                if (!(desc.maxX > desc.minX) || !(desc.maxZ > desc.minZ)) {
                    return "ERR max must exceed min on both axes";
                }

                DensityScatterResult scattered = ScatterByDensity(desc);
                if (scattered.transforms.empty()) {
                    return "ERR no placement accepted (attempts=" + std::to_string(scattered.attempts) + ")";
                }

                const size_t placed = scattered.transforms.size();
                const std::string error = SpawnInstancedModel(app, args[0], *format, optional(9, 1.0f), std::move(scattered.transforms));
                if (!error.empty()) {
                    return error;
                }
                return "OK placed=" + std::to_string(placed) + "/" + std::to_string(desc.count)
                     + " attempts=" + std::to_string(scattered.attempts);
            });

        registry.Register("scene.spline",
            "<model> <obj|gltf|fbx> <spacing> <x0> <z0> <x1> <z1> [<x> <z> ...] [width=W] [seed=N] [y=Y] [scaleMin=S] [scaleMax=S]"
            " [yawJitter=rad] [uniformScale=S] - place instances every <spacing> m along a centripetal Catmull-Rom curve"
            " through the points, facing along it (local +Z); scene.save bakes them",
            [&app](const std::vector<std::string>& args) -> std::string {
                const std::string usage = "ERR usage: scene.spline <model> <obj|gltf|fbx> <spacing> <x0> <z0> <x1> <z1> [<x> <z> ...]"
                                          " [width=W] [seed=N] [y=Y] [scaleMin=S] [scaleMax=S] [yawJitter=rad] [uniformScale=S]";
                if (args.size() < 7) {
                    return usage;
                }

                const std::optional<StaticModel::ModelFormat> format = ParseModelFormatArg(args[1]);
                if (!format) {
                    return "ERR format must be obj, gltf or fbx";
                }

                SplinePlacementDesc desc{};
                float uniformScale = 1.0f;
                bool scaleMaxGiven = false;
                std::vector<float> coordinates;
                for (size_t i = 2; i < args.size(); ++i) {
                    const size_t eq = args[i].find('=');
                    const std::string key = eq == std::string::npos ? std::string() : args[i].substr(0, eq);
                    const std::optional<float> value = ParseFloat(eq == std::string::npos ? args[i] : args[i].substr(eq + 1));
                    if (!value) {
                        return "ERR not a number: " + args[i];
                    }
                    if (eq == std::string::npos) {
                        coordinates.push_back(*value);
                    } else if (key == "width") {
                        desc.width = *value;
                    } else if (key == "seed") {
                        desc.seed = static_cast<uint32_t>(*value);
                    } else if (key == "y") {
                        desc.y = *value;
                    } else if (key == "scaleMin") {
                        desc.scaleMin = *value;
                    } else if (key == "scaleMax") {
                        desc.scaleMax = *value;
                        scaleMaxGiven = true;
                    } else if (key == "yawJitter") {
                        desc.yawJitter = *value;
                    } else if (key == "uniformScale") {
                        uniformScale = *value;
                    } else {
                        return "ERR unknown option " + key;
                    }
                }
                if (!scaleMaxGiven) {
                    desc.scaleMax = desc.scaleMin;
                }

                // coordinates = spacing, then x/z pairs.
                if (coordinates.size() < 5 || (coordinates.size() - 1) % 2 != 0) {
                    return usage;
                }
                desc.spacing = coordinates[0];
                if (!(desc.spacing > 0.0f)) {
                    return "ERR spacing must be positive";
                }
                for (size_t i = 1; i + 1 < coordinates.size(); i += 2) {
                    desc.points.push_back({ coordinates[i], coordinates[i + 1] });
                }

                SplinePlacementResult placed = PlaceAlongSpline(desc);
                if (placed.transforms.empty()) {
                    return "ERR no placement produced (need 2 distinct points)";
                }

                const size_t count = placed.transforms.size();
                const std::string error = SpawnInstancedModel(app, args[0], *format, uniformScale, std::move(placed.transforms));
                if (!error.empty()) {
                    return error;
                }
                return "OK placed=" + std::to_string(count) + " length=" + FormatFloat(placed.length);
            });

        registry.Register("scene.place",
            "<model> <obj|gltf|fbx> <minX> <minZ> <maxX> <maxZ> <spacing> [density=<image>] [seed=N] [snap=0|1] [y=Y]"
            " [slopeMax=deg] [heightMin=Y] [heightMax=Y] [align=0..1] [scaleMin=S] [scaleMax=S] [uniformScale=S] [maxCount=N]"
            " | selftest - Poisson-disk points at least <spacing> m apart, then the rules: density map (R, image top = minZ),"
            " snap onto the static models below (snap=1), height range, max slope, tilt toward the normal; scene.save bakes them",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (args.size() == 1 && args[0] == "selftest") {
                    std::string failed;
                    const int passed = RunPlacementSelfTest(failed);
                    return (failed.empty() ? "OK checks=" : "ERR checks=") + std::to_string(passed)
                         + (failed.empty() ? "" : " failed=" + failed);
                }
                const std::string usage = "ERR usage: scene.place <model> <obj|gltf|fbx> <minX> <minZ> <maxX> <maxZ> <spacing>"
                                          " [density=<image>] [seed=N] [snap=0|1] [y=Y] [slopeMax=deg] [heightMin=Y] [heightMax=Y]"
                                          " [align=0..1] [scaleMin=S] [scaleMax=S] [uniformScale=S] [maxCount=N] | selftest";
                if (args.size() < 7) {
                    return usage;
                }
                const std::optional<StaticModel::ModelFormat> format = ParseModelFormatArg(args[1]);
                if (!format) {
                    return "ERR format must be obj, gltf or fbx";
                }
                float numbers[5];
                for (size_t i = 0; i < 5; ++i) {
                    const std::optional<float> value = ParseFiniteFloat(args[2 + i]);
                    if (!value) {
                        return "ERR not a number: " + args[2 + i];
                    }
                    numbers[i] = *value;
                }
                const PlacementRect rect{ numbers[0], numbers[1], numbers[2], numbers[3] };
                const float spacing = numbers[4];
                if (!(rect.maxX > rect.minX) || !(rect.maxZ > rect.minZ)) {
                    return "ERR max must exceed min on both axes";
                }
                if (!(spacing > 0.0f)) {
                    return "ERR spacing must be positive";
                }

                std::map<std::string, std::string> options;
                if (!ParseKeyValues(std::vector<std::string>(args.begin() + 7, args.end()),
                        { "density", "seed", "snap", "y", "slopeMax", "heightMin", "heightMax", "align",
                          "scaleMin", "scaleMax", "uniformScale", "maxCount" }, options)) {
                    return usage;
                }
                PlacementRules rules;
                float uniformScale = 1.0f;
                uint32_t maxCount = kMaxRulePlacements;
                bool snap = false;
                for (const auto& [key, text] : options) {
                    if (key == "density") {
                        continue;
                    }
                    if (key == "seed") {
                        // Parsed as an integer: a float would round seeds above 2^24 together.
                        const std::optional<uint32_t> seed = ParseUintInRange(text, 0, 0xFFFFFFFFu);
                        if (!seed) {
                            return "ERR seed must be an integer in [0, 4294967295]";
                        }
                        rules.seed = *seed;
                        continue;
                    }
                    const std::optional<float> value = ParseFiniteFloat(text);
                    if (!value) {
                        return "ERR not a number: " + key + "=" + text;
                    }
                    if (key == "snap") snap = *value != 0.0f;
                    else if (key == "y") rules.fixedY = *value;
                    else if (key == "slopeMax") rules.maxSlopeRadians = *value * 3.14159265f / 180.0f;
                    else if (key == "heightMin") rules.heightMin = *value;
                    else if (key == "heightMax") rules.heightMax = *value;
                    else if (key == "align") rules.alignToNormal = std::clamp(*value, 0.0f, 1.0f);
                    else if (key == "scaleMin") rules.scaleMin = *value;
                    else if (key == "scaleMax") rules.scaleMax = *value;
                    else if (key == "uniformScale") uniformScale = *value;
                    else if (key == "maxCount" && !ToCount(*value, 1, kMaxRulePlacements, maxCount)) {
                        return "ERR maxCount must be in [1, " + std::to_string(kMaxRulePlacements) + "]";
                    }
                }
                if (options.count("scaleMax") == 0) {
                    rules.scaleMax = rules.scaleMin;
                }

                std::vector<uint8_t> pixels;
                if (const auto it = options.find("density"); it != options.end()) {
                    UINT width = 0;
                    UINT height = 0;
                    if (!AssetLoader::LoadRgba8ViaWIC(ApplicationResourcePaths::ResolveAssetPathWide(it->second), pixels, width, height)) {
                        return "ERR could not load density image " + it->second;
                    }
                    rules.densityRgba = pixels.data();
                    rules.densityWidth = width;
                    rules.densityHeight = height;
                }

                // Snap targets are the static models already in the scene; the BVH is built before
                // the new model exists, so placements never land on each other. Its build is part of ms=.
                const auto start = Common::Performance::ScopedPerfTimer::Now();
                Gameplay::TriangleBvh bvh;
                Gameplay::Vec3 boundsLo;
                Gameplay::Vec3 boundsHi;
                if (snap) {
                    bvh.BuildFromStaticModels(app.GetStaticModels());
                    if (!bvh.Bounds(boundsLo, boundsHi)) {
                        return "ERR snap=1 but no ready static model to snap to";
                    }
                    rules.surface = [&](float x, float z, SurfaceHit& out) {
                        Gameplay::Vec3 normal;
                        if (!bvh.RaycastDown(x, z, boundsHi.y + 1.0f, boundsLo.y - 1.0f, out.y, normal)) {
                            return false;
                        }
                        out.normal[0] = normal.x;
                        out.normal[1] = normal.y;
                        out.normal[2] = normal.z;
                        return true;
                    };
                }

                bool gridTooLarge = false;
                const std::vector<PlacementPoint> points = PoissonDiskPoints(rect, spacing, rules.seed, maxCount, &gridTooLarge);
                if (gridTooLarge) {
                    return "ERR spacing too small for the rectangle (grid over " + std::to_string(kMaxPoissonGridCells) + " cells)";
                }
                PlacementRuleStats stats;
                std::vector<PlacementMatrix> placed = ApplyPlacementRules(points, rect, rules, stats);
                const double placeMs = Common::Performance::MillisecondsSince(start);
                const std::string counts = " candidates=" + std::to_string(stats.candidates)
                    + " rejected density=" + std::to_string(stats.rejectedDensity)
                    + " nosurface=" + std::to_string(stats.rejectedNoSurface)
                    + " height=" + std::to_string(stats.rejectedHeight)
                    + " slope=" + std::to_string(stats.rejectedSlope);
                if (placed.empty()) {
                    return "ERR no placement kept" + counts;
                }

                const size_t count = placed.size();
                const std::string error = SpawnInstancedModel(app, args[0], *format, uniformScale, std::move(placed));
                if (!error.empty()) {
                    return error;
                }
                return "OK placed=" + std::to_string(count) + counts + " ms=" + FormatFloat(static_cast<float>(placeMs));
            });
    }
}
