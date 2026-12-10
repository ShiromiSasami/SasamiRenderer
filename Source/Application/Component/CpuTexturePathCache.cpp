#include "Component/CpuTexturePathCache.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cwctype>
#include <vector>

#include "Loader/AssetLoader.h"
#include "Loader/DdsTextureLoader.h"
#include "Renderer/Diagnostics/AdapterDiagnostics.h"

import Sasami.Common;

namespace SasamiEngine::inline Application
{
    namespace
    {
        // Largest top mip a BC chain keeps (0 = no limit). SASAMI_TEXTURE_MAX_SIZE=<texels> sets it
        // (0 turns the limit off even under pressure); otherwise it is 1024 when the DX12 startup
        // VRAM budget was under half the adapter's VRAM (another process holding it), else none.
        // Resolved once, on the first BC texture load; a load before the DX12 device logged its
        // adapter sees no pressure. The trim applies to the BC chain only: RGBA8 sources and the
        // decoded top mip kept in pixels (the fallback upload) stay full size.
        uint32_t ResolveBlockTextureSizeCap()
        {
            constexpr uint32_t PRESSURE_CAP = 1024;
            uint32_t cap = 0;
            const char* source = "none";
            char value[32] = {};
            const DWORD length = ::GetEnvironmentVariableA("SASAMI_TEXTURE_MAX_SIZE", value, sizeof(value));
            // A value that is not a plain number is ignored (logged) rather than read as 0, so a typo
            // does not switch the pressure fallback off.
            char* end = nullptr;
            const unsigned long parsed = (length > 0 && length < sizeof(value)) ? std::strtoul(value, &end, 10) : 0;
            const bool fromEnv = end != nullptr && end != value && *end == '\0';
            if (fromEnv) {
                cap = static_cast<uint32_t>((std::min)(parsed, 0xFFFFFFFFul));
                source = "SASAMI_TEXTURE_MAX_SIZE";
            } else if (length > 0) {
                DebugLog("[TextureMipCap] SASAMI_TEXTURE_MAX_SIZE is not a number; ignored\n");
            }
            if (!fromEnv && Renderer::Diagnostics::IsStartupVideoMemoryConstrained()) {
                cap = PRESSURE_CAP;
                source = "VRAM budget under half of dedicated";
            }
            char message[160];
            std::snprintf(message, sizeof(message), "[TextureMipCap] max top mip %u (0 = off), source: %s\n",
                          cap, source);
            DebugLog(message);
            return cap;
        }

        // Drops top levels of a BC chain until the top fits in cap, keeping a top level that is a
        // multiple of 4 on both axes (what a BC resource needs) and at least one level. The dropped
        // bytes are freed. Returns the number of levels dropped.
        size_t TrimBlockChainToSize(DdsTextureLoader::DdsBlockChain& chain, uint32_t cap)
        {
            size_t drop = 0;
            while (cap > 0 && drop + 1 < chain.mips.size() &&
                   (chain.mips[drop].width > cap || chain.mips[drop].height > cap) &&
                   chain.mips[drop + 1].width % 4 == 0 && chain.mips[drop + 1].height % 4 == 0) {
                ++drop;
            }
            if (drop == 0) {
                return 0;
            }
            // A fresh vector, not erase: erase keeps the full capacity alive in the cache.
            const size_t base = chain.mips[drop].offset;
            chain.bytes = std::vector<uint8_t>(chain.bytes.begin() + static_cast<ptrdiff_t>(base), chain.bytes.end());
            chain.mips.erase(chain.mips.begin(), chain.mips.begin() + static_cast<ptrdiff_t>(drop));
            for (DdsTextureLoader::DdsMipLevel& level : chain.mips) {
                level.offset -= base;
            }
            return drop;
        }

