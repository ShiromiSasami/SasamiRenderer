#pragma once

#include <dxgi1_4.h>

namespace SasamiEngine::Renderer::Diagnostics
{
    // Logs the adapter's name/VRAM budget and warns if another process is
    // hogging VRAM. Diagnostic only: failures never propagate to the caller.
    void LogAdapterDiagnostics(IDXGIAdapter1* adapter);

    // True once LogAdapterDiagnostics has seen a budget under half the adapter's dedicated
    // VRAM (the same condition as its warning). False before it ran and on non-DX12 backends,
    // which never call it.
    bool IsStartupVideoMemoryConstrained();
}

// Same reason as the Foundation headers: the directive sits on
// SasamiEngine so that anything nested under it finds these names by enclosing-namespace lookup.
namespace SasamiEngine { using namespace Renderer; }

namespace SasamiEngine::Renderer { using namespace Diagnostics; }
