#pragma once

#include "Renderer/RHI/RhiDevice.h"

#include <string>

namespace SasamiEngine::inline Renderer::RHI
{
    // gpu.hang (Debug builds): submits Shaders/Debug/GpuHang_CS.hlsl once on the graphics queue and returns
    // without waiting. The kernel outlives the TDR limit, so the next Present reports device removal and
    // GpuDumpFile writes its [DumpFile] lines. DX12 only (the dump file is a D3D12 feature).
    // Returns "OK ..." or "ERR ...". The app cannot render after this; close it.
    std::string SubmitRhiGpuHang(IRhiDevice& device);
}
