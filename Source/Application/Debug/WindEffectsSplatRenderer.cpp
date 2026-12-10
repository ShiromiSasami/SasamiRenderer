#include "Application/Debug/WindEffectsSplatRenderer.h"
#include "Application/Tools/AppTools.h"
#include "Application/Debug/DebugOverlays.h"
#include "Application/Internal/RendererAccess.h"

#include "Application/ApplicationCore.h"
#include "Application/Debug/IsoSurfaceOverlayDraw.h"
#include "Application/Debug/WindFlowOverlay.h"
import Sasami.Common;
#include "Renderer/Runtime/Renderer.h"
#include "Renderer/Voxel/FlameColor.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <sstream>

namespace SasamiEngine::inline Application::Debug
{
    namespace
    {
        // A lone particle of weight 1 crosses ISO_LEVEL where (1 - s^2)^3 = 0.5, s = 0.454, so radius 2.2 * Size
        // gives it about the sprite's size; 2.5 lets neighbouring flames merge into tongues (3.0 fused the roof fire into one sheet).
        constexpr float ISO_LEVEL = 0.5f;
        constexpr float SPLAT_RADIUS_PER_SIZE = 2.5f;
        constexpr float SURFACE_CELL_PER_VOXEL = 0.45f;
        constexpr uint32_t SURFACE_MAX_DIM = 72;

        // Volume cells are finer than the iso-surface ones: the ray march interpolates them, so they do not
        // need to resolve a level set, but blocky density shows as banding in thin smoke.
        constexpr float VOLUME_CELL_PER_VOXEL = 0.4f;
        constexpr uint32_t VOLUME_MAX_DIM = 96;
        constexpr float VOLUME_SMOKE_DENSITY_CAP = 2.0f;  // soft cap of the packed smoke density
        constexpr float VOLUME_MIN_KERNEL_CELLS = 1.5f;   // narrower kernels are widened (mass kept) to avoid blocks

        void FlameSurfaceColor(float age, float outRgb[3], float& outAlpha)
        {
            Renderer::Voxel::BlackbodySrgb(Renderer::Voxel::FlameTemperature((std::min)((std::max)(age, 0.0f), 1.0f)), outRgb);
            outAlpha = 0.85f * (1.0f - 0.6f * age * age);
        }

        // attribute 0 = plain smoke (light grey), 1 = smoke off the fire (dark).
        void SmokeSurfaceColor(float attribute, float outRgb[3], float& outAlpha)
        {
            const float t = (std::min)((std::max)(attribute, 0.0f), 1.0f);
            outRgb[0] = 175.0f + (70.0f - 175.0f) * t;
            outRgb[1] = 175.0f + (66.0f - 175.0f) * t;
            outRgb[2] = 180.0f + (64.0f - 180.0f) * t;
            outAlpha = 0.45f - 0.15f * t;
        }

        float SrgbByteToLinear(float v)
        {
            const float c = v / 255.0f;
            return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
        }

        // Scene-mesh mode: the same colours as linear vertex colours (they multiply the albedo); alpha is unused.
        void FlameVertexColor(float age, float outRgba[4])
        {
            float rgb[3];
            float alpha;
            FlameSurfaceColor(age, rgb, alpha);
            for (int c = 0; c < 3; ++c) {
                outRgba[c] = SrgbByteToLinear(rgb[c]);
            }
            outRgba[3] = 1.0f;
        }

        void SmokeVertexColor(float attribute, float outRgba[4])
        {
            float rgb[3];
            float alpha;
            SmokeSurfaceColor(attribute, rgb, alpha);
            for (int c = 0; c < 3; ++c) {
                outRgba[c] = SrgbByteToLinear(rgb[c]);
            }
            outRgba[3] = 1.0f;
        }

