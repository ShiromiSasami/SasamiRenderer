#pragma once

#include <cstdint>

namespace SasamiEngine::inline Renderer::RHI
{
    using RhiGpuAddress = uint64_t;

    enum class RhiBackendApi : uint32_t
    {
        Unknown,
        DirectX12,
        Vulkan,
        DirectX11,
        OpenGL,
        Metal,
    };

    enum class RhiFormat : uint32_t
    {
        Unknown,
        R8UNorm,
        R8G8B8A8UNorm,
        // Same 32bpp layout as R8G8B8A8UNorm; the difference is that the sampler decodes to
        // linear on read and encodes on write. Base-colour textures and the G-Buffer albedo
        // target use it so 8-bit storage keeps its precision in the darks. A fully typed
        // D3D12 resource cannot be viewed through a different format, so the resource itself
        // has to be created with this -- not created as UNorm and viewed as sRGB.
        R8G8B8A8UNormSrgb,
        B8G8R8A8UNorm,
        // HDR10 swap-chain back buffer. OpenGL has no mapping yet (falls back to RGBA8).
        R10G10B10A2UNorm,
        R16G16B16A16Float,
        // Layered VSM moments: two layers of (d, d^2), each warped into [0,1].
        R16G16B16A16UNorm,
        // Vertex COLOR (float4) of the 48-byte mesh Vertex; also a valid texture format.
        R32G32B32A32Float,
        R32G32B32Float,
        R32G32Float,
        R16Float,
        R16Typeless,
        R16UNorm,
        R32Float,
        R32UInt,
        // Skinned vertex JOINTS_ (4 x uint8 bone indices of the 68-byte skinned vertex).
        R8G8B8A8UInt,
        R32Typeless,
        D16UNorm,
        D32Float,
        D24UNormS8UInt,
        // Block-compressed (4x4 texel blocks; BC1/BC4 8 bytes per block, the rest 16). Only
        // sampled textures uploaded through CreateRhiTexture2DFromData accept them.
        BC1UNorm,
        BC1UNormSrgb,
        BC3UNorm,
        BC3UNormSrgb,
        BC4UNorm,
        BC5UNorm,
        BC7UNorm,
        BC7UNormSrgb,
    };

    // Bytes per 4x4 block of a BC format; 0 for every other format.
    inline uint32_t RhiBcBlockBytes(RhiFormat format)
    {
        switch (format) {
        case RhiFormat::BC1UNorm:
        case RhiFormat::BC1UNormSrgb:
        case RhiFormat::BC4UNorm: return 8;
        case RhiFormat::BC3UNorm:
        case RhiFormat::BC3UNormSrgb:
        case RhiFormat::BC5UNorm:
        case RhiFormat::BC7UNorm:
        case RhiFormat::BC7UNormSrgb: return 16;
        default: return 0;
        }
    }

    // Checks the arguments of IRhiDevice::CreateRhiTexture2DFromData the way the DX12 backend
    // does: R8G8B8A8UNorm[Srgb] or a BC format, 1..16 mips, a BC top mip that is a multiple of 4,
    // and every mip present with a row pitch of at least one row. Writes the row count of each
    // mip (texel rows, or 4x4 block rows for BC) to rowsOut[mip]. Returns false otherwise.
    inline bool RhiCheckTexture2DMipData(uint32_t width,
                                         uint32_t height,
                                         uint32_t mipLevels,
                                         const void* const* mipData,
                                         const uint32_t* rowPitchBytes,
                                         RhiFormat format,
                                         uint32_t* rowsOut)
    {
        const uint32_t blockBytes = RhiBcBlockBytes(format);
        const bool rgba8 = format == RhiFormat::R8G8B8A8UNorm || format == RhiFormat::R8G8B8A8UNormSrgb;
        if ((blockBytes == 0 && !rgba8) || width == 0 || height == 0 || mipLevels == 0 || mipLevels > 16 ||
            !mipData || !rowPitchBytes || !rowsOut) {
            return false;
        }
        if (blockBytes != 0 && ((width % 4) != 0 || (height % 4) != 0)) {
            return false;
        }
        for (uint32_t mip = 0; mip < mipLevels; ++mip) {
            const uint32_t mipWidth = (width >> mip) > 0 ? (width >> mip) : 1u;
            const uint32_t mipHeight = (height >> mip) > 0 ? (height >> mip) : 1u;
            const uint32_t columns = blockBytes != 0 ? (mipWidth + 3) / 4 : mipWidth;
            rowsOut[mip] = blockBytes != 0 ? (mipHeight + 3) / 4 : mipHeight;
            if (!mipData[mip] || rowPitchBytes[mip] < columns * (blockBytes != 0 ? blockBytes : 4u)) {
                return false;
            }
        }
        return true;
    }

    enum class RhiResourceState : uint32_t
    {
        Common,
        RenderTarget,
        DepthWrite,
        DepthRead,
        ShaderResource,
        UnorderedAccess,
        CopySource,
        CopyDest,
        Present,
        // Argument / count buffer read by DrawIndexedIndirect (D3D12 INDIRECT_ARGUMENT,
        // Vulkan DRAW_INDIRECT stage + INDIRECT_COMMAND_READ access). Appended last so the
        // numeric values of the older states do not move.
        IndirectArgument,
        // Vertex buffer read by the input assembler after a compute write (D3D12
        // VERTEX_AND_CONSTANT_BUFFER). Appended last like IndirectArgument.
        VertexBuffer,
        // Shader reads split by stage so the render graph can request the same states it used
        // to issue as raw D3D12 states (PIXEL_SHADER_RESOURCE / NON_PIXEL_SHADER_RESOURCE).
        // Passes still barrier between the two mid-frame, so ShaderResource (both) would not match.
        PixelShaderResource,
        NonPixelShaderResource,
        // Read-only depth that is also sampled (D3D12 DEPTH_READ | shader resource; Vulkan
        // DEPTH_STENCIL_READ_ONLY_OPTIMAL).
        DepthReadShaderResource,
    };

