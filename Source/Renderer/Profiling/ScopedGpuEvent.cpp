#include "Renderer/Profiling/ScopedGpuEvent.h"
#include "Renderer/RHI/GraphicsDevice.h"

#if defined(__has_include)
#if __has_include("pix3.h")
#define SASAMI_HAS_PIX3 1
#include "pix3.h"
#endif
#endif

#ifndef SASAMI_HAS_PIX3
#define SASAMI_HAS_PIX3 0
#endif

namespace SasamiEngine::inline Renderer
{
    void BeginGpuEvent(RHI::CommandList* cmdList, const char* name)
    {
        if (!cmdList || !cmdList->Get()) {
            return;
        }

#if SASAMI_HAS_PIX3
        PIXBeginEvent(cmdList->Get(), PIX_COLOR(80, 180, 255), "%s", (name && *name) ? name : "Unnamed");
#else
        (void)name;
#endif
    }

    void EndGpuEvent(RHI::CommandList* cmdList)
    {
        if (!cmdList || !cmdList->Get()) {
            return;
        }

#if SASAMI_HAS_PIX3
        PIXEndEvent(cmdList->Get());
#endif
    }
}