        // Splats flames and smoke into the two grids (already Reset on one desc) and packs the float4 cells the
        // volume shader reads; maxSmoke / maxFlame are the raw splat sums before saturation.
        void PackVolumeOnCpu(Renderer::Fluid::ParticleSplatGrid& flameGrid, Renderer::Fluid::ParticleSplatGrid& smokeGrid,
                             const std::vector<float>& positions, const std::vector<float>& radii,
                             const std::vector<float>& weights, const std::vector<float>& attributes,
                             uint32_t flameCount, std::vector<float>& cells, float& maxSmokeOut,
                             float& maxFlameOut)
        {
            const uint32_t count = static_cast<uint32_t>(radii.size());
            if (flameCount > 0) {
                flameGrid.SplatAll(positions.data(), flameCount, 3, radii.data(), 0.0f, weights.data(),
                                   attributes.data());
            }
            if (count > flameCount) {
                smokeGrid.SplatAll(positions.data() + size_t(flameCount) * 3, count - flameCount, 3,
                                   radii.data() + flameCount, 0.0f, weights.data() + flameCount,
                                   attributes.data() + flameCount);
            }

            const Renderer::Fluid::SplatGridDesc& desc = smokeGrid.Desc();
            cells.resize(size_t(smokeGrid.CellCount()) * 4);
            const std::vector<float>& smokeDensity = smokeGrid.DensityData();
            const std::vector<float>& flameDensity = flameGrid.DensityData();
            float maxSmoke = 0.0f;
            float maxFlame = 0.0f;
            size_t i = 0;
            for (uint32_t z = 0; z < desc.dims[2]; ++z) {
                for (uint32_t y = 0; y < desc.dims[1]; ++y) {
                    for (uint32_t x = 0; x < desc.dims[0]; ++x, ++i) {
                        // Soft cap cap*(1-e^(-d/cap)): many particles pile up near the source (raw sum ~35 on
                        // Bistro vs <1 at the plume edge), which made the core opaque and self-shadowed while only
                        // the thin rim was lit. Linear for small d, so thin smoke is unchanged.
                        cells[i * 4 + 0] = VOLUME_SMOKE_DENSITY_CAP
                                         * (1.0f - std::exp(-smokeDensity[i] / VOLUME_SMOKE_DENSITY_CAP));
                        cells[i * 4 + 1] = smokeGrid.Attribute(x, y, z);
                        cells[i * 4 + 2] = flameDensity[i];
                        cells[i * 4 + 3] = flameGrid.Attribute(x, y, z);
                        maxSmoke = (std::max)(maxSmoke, smokeDensity[i]);
                        maxFlame = (std::max)(maxFlame, flameDensity[i]);
                    }
                }
            }
            maxSmokeOut = maxSmoke;
            maxFlameOut = maxFlame;
        }
    }

    // useAge: the attribute is each particle's Age01 (flames), else `attribute`. Old particles weigh less, so
    // a puff shrinks away instead of popping out when it dies.
    void WindEffectsSplatRenderer::GatherSplat(const Renderer::Voxel::WindDrivenParticles& particles, float attribute, bool useAge)
    {
        for (uint32_t i = 0; i < particles.Count(); ++i) {
            const float* p = particles.Position(i);
            const float age = particles.Age01(i);
            m_splatPositions.insert(m_splatPositions.end(), p, p + 3);
            m_splatRadii.push_back(SPLAT_RADIUS_PER_SIZE * particles.Size(i));
            m_splatWeights.push_back(1.0f - age * age);
            m_splatAttributes.push_back(useAge ? age : attribute);
        }
    }

