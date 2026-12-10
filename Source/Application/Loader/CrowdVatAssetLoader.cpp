#include "Application/Loader/CrowdVatAssetLoader.h"

#include "Application/ApplicationResourcePaths.h"
#include "Application/Loader/ModelLoader.h"
#include "Renderer/Crowd/CrowdSystem.h"

namespace SasamiEngine::inline Application::Loader
{
    bool LoadCrowdVatAsset(Renderer::Crowd::CrowdSystem& crowd, const std::string& assetPath,
                           Renderer::Crowd::VatMode mode, float sampleRate, std::string& outError)
    {
        const std::string path = ApplicationResourcePaths::ResolveAssetPathString(assetPath);
        SkinnedModelData model;
        if (!LoadGLTFSkinned(path, model)) {
            outError = "load failed " + path;
            return false;
        }

        Renderer::Crowd::VatBakeDesc desc;
        desc.mode = mode;
        desc.sampleRate = sampleRate;
        Renderer::Crowd::VatBakedAnimation baked;
        std::string error;
        if (!Renderer::Crowd::BakeVat(model.meshes, model.skeleton, model.animations, desc, baked, error)) {
            outError = "bake: " + error;
            return false;
        }
        if (!crowd.SetAsset(model.meshes, baked, error)) {
            outError = "set asset: " + error;
            return false;
        }
        return true;
    }
}
