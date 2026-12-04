#pragma once
#ifndef SASAMI_COMMON_MODULE_INTERFACE
#error This header belongs to the Sasami.Common module; write "import Sasami.Common;" instead.
#endif

#include "Common/Jobs/JobTypes.h"

#include <cstdint>

namespace SasamiEngine::Common::JobSystem
{
    // workerCount == 0 selects std::max(1u, std::thread::hardware_concurrency() - 1).
    void Initialize(uint32_t workerCount = 0);
    void Shutdown();

    void Kick(JobFunction fn, void* userdata, JobCounter* counter = nullptr);
    void KickN(const Job* jobs, uint32_t count, JobCounter* counter = nullptr);
    void Wait(const JobCounter& counter);
    void KickAndWait(const Job* jobs, uint32_t count);

    uint32_t GetWorkerCount();

#if defined(_DEBUG)
    // Kicks and waits on a battery of self-checks covering fan-out/fan-in and
    // ParallelFor correctness; logs pass/fail via DebugLog. Call once after
    // Initialize(). Debug-only; compiled out entirely in release.
    void RunSelfTest();
#endif
}

// Lets the other layers name Common types unqualified. The directive sits on SasamiEngine rather
// than on a layer, so anything nested under it -- SasamiEngine::Renderer, SasamiEngine::Application -- finds these
// names by enclosing-namespace lookup.
//
// The SasamiRenderer -> SasamiEngine::<layer> namespace migration it was written for is finished; what
// is left is deciding whether the layers should qualify Common:: explicitly instead. That is not a
// mechanical change (roughly 76 files name these types unqualified), so the directive stays until then.
namespace SasamiEngine::Common { using namespace JobSystem; }
namespace SasamiEngine { using namespace Common; }
