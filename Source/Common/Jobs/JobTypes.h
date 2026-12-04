#pragma once
#ifndef SASAMI_COMMON_MODULE_INTERFACE
#error This header belongs to the Sasami.Common module; write "import Sasami.Common;" instead.
#endif

namespace SasamiEngine::Common::JobSystem
{
    class JobCounter;

    using JobFunction = void(*)(void* userdata);

    // Plain-old-data job descriptor. No heap allocation, no captures --
    // callers stash any needed state behind userdata (caller-owned storage
    // that must outlive the corresponding JobCounter::Wait()).
    struct Job
    {
        JobFunction function = nullptr;
        void* userdata = nullptr;
        JobCounter* counter = nullptr; // decremented on completion; may be null (fire-and-forget)
    };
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