    enum class RhiResourceDimension : uint32_t
    {
        Buffer,
        Texture1D,
        Texture2D,
        Texture3D,
    };

    enum class RhiMemoryUsage : uint32_t
    {
        GpuOnly,
        CpuToGpu,
        GpuToCpu,
    };

    enum class RhiQueueType : uint32_t
    {
        Graphics,
        Compute,
        Copy,
        Present,
    };

    enum class RhiCommandListType : uint32_t
    {
        Graphics,
        Compute,
        Copy,
    };

    enum class RhiDescriptorHeapType : uint32_t
    {
        CbvSrvUav,
        Sampler,
        RenderTarget,
        DepthStencil,
    };

    enum class RhiTextureViewDimension : uint32_t
    {
        Texture1D,
        Texture1DArray,
        Texture2D,
        Texture2DArray,
        Texture3D,
        TextureCube,
        TextureCubeArray,
    };

    enum class RhiBufferViewType : uint32_t
    {
        Raw,
        Structured,
        Typed,
        Constant,
    };

    enum class RhiTextureUsageFlags : uint32_t
    {
        None = 0,
        ShaderResource = 1u << 0,
        RenderTarget = 1u << 1,
        DepthStencil = 1u << 2,
        UnorderedAccess = 1u << 3,
        CopySource = 1u << 4,
        CopyDest = 1u << 5,
        Present = 1u << 6,
    };

    inline RhiTextureUsageFlags operator|(RhiTextureUsageFlags lhs, RhiTextureUsageFlags rhs)
    {
        return static_cast<RhiTextureUsageFlags>(
            static_cast<uint32_t>(lhs) | static_cast<uint32_t>(rhs));
    }

    inline bool HasFlag(RhiTextureUsageFlags value, RhiTextureUsageFlags flag)
    {
        return (static_cast<uint32_t>(value) & static_cast<uint32_t>(flag)) != 0;
    }

    enum class RhiBufferUsageFlags : uint32_t
    {
        None = 0,
        Vertex = 1u << 0,
        Index = 1u << 1,
        Constant = 1u << 2,
        Structured = 1u << 3,
        ShaderResource = 1u << 4,
        UnorderedAccess = 1u << 5,
        CopySource = 1u << 6,
        CopyDest = 1u << 7,
        AccelerationStructure = 1u << 8,
    };

    inline RhiBufferUsageFlags operator|(RhiBufferUsageFlags lhs, RhiBufferUsageFlags rhs)
    {
        return static_cast<RhiBufferUsageFlags>(
            static_cast<uint32_t>(lhs) | static_cast<uint32_t>(rhs));
    }

    inline bool HasFlag(RhiBufferUsageFlags value, RhiBufferUsageFlags flag)
    {
        return (static_cast<uint32_t>(value) & static_cast<uint32_t>(flag)) != 0;
    }

    enum class RhiShaderStageFlags : uint32_t
    {
        None = 0,
        Vertex = 1u << 0,
        Hull = 1u << 1,
        Domain = 1u << 2,
        Geometry = 1u << 3,
        Pixel = 1u << 4,
        Compute = 1u << 5,
        RayGeneration = 1u << 6,
        AnyHit = 1u << 7,
        ClosestHit = 1u << 8,
        Miss = 1u << 9,
        Mesh = 1u << 10,
        Amplification = 1u << 11,
        AllGraphics = (1u << 0) | (1u << 1) | (1u << 2) | (1u << 3) | (1u << 4) | (1u << 10) | (1u << 11),
        All = 0xffffffffu,
    };

    inline RhiShaderStageFlags operator|(RhiShaderStageFlags lhs, RhiShaderStageFlags rhs)
    {
        return static_cast<RhiShaderStageFlags>(
            static_cast<uint32_t>(lhs) | static_cast<uint32_t>(rhs));
    }

    enum class RhiLoadOp : uint32_t
    {
        Load,
        Clear,
        DontCare,
    };

    enum class RhiStoreOp : uint32_t
    {
        Store,
        DontCare,
    };

    enum class RhiPrimitiveTopology : uint32_t
    {
        TriangleList,
        TriangleStrip,
        LineList,
        LineStrip,
        PointList,
        PatchList,
    };

    enum class RhiCullMode : uint32_t
    {
        None,
        Front,
        Back,
    };

    enum class RhiFillMode : uint32_t
    {
        Solid,
        Wireframe,
    };

    struct RhiHandle
    {
        uint64_t id = 0;
        bool IsValid() const { return id != 0; }
    };

    using RhiResourceHandle = RhiHandle;
    using RhiTextureHandle = RhiHandle;
    using RhiBufferHandle = RhiHandle;
    using RhiShaderHandle = RhiHandle;
    using RhiPipelineHandle = RhiHandle;
    using RhiPipelineLayoutHandle = RhiHandle;
    using RhiDescriptorSetHandle = RhiHandle;

