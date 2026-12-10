module;

#if defined(_WIN32)
#define NOMINMAX
#include <windows.h>
#include <TraceLoggingProvider.h>
#endif
#include <atomic>
#include <cstring>

module Sasami.Common;

// ETW TraceLogging is Windows only; elsewhere the events go to the CPU zone recorder alone.
#if defined(_WIN32)
#pragma comment(lib, "advapi32.lib")

TRACELOGGING_DEFINE_PROVIDER(
    g_sasamiProfilerProvider,
    "SasamiEngine",
    (0x7f4d1fb4, 0x2cb4, 0x4c78, 0x9b, 0x2f, 0x40, 0x5c, 0x2b, 0x6e, 0x6d, 0x51));
#endif

namespace SasamiEngine::inline Common::Profiler
{
#if !defined(_WIN32)
    void Initialize() {}
    void Shutdown() {}
    void BeginCpuEvent(const char* name) { RecordCpuZoneBegin(name); }
    void EndCpuEvent(const char* name) { RecordCpuZoneEnd(name); }
#else
    namespace
    {
        std::atomic_uint32_t g_registrationCount{ 0 };

        const char* SafeName(const char* name)
        {
            return (name && *name) ? name : "Unnamed";
        }
    }

    void Initialize()
    {
        const uint32_t oldCount = g_registrationCount.fetch_add(1, std::memory_order_acq_rel);
        if (oldCount == 0) {
            TraceLoggingRegister(g_sasamiProfilerProvider);
        }
    }

    void Shutdown()
    {
        const uint32_t oldCount = g_registrationCount.load(std::memory_order_acquire);
        if (oldCount == 0) {
            return;
        }

        if (g_registrationCount.fetch_sub(1, std::memory_order_acq_rel) == 1) {
            TraceLoggingUnregister(g_sasamiProfilerProvider);
        }
    }

    void BeginCpuEvent(const char* name)
    {
        TraceLoggingWrite(
            g_sasamiProfilerProvider,
            "CpuEventBegin",
            TraceLoggingString(SafeName(name), "Name"));
        RecordCpuZoneBegin(name);
    }

    void EndCpuEvent(const char* name)
    {
        TraceLoggingWrite(
            g_sasamiProfilerProvider,
            "CpuEventEnd",
            TraceLoggingString(SafeName(name), "Name"));
        RecordCpuZoneEnd(name);
    }
#endif
}
