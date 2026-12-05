#pragma once

#include "Application/Debug/IsoSurfaceSceneMeshes.h"
#include "Renderer/Fluid/GpuParticleVolumeSplatter.h"
#include "Renderer/Fluid/IsoSurfaceMesh.h"
#include "Renderer/Fluid/ParticleSplatGrid.h"
#include "Renderer/Scene/RenderCameraProxy.h"
#include "Renderer/Voxel/WindDrivenParticles.h"
#include "imgui.h"

#include <cstdint>
#include <iosfwd>
#include <string>
#include <vector>

namespace SasamiEngine::Renderer::Voxel
{
    class SignedDistanceGrid;
}

namespace SasamiEngine::Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;

    namespace Debug
    {
        // The main view WindEffectsOverlay draws into this frame (set at the start of its Draw).
        struct WindEffectsFrameView
        {
            Renderer::RenderCameraProxy proxy;
            ImVec2 origin;
            ImVec2 size;
            ImDrawList* drawList = nullptr;
            const Renderer::Voxel::SignedDistanceGrid* sdf = nullptr;
            Renderer::Voxel::VoxelGridDesc desc;
            bool valid = false;
        };

        // The particles to splat; null when that effect is off.
        struct WindEffectsSplatInput
        {
            const Renderer::Voxel::WindDrivenParticles* flames = nullptr;
            const Renderer::Voxel::WindDrivenParticles* smoke = nullptr;
            const Renderer::Voxel::WindDrivenParticles* fireSmoke = nullptr;
            float voxelSize = 1.0f;     // of the wind overlay; sets the splat cell size
        };

        // The splat modes of WindEffectsOverlay: flames and smoke are splatted into density grids and drawn as
        // a level set (iso-surface, in ImGui or as scene meshes) or ray-marched as a volume instead of sprites.
        class WindEffectsSplatRenderer
        {
        public:
            // Iso-surface mode: flames and smoke are splatted into a density grid and drawn as its level
            // set (ParticleSplatGrid + ExtractIsoSurface) instead of sprites. Embers and petals stay points.
            // On turns the volume mode off (it is on by default and would be drawn instead).
            void SetSurface(ApplicationCore& app, bool on);
            bool IsSurface() const { return m_surface; }
            // Scene-mesh variant of the iso-surface mode: the surfaces go into two StaticModels drawn by the
            // renderer (IsoSurfaceSceneMeshes) instead of ImGui. On turns the iso-surface mode on too; needs the
            // wind overlay (its grid bounds the models). Returns "OK ..." or "ERR ...".
            std::string SetSurfaceScene(ApplicationCore& app, bool on);
            bool IsSurfaceScene() const { return m_surfaceScene; }
            // Volume mode: flames and smoke are splatted into one float4 grid (smoke, soot, flame, flame age)
            // that ParticleVolumeRenderPass ray-marches in the frame (Hillaire 2015 integration, blackbody
            // flames). Replaces the flame/smoke sprites and the iso-surface; embers and petals stay points.
            // On by default; frames whose upload fails (the volume pass did not initialize) fall back to the sprites.
            void SetVolume(ApplicationCore& app, bool on);
            bool IsVolume() const { return m_volume; }
            // GPU splat of the volume (default on): only the particles are uploaded and the renderer splats
            // them (GpuParticleVolumeSplatter). Off = the CPU splat and the per-cell upload.
            void SetVolumeGpuSplat(bool on) { m_volumeGpuSplat = on; }
            bool IsVolumeGpuSplat() const { return m_volumeGpuSplat; }
            // The next GPU-splat volume build also splats on the CPU; the one after it compares the GPU cells with
            // that (Renderer::CompareParticleVolumeGpuCells) and stores the result line in VolumeCheckResult().
            void RequestVolumeCheck() { m_volumeCheckState = 1; }
            const std::string& VolumeCheckResult() const { return m_volumeCheckResult; }
            IsoSurfaceSceneMeshes& SceneSurfaces() { return m_sceneSurfaces; }

            // Volume mode: builds this frame's volume and shows it in the renderer when it has anything to draw.
            // Returns whether the volume was drawn (false when the volume mode is off).
            bool UpdateVolume(ApplicationCore& app, const WindEffectsSplatInput& input);
            // Iso-surface mode: flame surface (blackbody by age) and one smoke surface for smoke + fire smoke,
            // pushed to the scene meshes or drawn into view.drawList. Returns the ImGui triangles drawn.
            uint32_t DrawSurfaces(ApplicationCore& app, const WindEffectsSplatInput& input, const WindEffectsFrameView& view);
            // Scene-mesh mode, on frames that build no surface: empties the models once.
            void ClearSceneSurfaces(ApplicationCore& app);
            // Frames with nothing to splat: ClearSceneSurfaces and hide the volume.
            void Hide(ApplicationCore& app);
            void AppendStatus(std::ostream& out) const;

        private:
            // Splats flames and smoke into m_volumeFlameGrid / m_volumeSmokeGrid on one shared grid and
            // hands the packed cells to the renderer. Returns false when there is nothing to draw.
            bool BuildVolume(ApplicationCore& app, const WindEffectsSplatInput& input);
            // Splats the gathered m_splat* particles into `grid`, extracts the surface into `mesh`; returns its triangles.
            uint32_t BuildSurface(Renderer::Fluid::ParticleSplatGrid& grid, Renderer::Fluid::IsoSurfaceMesh& mesh, float voxelSize);
            void GatherSplat(const Renderer::Voxel::WindDrivenParticles& particles, float attribute, bool useAge);

            bool m_surface = false;
            uint32_t m_lastSurfaceTris = 0;
            double m_lastSurfaceMs = 0.0;           // splat + extract of both surfaces
            double m_lastExtractMs = 0.0;           // ExtractIsoSurface of both surfaces, part of m_lastSurfaceMs
            bool m_surfaceScene = false;
            bool m_sceneSurfacesEmpty = true;       // the models hold no triangle, ClearSceneSurfaces can skip the push
            IsoSurfaceSceneMeshes m_sceneSurfaces;
            Renderer::Fluid::ParticleSplatGrid m_flameGrid;
            Renderer::Fluid::ParticleSplatGrid m_smokeGrid;
            Renderer::Fluid::IsoSurfaceMesh m_flameMesh;
            Renderer::Fluid::IsoSurfaceMesh m_smokeMesh;
            bool m_volume = true;
            uint64_t m_volumeVersion = 0;
            uint32_t m_lastVolumeDims[3] = { 0, 0, 0 };
            double m_lastVolumeMs = 0.0;            // splat + pack
            float m_lastVolumeMaxSmoke = 0.0f;      // raw splat sum before saturation
            float m_lastVolumeMaxFlame = 0.0f;
            Renderer::Fluid::ParticleSplatGrid m_volumeFlameGrid;
            Renderer::Fluid::ParticleSplatGrid m_volumeSmokeGrid;
            std::vector<float> m_volumeCells;       // float4 per cell
            bool m_volumeGpuSplat = true;
            std::vector<Renderer::Fluid::ParticleVolumeParticle> m_volumeParticles;  // GPU splat upload
            int m_volumeCheckState = 0;             // 0 idle, 1 splat on the CPU too, 2 compare on the next build
            std::string m_volumeCheckResult;
            std::vector<float> m_splatPositions;    // gather scratch for BuildSurface / BuildVolume
            std::vector<float> m_splatRadii;
            std::vector<float> m_splatWeights;
            std::vector<float> m_splatAttributes;
        };
    }
}
namespace SasamiEngine { using namespace Application; }
