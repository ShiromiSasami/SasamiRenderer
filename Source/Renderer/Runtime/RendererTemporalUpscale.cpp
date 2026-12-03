// RendererTemporalUpscale.cpp
// Inputs a temporal upscaler (FSR2 / DLSS / TAAU style) needs (Docs/Notes/temporal-upscaling-prereqs.md):
// the render-size / output-size split, the Halton sub-pixel jitter on the projection, camera motion
// vectors and the material texture mip bias; plus the per-frame decision whether the SDK upscaler
// (TemporalUpscaler) runs. DX12 raster path only (debt): the native backends return from Render()
// before this runs.
#include "Renderer/Runtime/Renderer.h"

#include "Common/Tools/DebugOutput.h"
#include "Renderer/Runtime/RendererPasses.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

namespace SasamiEngine::Renderer::Runtime
{
    namespace
    {
        // Radical inverse of index in the given base: Halton(1..n, 2) and Halton(1..n, 3) give the
        // FSR2 / UE TAA jitter pattern.
        float Halton(uint32_t index, uint32_t base)
        {
            float result = 0.0f;
            float fraction = 1.0f;
            while (index > 0u) {
                fraction /= static_cast<float>(base);
                result += fraction * static_cast<float>(index % base);
                index /= base;
            }
            return result;
        }

        // Row vector times row-major matrix, then the reverse-Z / +y-up NDC to UV mapping.
        void ProjectToUv(const float point[4], const float m[16], float outUv[2], float* outClip = nullptr)
        {
            float clip[4] = {};
            for (int column = 0; column < 4; ++column) {
                for (int row = 0; row < 4; ++row) {
                    clip[column] += point[row] * m[row * 4 + column];
                }
            }
            outUv[0] = clip[0] / clip[3] * 0.5f + 0.5f;
            outUv[1] = clip[1] / clip[3] * -0.5f + 0.5f;
            if (outClip) {
                std::memcpy(outClip, clip, sizeof(clip));
            }
        }
    }

    std::string RenderEngine::RunTemporalUpscaleSelfTest() const
    {
        // Halton(2,3) values FSR2's jitter table starts with.
        if (std::fabs(Halton(1u, 2u) - 0.5f) > 1e-6f || std::fabs(Halton(2u, 2u) - 0.25f) > 1e-6f ||
            std::fabs(Halton(1u, 3u) - 1.0f / 3.0f) > 1e-6f || std::fabs(Halton(2u, 3u) - 2.0f / 3.0f) > 1e-6f) {
            return "ERR halton";
        }
        // Jitter on the current camera: a world point must move by exactly the jitter in UV, and
        // MotionVector_PS's math (jittered unproject, unjittered reproject, minus jitter) must give 0
        // for a camera that did not move.
        constexpr float WIDTH = 1920.0f;
        constexpr float HEIGHT = 1080.0f;
        const float jitterPixels[2] = { 0.25f, -0.125f };
        CameraState camera = m_cameraState;
        camera.ApplyJitter(2.0f * jitterPixels[0] / WIDTH, -2.0f * jitterPixels[1] / HEIGHT);
        const float* unjittered = camera.GetUnjitteredPV();
        float invUnjittered[16];
        if (!Math::Invert4x4(unjittered, invUnjittered)) {
            return "ERR camera matrix not invertible";
        }
        const float ndc[4] = { 0.3f, -0.2f, 0.5f, 1.0f };
        float world[4] = {};
        for (int column = 0; column < 4; ++column) {
            for (int row = 0; row < 4; ++row) {
                world[column] += ndc[row] * invUnjittered[row * 4 + column];
            }
        }
        float uvUnjittered[2];
        float uvJittered[2];
        float clipJittered[4];
        ProjectToUv(world, unjittered, uvUnjittered);
        ProjectToUv(world, camera.GetPV(), uvJittered, clipJittered);
        const float jitterUv[2] = { jitterPixels[0] / WIDTH, jitterPixels[1] / HEIGHT };
        const float shiftError = std::max(std::fabs(uvJittered[0] - uvUnjittered[0] - jitterUv[0]),
                                          std::fabs(uvJittered[1] - uvUnjittered[1] - jitterUv[1]));

        const float ndcJittered[4] = { uvJittered[0] * 2.0f - 1.0f, (1.0f - uvJittered[1]) * 2.0f - 1.0f,
                                       clipJittered[2] / clipJittered[3], 1.0f };
        float worldBack[4] = {};
        for (int column = 0; column < 4; ++column) {
            for (int row = 0; row < 4; ++row) {
                worldBack[column] += ndcJittered[row] * camera.GetInvPV()[row * 4 + column];
            }
        }
        float uvPrevious[2];
        ProjectToUv(worldBack, unjittered, uvPrevious);
        const float motionError = std::max(std::fabs(uvPrevious[0] - (uvJittered[0] - jitterUv[0])),
                                           std::fabs(uvPrevious[1] - (uvJittered[1] - jitterUv[1])));

        char message[160];
        const bool ok = shiftError < 1e-5f && motionError < 1e-5f;
        std::snprintf(message, sizeof(message), "%s selftest shiftErr=%.2e mvErr=%.2e",
                      ok ? "OK" : "ERR", shiftError, motionError);
        return message;
    }