    enum class RhiBindingType : uint32_t
    {
        ConstantBuffer,
        ShaderResource,
        UnorderedAccess,
        Sampler,
        RootConstants,
    };

    enum class RhiInputRate : uint32_t
    {
        PerVertex,
        PerInstance,
    };

    enum class RhiCompareOp : uint32_t
    {
        Never,
        Less,
        Equal,
        LessEqual,
        Greater,
        NotEqual,
        GreaterEqual,
        Always,
    };

    struct RhiCpuDescriptorHandle
    {
        uint64_t ptr = 0;
        bool IsValid() const { return ptr != 0; }
    };

    struct RhiGpuDescriptorHandle
    {
        uint64_t ptr = 0;
        bool IsValid() const { return ptr != 0; }
    };

    struct RhiDescriptorAllocation
    {
        RhiDescriptorHeapType type = RhiDescriptorHeapType::CbvSrvUav;
        RhiCpuDescriptorHandle cpu{};
        RhiGpuDescriptorHandle gpu{};
        uint32_t count = 0;
        uint32_t increment = 0;
        // Heap to pass to IRhiCommandEncoder::SetDescriptorHeap (DX12: id is the raw
        // ID3D12DescriptorHeap*). Left invalid on backends without descriptor heaps.
        RhiHandle heap{};
        bool IsValid() const { return count > 0 && cpu.IsValid(); }
    };

    struct RhiExtent3D
    {
        uint32_t width = 1;
        uint32_t height = 1;
        uint32_t depth = 1;
    };

    struct RhiViewport
    {
        float x = 0.0f;
        float y = 0.0f;
        float width = 0.0f;
        float height = 0.0f;
        float minDepth = 0.0f;
        float maxDepth = 1.0f;
    };

    struct RhiRect
    {
        int32_t left = 0;
        int32_t top = 0;
        int32_t right = 0;
        int32_t bottom = 0;
    };

    struct RhiClearColor
    {
        float r = 0.0f;
        float g = 0.0f;
        float b = 0.0f;
        float a = 1.0f;
    };

    struct RhiClearDepthStencil
    {
        float depth = 0.0f; // Reverse-Z: far plane clears to 0.0, near plane is 1.0
        uint32_t stencil = 0;
    };

    struct RhiTextureDesc
    {
        RhiResourceDimension dimension = RhiResourceDimension::Texture2D;
        RhiExtent3D extent{};
        uint32_t mipLevels = 1;
        uint32_t arrayLayers = 1;
        RhiFormat format = RhiFormat::Unknown;
        RhiTextureUsageFlags usage = RhiTextureUsageFlags::ShaderResource;
        RhiMemoryUsage memoryUsage = RhiMemoryUsage::GpuOnly;
        RhiResourceState initialState = RhiResourceState::Common;
        // Set when the texture will be viewed as a cube (RhiTextureViewDimension::TextureCube or
        // TextureCubeArray). Vulkan needs VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT at image-creation
        // time -- a cube view over an image created without it is invalid -- so the intent cannot
        // be inferred later from the view desc alone. Requires arrayLayers to be a multiple of 6.
        // D3D12/D3D11 derive the cube-ness from the view and ignore this.
        bool cubeCompatible = false;
    };

    struct RhiTextureViewDesc
    {
        RhiFormat format = RhiFormat::Unknown;
        RhiTextureViewDimension dimension = RhiTextureViewDimension::Texture2D;
        uint32_t baseMipLevel = 0;
        uint32_t mipLevelCount = 1;
        uint32_t baseArrayLayer = 0;
        uint32_t arrayLayerCount = 1;
    };

    struct RhiBufferViewDesc
    {
        RhiBufferViewType type = RhiBufferViewType::Structured;
        RhiFormat format = RhiFormat::Unknown;
        uint64_t offset = 0;
        uint64_t sizeInBytes = 0;
        uint32_t strideInBytes = 0;
    };

    struct RhiRenderTargetViewDesc
    {
        RhiFormat format = RhiFormat::Unknown;
        RhiTextureViewDimension dimension = RhiTextureViewDimension::Texture2D;
        uint32_t mipLevel = 0;
        uint32_t baseArrayLayer = 0;
        uint32_t arrayLayerCount = 1;
    };

    struct RhiDepthStencilViewDesc
    {
        RhiFormat format = RhiFormat::Unknown;
        RhiTextureViewDimension dimension = RhiTextureViewDimension::Texture2D;
        uint32_t mipLevel = 0;
        uint32_t baseArrayLayer = 0;
        uint32_t arrayLayerCount = 1;
        bool readOnlyDepth = false;
        bool readOnlyStencil = false;
    };

    struct RhiBufferDesc
    {
        uint64_t sizeInBytes = 0;
        uint32_t strideInBytes = 0;
        RhiBufferUsageFlags usage = RhiBufferUsageFlags::ShaderResource;
        RhiMemoryUsage memoryUsage = RhiMemoryUsage::GpuOnly;
        RhiResourceState initialState = RhiResourceState::Common;
    };

    struct RhiAttachmentDesc
    {
        RhiTextureHandle texture{};
        RhiFormat format = RhiFormat::Unknown;
        RhiResourceState initialState = RhiResourceState::Common;
        RhiResourceState finalState = RhiResourceState::Common;
        RhiLoadOp loadOp = RhiLoadOp::Load;
        RhiStoreOp storeOp = RhiStoreOp::Store;
        RhiClearColor clearColor{};
        RhiClearDepthStencil clearDepthStencil{};
    };

