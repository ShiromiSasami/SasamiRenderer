// Dx11GraphicsDeviceResource.cpp
// RHI resource creation, pipeline state, command encoding.
#include "Renderer/Backends/DirectX11/Dx11GraphicsDevice.h"

#if RHI_DIRECTX11

import Sasami.Common;

#include <algorithm>
#include <cstring>
#include <utility>


namespace SasamiEngine::inline Renderer::Backends::DirectX11
{
    namespace
    {
        DXGI_FORMAT ToDx11Format(RhiFormat format)
        {
            switch (format) {
            case RhiFormat::R8UNorm: return DXGI_FORMAT_R8_UNORM;
            case RhiFormat::R8G8B8A8UNorm: return DXGI_FORMAT_R8G8B8A8_UNORM;
            case RhiFormat::R8G8B8A8UNormSrgb: return DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
            case RhiFormat::B8G8R8A8UNorm: return DXGI_FORMAT_B8G8R8A8_UNORM;
            case RhiFormat::R10G10B10A2UNorm: return DXGI_FORMAT_R10G10B10A2_UNORM;
            case RhiFormat::R16G16B16A16Float: return DXGI_FORMAT_R16G16B16A16_FLOAT;
            case RhiFormat::R32G32B32A32Float: return DXGI_FORMAT_R32G32B32A32_FLOAT;
            case RhiFormat::R32G32B32Float: return DXGI_FORMAT_R32G32B32_FLOAT;
            case RhiFormat::R16G16B16A16UNorm: return DXGI_FORMAT_R16G16B16A16_UNORM;
            case RhiFormat::R32G32Float: return DXGI_FORMAT_R32G32_FLOAT;
            case RhiFormat::R16Float: return DXGI_FORMAT_R16_FLOAT;
            case RhiFormat::R16Typeless: return DXGI_FORMAT_R16_TYPELESS;
            case RhiFormat::R16UNorm: return DXGI_FORMAT_R16_UNORM;
            case RhiFormat::R32Float: return DXGI_FORMAT_R32_FLOAT;
            case RhiFormat::R32UInt: return DXGI_FORMAT_R32_UINT;
            case RhiFormat::R8G8B8A8UInt: return DXGI_FORMAT_R8G8B8A8_UINT;
            case RhiFormat::R32Typeless: return DXGI_FORMAT_R32_TYPELESS;
            case RhiFormat::D16UNorm: return DXGI_FORMAT_D16_UNORM;
            case RhiFormat::D32Float: return DXGI_FORMAT_D32_FLOAT;
            case RhiFormat::D24UNormS8UInt: return DXGI_FORMAT_D24_UNORM_S8_UINT;
            case RhiFormat::BC1UNorm: return DXGI_FORMAT_BC1_UNORM;
            case RhiFormat::BC1UNormSrgb: return DXGI_FORMAT_BC1_UNORM_SRGB;
            case RhiFormat::BC3UNorm: return DXGI_FORMAT_BC3_UNORM;
            case RhiFormat::BC3UNormSrgb: return DXGI_FORMAT_BC3_UNORM_SRGB;
            case RhiFormat::BC4UNorm: return DXGI_FORMAT_BC4_UNORM;
            case RhiFormat::BC5UNorm: return DXGI_FORMAT_BC5_UNORM;
            case RhiFormat::BC7UNorm: return DXGI_FORMAT_BC7_UNORM;
            case RhiFormat::BC7UNormSrgb: return DXGI_FORMAT_BC7_UNORM_SRGB;
            default: return DXGI_FORMAT_UNKNOWN;
            }
        }

        UINT ToDx11TextureBindFlags(RhiTextureUsageFlags usage)
        {
            UINT flags = 0;
            if (HasFlag(usage, RhiTextureUsageFlags::ShaderResource)) {
                flags |= D3D11_BIND_SHADER_RESOURCE;
            }
            if (HasFlag(usage, RhiTextureUsageFlags::RenderTarget)) {
                flags |= D3D11_BIND_RENDER_TARGET;
            }
            if (HasFlag(usage, RhiTextureUsageFlags::DepthStencil)) {
                flags |= D3D11_BIND_DEPTH_STENCIL;
            }
            if (HasFlag(usage, RhiTextureUsageFlags::UnorderedAccess)) {
                flags |= D3D11_BIND_UNORDERED_ACCESS;
            }
            return flags;
        }

        UINT ToDx11BufferBindFlags(RhiBufferUsageFlags usage)
        {
            UINT flags = 0;
            if (HasFlag(usage, RhiBufferUsageFlags::Vertex)) {
                flags |= D3D11_BIND_VERTEX_BUFFER;
            }
            if (HasFlag(usage, RhiBufferUsageFlags::Index)) {
                flags |= D3D11_BIND_INDEX_BUFFER;
            }
            if (HasFlag(usage, RhiBufferUsageFlags::Constant)) {
                flags |= D3D11_BIND_CONSTANT_BUFFER;
            }
            if (HasFlag(usage, RhiBufferUsageFlags::ShaderResource) ||
                HasFlag(usage, RhiBufferUsageFlags::Structured)) {
                flags |= D3D11_BIND_SHADER_RESOURCE;
            }
            if (HasFlag(usage, RhiBufferUsageFlags::UnorderedAccess)) {
                flags |= D3D11_BIND_UNORDERED_ACCESS;
            }
            return flags;
        }

        D3D11_SRV_DIMENSION ToDx11SrvDimension(RhiTextureViewDimension dimension)
        {
            switch (dimension) {
            case RhiTextureViewDimension::Texture2DArray: return D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
            case RhiTextureViewDimension::TextureCube: return D3D11_SRV_DIMENSION_TEXTURECUBE;
            case RhiTextureViewDimension::Texture3D: return D3D11_SRV_DIMENSION_TEXTURE3D;
            case RhiTextureViewDimension::Texture2D:
            default: return D3D11_SRV_DIMENSION_TEXTURE2D;
            }
        }

