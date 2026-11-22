#include "AppFramework/Loader/CrowdVatAssetLoader.h"

#include "AppFramework/ApplicationResourcePaths.h"
#include "AppFramework/Loader/ModelLoader.h"
#include "Renderer/Crowd/CrowdSystem.h"

namespace SasamiEngine::App
{
    bool LoadCrowdVatAsset(Render::Crowd::CrowdSystem& crowd, const std::string& assetPath,
                           Render::Crowd::VatMode mode, float sampleRate, std::string& outError)
    {
        const std::string path = ApplicationResourcePaths::ResolveAssetPathString(assetPath);
        SkinnedModelData model;
        if (!LoadGLTFSkinned(path, model)) {
            outError = "load failed " + path;
            return false;
        }

        Render::Crowd::VatBakeDesc desc;
        desc.mode = mode;
        desc.sampleRate = sampleRate;
        Render::Crowd::VatBakedAnimation baked;
        std::string error;
        if (!Render::Crowd::BakeVat(model.meshes, model.skeleton, model.animations, desc, baked, error)) {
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