    struct RhiRenderPassDesc
    {
        const RhiAttachmentDesc* colorAttachments = nullptr;
        uint32_t colorAttachmentCount = 0;
        const RhiAttachmentDesc* depthStencilAttachment = nullptr;
    };

    struct RhiShaderModuleDesc
    {
        const void* bytecode = nullptr;
        uint64_t bytecodeSize = 0;
        const char* entryPoint = nullptr;
        RhiShaderStageFlags stage = RhiShaderStageFlags::None;
    };

    struct RhiBindingRangeDesc
    {
        RhiBindingType type = RhiBindingType::ShaderResource;
        RhiShaderStageFlags visibility = RhiShaderStageFlags::All;
        uint32_t baseRegister = 0;
        uint32_t registerSpace = 0;
        uint32_t descriptorCount = 1;
        bool inlineRootDescriptor = false;
        uint32_t rootConstantCount = 0;
        bool bufferResource = false;
    };

    struct RhiStaticSamplerDesc
    {
        RhiShaderStageFlags visibility = RhiShaderStageFlags::Pixel;
        uint32_t shaderRegister = 0;
        uint32_t registerSpace = 0;
        bool linearFilter = true;
        bool clamp = false;
        // With clamp: U still wraps (an equirect's longitude seam); V and W clamp.
        bool wrapU = false;
        // With linearFilter: anisotropic filtering up to this many samples (0 or 1 = off).
        // Vulkan falls back to plain linear when the device lacks samplerAnisotropy; OpenGL ignores it.
        uint32_t maxAnisotropy = 0;
        // Comparison sampler for SampleCmp (shadow PCF): linear min/mag, point mip, compared with compareOp.
        bool comparison = false;
        RhiCompareOp compareOp = RhiCompareOp::GreaterEqual;
        // Highest mip the sampler may read. 0 reads mip 0 only (the zero-initialised D3D12 static
        // sampler); RHI_SAMPLER_LOD_UNCLAMPED opens the whole chain. OpenGL always reads mip 0.
        float maxLod = 0.0f;
    };
    constexpr float RHI_SAMPLER_LOD_UNCLAMPED = 1000.0f; // VK_LOD_CLAMP_NONE

    struct RhiPipelineLayoutDesc
    {
        const RhiBindingRangeDesc* bindings = nullptr;
        uint32_t bindingCount = 0;
        const RhiStaticSamplerDesc* staticSamplers = nullptr;
        uint32_t staticSamplerCount = 0;
        bool allowInputAssembler = true;
    };

    struct RhiVertexAttributeDesc
    {
        const char* semantic = nullptr;
        uint32_t semanticIndex = 0;
        RhiFormat format = RhiFormat::Unknown;
        uint32_t binding = 0;
        uint32_t offset = 0;
    };

    struct RhiVertexBindingDesc
    {
        uint32_t binding = 0;
        uint32_t stride = 0;
        RhiInputRate inputRate = RhiInputRate::PerVertex;
    };

    struct RhiRasterStateDesc
    {
        RhiFillMode fillMode = RhiFillMode::Solid;
        RhiCullMode cullMode = RhiCullMode::Back;
        bool frontCounterClockwise = false;
        bool depthClipEnabled = true;
        // D3D-style rasterizer depth bias (constant in minimum-resolvable-depth units, clamp, slope).
        // Reverse-Z engines pass negative values to push casters away from the light.
        // OpenGL applies cullMode / frontCounterClockwise on bind (2026-11-01); fill mode, depth clip
        // and depth bias are still ignored there.
        int32_t depthBias = 0;
        float depthBiasClamp = 0.0f;
        float slopeScaledDepthBias = 0.0f;
    };

    struct RhiDepthStencilStateDesc
    {
        bool depthTestEnabled = true;
        bool depthWriteEnabled = true;
        bool stencilEnabled = false;
        // Reverse-Z: near=1.0, far=0.0, so a fragment passes when its depth is >= what's stored.
        RhiCompareOp depthCompare = RhiCompareOp::GreaterEqual;
    };

    enum class RhiBlendAlphaMode : uint32_t
    {
        Source,   // src (ONE / ZERO)
        KeepDest, // dst unchanged (ZERO / ONE)
        Over,     // src + dst * (1 - src alpha) (ONE / INV_SRC_ALPHA)
    };

    struct RhiBlendStateDesc
    {
        // Colour = src * SRC_ALPHA + dst * (1 - SRC_ALPHA); alpha = src.
        bool alphaBlendEnabled = false;
        // With alphaBlendEnabled: the shader outputs colour already multiplied by its alpha, so the
        // colour source factor is ONE (src + dst * (1 - SRC_ALPHA)). Lets emission exceed the coverage it
        // comes with, which the straight-alpha form cannot express.
        bool premultipliedAlpha = false;
        // With alphaBlendEnabled: colour = src + dst (ONE / ONE). Accumulates, e.g. a thickness target or
        // light added onto the image; overrides premultipliedAlpha. Alpha follows alphaMode.
        bool additive = false;
        // With alphaBlendEnabled: what lands in the target's alpha. DX12 / DX11 / Vulkan only;
        // the OpenGL RHI pipeline ignores the whole blend state for now.
        RhiBlendAlphaMode alphaMode = RhiBlendAlphaMode::Source;
        // With alphaBlendEnabled and not additive: colour = src + dst * SRC_ALPHA (ONE / SRC_ALPHA). The shader
        // writes in-scattered light in rgb and transmittance in a, so the target becomes scene * T + S.
        bool transmittance = false;
        // false masks every colour channel (a pass that only writes UAVs but draws into a bound target).
        // DX12 / DX11 / Vulkan only, like the rest of the blend state.
        bool colorWriteEnabled = true;
    };

