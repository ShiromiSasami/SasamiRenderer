#pragma once

#include <string>

namespace SasamiEngine::inline Application::Diagnostics
{
    // RenderDoc in-app API (renderdoc_app.h, MIT) for GPU frame captures driven over the debug pipe.
    // SASAMI_RENDERDOC=<path to renderdoc.dll> loads the DLL before the graphics device exists, which is
    // what lets RenderDoc hook D3D12 / D3D11 / OpenGL (Vulkan also needs its layer registered:
    // `renderdoccmd vulkanlayer --register`). Source/NativeTools/Debug/fetch-renderdoc.ps1 puts a
    // portable RenderDoc in Build/keep/tools; run-wsl.ps1 -RenderDoc sets the variable.
    // The hooks are process-wide, so the state is too: these are free functions, not an object.

    // Loads RenderDoc when SASAMI_RENDERDOC is set; logs the result. Call once, before device creation.
    void LoadRenderDocFromEnvironment();
    // "loaded=<0|1> captures=<n> last=<path>" for the debug pipe.
    std::string RenderDocStatus();
    // Captures the next presented frame into <pathTemplate>_frame<N>.rdc (RenderDoc appends the
    // suffix). Returns "" on success or an error message.
    std::string RenderDocTriggerCapture(const std::string& pathTemplate);
}