        D3D11_COMPARISON_FUNC ToDx11CompareOp(RhiCompareOp op)
        {
            switch (op) {
            case RhiCompareOp::Never: return D3D11_COMPARISON_NEVER;
            case RhiCompareOp::Less: return D3D11_COMPARISON_LESS;
            case RhiCompareOp::Equal: return D3D11_COMPARISON_EQUAL;
            case RhiCompareOp::LessEqual: return D3D11_COMPARISON_LESS_EQUAL;
            case RhiCompareOp::Greater: return D3D11_COMPARISON_GREATER;
            case RhiCompareOp::NotEqual: return D3D11_COMPARISON_NOT_EQUAL;
            case RhiCompareOp::GreaterEqual: return D3D11_COMPARISON_GREATER_EQUAL;
            case RhiCompareOp::Always:
            default: return D3D11_COMPARISON_ALWAYS;
            }
        }

        D3D11_CULL_MODE ToDx11CullMode(RhiCullMode mode)
        {
            switch (mode) {
            case RhiCullMode::None: return D3D11_CULL_NONE;
            case RhiCullMode::Front: return D3D11_CULL_FRONT;
            case RhiCullMode::Back:
            default: return D3D11_CULL_BACK;
            }
        }

        D3D11_FILL_MODE ToDx11FillMode(RhiFillMode mode)
        {
            return mode == RhiFillMode::Wireframe ? D3D11_FILL_WIREFRAME : D3D11_FILL_SOLID;
        }

        D3D11_PRIMITIVE_TOPOLOGY ToDx11Topology(RhiPrimitiveTopology topology)
        {
            switch (topology) {
            case RhiPrimitiveTopology::TriangleStrip: return D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP;
            case RhiPrimitiveTopology::LineList: return D3D11_PRIMITIVE_TOPOLOGY_LINELIST;
            case RhiPrimitiveTopology::LineStrip: return D3D11_PRIMITIVE_TOPOLOGY_LINESTRIP;
            case RhiPrimitiveTopology::PointList: return D3D11_PRIMITIVE_TOPOLOGY_POINTLIST;
            case RhiPrimitiveTopology::PatchList: return D3D11_PRIMITIVE_TOPOLOGY_1_CONTROL_POINT_PATCHLIST;
            case RhiPrimitiveTopology::TriangleList:
            default: return D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
            }
        }
    }

    RhiTextureHandle Dx11GraphicsDevice::CreateRhiTexture2DFromRgba8(uint32_t width,
                                                                     uint32_t height,
                                                                     const void* pixels,
                                                                     uint32_t rowPitchBytes,
                                                                     RhiFormat format)
    {
        if (!m_device || width == 0 || height == 0 || !pixels || rowPitchBytes < width * 4u) {
            return {};
        }
        if (format != RhiFormat::R8G8B8A8UNorm && format != RhiFormat::R8G8B8A8UNormSrgb) {
            DebugLog("Dx11GraphicsDevice::CreateRhiTexture2DFromRgba8: unsupported format, only R8G8B8A8UNorm/Srgb are accepted.\n");
            return {};
        }

        D3D11_TEXTURE2D_DESC textureDesc{};
        textureDesc.Width = width;
        textureDesc.Height = height;
        textureDesc.MipLevels = 1;
        textureDesc.ArraySize = 1;
        textureDesc.Format = ToDx11Format(format);
        textureDesc.SampleDesc.Count = 1;
        textureDesc.Usage = D3D11_USAGE_DEFAULT;
        textureDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

        D3D11_SUBRESOURCE_DATA initData{};
        initData.pSysMem = pixels;
        initData.SysMemPitch = rowPitchBytes;

        Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
        if (FAILED(m_device->CreateTexture2D(&textureDesc, &initData, texture.GetAddressOf()))) {
            DebugLog("Dx11GraphicsDevice::CreateRhiTexture2DFromRgba8: CreateTexture2D failed.\n");
            return {};
        }

        Microsoft::WRL::ComPtr<ID3D11Resource> resource;
        if (FAILED(texture.As(&resource))) {
            return {};
        }

        const uint64_t id = m_nextRhiResourceHandle++;
        m_rhiResources.emplace(id, resource);
        return RhiTextureHandle{ id };
    }

    RhiTextureHandle Dx11GraphicsDevice::CreateRhiTexture2DFromData(uint32_t width,
                                                                    uint32_t height,
                                                                    uint32_t mipLevels,
                                                                    const void* const* mipData,
                                                                    const uint32_t* rowPitchBytes,
                                                                    RhiFormat format)
    {
        uint32_t rows[16] = {};
        if (!m_device ||
            !RhiCheckTexture2DMipData(width, height, mipLevels, mipData, rowPitchBytes, format, rows)) {
            DebugLog("Dx11GraphicsDevice::CreateRhiTexture2DFromData: invalid arguments or unsupported format.\n");
            return {};
        }

        D3D11_TEXTURE2D_DESC textureDesc{};
        textureDesc.Width = width;
        textureDesc.Height = height;
        textureDesc.MipLevels = mipLevels;
        textureDesc.ArraySize = 1;
        textureDesc.Format = ToDx11Format(format);
        textureDesc.SampleDesc.Count = 1;
        textureDesc.Usage = D3D11_USAGE_DEFAULT;
        textureDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

        D3D11_SUBRESOURCE_DATA initData[16]{};
        for (uint32_t mip = 0; mip < mipLevels; ++mip) {
            initData[mip].pSysMem = mipData[mip];
            initData[mip].SysMemPitch = rowPitchBytes[mip];
            initData[mip].SysMemSlicePitch = rowPitchBytes[mip] * rows[mip];
        }

        Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
        if (FAILED(m_device->CreateTexture2D(&textureDesc, initData, texture.GetAddressOf()))) {
            DebugLog("Dx11GraphicsDevice::CreateRhiTexture2DFromData: CreateTexture2D failed.\n");
            return {};
        }

        Microsoft::WRL::ComPtr<ID3D11Resource> resource;
        if (FAILED(texture.As(&resource))) {
            return {};
        }

        const uint64_t id = m_nextRhiResourceHandle++;
        m_rhiResources.emplace(id, resource);
        return RhiTextureHandle{ id };
    }