    struct RhiGraphicsPipelineDesc
    {
        RhiPipelineLayoutHandle layout{};
        const RhiShaderHandle* shaderHandles = nullptr;
        uint32_t shaderHandleCount = 0;
        const RhiShaderModuleDesc* shaders = nullptr;
        uint32_t shaderCount = 0;
        const RhiVertexBindingDesc* vertexBindings = nullptr;
        uint32_t vertexBindingCount = 0;
        const RhiVertexAttributeDesc* vertexAttributes = nullptr;
        uint32_t vertexAttributeCount = 0;
        RhiPrimitiveTopology topology = RhiPrimitiveTopology::TriangleList;
        RhiRasterStateDesc raster{};
        RhiDepthStencilStateDesc depthStencil{};
        RhiBlendStateDesc blend{};
        const RhiFormat* colorFormats = nullptr;
        uint32_t colorFormatCount = 0;
        RhiFormat depthStencilFormat = RhiFormat::Unknown;
    };

    struct RhiComputePipelineDesc
    {
        RhiPipelineLayoutHandle layout{};
        RhiShaderModuleDesc shader{};
    };

    struct RhiBackendRayMarchFrameDesc
    {
        bool enabled = false;
        float invViewProjection[16] = {};
        float cameraPos[3] = {};
        float sceneTimeSec = 0.0f;
        float sunDir[3] = { 0.0f, -1.0f, 0.0f };
        float sunIntensity = 1.0f;
        float sunColor[3] = { 1.0f, 1.0f, 1.0f };
        float cloudCover = 0.35f;
        float renderWidth = 1.0f;
        float renderHeight = 1.0f;
        float fluidMode = 0.0f;
        float cloudDensity = 2.0f;
        float debugMode = 0.0f;
        // Half extents of the frustum at view depth 1, read from the camera projection
        // (Common::Math::PerspectiveTanHalfFov).
        float tanHalfFovX = 0.577350269f;
        float tanHalfFovY = 0.577350269f;
        float cameraRight[3] = { 1.0f, 0.0f, 0.0f };
        float cameraUp[3] = { 0.0f, 1.0f, 0.0f };
        bool explicitCameraBasis = false;
    };

    struct RhiBackendMeshDrawDesc
    {
        uint64_t vertexBufferHandle = 0;
        uint64_t indexBufferHandle = 0;
        uint32_t vertexCount = 0;
        uint32_t indexCount = 0;
        uint32_t vertexStride = 0;
        // Byte size of the index buffer. Backends only check indexed draws against it
        // (RhiIndexRangeFits); the bound range itself always starts at offset 0.
        uint32_t indexSizeInBytes = 0;
        bool index32Bit = true;
        bool transparent = false;
        uint64_t albedoSrv = 0;
        uint64_t occlusionSrv = 0;
        // Whether occlusionSrv's R channel may be read as ambient occlusion. The raster material
        // layout has a single texture slot, so when a model ships occlusion and metallic-roughness
        // as separate images the loader keeps metallic-roughness here and drops AO (see
        // MeshComponent.cpp), leaving this false. Without this flag a consumer cannot tell whether
        // .r is ambient occlusion or someone else's channel. Derived from the same material field
        // the D3D12 path gates on, MaterialConstants' extra[2][1] (occlusionStrength); D3D12 uses
        // it as a continuous scale, while the native paths can only treat it as on/off because
        // their push constants are already at Vulkan's guaranteed 128-byte minimum.
        bool occlusionSlotHasAo = false;
        float model[16] = {};
        float baseColor[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
        float emissive[3] = {};
        float roughness = 0.5f;
        float metallic = 0.0f;
    };

    struct RhiBackendSkinnedMeshDrawDesc
    {
        uint64_t vertexBufferHandle = 0;
        uint64_t indexBufferHandle = 0;
        uint32_t vertexCount = 0;
        uint32_t indexCount = 0;
        uint32_t vertexStride = 0;
        // Same as RhiBackendMeshDrawDesc::indexSizeInBytes.
        uint32_t indexSizeInBytes = 0;
        bool index32Bit = true;
        bool transparent = false;
        uint64_t albedoSrv = 0;
        uint64_t occlusionSrv = 0;
        // Whether occlusionSrv's R channel may be read as ambient occlusion. Unlike the static
        // path, the skinned loader (ModelLoaderSkinned.cpp) only ever populates occlusionSrv from
        // glTF's dedicated occlusionTexture slot and never substitutes metallic-roughness into it,
        // so the slot always holds real AO; this then only reflects the asset-authored
        // occlusionStrength, matching the static path's test.
        bool occlusionSlotHasAo = false;
        float model[16] = {};
        float baseColor[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
        float emissive[3] = {};
        float roughness = 0.5f;
        float metallic = 0.0f;
        // Points at Skeleton::kMaxBones * 16 floats (row-major 4x4 palette); owned by the caller
        // for the duration of the synchronous ExecuteBackendFrame call, same convention as `draws`.
        const float* boneMatrices = nullptr;
    };