        RhiFormat ToRhiBlockFormat(DdsTextureLoader::DdsFormat format)
        {
            using DdsFormat = DdsTextureLoader::DdsFormat;
            switch (format) {
            case DdsFormat::BC1: return RhiFormat::BC1UNorm;
            case DdsFormat::BC3: return RhiFormat::BC3UNorm;
            case DdsFormat::BC4: return RhiFormat::BC4UNorm;
            case DdsFormat::BC5: return RhiFormat::BC5UNorm;
            case DdsFormat::BC7: return RhiFormat::BC7UNorm;
            default: return RhiFormat::Unknown;
            }
        }
    }

    struct CpuTexturePathCache::Slot
    {
        std::mutex m;
        uint64_t id = 0;
        bool done = false;
        std::shared_ptr<const CpuTextureRgba8> texture;
    };

    CpuTexturePathCache& CpuTexturePathCache::Instance()
    {
        static CpuTexturePathCache instance;
        return instance;
    }

    std::shared_ptr<const CpuTextureRgba8> CpuTexturePathCache::GetOrLoad(const std::wstring& resolvedPath)
    {
        // resolvedPath is already canonicalized by ApplicationResourcePaths::ResolveAssetPathWide,
        // so it can be used as-is as the dedup key without further normalization.
        std::shared_ptr<Slot> slot;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            auto& entry = m_slots[resolvedPath];
            if (!entry) {
                entry = std::make_shared<Slot>();
                auto [id, inserted] = m_ids.try_emplace(resolvedPath, 0);
                if (inserted) {
                    id->second = m_nextId.fetch_add(1, std::memory_order_relaxed);
                }
                entry->id = id->second;
            }
            slot = entry;
        }

        std::lock_guard<std::mutex> slotLock(slot->m);
        if (!slot->done) {
            UINT textureWidth = 0;
            UINT textureHeight = 0;
            std::vector<uint8_t> pixels;

            bool isDds = false;
            if (resolvedPath.size() >= 4) {
                std::wstring extension = resolvedPath.substr(resolvedPath.size() - 4);
                std::transform(extension.begin(), extension.end(), extension.begin(),
                               [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
                isDds = (extension == L".dds");
            }

            // SceneSubmitter uploads the BC chain on every backend (DX12 batched path, and
            // CreateRhiTexture2DFromData on DX11 / Vulkan / OpenGL), falling back to RGBA8.
            DdsTextureLoader::DdsBlockChain blockChain;
            const bool loaded = isDds
                ? DdsTextureLoader::LoadRgba8FromDds(resolvedPath, pixels, textureWidth, textureHeight, &blockChain)
                : AssetLoader::LoadRgba8ViaWIC(resolvedPath, pixels, textureWidth, textureHeight);

            if (loaded) {
                auto textureData = std::make_shared<CpuTextureRgba8>();
                textureData->id = slot->id;
                textureData->pixels = std::move(pixels);
                textureData->width = textureWidth;
                textureData->height = textureHeight;
                textureData->blockFormat = ToRhiBlockFormat(blockChain.format);
                if (textureData->blockFormat != RhiFormat::Unknown) {
                    static const uint32_t sizeCap = ResolveBlockTextureSizeCap();
                    if (TrimBlockChainToSize(blockChain, sizeCap) > 0) {
                        const uint32_t trimmed = m_trimmedTextures.fetch_add(1, std::memory_order_relaxed) + 1;
                        if (trimmed == 1 || trimmed % 100 == 0) {
                            char message[160];
                            std::snprintf(message, sizeof(message),
                                          "[TextureMipCap] trimmed %u textures (latest top mip %ux%u)\n",
                                          trimmed, blockChain.mips[0].width, blockChain.mips[0].height);
                            DebugLog(message);
                        }
                    }
                    textureData->blocks = std::move(blockChain.bytes);
                    for (const DdsTextureLoader::DdsMipLevel& level : blockChain.mips) {
                        textureData->blockMips.push_back({ level.offset, level.byteSize, level.rowPitch,
                                                           level.width, level.height });
                    }
                }
                slot->texture = std::move(textureData);
            }
            slot->done = true;
        }

        return slot->texture;
    }

    void CpuTexturePathCache::Clear()
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_slots.clear();
    }
}
