#include "Application/Editor/EditorSceneSnapshot.h"

#include "Application/ApplicationCore.h"
#include "Application/Object/Camera.h"
#include "Application/Object/PointLight.h"
#include "Application/Object/SkinnedModel.h"
#include "Application/Object/SpotLight.h"
#include "Application/Object/StaticModel.h"
#include "Renderer/Simulation/DynamicWindSources.h"

#include <algorithm>
#include <cstring>

namespace SasamiEngine::inline Application::Editor
{
    namespace
    {
        template <typename TObject, typename TState>
        const TState* FindState(const std::vector<TState>& states, const TObject* object)
        {
            for (const TState& state : states)
            {
                if (state.object == object)
                {
                    return &state;
                }
            }
            return nullptr;
        }

        // Counts captured states whose object is not in `current` (deleted while playing).
        template <typename TObject, typename TState>
        uint32_t CountMissing(const std::vector<TState>& states, const std::vector<TObject*>& current)
        {
            uint32_t missing = 0;
            for (const TState& state : states)
            {
                if (std::find(current.begin(), current.end(), state.object) == current.end())
                {
                    ++missing;
                }
            }
            return missing;
        }

        template <typename TFlags>
        void ApplyFlags(SObject& object, const TFlags& flags)
        {
            object.SetVisible(flags.visible);
            object.SetUpdateEnabled(flags.updateEnabled);
        }

        void CopyMatrix(std::array<float, 16>& out, const float* matrix)
        {
            std::copy(matrix, matrix + 16, out.begin());
        }

        // Keeps only the state of `object` (nothing when it is not in the list).
        template <typename TState>
        void KeepOnly(std::vector<TState>& states, const void* object)
        {
            states.erase(std::remove_if(states.begin(), states.end(),
                                        [object](const TState& state) { return state.object != object; }),
                         states.end());
        }

        // Bitwise: undo must notice any edit and restore exactly, so -0 vs 0 or NaN count as different.
        template <typename T>
        bool SameBits(const T& a, const T& b)
        {
            return std::memcmp(&a, &b, sizeof(T)) == 0;
        }

        bool SameDirectionalLight(const DirectionalLight& a, const DirectionalLight& b)
        {
            return SameBits(a.yaw, b.yaw) && SameBits(a.pitch, b.pitch) && SameBits(a.distance, b.distance)
                && SameBits(a.orthoHalf, b.orthoHalf) && SameBits(a.nearZ, b.nearZ) && SameBits(a.farZ, b.farZ)
                && SameBits(a.color.r, b.color.r) && SameBits(a.color.g, b.color.g) && SameBits(a.color.b, b.color.b)
                && SameBits(a.color.a, b.color.a) && SameBits(a.intensity, b.intensity) && a.shadowMode == b.shadowMode
                && SameBits(a.shadowDistance, b.shadowDistance)
                && SameBits(a.cascadeDistributionExponent, b.cascadeDistributionExponent)
                && SameBits(a.cascadeBlendFraction, b.cascadeBlendFraction) && a.depthRangeMode == b.depthRangeMode
                && SameBits(a.depthBias, b.depthBias) && SameBits(a.slopeScaleBias, b.slopeScaleBias)
                && SameBits(a.normalBias, b.normalBias) && SameBits(a.farBiasScale, b.farBiasScale)
                && a.contactShadowEnabled == b.contactShadowEnabled && a.vsmLayered == b.vsmLayered;
        }
    }

    void EditorSceneSnapshot::Clear()
    {
        m_captured = false;
        m_staticModels.clear();
        m_skinnedModels.clear();
        m_pointLights.clear();
        m_spotLights.clear();
        m_cameras.clear();
        m_hasDirectionalLight = false;
        m_winds.clear();
        m_hasSmoke = false;
    }

    void EditorSceneSnapshot::RemapObject(const void* from, const void* to)
    {
        const auto remap = [from, to](auto& states) {
            for (auto& state : states)
            {
                if (state.object == from)
                {
                    state.object = static_cast<decltype(state.object)>(to);
                }
            }
        };
        remap(m_staticModels);
        remap(m_skinnedModels);
        remap(m_pointLights);
        remap(m_spotLights);
        remap(m_cameras);
    }