    // True when indexCount indices of the given width fit in indexSizeInBytes. The backends
    // assert this before an indexed mesh draw, so a stale indexCount or a 16/32-bit mix-up shows
    // up in Debug instead of reading past the index buffer.
    inline bool RhiIndexRangeFits(uint32_t indexCount, bool index32Bit, uint32_t indexSizeInBytes)
    {
        return static_cast<uint64_t>(indexCount) * (index32Bit ? 4u : 2u) <= indexSizeInBytes;
    }

    // GTAO depth mip atlas (Shaders/Effects/AmbientOcclusion/SSAO/SSAO_DepthMips.sir): depth levels 1..4 of a
    // width x height target side by side in one R32F texture, so every backend writes them with one draw.
    // Level k is max(1, width >> k) x max(1, height >> k); the atlas is the sum of those widths x level 1's height.
    inline constexpr uint32_t GTAO_DEPTH_MIP_COUNT = 4u;
    inline void GetGtaoDepthMipAtlasSize(uint32_t width, uint32_t height, uint32_t& outWidth, uint32_t& outHeight)
    {
        outWidth = 0u;
        for (uint32_t level = 1u; level <= GTAO_DEPTH_MIP_COUNT; ++level) {
            outWidth += (width >> level) > 1u ? (width >> level) : 1u;
        }
        outHeight = (height >> 1u) > 1u ? (height >> 1u) : 1u;
    }

    struct RhiBackendMeshFrameDesc
    {
        bool enabled = false;
        const RhiBackendMeshDrawDesc* draws = nullptr;
        uint32_t drawCount = 0;
        const RhiBackendSkinnedMeshDrawDesc* skinnedDraws = nullptr;
        uint32_t skinnedDrawCount = 0;
        float viewProjection[16] = {};
        // Inverse of the above. The sky pass needs it to turn a screen position back into a
        // world-space ray; inverting on the GPU per pixel would be absurd, and the camera
        // already has it (RhiBackendRayMarchFrameDesc carries the same thing for the same reason).
        float invViewProjection[16] = {};
        float cameraPos[3] = {};
        float sunDir[3] = { 0.0f, -1.0f, 0.0f };
        float sunIntensity = 1.0f;
        // RenderSettings::exposure, applied before the native ACES tonemap (NativeTonemap.hlsli).
        float exposure = 1.3f;
        float sunColor[3] = { 1.0f, 1.0f, 1.0f };
        float renderWidth = 1.0f;
        float renderHeight = 1.0f;
        bool enableIbl = false;
        bool enableShadow = false;
        bool enableSsao = false;
        // Tonemap (NativeTonemap, exposure above) and gamma-encode in the mesh pixel shader. When
        // false the mesh shaders write saturated linear radiance. Read by DX11, Vulkan and OpenGL.
        bool enablePostProcess = false;
        // Rasterizer cull of the opaque static and skinned mesh draws (`render.cull gbuffer=back|front`), so the
        // front-face convention can be compared against D3D. Shadow, transparent static and other native draws stay
        // None; transparent skinned draws share the skinned pipeline and are culled too.
        RhiCullMode gbufferCull = RhiCullMode::None;

        // Opaque descriptor handle of the environment cubemap for the native sky/ambient path, or 0
        // when no HDR environment is loaded. Same convention as the per-draw albedo handle: the value
        // is produced by CreateRhiShaderResourceView and only the owning backend can interpret it.
        uint64_t environmentCubeSrv = 0;

        // Low-resolution counterpart of environmentCubeSrv used as diffuse ambient. Sampling the full
        // resolution cube along the normal would read like a mirror, not an irradiance term.
        uint64_t ambientCubeSrv = 0;

        // Directional-shadow parameters for the native path. DirectX 11 and Vulkan both consume
        // them (Vulkan since 2026-09-25); OpenGL still reads none of them, so it renders the
        // native path unshadowed.
        //
        // `lightViewProjection` follows this renderer's row-vector convention and reverse-Z depth
        // (near = 1.0, far = 0.0), same as `viewProjection` above. Build it with
        // Math::BuildDirectionalLightViewProjection rather than by hand.
        float lightViewProjection[16] = {};
        float shadowDepthBias = 0.0f;
        // World-space offset along the surface normal, scaled by `shadowTexelWorld` in the shader.
        float shadowNormalBias = 0.0f;
        // World size of one shadow-map texel. The normal bias is meaningless without it.
        float shadowTexelWorld = 0.0f;
        // 0 means "no shadow map this frame" -- the backend falls back to unshadowed lighting even
        // when enableShadow is set, so a failed shadow allocation degrades instead of going black.
        uint32_t shadowMapResolution = 0u;

