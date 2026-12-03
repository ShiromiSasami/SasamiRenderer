#pragma once

#include "Renderer/GI/ReflectionProbeCubeFilter.h"
#include "Renderer/GI/ReflectionProbeSet.h"
#include "Renderer/RHI/GraphicsDevice.h"

#include <cstdint>
#include <functional>

namespace SasamiEngine::Renderer
{
    // Reflection probes RP-1/RP-2: GPU resources of the probe cubes and the capture sequence of one probe.
    //
    // A capture of cube-array slot `slot` renders six ordinary frames, one cube face each (the Renderer swaps in the face camera of
    // ReflectionProbeMath::BuildFaceCameraProxy and a faceSize^2 render size); after each recorded frame
    // CopyFace copies the frame's SceneColor (HDR, before tone mapping, R16G16B16A16_FLOAT, faceSize^2) into
    // face `CurrentFace()` mip 0 of the capture cube. After face 5, Finish builds the capture cube's mip chain
    // (box downsample) and GGX-prefilters it into layer `slot` of the prefilter cube array (PREFILTER_MIPS
    // mips, roughness mip / (PREFILTER_MIPS - 1), PREFILTER_SAMPLES samples), a TextureCubeArray of MAX_SLOTS
    // cubes that DeferredLighting_PS samples at t22. All slots share one face size.
    //
    // States: the capture cube rests in COPY_DEST while capturing and in NON_PIXEL_SHADER_RESOURCE after
    // Finish; the prefilter array rests in PIXEL | NON_PIXEL shader resource. Resources are (re)created by
    // Begin when the face size changes, which loses every slot's capture; Begin waits for the GPU only in
    // that case (the caller is between frames). DX12 only.
    class ReflectionProbeCapture
    {
    public:
        using SrvAllocFn = std::function<bool(UINT count, CpuDescriptorHandle&, GpuDescriptorHandle&)>;
        static constexpr UINT PREFILTER_MIPS = 6;
        static constexpr UINT PREFILTER_SAMPLES = 256;
        static constexpr UINT MAX_SLOTS = ReflectionProbeSet::MAX_PROBES;

        // Stores the device / allocator and creates the null TextureCubeArray SRV that PrefilterSrv() returns
        // before the first capture. Cheap: the filter PSOs and cubes are created by the first Begin.
        bool Initialize(IRHIDevice& device, SrvAllocFn srvAlloc, DescriptorHeap* srvHeap);
        bool IsInitialized() const { return m_device != nullptr; }

        // Starts a capture of `slot` (< MAX_SLOTS) at faceSize (power of two 16..512, else false).
        // Main thread, between frames.
        bool Begin(uint32_t slot, uint32_t faceSize);
        bool IsCapturing() const { return m_capturing; }
        uint32_t CurrentFace() const { return m_face; }   // valid while capturing
        uint32_t CurrentSlot() const { return m_slot; }
        uint32_t FaceSize() const { return m_faceSize; }  // 0 before the first capture

        // After a frame rendered with face CurrentFace(): copy sceneColor (in PIXEL | NON_PIXEL shader
        // resource state, left in it) into that face and advance. After the sixth face it records Finish
        // (mips + prefilter) on the same list and IsCapturing() turns false. Returns false on failure (the
        // capture is abandoned; the slot keeps its old contents).
        bool CopyFace(CommandList* cmdList, ID3D12Resource* sceneColor, UINT width, UINT height);
        // Abandons a running capture (e.g. the frame size went wrong).
        void Cancel() { m_capturing = false; }

        uint32_t CaptureCount() const { return m_captureCount; }
        // Descriptor table of one TextureCubeArray SRV: the prefilter array, or a null array before it exists.
        GpuDescriptorHandle PrefilterSrv() const { return m_prefilterCube.IsValid() ? m_prefilterSrv : m_nullCubeSrv; }
        uint32_t PrefilterMipCount() const { return PREFILTER_MIPS; }

    private:
        bool EnsureResources(UINT faceSize);
        void ReleaseResources();
        bool CreateDescriptors();
        void Finish(CommandList* cmdList);

        IRHIDevice* m_device = nullptr;
        SrvAllocFn m_srvAlloc;
        DescriptorHeap* m_srvHeap = nullptr;
        ReflectionProbeCubeFilter m_filter;

        UINT m_faceSize = 0;
        UINT m_captureMips = 0;                  // log2(faceSize) + 1
        Resource m_captureCube;                  // faceSize^2 x 6, m_captureMips mips, ALLOW_UNORDERED_ACCESS
        Resource m_prefilterCube;                // faceSize^2 x 6 MAX_SLOTS, PREFILTER_MIPS mips, ALLOW_UNORDERED_ACCESS
        GpuDescriptorHandle m_nullCubeSrv{};
        GpuDescriptorHandle m_prefilterSrv{};    // TextureCubeArray, all PREFILTER_MIPS mips
        GpuDescriptorHandle m_captureCubeTable{}; // 4 descriptors: null 2D x3, then the capture TextureCube (all mips)
        GpuDescriptorHandle m_captureMipSrv[10]{};  // Texture2DArray of capture mip m (6 slices), m < m_captureMips - 1
        GpuDescriptorHandle m_captureMipUav[10]{};  // RWTexture2DArray of capture mip m, 1 <= m < m_captureMips
        GpuDescriptorHandle m_prefilterMipUav[MAX_SLOTS][PREFILTER_MIPS]{};  // the slot's 6 faces of mip m
        // Descriptors are allocated once per face size from a linear allocator, so a size change leaks the
        // old ones (bounded by the number of distinct sizes requested).

        bool m_capturing = false;
        uint32_t m_slot = 0;
        uint32_t m_face = 0;
        uint32_t m_captureCount = 0;
    };
}

namespace SasamiEngine { using namespace Renderer; }