    void EditorSceneSnapshot::Capture(const ApplicationCore& app)
    {
        Clear();
        for (StaticModel* model : app.GetStaticModels())
        {
            ModelState state;
            state.object = model;
            CopyMatrix(state.matrix, model->MeshComponentRef().GetModelMatrix());
            state.flags = { model->IsVisible(), model->IsUpdateEnabled() };
            m_staticModels.push_back(state);
        }
        for (SkinnedModel* model : app.GetSkinnedModels())
        {
            ModelState state;
            state.object = model;
            CopyMatrix(state.matrix, model->SkinnedMeshComponentRef().GetModelMatrix());
            state.flags = { model->IsVisible(), model->IsUpdateEnabled() };
            m_skinnedModels.push_back(state);
        }
        for (PointLight* light : app.GetPointLightObjects())
        {
            LightState state;
            state.object = light;
            state.flags = { light->IsVisible(), light->IsUpdateEnabled() };
            state.position = light->Transform().position;
            state.rotation = light->Transform().rotation;
            std::copy(light->ColorData(), light->ColorData() + 4, state.color.begin());
            state.intensity = light->Intensity();
            state.range = light->Range();
            m_pointLights.push_back(state);
        }
        for (SpotLight* light : app.GetSpotLightObjects())
        {
            LightState state;
            state.object = light;
            state.flags = { light->IsVisible(), light->IsUpdateEnabled() };
            state.position = light->Transform().position;
            state.rotation = light->Transform().rotation;
            std::copy(light->ColorData(), light->ColorData() + 4, state.color.begin());
            state.intensity = light->Intensity();
            state.range = light->Range();
            state.innerAngle = light->InnerAngle();
            state.outerAngle = light->OuterAngle();
            m_spotLights.push_back(state);
        }
        for (Camera* camera : app.GetCameraObjects())
        {
            CameraState state;
            state.object = camera;
            state.target = camera->Transform().position;
            state.yaw = camera->Yaw();
            state.pitch = camera->Pitch();
            state.distance = camera->Distance();
            state.nearClip = camera->NearClip();
            state.farClip = camera->FarClip();
            state.moveSpeed = camera->MoveSpeed();
            m_cameras.push_back(state);
        }
        m_directionalLight = app.GetDirectionalLight();
        m_hasDirectionalLight = true;
        for (const Renderer::Simulation::DynamicWindSource& source : app.GetDynamicWind().Sources())
        {
            WindState state;
            state.id = source.id;
            std::copy(source.position, source.position + 3, state.position.begin());
            state.radius = source.radius;
            std::copy(source.velocity, source.velocity + 3, state.velocity.begin());
            state.lifetime = source.lifetime;
            m_winds.push_back(state);
        }
        app.GetSmokeEmitter(m_smoke.position.data(), m_smoke.radius);
        m_smoke.active = app.GetSmokeEmitterActive();
        m_hasSmoke = true;
        m_captured = true;
    }

    void EditorSceneSnapshot::CaptureObject(const ApplicationCore& app, EditorObjectKind kind, const void* object, uint32_t index)
    {
        Capture(app);
        const bool directional = kind == EditorObjectKind::DirectionalLight;
        const void* keep = directional ? nullptr : object;
        KeepOnly(m_staticModels, kind == EditorObjectKind::StaticModel ? keep : nullptr);
        KeepOnly(m_skinnedModels, kind == EditorObjectKind::SkinnedModel ? keep : nullptr);
        KeepOnly(m_pointLights, kind == EditorObjectKind::PointLight ? keep : nullptr);
        KeepOnly(m_spotLights, kind == EditorObjectKind::SpotLight ? keep : nullptr);
        KeepOnly(m_cameras, kind == EditorObjectKind::Camera ? keep : nullptr);
        m_hasDirectionalLight = directional;
        const bool wind = kind == EditorObjectKind::WindSource;
        m_winds.erase(std::remove_if(m_winds.begin(), m_winds.end(),
                                     [wind, index](const WindState& state) { return !wind || state.id != index; }),
                      m_winds.end());
        m_hasSmoke = kind == EditorObjectKind::SmokeSource;
    }