        // SSAO tuning for the native path. These mirror the RenderSettings fields of the same
        // names that the DirectX 12 generator is fed through its SSAOCB; before they existed here
        // all three native backends duplicated the defaults as local constants, so moving the UI
        // sliders changed nothing outside DirectX 12. The defaults below are those same
        // RenderSettings defaults, so a description left untouched renders exactly as before.
        float    runtimeAoRadius = 0.5f;
        float    runtimeAoBias = 0.025f;
        float    runtimeAoIntensity = 2.5f;
        float    runtimeAoThickness = 0.15f;
        // 0 = 12 samples, 1 = 20, 2 = 32 (ResolveSampleCount in SSAO_PS.hlsl).
        uint32_t runtimeAoQuality = 1u;
        // runtimeAoMethod == GTAO or CORTAO: the SSAO pass runs GtaoVisibility (or, with runtimeAoCortao,
        // CortaoVisibility) instead of its kernel (u_ssaoStability2.y = 1 / 2). The depth-mip and bent-normal
        // switches below apply to both. The other methods still render SSAO on these backends
        // (20261205-ao-method-native-backends).
        bool     runtimeAoGtao = false;
        bool     runtimeAoCortao = false;
        // With runtimeAoGtao: far taps read the depth mip atlas (u_ssaoStability2.z, render.runtimeao.gtaomips).
        bool     runtimeAoGtaoDepthMips = true;
        // With runtimeAoGtao: the AO target also carries the bent normal in .gba and the mesh shaders look the
        // ambient up along it (u_ssaoStability2.w, render.runtimeao.bentnormal).
        bool     runtimeAoGtaoBentNormal = true;
        // Directional contact shadow (CS-2a; same constants as LightSystemShadow's contactShadowParams).
        // contactShadowBlur selects the bilateral-blurred mask over the raw march (render.contactshadow blur).
        bool     enableContactShadow = false;
        bool     contactShadowBlur = true;
        float    contactShadowLength = 0.75f;
        float    contactShadowThickness = 0.05f;
        uint32_t contactShadowSteps = 12u;
    };

    // Defined in RhiUIOverlay.h. Backends that render their whole frame internally call this back
    // between the scene and Present so the UI layer can draw on top; null means "no overlay".
    class IRhiFrameOverlay;

    // A back-buffer capture asked of a backend that owns its whole frame.
    //
    // The capture has to happen after the overlay and before Present: with a discard swap effect
    // the back buffer is undefined once presented, so there is nothing left to read afterwards.
    // The backend fills in the result fields before returning from ExecuteBackendFrame.
    struct RhiBackendCaptureRequest
    {
        const wchar_t* path = nullptr;
        bool completed = false;
        bool succeeded = false;
    };

    struct RhiBackendFrameDesc
    {
        RhiClearColor clearColor{};
        RhiBackendRayMarchFrameDesc rayMarch{};
        RhiBackendMeshFrameDesc mesh{};
        IRhiFrameOverlay* overlay = nullptr;
        RhiBackendCaptureRequest* capture = nullptr;
        bool present = true;
    };

    struct RhiResourceTransitionDesc
    {
        RhiResourceHandle resource{};
        RhiResourceState before = RhiResourceState::Common;
        RhiResourceState after = RhiResourceState::Common;
        uint32_t subresource = 0xffffffffu;
    };

    struct RhiDrawIndexedDesc
    {
        uint32_t indexCount = 0;
        uint32_t instanceCount = 1;
        uint32_t startIndex = 0;
        int32_t baseVertex = 0;
        uint32_t startInstance = 0;
    };

    // GPU-driven indexed draws. `argsBuffer` holds tightly packed records of five uint32
    // {indexCountPerInstance, instanceCount, startIndex, baseVertex(int), startInstance}, the
    // D3D12_DRAW_INDEXED_ARGUMENTS / VkDrawIndexedIndirectCommand layout (stride 20 bytes).
    // With a valid `countBuffer`, the GPU draws min(maxDrawCount, *count) records; otherwise
    // exactly maxDrawCount. Both buffers must be in RhiResourceState::IndirectArgument.
    struct RhiDrawIndexedIndirectDesc
    {
        RhiBufferHandle argsBuffer{};
        uint64_t argsOffsetInBytes = 0;
        uint32_t maxDrawCount = 1;
        RhiBufferHandle countBuffer{};
        uint64_t countOffsetInBytes = 0;
    };

    struct RhiDrawDesc
    {
        uint32_t vertexCount = 0;
        uint32_t instanceCount = 1;
        uint32_t startVertex = 0;
        uint32_t startInstance = 0;
    };

    struct RhiDispatchDesc
    {
        uint32_t groupCountX = 1;
        uint32_t groupCountY = 1;
        uint32_t groupCountZ = 1;
    };

    struct RhiBufferCopyDesc
    {
        RhiBufferHandle source{};
        RhiBufferHandle destination{};
        uint64_t sourceOffsetInBytes = 0;
        uint64_t destinationOffsetInBytes = 0;
        uint64_t sizeInBytes = 0;
    };

    using RhiDescriptorHeapHandle = RhiHandle;

    struct RhiVertexBufferView
    {
        RhiGpuAddress gpuAddress   = 0;
        uint32_t      strideInBytes = 0;
        uint32_t      sizeInBytes   = 0;
    };

    struct RhiIndexBufferView
    {
        RhiGpuAddress gpuAddress  = 0;
        uint32_t      sizeInBytes = 0;
        bool          is32Bit     = true;
    };

    struct RhiVertexBufferBinding
    {
        RhiBufferHandle buffer{};
        uint64_t        offsetInBytes = 0;
        uint32_t        strideInBytes = 0;
        uint32_t        sizeInBytes   = 0;
    };

    struct RhiIndexBufferBinding
    {
        RhiBufferHandle buffer{};
        uint64_t        offsetInBytes = 0;
        uint32_t        sizeInBytes   = 0;
        bool            is32Bit       = true;
    };

