#include "Renderer/Scene/EnvironmentManager.h"

namespace SasamiEngine::inline Renderer::Scene
{
    EnvironmentManager::EnvironmentManager(Skybox& skybox, SWRTExecutor& swrtExecutor)
        : m_skybox(skybox)
        , m_swrtExecutor(swrtExecutor)
    {
    }

    void EnvironmentManager::SetSkyboxHdrEquirectData(std::vector<float> pixels, UINT width, UINT height)
    {
        m_skybox.SetHdrEquirectData(std::move(pixels), width, height);
        m_swrtExecutor.OnReflectionResourcesReallocated();
    }

    void EnvironmentManager::SetSkyboxLdrEquirectData(std::vector<uint8_t> pixels, UINT width, UINT height)
    {
        m_skybox.SetLdrEquirectData(std::move(pixels), width, height);
        m_swrtExecutor.OnReflectionResourcesReallocated();
    }

    void EnvironmentManager::SetSkyboxLdrCubemapFacesData(std::vector<std::vector<uint8_t>> facePixels, UINT width, UINT height)
    {
        m_skybox.SetLdrCubemapFaceData(std::move(facePixels), width, height);
        m_swrtExecutor.OnReflectionResourcesReallocated();
    }

    void EnvironmentManager::SetSkyboxLoadFormat(SkyboxLoadFormat format)
    {
        m_skybox.SetLoadFormat(format);
        m_swrtExecutor.OnReflectionResourcesReallocated();
    }

    void EnvironmentManager::AdoptPregeneratedIblData(IblSystem::GeneratedIblData&& data)
    {
        m_skybox.AdoptPregeneratedIblData(std::move(data));
    }

    void EnvironmentManager::RefreshEnvironmentAssets()
    {
        m_skybox.RefreshEnvironmentAssets();
        m_swrtExecutor.InvalidateCache();
    }

    void EnvironmentManager::EnsureTexturesUploaded(CommandList* cmdList, std::vector<Resource>& outTransientUploads)
    {
        if (m_skybox.RecordAtmosphereSky(cmdList)) {
            // AdoptExternalCubes may have uploaded the BRDF LUT on the first publish.
        } else if (!m_skybox.IsSkyboxTextureUploaded() && !m_skybox.HasSkyboxUploadAttempted()) {
            m_skybox.EnsureSkyboxTextureUploaded(cmdList);
        } else if (!m_skybox.IsIblUploaded() && !m_skybox.HasIblUploadAttempted()) {
            m_skybox.EnsureIblTexturesUploaded(cmdList);
        }
        m_skybox.TakeTransientUploads(outTransientUploads);
    }
}
