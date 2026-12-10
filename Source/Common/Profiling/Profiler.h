#pragma once
#ifndef SASAMI_COMMON_MODULE_INTERFACE
#error This header belongs to the Sasami.Common module; write "import Sasami.Common;" instead.
#endif

// GPU event markers take a CommandList, so they live in Renderer/Profiling/ScopedGpuEvent.h.
namespace SasamiEngine::inline Common::Profiler
{
    void Initialize();
    void Shutdown();

    void BeginCpuEvent(const char* name);
    void EndCpuEvent(const char* name);

    class ScopedCpuEvent
    {
    public:
        explicit ScopedCpuEvent(const char* name)
            : m_name(name)
        {
            BeginCpuEvent(m_name);
        }

        ~ScopedCpuEvent()
        {
            EndCpuEvent(m_name);
        }

        ScopedCpuEvent(const ScopedCpuEvent&) = delete;
        ScopedCpuEvent& operator=(const ScopedCpuEvent&) = delete;

    private:
        const char* m_name = nullptr;
    };

}