    bool EditorSceneSnapshot::SameAs(const EditorSceneSnapshot& other) const
    {
        const auto sameModels = [](const std::vector<ModelState>& a, const std::vector<ModelState>& b) {
            if (a.size() != b.size()) return false;
            for (size_t i = 0; i < a.size(); ++i)
            {
                if (a[i].object != b[i].object || !SameBits(a[i].matrix, b[i].matrix) || !(a[i].flags == b[i].flags)) return false;
            }
            return true;
        };
        const auto sameLights = [](const std::vector<LightState>& a, const std::vector<LightState>& b) {
            if (a.size() != b.size()) return false;
            for (size_t i = 0; i < a.size(); ++i)
            {
                const LightState& x = a[i];
                const LightState& y = b[i];
                if (x.object != y.object || !(x.flags == y.flags) || !SameBits(x.position.x, y.position.x) || !SameBits(x.position.y, y.position.y)
                    || !SameBits(x.position.z, y.position.z) || !SameBits(x.rotation.pitch, y.rotation.pitch)
                    || !SameBits(x.rotation.yaw, y.rotation.yaw) || !SameBits(x.rotation.roll, y.rotation.roll)
                    || !SameBits(x.color, y.color) || !SameBits(x.intensity, y.intensity) || !SameBits(x.range, y.range)
                    || !SameBits(x.innerAngle, y.innerAngle) || !SameBits(x.outerAngle, y.outerAngle))
                {
                    return false;
                }
            }
            return true;
        };
        const auto sameCameras = [](const std::vector<CameraState>& a, const std::vector<CameraState>& b) {
            if (a.size() != b.size()) return false;
            for (size_t i = 0; i < a.size(); ++i)
            {
                const CameraState& x = a[i];
                const CameraState& y = b[i];
                if (x.object != y.object || !SameBits(x.target.x, y.target.x) || !SameBits(x.target.y, y.target.y)
                    || !SameBits(x.target.z, y.target.z) || !SameBits(x.yaw, y.yaw) || !SameBits(x.pitch, y.pitch)
                    || !SameBits(x.distance, y.distance) || !SameBits(x.nearClip, y.nearClip)
                    || !SameBits(x.farClip, y.farClip) || !SameBits(x.moveSpeed, y.moveSpeed))
                {
                    return false;
                }
            }
            return true;
        };
        const auto sameWinds = [](const std::vector<WindState>& a, const std::vector<WindState>& b) {
            if (a.size() != b.size()) return false;
            for (size_t i = 0; i < a.size(); ++i)
            {
                const WindState& x = a[i];
                const WindState& y = b[i];
                if (x.id != y.id || !SameBits(x.position, y.position) || !SameBits(x.radius, y.radius)
                    || !SameBits(x.velocity, y.velocity) || !SameBits(x.lifetime, y.lifetime))
                {
                    return false;
                }
            }
            return true;
        };
        return m_captured == other.m_captured && m_hasDirectionalLight == other.m_hasDirectionalLight
            && sameModels(m_staticModels, other.m_staticModels) && sameModels(m_skinnedModels, other.m_skinnedModels)
            && sameLights(m_pointLights, other.m_pointLights) && sameLights(m_spotLights, other.m_spotLights)
            && sameCameras(m_cameras, other.m_cameras)
            && (!m_hasDirectionalLight || SameDirectionalLight(m_directionalLight, other.m_directionalLight))
            && sameWinds(m_winds, other.m_winds) && m_hasSmoke == other.m_hasSmoke
            && (!m_hasSmoke || (SameBits(m_smoke.position, other.m_smoke.position)
                                && SameBits(m_smoke.radius, other.m_smoke.radius) && m_smoke.active == other.m_smoke.active));
    }

