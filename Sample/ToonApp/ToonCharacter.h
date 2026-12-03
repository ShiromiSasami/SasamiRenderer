#pragma once

#include <cstddef>

namespace SasamiEngine::Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;
    class StaticModel;
}

namespace SasamiEngine::Sample::Toon
{
    using Application::ApplicationCore;
    using Application::StaticModel;

    // The anime test character of the sample (CC0 VRoid AvatarSample_D, T-pose, no animation).
    // Loaded asynchronously; once the meshes arrive every material is switched to toon shading
    // (what `toon.apply all` does), emission is cleared and the hair meshes get the angel ring.
    class ToonCharacter
    {
    public:
        bool Spawn(ApplicationCore& app, float x, float y, float z);
        // Applies the toon materials once the async load is Ready. Call every frame.
        void Tick(ApplicationCore& app);

    private:
        void ApplyToonMaterials(ApplicationCore& app);

        StaticModel* m_model = nullptr;
        float m_position[3] = { 0.0f, 0.0f, 0.0f };
        bool m_materialsApplied = false;
        size_t m_meshCount = 0;
    };
}
