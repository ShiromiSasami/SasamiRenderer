#pragma once

#include "Renderer/RHI/RhiTypes.h"

#include <cstdint>
#include <string>
#include <vector>

// Loads one HLSL compute kernel in the form the current RHI backend's CreateRhiComputePipeline
// takes, so a compute job written once against the RHI runs on every backend:
//   DirectX12  DXIL (cs_6_0, cached .cso)
//   Vulkan     SPIR-V (cs_6_0 through DXC -spirv; Vulkan maps the layout's registers itself)
//   DirectX11  DXBC (cs_5_0 through FXC)
//   OpenGL     GLSL 430 text from <hlsl dir>/Generated/<stem>.<entry>.glsl, written ahead of time by
//              Source/NativeTools/Compile/ShaderGen/compute_glsl_gen.py (list the kernel in
//              Shaders/Compute/GlslKernels.txt and re-run the script after editing the HLSL)
//
// Rules for kernels that go through here (Docs/Notes/build-and-debug-tools.md, "RHI compute"):
// - Bind buffers through descriptor tables (SetComputeDescriptorTable), one binding range per
//   slot; inline root descriptors are DX12 only.
// - Pass parameters as a StructuredBuffer SRV, not a cbuffer (Vulkan buffer SRVs are storage buffers).
// - Structured elements use 4-byte scalars, uint4 or float4 only: float3 arrays lay out differently
//   in D3D and GL std430.
namespace SasamiEngine::inline Renderer::RHI
{
    // GL has one SSBO binding space for SRVs and UAVs, so buffer UAV uN binds at 16 + N and SRV tN
    // at N. compute_glsl_gen.py passes the same shift to DXC (-fvk-u-shift 16).
    inline constexpr uint32_t GLSL_UAV_BINDING_OFFSET = 16;

    // relPath is relative to Shaders/ (e.g. L"Compute/RhiComputeSelfTest_CS.hlsl").
    bool LoadRhiComputeShader(RhiBackendApi api,
                              const wchar_t* relPath,
                              const char* entry,
                              std::vector<uint8_t>& outCode,
                              std::string& outError);
}
