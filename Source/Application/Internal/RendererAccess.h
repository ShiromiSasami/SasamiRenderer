#pragma once

#ifndef SASAMI_APPLICATION_INTERNAL
#error RendererAccess is private to the Application project.
#endif

#include "Application/ApplicationCore.h"

namespace SasamiEngine::inline Application::Internal
{
    class RendererAccess
    {
    public:
        static Renderer::Runtime::RenderEngine& Get(Runtime::ApplicationCore& app)
        {
            return *app.m_renderer;
        }

        static Renderer::Voxel::SceneVoxelization& GetSceneVoxelization(Runtime::ApplicationCore& app)
        {
            return *app.m_sceneVoxelization;
        }
    };
}
