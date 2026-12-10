#pragma once

namespace SasamiEngine::inline Renderer::RHI
{
    class CommandList;
}

namespace SasamiEngine::inline Renderer
{
    // PIX GPU event markers. They live in Renderer rather than next to the CPU events in
    // Common/Profiling/Profiler.h because they take a CommandList, and Common must not depend on
    // the RHI.
    void BeginGpuEvent(RHI::CommandList* cmdList, const char* name);
    void EndGpuEvent(RHI::CommandList* cmdList);

    class ScopedGpuEvent
    {
    public:
        ScopedGpuEvent(RHI::CommandList* cmdList, const char* name)
            : m_cmdList(cmdList)
        {
            BeginGpuEvent(m_cmdList, name);
        }

        ~ScopedGpuEvent()
        {
            EndGpuEvent(m_cmdList);
        }

        ScopedGpuEvent(const ScopedGpuEvent&) = delete;
        ScopedGpuEvent& operator=(const ScopedGpuEvent&) = delete;

    private:
        RHI::CommandList* m_cmdList = nullptr;
    };
}
