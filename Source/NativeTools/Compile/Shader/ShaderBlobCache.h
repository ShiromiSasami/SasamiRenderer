#pragma once

#include <d3dcompiler.h>
#include <functional>
#include <mutex>
#include <string>
#include <unordered_map>
#include <wrl/client.h>

namespace SasamiEngine::Renderer::Resources
{
    // Memoizes resolved shader bytecode blobs keyed by (source rel path, entry, target)
    // so the same shader is disk-loaded/compiled once per run even when several
    // pipeline-setup functions request it. Thread-safe for future parallel PSO builds.
    class ShaderBlobCache
    {
    public:
        using ResolveFn = std::function<Microsoft::WRL::ComPtr<ID3DBlob>()>;

        // Returns the cached blob for key, or runs resolve() once, caches and returns it.
        // A failed resolve (null blob) is NOT cached, so callers may retry.
        Microsoft::WRL::ComPtr<ID3DBlob> GetOrResolve(const std::wstring& key, const ResolveFn& resolve);

    private:
        std::mutex m_mutex;
        std::unordered_map<std::wstring, Microsoft::WRL::ComPtr<ID3DBlob>> m_blobs;
    };
}

// Same reason as the Foundation headers: the directive sits on
// SasamiEngine so that anything nested under it finds these names by enclosing-namespace lookup.
namespace SasamiEngine { using namespace Renderer; }

namespace SasamiEngine::Renderer { using namespace Resources; }
