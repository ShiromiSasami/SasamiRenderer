#pragma once
#include "Renderer/Scene/Skybox.h"
#include "Renderer/RayTracing/SWRTExecutor.h"
#include "Renderer/Settings/RendererEnums.h"
#include "Renderer/RHI/GraphicsDevice.h"
#include <vector>
#include <cstdint>

namespace SasamiEngine::inline Renderer::Scene
{
    class EnvironmentManager
    {
    public:
        using SkyboxLoadFormat = RendererEnums::SkyboxLoadFormat;

        EnvironmentManager(Skybox& skybox, SWRTExecutor& swrtExecutor);

        void SetSkyboxHdrEquirectData(std::vector<float> pixels, UINT width, UINT height);
        void SetSkyboxLdrEquirectData(std::vector<uint8_t> pixels, UINT width, UINT height);
        void SetSkyboxLdrCubemapFacesData(std::vector<std::vector<uint8_t>> facePixels, UINT width, UINT height);
        void SetSkyboxLoadFormat(SkyboxLoadFormat format);
        // Worker-pregenerated IBL data (see IblSystem::AdoptPregeneratedIblData).
        void AdoptPregeneratedIblData(IblSystem::GeneratedIblData&& data);
        void RefreshEnvironmentAssets();
        // Records any pending sky / IBL upload into cmdList. The staging resources those copies read
        // are appended to outTransientUploads; keep them until cmdList has run on the GPU.
        void EnsureTexturesUploaded(CommandList* cmdList, std::vector<Resource>& outTransientUploads);

    private:
        Skybox& m_skybox;
        SWRTExecutor& m_swrtExecutor;
    };
}

namespace SasamiEngine::inline Renderer { using namespace Scene; }
