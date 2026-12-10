// SkyboxIBL.cpp
// IBL texture upload entry point — delegates to IblSystem.
#include "Renderer/Scene/Skybox.h"

namespace SasamiEngine::inline Renderer::Scene
{
    void Skybox::EnsureIblTexturesUploaded(CommandList* cmdList)
    {
        const bool equirectLoaded = EnsureHdrEnvironmentLoaded();
        m_iblSystem.EnsureTexturesUploaded(cmdList, equirectLoaded,
                                           HdrEquirectPixels(),
                                           m_hdrEquirectWidth,
                                           m_hdrEquirectHeight);
    }

} // namespace SasamiEngine::Renderer::Scene
