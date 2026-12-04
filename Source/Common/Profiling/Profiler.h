#pragma once
#ifndef SASAMI_COMMON_MODULE_INTERFACE
#error This header belongs to the Sasami.Common module; write "import Sasami.Common;" instead.
#endif

// GPU event markers take a CommandList, so they live in Renderer/Profiling/ScopedGpuEvent.h.
namespace SasamiEngine::Common::Profiler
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

// Lets the other layers name Common types unqualified. The directive sits on SasamiEngine rather
// than on a layer, so anything nested under it -- SasamiEngine::Renderer, SasamiEngine::Application -- finds these
// names by enclosing-namespace lookup.
//
// The SasamiRenderer -> SasamiEngine::<layer> namespace migration it was written for is finished; what
// is left is deciding whether the layers should qualify Common:: explicitly instead. That is not a
// mechanical change (roughly 76 files name these types unqualified), so the directive stays until then.
namespace SasamiEngine { using namespace Common; }