    // =========================================================================
    // Ray Tracing types
    // =========================================================================

    using RhiAccelerationStructureHandle = RhiHandle;
    using RhiRayTracingPipelineHandle    = RhiHandle;
    using RhiShaderBindingTableHandle    = RhiHandle;

    struct RhiRayTracingGeometryDesc
    {
        RhiGpuAddress vertexBufferAddress  = 0;   // GPU virtual address of vertex data
        RhiFormat     vertexFormat         = RhiFormat::R32G32B32Float;
        uint32_t      vertexCount          = 0;
        uint32_t      vertexStrideInBytes  = 0;
        RhiGpuAddress indexBufferAddress   = 0;   // GPU virtual address of index data (0 = no index buffer)
        uint32_t      indexCount           = 0;
        bool          index32Bit           = true;
        bool          opaque               = true;
    };

    struct RhiBlasDesc
    {
        const RhiRayTracingGeometryDesc* geometries    = nullptr;
        uint32_t                         geometryCount = 0;
        bool                             preferFastTrace = true;
    };

    struct RhiTlasInstanceDesc
    {
        RhiAccelerationStructureHandle blasHandle{};
        float    transform[12]  = {};  // 3×4 row-major affine transform
        uint32_t instanceID     = 0;
        uint32_t instanceMask   = 0xFF;
        uint32_t hitGroupIndex  = 0;
        bool     forceOpaque    = true;
    };

    struct RhiTlasDesc
    {
        const RhiTlasInstanceDesc* instances      = nullptr;
        uint32_t                   instanceCount  = 0;
        bool                       preferFastTrace = true;
    };

    struct RhiRayTracingShaderGroupDesc
    {
        enum class Type : uint32_t { General, TrianglesHit } type = Type::General;
        // General group: name of the shader export (raygen, miss, callable)
        const char* exportName       = nullptr;
        // TrianglesHit group: unique name for this hit group and the closest-hit shader import
        const char* hitGroupExport   = nullptr;
        const char* closestHitExport = nullptr;
    };

    struct RhiRayTracingPipelineDesc
    {
        // Pre-compiled shader library bytecode (DXIL lib_6_6 for DX12)
        const uint8_t* libraryBytecode              = nullptr;
        uint64_t       libraryBytecodeSizeInBytes   = 0;

        // Optional pre-compiled SPIR-V library bytecode (for Vulkan). When null the
        // DX12 backend uses libraryBytecode (DXIL); the Vulkan backend requires this.
        // DX12 ignores these fields, so setting them does not affect the DXIL path.
        const uint8_t* spirvBytecode                = nullptr;
        size_t         spirvBytecodeSizeInBytes     = 0;

        const RhiRayTracingShaderGroupDesc* shaderGroups     = nullptr;
        uint32_t                            shaderGroupCount = 0;

        uint32_t maxRecursionDepth     = 1;
        uint32_t maxPayloadSizeBytes   = 32;
        uint32_t maxAttributeSizeBytes = 32;
    };

    struct RhiShaderBindingTableDesc
    {
        RhiRayTracingPipelineHandle pipeline{};
        uint32_t        rayGenGroupIndex  = 0;
        const uint32_t* missGroupIndices  = nullptr;
        uint32_t        missGroupCount    = 0;
        const uint32_t* hitGroupIndices   = nullptr;
        uint32_t        hitGroupCount     = 0;
    };

    struct RhiDispatchRaysDesc
    {
        RhiShaderBindingTableHandle sbt{};
        uint32_t width  = 0;
        uint32_t height = 0;
        uint32_t depth  = 1;
    };

    // =========================================================================
    // Capabilities
    // =========================================================================

    struct RhiBackendCapabilities
    {
        RhiBackendApi api = RhiBackendApi::Unknown;
        bool supportsGraphicsQueue = true;
        bool supportsComputeQueue = false;
        bool supportsSwapChain = true;
        bool supportsNativeFrame = false;
        bool supportsFeatureRenderPasses = false;
        bool supportsD3D12CompatibilitySurface = false;
        bool supportsRhiResourceCreation = false;
        bool supportsRhiDescriptorCreation = false;
        bool supportsRhiPipelineCreation = false;
        bool supportsRhiCommandEncoding = false;
        bool supportsDynamicRenderPass = false;
        bool supportsHardwareRayTracing = false;
        bool supportsMeshShaders = false;
        bool supportsPipelineStateStream = false;
        bool supportsVulkanDynamicRendering = false;
        bool supportsRayQuery = false;
        bool supportsRayTracingPipeline = false;
        bool supportsDescriptorIndexing = false;
        bool supportsTimelineSemaphore = false;
        // Whether device-level resource creation (buffers/textures/views/allocators/fences)
        // may be called from worker threads. True for D3D12 (device is free-threaded per
        // Microsoft docs), D3D11 (ID3D11Device, not the immediate context) and Vulkan
        // (device-level creates with per-object external sync). False for OpenGL
        // (single context bound to one thread) -> use main-thread time slicing instead.
        bool supportsThreadedResourceCreation = false;
        // Whether shader/PSO creation may run on worker threads. Same backend rationale
        // as supportsThreadedResourceCreation; D3D12 PSO creation is officially
        // free-threaded.
        bool supportsThreadedPipelineCreation = false;
    };
}

namespace SasamiEngine::inline Renderer { using namespace RHI; }