    RhiTextureHandle Dx11GraphicsDevice::CreateRhiTextureCubeFromFaces(uint32_t faceSize,
                                                                       const void* const faces[6],
                                                                       uint32_t rowPitchBytes,
                                                                       RhiFormat format)
    {
        if (format != RhiFormat::R8G8B8A8UNorm && format != RhiFormat::R8G8B8A8UNormSrgb &&
            format != RhiFormat::R16G16B16A16Float) {
            DebugLog("Dx11GraphicsDevice::CreateRhiTextureCubeFromFaces: unsupported format, only "
                     "R8G8B8A8UNorm, R8G8B8A8UNormSrgb and R16G16B16A16Float are accepted.\n");
            return {};
        }
        // R16G16B16A16Float is twice as wide per texel as the 8-bit formats; a hardcoded 4 here
        // would silently accept an under-sized HDR row pitch and corrupt the upload.
        const uint32_t faceBytesPerPixel = format == RhiFormat::R16G16B16A16Float ? 8u : 4u;
        if (!m_device || faceSize == 0 || !faces || rowPitchBytes < faceSize * faceBytesPerPixel) {
            return {};
        }
        for (uint32_t face = 0; face < 6u; ++face) {
            if (!faces[face]) {
                return {};
            }
        }

        D3D11_TEXTURE2D_DESC textureDesc{};
        textureDesc.Width = faceSize;
        textureDesc.Height = faceSize;
        textureDesc.MipLevels = 1;
        textureDesc.ArraySize = 6;
        textureDesc.Format = ToDx11Format(format);
        textureDesc.SampleDesc.Count = 1;
        textureDesc.Usage = D3D11_USAGE_DEFAULT;
        textureDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        textureDesc.MiscFlags = D3D11_RESOURCE_MISC_TEXTURECUBE;

        // Face order matches the +X, -X, +Y, -Y, +Z, -Z convention documented on
        // IRhiDevice::CreateRhiTextureCubeFromFaces, which is also D3D's native array-slice order.
        D3D11_SUBRESOURCE_DATA initData[6]{};
        for (uint32_t face = 0; face < 6u; ++face) {
            initData[face].pSysMem = faces[face];
            initData[face].SysMemPitch = rowPitchBytes;
        }

        Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
        if (FAILED(m_device->CreateTexture2D(&textureDesc, initData, texture.GetAddressOf()))) {
            DebugLog("Dx11GraphicsDevice::CreateRhiTextureCubeFromFaces: CreateTexture2D failed.\n");
            return {};
        }

        Microsoft::WRL::ComPtr<ID3D11Resource> resource;
        if (FAILED(texture.As(&resource))) {
            return {};
        }

        const uint64_t id = m_nextRhiResourceHandle++;
        m_rhiResources.emplace(id, resource);
        return RhiTextureHandle{ id };
    }

    RhiTextureHandle Dx11GraphicsDevice::CreateRhiTexture3DFromData(uint32_t width,
                                                                    uint32_t height,
                                                                    uint32_t depth,
                                                                    const void* texels,
                                                                    uint32_t rowPitchBytes,
                                                                    uint32_t slicePitchBytes,
                                                                    RhiFormat format)
    {
        const uint32_t texelBytes = format == RhiFormat::R32Float ? 4u : (format == RhiFormat::R16Float ? 2u : 0u);
        if (texelBytes == 0) {
            DebugLog("Dx11GraphicsDevice::CreateRhiTexture3DFromData: unsupported format, only R32Float/R16Float are accepted.\n");
            return {};
        }
        if (!m_device || width == 0 || height == 0 || depth == 0 || !texels || rowPitchBytes < width * texelBytes ||
            static_cast<uint64_t>(slicePitchBytes) < static_cast<uint64_t>(rowPitchBytes) * height) {
            return {};
        }

        D3D11_TEXTURE3D_DESC textureDesc{};
        textureDesc.Width = width;
        textureDesc.Height = height;
        textureDesc.Depth = depth;
        textureDesc.MipLevels = 1;
        textureDesc.Format = ToDx11Format(format);
        textureDesc.Usage = D3D11_USAGE_DEFAULT;
        textureDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

        D3D11_SUBRESOURCE_DATA initData{};
        initData.pSysMem = texels;
        initData.SysMemPitch = rowPitchBytes;
        initData.SysMemSlicePitch = slicePitchBytes;

        Microsoft::WRL::ComPtr<ID3D11Texture3D> texture;
        if (FAILED(m_device->CreateTexture3D(&textureDesc, &initData, texture.GetAddressOf()))) {
            DebugLog("Dx11GraphicsDevice::CreateRhiTexture3DFromData: CreateTexture3D failed.\n");
            return {};
        }

        Microsoft::WRL::ComPtr<ID3D11Resource> resource;
        if (FAILED(texture.As(&resource))) {
            return {};
        }

        const uint64_t id = m_nextRhiResourceHandle++;
        m_rhiResources.emplace(id, resource);
        return RhiTextureHandle{ id };
    }

    RhiTextureHandle Dx11GraphicsDevice::CreateRhiTexture(const RhiTextureDesc& desc)
    {
        if (!m_device || desc.extent.width == 0 || desc.extent.height == 0) {
            return {};
        }
        if (desc.dimension != RhiResourceDimension::Texture2D) {
            return {};
        }

        D3D11_TEXTURE2D_DESC textureDesc{};
        textureDesc.Width = desc.extent.width;
        textureDesc.Height = desc.extent.height;
        textureDesc.MipLevels = desc.mipLevels;
        textureDesc.ArraySize = desc.arrayLayers;
        textureDesc.Format = ToDx11Format(desc.format);
        textureDesc.SampleDesc.Count = 1;
        textureDesc.Usage = desc.memoryUsage == RhiMemoryUsage::CpuToGpu ? D3D11_USAGE_DYNAMIC : D3D11_USAGE_DEFAULT;
        textureDesc.BindFlags = ToDx11TextureBindFlags(desc.usage);
        textureDesc.CPUAccessFlags = desc.memoryUsage == RhiMemoryUsage::CpuToGpu ? D3D11_CPU_ACCESS_WRITE : 0;

        Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
        if (FAILED(m_device->CreateTexture2D(&textureDesc, nullptr, texture.GetAddressOf()))) {
            return {};
        }

        Microsoft::WRL::ComPtr<ID3D11Resource> resource;
        if (FAILED(texture.As(&resource))) {
            return {};
        }
        const uint64_t id = m_nextRhiResourceHandle++;
        m_rhiResources.emplace(id, resource);
        return RhiTextureHandle{ id };
    }

