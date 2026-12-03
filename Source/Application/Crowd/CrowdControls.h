#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace SasamiEngine::Application::Runtime { class ApplicationCore; }

namespace SasamiEngine::Application::Crowd
{
    enum class UpdateMode { Off, Cpu, Gpu };

    struct CullSettings
    {
        bool enabled;
        bool frustum;
        float lodDistance[2];
        int forceLod;
    };

    class CrowdControls
    {
    public:
        explicit CrowdControls(Runtime::ApplicationCore& app) : m_app(app) {}

        bool IsInitialized() const;
        uint32_t AgentCount() const;
        bool SpawnFoxes(uint32_t count, float halfExtent, uint32_t seed, float height, std::string& error);
        UpdateMode GetUpdateMode() const;
        bool SetUpdateMode(UpdateMode mode, std::string& error);
        CullSettings GetCullSettings() const;
        void SetCullSettings(const CullSettings& settings);
        std::optional<bool> GetCastShadows() const;
        void SetCastShadows(bool enabled);
        bool CanReadVisibleCounts() const;
        std::vector<uint32_t> ReadVisibleCounts(std::string& error);

    private:
        Runtime::ApplicationCore& m_app;
    };
}
