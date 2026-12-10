#include "Renderer/Passes/Sky/VolumetricCloudRenderPass.h"
#include "Renderer/RenderGraph/RenderGraph.h"
#include "Renderer/Scene/Skybox.h"
import Sasami.Common;

namespace SasamiEngine::inline Renderer
{
    namespace
    {
        // CL-1 ambient: uniform bluish fill.
        constexpr float kConstantAmbient[3] = { 0.3f * 0.25f, 0.5f * 0.25f, 0.75f * 0.25f };

        // Cloud top / base ambient radiance. With the environment's diffuse SH (radiance projected on the
        // RendererMathUtility L2 basis, y = basis 1) the mean over the upper / lower hemisphere keeps only
        // two terms: c0 Y00 +- c1 0.488603 / 2 (the hemisphere mean of y is 1/2; the l = 2 terms average 0).
        // Both sources carry the render.skyambient intensity like the surfaces' sky ambient, so 0 darkens the
        // clouds' ambient too.
        CloudAmbientSource ComputeCloudAmbient(const CloudLightingSettings& lighting, const Skybox* skybox,
                                               const LightSystem& lightSystem, float top[3], float bottom[3])
        {
            if (lighting.skyAmbient && skybox != nullptr && skybox->HasDiffuseShCoefficients()) {
                const float (*sh)[3] = skybox->GetDiffuseShCoefficients();
                const float scale = lightSystem.GetSkyAmbientIntensity() * lighting.ambientScale;
                for (int c = 0; c < 3; ++c) {
                    const float mean = 0.282095f * sh[0][c];
                    const float tilt = 0.2443015f * sh[1][c];
                    top[c] = (std::max)(mean + tilt, 0.0f) * scale;
                    bottom[c] = (std::max)(mean - tilt, 0.0f) * scale;
                }
                return CloudAmbientSource::EnvironmentSh;
            }
            if (lighting.skyAmbient) {
                lightSystem.GetSkyAmbientHemisphere(top, bottom);
                for (int c = 0; c < 3; ++c) {
                    top[c] *= lighting.ambientScale;
                    bottom[c] *= lighting.ambientScale;
                }
                return CloudAmbientSource::Hemisphere;
            }
            for (int c = 0; c < 3; ++c) {
                top[c] = kConstantAmbient[c];
                bottom[c] = kConstantAmbient[c];
            }
            return CloudAmbientSource::Constant;
        }
    }

    void VolumetricCloudRenderPass::BuildRequirements(RenderPassRequirementBuilder& builder) const
    {
        builder.RequireRhiGraphicsBase();
        builder.RequireLightSystem();
        builder.RequireCameraPV();
        builder.RequireCameraPos();
        builder.RequireFrameConstants();
    }

    void VolumetricCloudRenderPass::Setup(RenderGraphBuilder& builder) const
    {
        builder.Read("SceneDepth");
        builder.Write("SceneColor");
        builder.UseColorTarget("SceneColor");
        // Depth-tested without writes (the VolumetricCloud PSO uses DepthWriteMask ZERO).
        builder.UseReadOnlyDepthTarget("SceneDepth");
        builder.DependsOnPrevious();
    }