    RhiBufferHandle Dx11GraphicsDevice::CreateRhiBuffer(const RhiBufferDesc& desc, const void* initialData)
    {
        if (!m_device || desc.sizeInBytes == 0 ||
            (initialData && desc.memoryUsage == RhiMemoryUsage::GpuToCpu)) {
            return {};
        }

        D3D11_BUFFER_DESC bufferDesc{};
        bufferDesc.ByteWidth = static_cast<UINT>(desc.sizeInBytes);
        if (desc.memoryUsage == RhiMemoryUsage::CpuToGpu) {
            bufferDesc.Usage = D3D11_USAGE_DYNAMIC;
            bufferDesc.BindFlags = ToDx11BufferBindFlags(desc.usage);
            bufferDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        } else if (desc.memoryUsage == RhiMemoryUsage::GpuToCpu) {
            bufferDesc.Usage = D3D11_USAGE_STAGING;
            bufferDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        } else {
            bufferDesc.Usage = D3D11_USAGE_DEFAULT;
            bufferDesc.BindFlags = ToDx11BufferBindFlags(desc.usage);
        }
        if (desc.memoryUsage != RhiMemoryUsage::GpuToCpu &&
            HasFlag(desc.usage, RhiBufferUsageFlags::Structured)) {
            bufferDesc.MiscFlags |= D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
            bufferDesc.StructureByteStride = desc.strideInBytes;
        } else if (desc.memoryUsage != RhiMemoryUsage::GpuToCpu &&
                   (HasFlag(desc.usage, RhiBufferUsageFlags::ShaderResource) ||
                    HasFlag(desc.usage, RhiBufferUsageFlags::UnorderedAccess))) {
            bufferDesc.MiscFlags |= D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
        }

        D3D11_SUBRESOURCE_DATA data{};
        data.pSysMem = initialData;

        Microsoft::WRL::ComPtr<ID3D11Buffer> buffer;
        if (FAILED(m_device->CreateBuffer(&bufferDesc, initialData ? &data : nullptr, buffer.GetAddressOf()))) {
            return {};
        }

        Microsoft::WRL::ComPtr<ID3D11Resource> resource;
        if (FAILED(buffer.As(&resource))) {
            return {};
        }
        const uint64_t id = m_nextRhiResourceHandle++;
        m_rhiResources.emplace(id, resource);
        return RhiBufferHandle{ id };
    }

    bool Dx11GraphicsDevice::UpdateRhiBuffer(RhiBufferHandle bufferHandle,
                                             uint64_t offsetInBytes,
                                             const void* data,
                                             uint64_t sizeInBytes)
    {
        const auto resourceIt = m_rhiResources.find(bufferHandle.id);
        if (resourceIt == m_rhiResources.end() || !m_context || !data || sizeInBytes == 0) {
            return false;
        }

        Microsoft::WRL::ComPtr<ID3D11Buffer> buffer;
        if (FAILED(resourceIt->second.As(&buffer))) {
            return false;
        }

        D3D11_BUFFER_DESC desc{};
        buffer->GetDesc(&desc);
        if (offsetInBytes >= desc.ByteWidth || sizeInBytes > desc.ByteWidth - offsetInBytes) {
            return false;
        }

        if (desc.Usage == D3D11_USAGE_DYNAMIC) {
            D3D11_MAPPED_SUBRESOURCE mapped{};
            if (FAILED(m_context->Map(buffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)) || !mapped.pData) {
                return false;
            }
            std::memcpy(static_cast<uint8_t*>(mapped.pData) + offsetInBytes,
                        data,
                        static_cast<size_t>(sizeInBytes));
            m_context->Unmap(buffer.Get(), 0);
            return true;
        }
        if (desc.Usage == D3D11_USAGE_STAGING) {
            return false;
        }

        D3D11_BOX box{};
        box.left = static_cast<UINT>(offsetInBytes);
        box.right = static_cast<UINT>(offsetInBytes + sizeInBytes);
        box.top = 0;
        box.bottom = 1;
        box.front = 0;
        box.back = 1;
        m_context->UpdateSubresource(buffer.Get(), 0, &box, data, 0, 0);
        return true;
    }

