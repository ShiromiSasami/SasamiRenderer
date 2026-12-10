#pragma once

#include "Renderer/Scene/RenderCameraProxy.h"
#include "Renderer/Voxel/CpuSurfaceVoxelizer.h"
#include "imgui.h"

namespace SasamiEngine::inline Renderer::Voxel
{
    class SignedDistanceGrid;
}

namespace SasamiEngine::inline Application::Debug
{
    // Pinhole projection of a world point into ImGui display pixels (same model as WindParticleImage).
    // Fails behind the near limit. outDepth, when given, receives the view depth (world units).
    bool ProjectToOverlay(const Renderer::RenderCameraProxy& camera, const ImVec2& origin, const ImVec2& size,
                          const float point[3], ImVec2& out, float* outDepth = nullptr);

    // Unit world direction of the camera ray through view pixel (pixelX, pixelY) (top-left origin, view of
    // `size`); the inverse of ProjectToOverlay.
    void OverlayPixelRay(const Renderer::RenderCameraProxy& camera, const ImVec2& size, float pixelX, float pixelY,
                         float outDirection[3]);

    // Display pixels covered by one world unit at view depth `depth`.
    float OverlayPixelsPerUnit(const Renderer::RenderCameraProxy& camera, const ImVec2& size, float depth);

    // True when solid voxels lie between `point` and the camera. The ray is traced from the point
    // toward the camera, ignoring solids within 2 voxels of the camera: traced from a camera standing
    // inside solid voxels (e.g. at floor level) it would hit on its first step and hide everything.
    // Voxel-accurate only; there is no depth-buffer test.
    bool IsOccludedBySdf(const Renderer::Voxel::SignedDistanceGrid& field, const Renderer::Voxel::VoxelGridDesc& desc,
                         const float cameraPosition[3], const float point[3]);
}
