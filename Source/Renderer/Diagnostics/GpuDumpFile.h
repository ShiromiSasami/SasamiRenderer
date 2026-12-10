#pragma once

#include <d3d12.h>
#include <string_view>

// DirectX Dump Files (Agility SDK 1.620+, https://microsoft.github.io/DirectX-Specs/d3d/D3D12GpuDumps.html).
// On a TDR the D3D12 runtime writes <exe>-<date>.dxdmp to %LOCALAPPDATA%\CrashDumps; PIX 2610.28+ opens it.
// Enable() registers callbacks that attach a text blob (last submitted frame, recent RenderGraph passes, last
// debug command) and copy the finished file to Build\tmp\dxdump\ (next to the exe outside the repo layout).
// The Note* functions are cheap and backend-agnostic; on an older runtime / unsupported OS they only fill buffers.
// DX12-only (debt per the multi-backend policy): Vulkan / DX11 / GL fill the same buffers but nothing reads them.
// Only real GPU timeouts produce a dump; software device removal does not (as of 1.620).
namespace SasamiEngine::inline Renderer::Diagnostics::GpuDumpFile
{
    // Call once after the D3D12 device is created. Logs one "[DumpFile]" line either way; never fails.
    void Enable(ID3D12Device* device);

    void NoteFrameSubmitted();
    void NotePass(const char* name);
    void NoteDebugCommand(std::string_view line);

    // Call when Present reports device removal. Logs the device error code and, the first time on a hang /
    // reset with dumps enabled, waits up to a few seconds for the dump copy so its path lands in the log.
    void OnDeviceRemoved(HRESULT removedReason);
}
