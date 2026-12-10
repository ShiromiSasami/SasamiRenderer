#pragma once

namespace SasamiEngine::inline Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;
}

namespace SasamiEngine::Sample::Crowd
{
    using SasamiEngine::Application::ApplicationCore;

    // "Particle Fox" tab: the ApplicationCore particle-character overlay (pchar.view), moved here
    // from ToonApp. The overlay itself stays in AppFramework, so pchar.* still works in every app.
    class ParticleCharacterPanel
    {
    public:
        void Draw(ApplicationCore& app);

    private:
        int m_count = 8000;
        float m_cycle = 0.0f;
    };
}