    bool Dx11GraphicsDevice::ReadRhiBuffer(RhiBufferHandle bufferHandle,
                                           uint64_t offsetInBytes,
                                           void* data,
                                           uint64_t sizeInBytes)
    {
        const auto resourceIt = m_rhiResources.find(bufferHandle.id);
        if (resourceIt == m_rhiResources.end() || !m_context || !data || sizeInBytes == 0) {
            return false;
        }

        Microsoft::WRL::ComPtr<ID3D11Buffer> buffer;
        if (FAILED(resourceIt->second.As(&buffer))) {
            return false;
        }
        D3D11_BUFFER_DESC desc{};
        buffer->GetDesc(&desc);
        if (desc.Usage != D3D11_USAGE_STAGING ||
            (desc.CPUAccessFlags & D3D11_CPU_ACCESS_READ) == 0 ||
            offsetInBytes >= desc.ByteWidth || sizeInBytes > desc.ByteWidth - offsetInBytes) {
            return false;
        }

        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(m_context->Map(buffer.Get(), 0, D3D11_MAP_READ, 0, &mapped)) || !mapped.pData) {
            return false;
        }
        std::memcpy(data,
                    static_cast<const uint8_t*>(mapped.pData) + offsetInBytes,
                    static_cast<size_t>(sizeInBytes));
        m_context->Unmap(buffer.Get(), 0);
        return true;
    }

    bool Dx11GraphicsDevice::DestroyRhiResource(RhiResourceHandle resource)
    {
        if (!resource.IsValid() || m_rhiResources.find(resource.id) == m_rhiResources.end()) {
            return false;
        }

        for (auto it = m_rhiViewResources.begin(); it != m_rhiViewResources.end();) {
            if (it->second == resource.id) {
                m_rhiSrvs.erase(it->first);
                m_rhiUavs.erase(it->first);
                m_rhiRtvs.erase(it->first);
                m_rhiDsvs.erase(it->first);
                it = m_rhiViewResources.erase(it);
            } else {
                ++it;
            }
        }
        m_rhiResources.erase(resource.id);
        return true;
    }

    RhiShaderHandle Dx11GraphicsDevice::CreateRhiShaderModule(const RhiShaderModuleDesc& desc)
    {
        if (!desc.bytecode || desc.bytecodeSize == 0) {
            return {};
        }

        RhiShaderModule shader{};
        shader.stage = desc.stage;
        shader.bytecode.resize(static_cast<size_t>(desc.bytecodeSize));
        std::memcpy(shader.bytecode.data(), desc.bytecode, static_cast<size_t>(desc.bytecodeSize));

        const uint64_t id = m_nextRhiShaderHandle++;
        m_rhiShaders.emplace(id, std::move(shader));
        return RhiShaderHandle{ id };
    }

    RhiPipelineLayoutHandle Dx11GraphicsDevice::CreateRhiPipelineLayout(const RhiPipelineLayoutDesc& desc)
    {
        if (!m_device || (desc.staticSamplerCount > 0 && !desc.staticSamplers)) return {};
        RhiPipelineLayoutState layout{};
        layout.bindingCount = desc.bindingCount;
        if (desc.bindings) {
            for (uint32_t i = 0; i < desc.bindingCount; ++i) {
                layout.bindingRegisters.push_back(desc.bindings[i].baseRegister);
            }
        }
        layout.staticSamplers.reserve(desc.staticSamplerCount);
        for (uint32_t i = 0; i < desc.staticSamplerCount; ++i) {
            const auto& source = desc.staticSamplers[i];
            if (source.registerSpace != 0 || source.shaderRegister >= D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT) return {};
            D3D11_SAMPLER_DESC samplerDesc{};
            samplerDesc.Filter = source.linearFilter ? D3D11_FILTER_MIN_MAG_MIP_LINEAR : D3D11_FILTER_MIN_MAG_MIP_POINT;
            samplerDesc.AddressV = source.clamp ? D3D11_TEXTURE_ADDRESS_CLAMP : D3D11_TEXTURE_ADDRESS_WRAP;
            samplerDesc.AddressW = samplerDesc.AddressV;
            samplerDesc.AddressU = source.wrapU ? D3D11_TEXTURE_ADDRESS_WRAP : samplerDesc.AddressV;
            if (source.comparison) {
                samplerDesc.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
                samplerDesc.ComparisonFunc = ToDx11CompareOp(source.compareOp);
            } else if (source.linearFilter && source.maxAnisotropy > 1) {
                samplerDesc.Filter = D3D11_FILTER_ANISOTROPIC;
                samplerDesc.MaxAnisotropy = (std::min)(source.maxAnisotropy, 16u);
            }
            samplerDesc.MaxLOD = source.maxLod;
            RhiPipelineLayoutState::StaticSampler sampler{};
            sampler.visibility = source.visibility;
            sampler.shaderRegister = source.shaderRegister;
            if (FAILED(m_device->CreateSamplerState(&samplerDesc, sampler.state.GetAddressOf()))) return {};
            layout.staticSamplers.push_back(std::move(sampler));
        }
        const uint64_t id = m_nextRhiPipelineLayoutHandle++;
        m_rhiPipelineLayouts.emplace(id, std::move(layout));
        return RhiPipelineLayoutHandle{ id };
    }

    RhiPipelineHandle Dx11GraphicsDevice::CreateRhiGraphicsPipeline(const RhiGraphicsPipelineDesc& desc)
    {
        if (!m_device || !desc.layout.IsValid() || m_rhiPipelineLayouts.find(desc.layout.id) == m_rhiPipelineLayouts.end()) {
            return {};
        }

        RhiPipelineStateObjects pipeline{};
        pipeline.topology = ToDx11Topology(desc.topology);

        const uint8_t* vertexShaderBytecode = nullptr;
        size_t vertexShaderBytecodeSize = 0;

        auto applyShader = [&](RhiShaderStageFlags stage, const void* data, uint64_t size) -> bool {
            if (!data || size == 0) {
                return true;
            }
            switch (stage) {
            case RhiShaderStageFlags::Vertex:
                vertexShaderBytecode = static_cast<const uint8_t*>(data);
                vertexShaderBytecodeSize = static_cast<size_t>(size);
                return SUCCEEDED(m_device->CreateVertexShader(data, static_cast<SIZE_T>(size), nullptr, pipeline.vertexShader.GetAddressOf()));
            case RhiShaderStageFlags::Pixel:
                return SUCCEEDED(m_device->CreatePixelShader(data, static_cast<SIZE_T>(size), nullptr, pipeline.pixelShader.GetAddressOf()));
            case RhiShaderStageFlags::Geometry:
                return SUCCEEDED(m_device->CreateGeometryShader(data, static_cast<SIZE_T>(size), nullptr, pipeline.geometryShader.GetAddressOf()));
            case RhiShaderStageFlags::Hull:
                return SUCCEEDED(m_device->CreateHullShader(data, static_cast<SIZE_T>(size), nullptr, pipeline.hullShader.GetAddressOf()));
            case RhiShaderStageFlags::Domain:
                return SUCCEEDED(m_device->CreateDomainShader(data, static_cast<SIZE_T>(size), nullptr, pipeline.domainShader.GetAddressOf()));
            default:
                return true;
            }
        };

        if (desc.shaderHandles) {
            for (uint32_t i = 0; i < desc.shaderHandleCount; ++i) {
                const auto shaderIt = m_rhiShaders.find(desc.shaderHandles[i].id);
                if (shaderIt != m_rhiShaders.end() &&
                    !applyShader(shaderIt->second.stage, shaderIt->second.bytecode.data(), shaderIt->second.bytecode.size())) {
                    return {};
                }
            }
        }
        if (desc.shaders) {
            for (uint32_t i = 0; i < desc.shaderCount; ++i) {
                const RhiShaderModuleDesc& shader = desc.shaders[i];
                if (!applyShader(shader.stage, shader.bytecode, shader.bytecodeSize)) {
                    return {};
                }
            }
        }

        std::vector<D3D11_INPUT_ELEMENT_DESC> inputElements(desc.vertexAttributeCount);
        for (uint32_t i = 0; i < desc.vertexAttributeCount; ++i) {
            const RhiVertexAttributeDesc& src = desc.vertexAttributes[i];
            D3D11_INPUT_ELEMENT_DESC& dst = inputElements[i];
            dst.SemanticName = src.semantic;
            dst.SemanticIndex = src.semanticIndex;
            dst.Format = ToDx11Format(src.format);
            dst.InputSlot = src.binding;
            dst.AlignedByteOffset = src.offset;
            dst.InputSlotClass = D3D11_INPUT_PER_VERTEX_DATA;
            dst.InstanceDataStepRate = 0;
            for (uint32_t bindingIndex = 0; bindingIndex < desc.vertexBindingCount; ++bindingIndex) {
                if (desc.vertexBindings[bindingIndex].binding == src.binding &&
                    desc.vertexBindings[bindingIndex].inputRate == RhiInputRate::PerInstance) {
                    dst.InputSlotClass = D3D11_INPUT_PER_INSTANCE_DATA;
                    dst.InstanceDataStepRate = 1;
                    break;
                }
            }
        }
        if (!inputElements.empty() && (!vertexShaderBytecode || vertexShaderBytecodeSize == 0 ||
            FAILED(m_device->CreateInputLayout(inputElements.data(),
                                               static_cast<UINT>(inputElements.size()),
                                               vertexShaderBytecode,
                                               vertexShaderBytecodeSize,
                                               pipeline.inputLayout.GetAddressOf())))) {
            return {};
        }

        D3D11_RASTERIZER_DESC raster{};
        raster.FillMode = ToDx11FillMode(desc.raster.fillMode);
        raster.CullMode = ToDx11CullMode(desc.raster.cullMode);
        raster.FrontCounterClockwise = desc.raster.frontCounterClockwise;
        raster.DepthClipEnable = desc.raster.depthClipEnabled;
        raster.DepthBias = desc.raster.depthBias;
        raster.DepthBiasClamp = desc.raster.depthBiasClamp;
        raster.SlopeScaledDepthBias = desc.raster.slopeScaledDepthBias;
        if (FAILED(m_device->CreateRasterizerState(&raster, pipeline.rasterizerState.GetAddressOf()))) {
            return {};
        }

        D3D11_DEPTH_STENCIL_DESC depth{};
        depth.DepthEnable = desc.depthStencil.depthTestEnabled;
        depth.DepthWriteMask = desc.depthStencil.depthWriteEnabled ? D3D11_DEPTH_WRITE_MASK_ALL : D3D11_DEPTH_WRITE_MASK_ZERO;
        depth.DepthFunc = ToDx11CompareOp(desc.depthStencil.depthCompare);
        depth.StencilEnable = desc.depthStencil.stencilEnabled;
        if (FAILED(m_device->CreateDepthStencilState(&depth, pipeline.depthStencilState.GetAddressOf()))) {
            return {};
        }

        D3D11_BLEND_DESC blend{};
        blend.RenderTarget[0].RenderTargetWriteMask = desc.blend.colorWriteEnabled ? D3D11_COLOR_WRITE_ENABLE_ALL : 0;
        if (desc.blend.alphaBlendEnabled) {
            blend.RenderTarget[0].BlendEnable = TRUE;
            blend.RenderTarget[0].SrcBlend = desc.blend.premultipliedAlpha ? D3D11_BLEND_ONE : D3D11_BLEND_SRC_ALPHA;
            blend.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
            blend.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
            blend.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
            blend.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
            blend.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
            if (desc.blend.alphaMode == RhiBlendAlphaMode::KeepDest) {
                blend.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO;
                blend.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
            } else if (desc.blend.alphaMode == RhiBlendAlphaMode::Over) {
                blend.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
            }
            if (desc.blend.transmittance) {
                blend.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
                blend.RenderTarget[0].DestBlend = D3D11_BLEND_SRC_ALPHA;
            }
            if (desc.blend.additive) {
                blend.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
                blend.RenderTarget[0].DestBlend = D3D11_BLEND_ONE;
            }
        }
        if (FAILED(m_device->CreateBlendState(&blend, pipeline.blendState.GetAddressOf()))) {
            return {};
        }

        const uint64_t id = m_nextRhiPipelineHandle++;
        m_rhiPipelines.emplace(id, std::move(pipeline));
        return RhiPipelineHandle{ id };
    }

    RhiPipelineHandle Dx11GraphicsDevice::CreateRhiComputePipeline(const RhiComputePipelineDesc& desc)
    {
        if (!m_device || !desc.shader.bytecode || desc.shader.bytecodeSize == 0) {
            return {};
        }

        RhiPipelineStateObjects pipeline{};
        if (FAILED(m_device->CreateComputeShader(desc.shader.bytecode,
                                                 static_cast<SIZE_T>(desc.shader.bytecodeSize),
                                                 nullptr,
                                                 pipeline.computeShader.GetAddressOf()))) {
            return {};
        }
        const uint64_t id = m_nextRhiPipelineHandle++;
        m_rhiPipelines.emplace(id, std::move(pipeline));
        return RhiPipelineHandle{ id };
    }

    RhiDescriptorAllocation Dx11GraphicsDevice::AllocateRhiDescriptors(RhiDescriptorHeapType type,
                                                                      uint32_t count,
                                                                      bool shaderVisible)
    {
        (void)shaderVisible;
        if (count == 0) {
            return {};
        }
        const uint64_t base = m_nextRhiDescriptorHandle;
        m_nextRhiDescriptorHandle += count;

        RhiDescriptorAllocation allocation{};
        allocation.type = type;
        allocation.cpu.ptr = base;
        allocation.gpu.ptr = base;
        allocation.count = count;
        allocation.increment = 1;
        return allocation;
    }

    bool Dx11GraphicsDevice::CreateRhiShaderResourceView(RhiResourceHandle resourceHandle,
                                                         const RhiTextureViewDesc& desc,
                                                         RhiCpuDescriptorHandle destination)
    {
        const auto resourceIt = m_rhiResources.find(resourceHandle.id);
        if (resourceIt == m_rhiResources.end() || !destination.IsValid()) {
            return false;
        }

        D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
        srvDesc.Format = ToDx11Format(desc.format);
        srvDesc.ViewDimension = ToDx11SrvDimension(desc.dimension);
        if (srvDesc.ViewDimension == D3D11_SRV_DIMENSION_TEXTURE2DARRAY) {
            srvDesc.Texture2DArray.MostDetailedMip = desc.baseMipLevel;
            srvDesc.Texture2DArray.MipLevels = desc.mipLevelCount;
            srvDesc.Texture2DArray.FirstArraySlice = desc.baseArrayLayer;
            srvDesc.Texture2DArray.ArraySize = desc.arrayLayerCount;
        } else if (srvDesc.ViewDimension == D3D11_SRV_DIMENSION_TEXTURECUBE) {
            srvDesc.TextureCube.MostDetailedMip = desc.baseMipLevel;
            srvDesc.TextureCube.MipLevels = desc.mipLevelCount;
        } else if (srvDesc.ViewDimension == D3D11_SRV_DIMENSION_TEXTURE3D) {
            srvDesc.Texture3D.MostDetailedMip = desc.baseMipLevel;
            srvDesc.Texture3D.MipLevels = desc.mipLevelCount;
        } else {
            srvDesc.Texture2D.MostDetailedMip = desc.baseMipLevel;
            srvDesc.Texture2D.MipLevels = desc.mipLevelCount;
        }

        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view;
        if (FAILED(m_device->CreateShaderResourceView(resourceIt->second.Get(), &srvDesc, view.GetAddressOf()))) {
            return false;
        }
        m_rhiSrvs[destination.ptr] = view;
        m_rhiViewResources[destination.ptr] = resourceHandle.id;
        return true;
    }

    bool Dx11GraphicsDevice::CreateRhiBufferShaderResourceView(RhiBufferHandle bufferHandle,
                                                               const RhiBufferViewDesc& desc,
                                                               RhiCpuDescriptorHandle destination)
    {
        const auto resourceIt = m_rhiResources.find(bufferHandle.id);
        if (resourceIt == m_rhiResources.end() || !destination.IsValid() ||
            desc.type == RhiBufferViewType::Raw || desc.type == RhiBufferViewType::Constant) {
            return false;
        }

        Microsoft::WRL::ComPtr<ID3D11Buffer> buffer;
        if (FAILED(resourceIt->second.As(&buffer))) {
            return false;
        }

        D3D11_BUFFER_DESC bufferDesc{};
        buffer->GetDesc(&bufferDesc);
        const uint64_t viewSize = desc.sizeInBytes == 0
            ? static_cast<uint64_t>(bufferDesc.ByteWidth) -
                std::min<uint64_t>(desc.offset, bufferDesc.ByteWidth)
            : desc.sizeInBytes;
        const uint32_t elementSize = desc.strideInBytes;
        if (elementSize == 0 || desc.offset >= bufferDesc.ByteWidth ||
            viewSize == 0 || viewSize > static_cast<uint64_t>(bufferDesc.ByteWidth) - desc.offset ||
            (desc.offset % elementSize) != 0 || (viewSize % elementSize) != 0) {
            return false;
        }

        D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
        srvDesc.Format = desc.type == RhiBufferViewType::Structured
            ? DXGI_FORMAT_UNKNOWN
            : ToDx11Format(desc.format);
        srvDesc.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
        srvDesc.Buffer.FirstElement = static_cast<UINT>(desc.offset / elementSize);
        srvDesc.Buffer.NumElements = static_cast<UINT>(viewSize / elementSize);

        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view;
        if (FAILED(m_device->CreateShaderResourceView(resourceIt->second.Get(), &srvDesc, view.GetAddressOf()))) {
            return false;
        }
        m_rhiSrvs[destination.ptr] = view;
        m_rhiViewResources[destination.ptr] = bufferHandle.id;
        return true;
    }

    bool Dx11GraphicsDevice::CreateRhiUnorderedAccessView(RhiTextureHandle texture,
                                                          const RhiTextureViewDesc& desc,
                                                          RhiCpuDescriptorHandle destination)
    {
        const auto it = m_rhiResources.find(texture.id);
        if (it == m_rhiResources.end() || !destination.IsValid()) return false;
        D3D11_UNORDERED_ACCESS_VIEW_DESC uavDesc{};
        uavDesc.Format = ToDx11Format(desc.format);
        if (desc.dimension == RhiTextureViewDimension::Texture2DArray) {
            uavDesc.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2DARRAY;
            uavDesc.Texture2DArray.MipSlice = desc.baseMipLevel;
            uavDesc.Texture2DArray.FirstArraySlice = desc.baseArrayLayer;
            uavDesc.Texture2DArray.ArraySize = desc.arrayLayerCount;
        } else if (desc.dimension == RhiTextureViewDimension::Texture2D) {
            uavDesc.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2D;
            uavDesc.Texture2D.MipSlice = desc.baseMipLevel;
        } else return false;
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> view;
        if (FAILED(m_device->CreateUnorderedAccessView(it->second.Get(), &uavDesc, view.GetAddressOf()))) return false;
        m_rhiUavs[destination.ptr] = view;
        m_rhiViewResources[destination.ptr] = texture.id;
        return true;
    }

    bool Dx11GraphicsDevice::CreateRhiBufferUnorderedAccessView(RhiBufferHandle bufferHandle,
                                                                const RhiBufferViewDesc& desc,
                                                                RhiCpuDescriptorHandle destination)
    {
        const auto it = m_rhiResources.find(bufferHandle.id);
        if (it == m_rhiResources.end() || !destination.IsValid() || desc.type == RhiBufferViewType::Constant) return false;
        Microsoft::WRL::ComPtr<ID3D11Buffer> buffer;
        if (FAILED(it->second.As(&buffer))) return false;
        D3D11_BUFFER_DESC bufferDesc{}; buffer->GetDesc(&bufferDesc);
        uint32_t elementSize = desc.type == RhiBufferViewType::Raw ? 4u : desc.strideInBytes;
        const uint64_t viewSize = desc.sizeInBytes == 0 && desc.offset < bufferDesc.ByteWidth ? bufferDesc.ByteWidth - desc.offset : desc.sizeInBytes;
        if (!elementSize || desc.offset >= bufferDesc.ByteWidth || !viewSize || viewSize > bufferDesc.ByteWidth - desc.offset || desc.offset % elementSize || viewSize % elementSize) return false;
        D3D11_UNORDERED_ACCESS_VIEW_DESC uavDesc{};
        uavDesc.Format = desc.type == RhiBufferViewType::Raw ? DXGI_FORMAT_R32_TYPELESS :
            (desc.type == RhiBufferViewType::Structured ? DXGI_FORMAT_UNKNOWN : ToDx11Format(desc.format));
        uavDesc.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
        uavDesc.Buffer.FirstElement = static_cast<UINT>(desc.offset / elementSize);
        uavDesc.Buffer.NumElements = static_cast<UINT>(viewSize / elementSize);
        if (desc.type == RhiBufferViewType::Raw) uavDesc.Buffer.Flags = D3D11_BUFFER_UAV_FLAG_RAW;
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> view;
        if (FAILED(m_device->CreateUnorderedAccessView(buffer.Get(), &uavDesc, view.GetAddressOf()))) return false;
        m_rhiUavs[destination.ptr] = view;
        m_rhiViewResources[destination.ptr] = bufferHandle.id;
        return true;
    }

    bool Dx11GraphicsDevice::CreateRhiRenderTargetView(RhiTextureHandle texture,
                                                       const RhiRenderTargetViewDesc& desc,
                                                       RhiCpuDescriptorHandle destination)
    {
        const auto resourceIt = m_rhiResources.find(texture.id);
        if (resourceIt == m_rhiResources.end() || !destination.IsValid()) {
            return false;
        }

        D3D11_RENDER_TARGET_VIEW_DESC rtvDesc{};
        rtvDesc.Format = ToDx11Format(desc.format);
        rtvDesc.ViewDimension = desc.dimension == RhiTextureViewDimension::Texture2DArray
            ? D3D11_RTV_DIMENSION_TEXTURE2DARRAY
            : D3D11_RTV_DIMENSION_TEXTURE2D;
        if (rtvDesc.ViewDimension == D3D11_RTV_DIMENSION_TEXTURE2DARRAY) {
            rtvDesc.Texture2DArray.MipSlice = desc.mipLevel;
            rtvDesc.Texture2DArray.FirstArraySlice = desc.baseArrayLayer;
            rtvDesc.Texture2DArray.ArraySize = desc.arrayLayerCount;
        } else {
            rtvDesc.Texture2D.MipSlice = desc.mipLevel;
        }

        Microsoft::WRL::ComPtr<ID3D11RenderTargetView> view;
        if (FAILED(m_device->CreateRenderTargetView(resourceIt->second.Get(), &rtvDesc, view.GetAddressOf()))) {
            return false;
        }
        m_rhiRtvs[destination.ptr] = view;
        m_rhiViewResources[destination.ptr] = texture.id;
        return true;
    }

    bool Dx11GraphicsDevice::CreateRhiDepthStencilView(RhiTextureHandle texture,
                                                       const RhiDepthStencilViewDesc& desc,
                                                       RhiCpuDescriptorHandle destination)
    {
        const auto resourceIt = m_rhiResources.find(texture.id);
        if (resourceIt == m_rhiResources.end() || !destination.IsValid()) {
            return false;
        }

        D3D11_DEPTH_STENCIL_VIEW_DESC dsvDesc{};
        dsvDesc.Format = ToDx11Format(desc.format);
        dsvDesc.ViewDimension = desc.dimension == RhiTextureViewDimension::Texture2DArray
            ? D3D11_DSV_DIMENSION_TEXTURE2DARRAY
            : D3D11_DSV_DIMENSION_TEXTURE2D;
        if (dsvDesc.ViewDimension == D3D11_DSV_DIMENSION_TEXTURE2DARRAY) {
            dsvDesc.Texture2DArray.MipSlice = desc.mipLevel;
            dsvDesc.Texture2DArray.FirstArraySlice = desc.baseArrayLayer;
            dsvDesc.Texture2DArray.ArraySize = desc.arrayLayerCount;
        } else {
            dsvDesc.Texture2D.MipSlice = desc.mipLevel;
        }
        if (desc.readOnlyDepth) {
            dsvDesc.Flags |= D3D11_DSV_READ_ONLY_DEPTH;
        }
        if (desc.readOnlyStencil) {
            dsvDesc.Flags |= D3D11_DSV_READ_ONLY_STENCIL;
        }

        Microsoft::WRL::ComPtr<ID3D11DepthStencilView> view;
        if (FAILED(m_device->CreateDepthStencilView(resourceIt->second.Get(), &dsvDesc, view.GetAddressOf()))) {
            return false;
        }
        m_rhiDsvs[destination.ptr] = view;
        m_rhiViewResources[destination.ptr] = texture.id;
        return true;
    }

} // namespace SasamiEngine::Renderer::Backends::DirectX11

#endif