    uint32_t WindEffectsSplatRenderer::BuildSurface(Renderer::Fluid::ParticleSplatGrid& grid, Renderer::Fluid::IsoSurfaceMesh& mesh,
                                                    float voxelSize)
    {
        const uint32_t count = static_cast<uint32_t>(m_splatRadii.size());
        float maxRadius = 0.0f;
        for (float r : m_splatRadii) {
            maxRadius = (std::max)(maxRadius, r);
        }
        grid.Fit(m_splatPositions.data(), count, 3, maxRadius, SURFACE_CELL_PER_VOXEL * voxelSize, SURFACE_MAX_DIM);
        grid.SplatAll(m_splatPositions.data(), count, 3, m_splatRadii.data(), 0.0f, m_splatWeights.data(), m_splatAttributes.data());
        const auto extractStart = std::chrono::steady_clock::now();
        Renderer::Fluid::ExtractIsoSurface(grid, ISO_LEVEL, mesh);
        m_lastExtractMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - extractStart).count();
        m_splatPositions.clear();
        m_splatRadii.clear();
        m_splatWeights.clear();
        m_splatAttributes.clear();
        return mesh.TriangleCount();
    }

    void WindEffectsSplatRenderer::SetVolume(ApplicationCore& app, bool on)
    {
        m_volume = on;
        if (!on) {
            Internal::RendererAccess::Get(app).SetParticleVolumeEnabled(false);
            m_lastVolumeDims[0] = m_lastVolumeDims[1] = m_lastVolumeDims[2] = 0;
        }
    }

    void WindEffectsSplatRenderer::SetSurface(ApplicationCore& app, bool on)
    {
        m_surface = on;
        if (on && m_volume) {
            SetVolume(app, false);
        }
    }

    bool WindEffectsSplatRenderer::UpdateVolume(ApplicationCore& app, const WindEffectsSplatInput& input)
    {
        if (!m_volume) {
            return false;
        }
        const bool drawn = (input.flames || input.smoke) && BuildVolume(app, input);
        Internal::RendererAccess::Get(app).SetParticleVolumeEnabled(drawn);
        return drawn;
    }

    bool WindEffectsSplatRenderer::BuildVolume(ApplicationCore& app, const WindEffectsSplatInput& input)
    {
        const auto start = std::chrono::steady_clock::now();
        // Flames first (attribute = age), then smoke (attribute = soot: 0 plain, 1 off the fire).
        if (input.flames) {
            GatherSplat(*input.flames, 0.0f, true);
        }
        const uint32_t flameCount = static_cast<uint32_t>(m_splatRadii.size());
        if (input.smoke) {
            GatherSplat(*input.smoke, 0.0f, false);
        }
        if (input.fireSmoke) {
            GatherSplat(*input.fireSmoke, 1.0f, false);
        }
        const uint32_t count = static_cast<uint32_t>(m_splatRadii.size());
        if (count == 0) {
            return false;
        }
        float maxRadius = 0.0f;
        for (float r : m_splatRadii) {
            maxRadius = (std::max)(maxRadius, r);
        }
        // Margin for the kernels widened below (at the requested cell size; a dims clamp only coarsens the cells,
        // and SplatAll clips whatever then reaches past the edge).
        maxRadius = (std::max)(maxRadius, VOLUME_MIN_KERNEL_CELLS * VOLUME_CELL_PER_VOXEL * input.voxelSize);
        // One shared grid for both fields, so the shader reads them from the same cell.
        m_volumeSmokeGrid.Fit(m_splatPositions.data(), count, 3, maxRadius, VOLUME_CELL_PER_VOXEL * input.voxelSize,
                              VOLUME_MAX_DIM);
        const Renderer::Fluid::SplatGridDesc& desc = m_volumeSmokeGrid.Desc();
        m_volumeFlameGrid.Reset(desc);
        // A kernel narrower than ~1.5 cells lands in one or two cells, and the trilinear fetch then draws it as a
        // square blob (fresh flames on Bistro looked blocky). Widen such kernels and scale the weight by
        // (r / rMin)^3, which keeps each particle's integrated mass for the (1-s^2)^3 kernel.
        const float minRadius = VOLUME_MIN_KERNEL_CELLS * desc.cellSize;
        for (size_t p = 0; p < m_splatRadii.size(); ++p) {
            const float r = m_splatRadii[p];
            if (r < minRadius) {
                const float ratio = r / minRadius;
                m_splatWeights[p] *= ratio * ratio * ratio;
                m_splatRadii[p] = minRadius;
            }
        }
        for (int k = 0; k < 3; ++k) {
            m_lastVolumeDims[k] = desc.dims[k];
        }
        bool uploaded = false;
        if (m_volumeGpuSplat) {
            // The previous check's CPU cells are still in m_volumeCells; compare before the particles change.
            if (m_volumeCheckState == 2) {
                float err[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
                const uint64_t checkCells = m_volumeCells.size() / 4;
                const bool ok = Internal::RendererAccess::Get(app).CompareParticleVolumeGpuCells(m_volumeCells.data(), checkCells, err);
                std::ostringstream result;
                result << (ok ? "OK" : "ERR") << " check cells=" << checkCells << " maxErr=" << err[0] << ","
                       << err[1] << "," << err[2] << "," << err[3];
                m_volumeCheckResult = result.str();
                m_volumeCheckState = 0;
            }
            m_volumeParticles.resize(count);
            for (uint32_t p = 0; p < count; ++p) {
                Renderer::Fluid::ParticleVolumeParticle& particle = m_volumeParticles[p];
                particle.position[0] = m_splatPositions[size_t(p) * 3 + 0];
                particle.position[1] = m_splatPositions[size_t(p) * 3 + 1];
                particle.position[2] = m_splatPositions[size_t(p) * 3 + 2];
                particle.radius = m_splatRadii[p];
                particle.weight = m_splatWeights[p];
                particle.attribute = m_splatAttributes[p];
                particle.channel = p < flameCount ? Renderer::Fluid::PARTICLE_VOLUME_FLAME
                                                  : Renderer::Fluid::PARTICLE_VOLUME_SMOKE;
                particle.pad = 0;
            }
            uploaded = Internal::RendererAccess::Get(app).SetParticleVolumeParticles(desc, m_volumeParticles.data(), count,
                                                                    VOLUME_SMOKE_DENSITY_CAP, ++m_volumeVersion);
            if (m_volumeCheckState == 1) {
                PackVolumeOnCpu(m_volumeFlameGrid, m_volumeSmokeGrid, m_splatPositions, m_splatRadii, m_splatWeights,
                                m_splatAttributes, flameCount, m_volumeCells, m_lastVolumeMaxSmoke,
                                m_lastVolumeMaxFlame);
                m_volumeCheckState = 2;
            } else {
                m_lastVolumeMaxSmoke = -1.0f;
                m_lastVolumeMaxFlame = -1.0f;
            }
        } else {
            PackVolumeOnCpu(m_volumeFlameGrid, m_volumeSmokeGrid, m_splatPositions, m_splatRadii, m_splatWeights,
                            m_splatAttributes, flameCount, m_volumeCells, m_lastVolumeMaxSmoke, m_lastVolumeMaxFlame);
            uploaded = Internal::RendererAccess::Get(app).SetParticleVolumeData(desc.origin, desc.cellSize, desc.dims,
                                                               m_volumeCells.data(), ++m_volumeVersion);
        }
        m_splatPositions.clear();
        m_splatRadii.clear();
        m_splatWeights.clear();
        m_splatAttributes.clear();
        m_lastVolumeMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        return uploaded;
    }

    uint32_t WindEffectsSplatRenderer::DrawSurfaces(ApplicationCore& app, const WindEffectsSplatInput& input,
                                                    const WindEffectsFrameView& view)
    {
        const auto start = std::chrono::steady_clock::now();
        m_flameMesh.Clear();
        m_smokeMesh.Clear();
        m_lastExtractMs = 0.0;
        uint32_t tris = 0;
        if (input.flames) {
            GatherSplat(*input.flames, 0.0f, true);
            tris += BuildSurface(m_flameGrid, m_flameMesh, input.voxelSize);
        }
        if (input.smoke) {
            GatherSplat(*input.smoke, 0.0f, false);
        }
        if (input.fireSmoke) {
            GatherSplat(*input.fireSmoke, 1.0f, false);
        }
        tris += BuildSurface(m_smokeGrid, m_smokeMesh, input.voxelSize);
        m_lastSurfaceTris = tris;
        m_lastSurfaceMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();

        if (m_surfaceScene) {
            if (m_sceneSurfaces.Update(app, m_flameMesh, FlameVertexColor, m_smokeMesh, SmokeVertexColor)) {
                m_sceneSurfacesEmpty = tris == 0;
                return 0;
            }
            // The models were deleted (scene load, editor); fall back to the ImGui surface.
            m_surfaceScene = false;
        }

        // DirectionFromYawPitch gives the direction the light travels; the shading wants the one toward it.
        const DirectionalLight light = app.GetDirectionalLight();
        float travel[3];
        Math::DirectionFromYawPitch(light.yaw, light.pitch, travel);
        IsoSurfaceDrawStyle flameStyle;
        flameStyle.color = FlameSurfaceColor;
        flameStyle.emissive = 0.85f;
        flameStyle.rim = 0.3f;
        IsoSurfaceDrawStyle smokeStyle;
        smokeStyle.color = SmokeSurfaceColor;
        smokeStyle.ambient = 0.55f;
        smokeStyle.rim = 0.35f;
        for (int k = 0; k < 3; ++k) {
            flameStyle.lightDirection[k] = -travel[k];
            smokeStyle.lightDirection[k] = -travel[k];
        }
        // Smoke first, flames over it: the meshes are sorted only within themselves, and with smoke on top the
        // dark fire smoke hid the flames it envelops.
        uint32_t drawn = DrawIsoSurfaceOverlay(m_smokeMesh, smokeStyle, view.proxy, view.origin, view.size,
                                               view.drawList, view.sdf, view.desc);
        drawn += DrawIsoSurfaceOverlay(m_flameMesh, flameStyle, view.proxy, view.origin, view.size,
                                       view.drawList, view.sdf, view.desc);
        return drawn;
    }

    void WindEffectsSplatRenderer::ClearSceneSurfaces(ApplicationCore& app)
    {
        if (!m_surfaceScene || m_sceneSurfacesEmpty) {
            return;
        }
        const Renderer::Fluid::IsoSurfaceMesh empty;
        m_sceneSurfaces.Update(app, empty, FlameVertexColor, empty, SmokeVertexColor);
        m_sceneSurfacesEmpty = true;
    }

    void WindEffectsSplatRenderer::Hide(ApplicationCore& app)
    {
        ClearSceneSurfaces(app);
        if (m_volume) {
            Internal::RendererAccess::Get(app).SetParticleVolumeEnabled(false);
        }
    }

    std::string WindEffectsSplatRenderer::SetSurfaceScene(ApplicationCore& app, bool on)
    {
        if (!on) {
            m_sceneSurfaces.Disable(app);
            m_surfaceScene = false;
            return "OK surface scene=0";
        }
        const WindFlowOverlay& wind = Tools::GetDebugOverlays(app).GetWindFlowOverlay();
        if (!wind.Field()) {
            return "ERR needs voxel.wind.overlay on";
        }
        // The voxel grid plus 8 voxels round it, and half its height again above it for rising smoke.
        const Renderer::Voxel::VoxelGridDesc& desc = wind.Desc();
        const float dims[3] = { float(desc.dimX), float(desc.dimY), float(desc.dimZ) };
        const float margin = 8.0f * desc.voxelSize;
        float boundsMin[3];
        float boundsMax[3];
        for (int c = 0; c < 3; ++c) {
            boundsMin[c] = desc.origin[c] - margin;
            boundsMax[c] = desc.origin[c] + dims[c] * desc.voxelSize + margin;
        }
        boundsMax[1] += 0.5f * dims[1] * desc.voxelSize;
        const std::string result = m_sceneSurfaces.Enable(app, boundsMin, boundsMax);
        if (result.rfind("OK", 0) == 0) {
            SetSurface(app, true);
            m_surfaceScene = true;
            m_sceneSurfacesEmpty = true;
        }
        return result;
    }

    void WindEffectsSplatRenderer::AppendStatus(std::ostream& out) const
    {
        if (m_volume) {
            out << " volume=1 dims=" << m_lastVolumeDims[0] << "x" << m_lastVolumeDims[1] << "x"
                << m_lastVolumeDims[2] << " volumeMs=" << m_lastVolumeMs
                << " maxSmoke=" << m_lastVolumeMaxSmoke << " maxFlame=" << m_lastVolumeMaxFlame
                << " volumeGpu=" << (m_volumeGpuSplat ? 1 : 0);
            if (!m_volumeCheckResult.empty()) {
                out << " check=\"" << m_volumeCheckResult << "\"";
            }
        }
        if (m_surface) {
            // splatMs = gather + fit + splat (isoMs minus the extraction).
            out << " surface=1 tris=" << m_lastSurfaceTris << " isoMs=" << m_lastSurfaceMs
                << " splatMs=" << (m_lastSurfaceMs - m_lastExtractMs) << " mtMs=" << m_lastExtractMs
                << " flameGrid=" << m_flameGrid.Desc().dims[0] << "x" << m_flameGrid.Desc().dims[1] << "x" << m_flameGrid.Desc().dims[2]
                << " smokeGrid=" << m_smokeGrid.Desc().dims[0] << "x" << m_smokeGrid.Desc().dims[1] << "x" << m_smokeGrid.Desc().dims[2];
            if (m_surfaceScene) {
                out << " scene=1 flameTris=" << m_sceneSurfaces.FlameTriangles()
                    << " smokeTris=" << m_sceneSurfaces.SmokeTriangles()
                    << " dropped=" << m_sceneSurfaces.DroppedTriangles()
                    << " pushMs=" << m_sceneSurfaces.LastPushMs()
                    << " expandMs=" << (m_sceneSurfaces.LastPushMs() - m_sceneSurfaces.LastUploadMs())
                    << " uploadMs=" << m_sceneSurfaces.LastUploadMs()
                    << " uploadKB=" << m_sceneSurfaces.LastUploadBytes() / 1024
                    << " pendingFrames=" << m_sceneSurfaces.PendingFrames();
            }
        }
    }
}