    EditorSceneRestoreReport EditorSceneSnapshot::Restore(ApplicationCore& app) const
    {
        EditorSceneRestoreReport report;
        if (!m_captured)
        {
            return report;
        }

        const std::vector<StaticModel*> staticModels = app.GetStaticModels();
        for (StaticModel* model : staticModels)
        {
            const ModelState* state = FindState(m_staticModels, model);
            if (state == nullptr)
            {
                ++report.added;
                continue;
            }
            model->MeshComponentRef().SetModelMatrix(state->matrix.data());
            ApplyFlags(*model, state->flags);
            ++report.restored;
        }
        report.missing += CountMissing(m_staticModels, staticModels);

        const std::vector<SkinnedModel*> skinnedModels = app.GetSkinnedModels();
        for (SkinnedModel* model : skinnedModels)
        {
            const ModelState* state = FindState(m_skinnedModels, model);
            if (state == nullptr)
            {
                ++report.added;
                continue;
            }
            model->SkinnedMeshComponentRef().SetModelMatrix(state->matrix.data());
            ApplyFlags(*model, state->flags);
            ++report.restored;
        }
        report.missing += CountMissing(m_skinnedModels, skinnedModels);

        const std::vector<PointLight*> pointLights = app.GetPointLightObjects();
        for (PointLight* light : pointLights)
        {
            const LightState* state = FindState(m_pointLights, light);
            if (state == nullptr)
            {
                ++report.added;
                continue;
            }
            light->Transform().position = state->position;
            ApplyFlags(*light, state->flags);
            light->Transform().rotation = state->rotation;
            std::copy(state->color.begin(), state->color.end(), light->ColorData());
            light->SetIntensity(state->intensity);
            light->SetRange(state->range);
            ++report.restored;
        }
        report.missing += CountMissing(m_pointLights, pointLights);

        const std::vector<SpotLight*> spotLights = app.GetSpotLightObjects();
        for (SpotLight* light : spotLights)
        {
            const LightState* state = FindState(m_spotLights, light);
            if (state == nullptr)
            {
                ++report.added;
                continue;
            }
            light->Transform().position = state->position;
            ApplyFlags(*light, state->flags);
            light->Transform().rotation = state->rotation;
            std::copy(state->color.begin(), state->color.end(), light->ColorData());
            light->SetIntensity(state->intensity);
            light->SetRange(state->range);
            light->SetInnerAngle(state->innerAngle);
            light->SetOuterAngle(state->outerAngle);
            ++report.restored;
        }
        report.missing += CountMissing(m_spotLights, spotLights);

        const std::vector<Camera*> cameras = app.GetCameraObjects();
        for (Camera* camera : cameras)
        {
            const CameraState* state = FindState(m_cameras, camera);
            if (state == nullptr)
            {
                ++report.added;
                continue;
            }
            camera->Transform().position = state->target;
            camera->SetYawPitch(state->yaw, state->pitch);
            camera->SetDistance(state->distance);
            camera->SetClipPlanes(state->nearClip, state->farClip);
            camera->SetMoveSpeed(state->moveSpeed);
            ++report.restored;
        }
        report.missing += CountMissing(m_cameras, cameras);

        if (m_hasDirectionalLight)
        {
            app.SetDirectionalLight(m_directionalLight);
        }

        Renderer::Simulation::DynamicWindSources& winds = app.GetDynamicWind();
        for (const Renderer::Simulation::DynamicWindSource& source : winds.Sources())
        {
            if (std::none_of(m_winds.begin(), m_winds.end(), [&source](const WindState& state) { return state.id == source.id; }))
            {
                ++report.added;
            }
        }
        for (const WindState& state : m_winds)
        {
            Renderer::Simulation::DynamicWindSource* source = winds.Find(state.id);
            if (source == nullptr)
            {
                ++report.missing;
                continue;
            }
            std::copy(state.position.begin(), state.position.end(), source->position);
            source->radius = state.radius;
            std::copy(state.velocity.begin(), state.velocity.end(), source->velocity);
            source->lifetime = state.lifetime;
            ++report.restored;
        }
        if (m_hasSmoke)
        {
            app.SetSmokeEmitter(m_smoke.position[0], m_smoke.position[1], m_smoke.position[2], m_smoke.radius);
            app.SetSmokeEmitterActive(m_smoke.active);
        }
        app.InvalidateRenderObjects();
        return report;
    }
}