    bool VolumetricCloudRenderPass::Execute(const RenderPassContextView& context) const
    {
        if (!m_enabled) {
            return true;
        }
        if (!context.IsSatisfied()) {
            DebugLog("VolumetricCloudRenderPass::Execute: runtime context is invalid.\n");
            return false;
        }

        const RenderPassExecutionPolicy& policy = context.Policy();

        // Skip in non-final-lit modes (GBuffer debug views show raw buffers).
        if (policy.gBufferDebugView != RendererEnums::GBufferDebugView::FinalLit) {
            return true;
        }

        const RenderPassFrameInputs& inputs = context.Inputs();

        if (!inputs.camera.invPv) {
            DebugLog("VolumetricCloudRenderPass::Execute: cameraInvPV is null.\n");
            return false;
        }

        auto*                     enc = inputs.execution.commandEncoder;
        RenderPipelineStateCache& psc = *inputs.execution.pipelineStateCache;

        // --- Root signature / PSO ---
        enc->SetGraphicsPipelineLayout(psc.GetVolumetricCloudLayout());
        enc->SetGraphicsPipeline(psc.GetVolumetricCloudPipeline());

        // --- Viewport / scissor ---
        enc->SetViewports(reinterpret_cast<const RhiViewport*>(inputs.execution.viewport), 1);
        enc->SetScissors(reinterpret_cast<const RhiRect*>(inputs.execution.scissorRect), 1);
        enc->SetPrimitiveTopology(RhiPrimitiveTopology::TriangleList);

        // --- Build VolumetricCloudCB packed into PushCameraCB slots ---
        // mvp  [16]     = invVP  (for world-space ray reconstruction)
        // world[0..3]   = camPos.xyz, sceneTime
        // world[4..7]   = sunDir.xyz (toward sun), sunIntensity
        // world[8..11]  = sunColor.rgb, cloudCover
        // world[12..15] = cloudDensity, windSpeed, cloudBaseAlt, cloudTopAlt
        // extra0[4]     = viewportWidth, viewportHeight, 0, 0
        // extra1[4]     = noise tile scales + erosion (below)
        // extra2[4]     = noise mode

        const RenderDirectionalLight& light = inputs.lighting.lightSystem->GetDirectionalLightSettings();
        float lightFwd[3] = {};
        Math::DirectionFromYawPitch(light.yaw, light.pitch, lightFwd);

        const float world[16] = {
            inputs.camera.pos[0], inputs.camera.pos[1], inputs.camera.pos[2], inputs.sceneTimeSec,
            -lightFwd[0],          -lightFwd[1],          -lightFwd[2],         light.intensity,
            light.color[0],        light.color[1],         light.color[2],      m_cloudCover,
            m_cloudDensity,        m_windSpeed,             m_cloudBaseAlt,      m_cloudTopAlt,
        };
        const float extra0[4] = {
            inputs.execution.viewport ? inputs.execution.viewport->Width  : 1.0f,
            inputs.execution.viewport ? inputs.execution.viewport->Height : 1.0f,
            0.0f, 0.0f
        };
        // The PS declares the noise table, so it must always be bound (an unbound table hung the
        // GPU for the skybox star catalogue even with the branch not taken). Without it, skip.
        if (!m_noise.IsInitialized()) {
            m_usedTextureNoise = false;
            return true;
        }
        const bool useTexture = m_noiseMode == CloudNoiseMode::Texture && m_noise.IsReady();
        m_usedTextureNoise = useTexture;
        // extra1 = 1/shapeTile, 1/detailTile, 1/weatherTile, erosion (all in metres)
        // extra2 = noise mode (0 hash, 1 texture), sun octaves, fade end (m, 0 = off), jitter frame
        // extra3 / extra4 = ambient radiance at the layer top / base
        const float extra1[4] = {
            1.0f / m_noiseShape.shapeTileMetres, 1.0f / m_noiseShape.detailTileMetres,
            1.0f / m_noiseShape.weatherTileMetres, m_noiseShape.erosion,
        };
        // Hash mode keeps the CL-1 look; the CloudLightingSettings apply to the texture mode only.
        CloudLightingSettings lighting = m_lighting;
        if (!useTexture) {
            lighting = CloudLightingSettings{ 1u, 0.0f, false, false, 1.0f };
        }
        if (lighting.temporalJitter) {
            m_jitterFrame = (m_jitterFrame + 1u) % 64u;
        }
        m_lastAmbientSource = ComputeCloudAmbient(lighting, inputs.skybox, *inputs.lighting.lightSystem,
                                                  m_lastAmbientTop, m_lastAmbientBottom);
        const float extra2[4] = {
            useTexture ? 1.0f : 0.0f, static_cast<float>(std::clamp(lighting.octaves, 1u, 4u)),
            (std::max)(lighting.fadeMetres, 0.0f), lighting.temporalJitter ? static_cast<float>(m_jitterFrame) : 0.0f,
        };
        const float extra3[4] = { m_lastAmbientTop[0], m_lastAmbientTop[1], m_lastAmbientTop[2], 0.0f };
        const float extra4[4] = { m_lastAmbientBottom[0], m_lastAmbientBottom[1], m_lastAmbientBottom[2], 0.0f };

        const RhiGpuAddress cbGpu =
            inputs.execution.frameConstants->PushCameraCB(inputs.camera.invPv,  // as mvp slot = invVP
                                                          world,
                                                          extra0,
                                                          extra1,
                                                          extra2,
                                                          extra3,
                                                          extra4);
        if (cbGpu != 0) {
            // Root param 0 = CBV b0 in the VolumetricCloud root signature.
            enc->SetGraphicsConstantBufferView(0, cbGpu);
        }
        enc->SetGraphicsDescriptorTable(1, { m_noise.GetTable().ptr });

        // --- Fullscreen triangle (no VB/IB needed) ---
        enc->Draw({3u, 1u, 0u, 0u});

        return true;
    }
}
