#pragma once
#include "Renderer/RHI/GraphicsDevice.h"

namespace SasamiEngine::inline Renderer
{
    struct TextureDesc {
        unsigned int width = 0;
        unsigned int height = 0;
        unsigned int mips = 1;
        Format format = DXGI_FORMAT_R8G8B8A8_UNORM;
    };

    class Texture {
    public:
        Resource resource;
        RhiTextureHandle rhiTexture{};
        GpuDescriptorHandle srv = {};
        TextureDesc desc;
    };
}