    float RenderEngine::GetEffectiveRenderScale() const
    {
        // A probe capture renders cube faces whose size EndReflectionProbeFrame checks against m_viewport,
        // and the hardware ray tracing path runs none of the raster passes these inputs are for.
        if (IsTemporalUpscaleSuspended() || !std::isfinite(m_settings.renderScale)) {
            return 1.0f;
        }
        return std::clamp(m_settings.renderScale, 0.25f, 1.0f);
    }

    bool RenderEngine::IsTemporalUpscaleSuspended() const
    {
        // With the view output on, the presenter resizes to the face size while a capture is still queued
        // (GetViewOutputSizeOverride), so the targets it makes must already be at scale 1.
        UINT faceWidth = 0u;
        UINT faceHeight = 0u;
        return m_reflectionProbes.IsCapturing() || GetViewOutputSizeOverride(faceWidth, faceHeight) ||
               m_settings.renderPathMode == RenderPathMode::HardwareRayTracing;
    }

    void RenderEngine::BeginTemporalUpscaleFrame()
    {
        const bool suspended = IsTemporalUpscaleSuspended();
        m_temporalUpscalerActive = false;

        // render.upscale, the probe restore and leaving the ray tracing path all land here: re-apply the size
        // whenever the scale the targets were built with is not the one wanted now. During a probe capture
        // the capture owns the size; on the ray tracing path GetEffectiveRenderScale() is 1.
        if (!m_reflectionProbes.IsCapturing() && m_outputWidth > 0u && m_outputHeight > 0u &&
            GetEffectiveRenderScale() != m_appliedRenderScale) {
            ApplyRenderSize(m_outputWidth, m_outputHeight);
            char message[160];
            std::snprintf(message, sizeof(message),
                          "Renderer::BeginTemporalUpscaleFrame: render %ux%u for output %ux%u (scale %.3f)\n",
                          static_cast<unsigned>(m_viewport.Width), static_cast<unsigned>(m_viewport.Height),
                          m_outputWidth, m_outputHeight, m_appliedRenderScale);
            DebugLog(message);
        }

        const float renderWidth = m_viewport.Width;
        const float renderHeight = m_viewport.Height;
        if (renderWidth <= 0.0f || renderHeight <= 0.0f) {
            return;
        }

        // Jitter (FSR2 convention): offset in render pixels, phases = 8 * (output / render)^2.
        if (m_settings.temporalJitter && !suspended) {
            const float ratio = static_cast<float>(m_outputWidth) / renderWidth;
            m_jitterPhaseCount = std::max(1u, static_cast<uint32_t>(std::ceil(8.0f * ratio * ratio)));
            const uint32_t phase = (m_jitterFrameIndex++ % m_jitterPhaseCount) + 1u;
            m_jitterPixels[0] = Halton(phase, 2u) - 0.5f;
            m_jitterPixels[1] = Halton(phase, 3u) - 0.5f;
            m_cameraState.ApplyJitter(2.0f * m_jitterPixels[0] / renderWidth,
                                      -2.0f * m_jitterPixels[1] / renderHeight);
        } else if (m_jitterPhaseCount != 0u) {
            // Only after a jittered frame, so the default path keeps CameraState's own inverse untouched.
            m_cameraState.ApplyJitter(0.0f, 0.0f);
            m_jitterPhaseCount = 0u;
            m_jitterPixels[0] = 0.0f;
            m_jitterPixels[1] = 0.0f;
        }

        // Negative below full resolution, so the GBuffer picks the mips the output resolution would.
        const float mipBias = (m_outputWidth > 0u && renderWidth < static_cast<float>(m_outputWidth))
            ? std::log2(renderWidth / static_cast<float>(m_outputWidth))
            : 0.0f;
        m_lightSystem.SetTextureMipBias(mipBias);

        const bool motionVectors = m_settings.motionVectors && !suspended;
        if (motionVectors && !m_passes.motionVectorRenderPass) {
            m_passes.motionVectorRenderPass = std::make_shared<MotionVectorRenderPass>();
        }
        MotionVectorRenderPass* pass = m_passes.motionVectorRenderPass.get();
        if (pass) {
            bool active = motionVectors;
            if (active && !HasRenderPass(pass->Tag())) {
                static bool s_insertFailureLogged = false;
                if (m_passRegistry.AddPassBefore("PostProcess", m_passes.motionVectorRenderPass).IsValid()) {
                    s_insertFailureLogged = false;
                } else {
                    active = false;
                    if (!s_insertFailureLogged) {
                        DebugLog("Renderer::BeginTemporalUpscaleFrame: failed to insert MotionVectors before "
                                 "PostProcess (anchor pass not found).\n");
                        s_insertFailureLogged = true;
                    }
                }
            }
            if (active) {
                active = pass->EnsureResources(*m_device,
                    [this](UINT count, CpuDescriptorHandle& outCpu, GpuDescriptorHandle& outGpu) {
                        return m_srvAllocator.Allocate(count, outCpu, outGpu);
                    },
                    static_cast<UINT>(renderWidth), static_cast<UINT>(renderHeight));
            }
            pass->SetActive(active);
            if (active) {
                const float jitterUv[2] = { m_jitterPixels[0] / renderWidth, m_jitterPixels[1] / renderHeight };
                pass->SetFrameData(m_prevUnjitteredPV, m_cameraState.GetInvPV(), jitterUv,
                                   m_motionVectorHistoryValid);
            }
        }

        // SDK upscaler (TemporalUpscaler, run by ToneMapSceneColor): only with this frame's jitter and motion
        // vectors. Its history restarts whenever the motion vectors have no previous frame either.
        const bool upscalerWanted = m_settings.temporalUpscaler != TemporalUpscalerKind::None &&
                                    m_jitterPhaseCount != 0u && pass && pass->IsActive();
        if (upscalerWanted && !m_temporalUpscaler) {
            m_temporalUpscaler = std::make_shared<TemporalUpscaler>();
        }
        if (m_temporalUpscaler) {
            m_temporalUpscalerActive = m_temporalUpscaler->Prepare(*m_device,
                [this](UINT count, CpuDescriptorHandle& outCpu, GpuDescriptorHandle& outGpu) {
                    return m_srvAllocator.Allocate(count, outCpu, outGpu);
                },
                upscalerWanted ? m_settings.temporalUpscaler : TemporalUpscalerKind::None,
                static_cast<UINT>(renderWidth), static_cast<UINT>(renderHeight), m_outputWidth, m_outputHeight);
        }
        m_temporalUpscalerReset = !m_motionVectorHistoryValid;
        if (m_passes.postProcessRenderPass) {
            m_passes.postProcessRenderPass->SetReadsSceneDepth(m_temporalUpscalerActive);
        }

        // The face camera of a capture is not a previous frame of the user's view (and the ray tracing path
        // writes no motion vectors to continue from).
        if (suspended) {
            m_motionVectorHistoryValid = false;
        } else {
            std::memcpy(m_prevUnjitteredPV, m_cameraState.GetUnjitteredPV(), sizeof(m_prevUnjitteredPV));
            m_motionVectorHistoryValid = true;
        }
    }

    RenderEngine::TemporalUpscaleState RenderEngine::GetTemporalUpscaleState() const
    {
        TemporalUpscaleState state;
        state.renderWidth = static_cast<UINT>(m_viewport.Width);
        state.renderHeight = static_cast<UINT>(m_viewport.Height);
        state.outputWidth = m_outputWidth;
        state.outputHeight = m_outputHeight;
        state.jitterPixels[0] = m_jitterPixels[0];
        state.jitterPixels[1] = m_jitterPixels[1];
        state.jitterPhaseCount = m_jitterPhaseCount;
        state.mipBias = m_lightSystem.GetTextureMipBias();
        state.motionVectorsActive = m_passes.motionVectorRenderPass && m_passes.motionVectorRenderPass->IsActive();
        state.upscalerActive = m_temporalUpscalerActive;
        return state;
    }

    std::string RenderEngine::GetTemporalUpscalerStatus() const
    {
        const std::string status = m_temporalUpscaler ? m_temporalUpscaler->GetStatus() : std::string("off");
        if (status == "off" && m_settings.temporalUpscaler != TemporalUpscalerKind::None) {
            return "off: needs render.upscale jitter 1 and mv 1 on the DX12 raster path";
        }
        return status;
    }
}
