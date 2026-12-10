#pragma once

#include "Renderer/Passes/Core/IRenderPass.h"
#include "Renderer/Passes/Core/RenderPassSetupContext.h"
#include "Renderer/Clouds/CloudNoiseTextures.h"

namespace SasamiEngine::inline Renderer
{
    // Volumetric cloud render pass.
    //
    // Renders a raymarched cloud layer over the existing sky background using
    // path-tracing style single scattering (Beer-Lambert + Henyey-Greenstein).
    // Draws a fullscreen triangle at NDC z=1 with alpha blending and a
    // depth test (LESS_EQUAL, no write) so it composites only on sky pixels.
    //
    // Parameters (adjustable at runtime via setters):
    //   cloudCover     Efraction of sky covered [0..1]  (default 0.45)
    //   cloudDensity   Eoverall optical thickness scale  (default 2.0)
    //   windSpeed      Eanimation speed in m/s           (default 8.0)
    //   cloudBaseAlt   Ecloud layer base altitude in m   (default 1500)
    //   cloudTopAlt    Ecloud layer top  altitude in m   (default 5000)
    //
    // Density source (CL-1, 2026-11-03): NoiseMode::Texture reads the baked Nubis noise
    // (CloudNoiseTextures: Perlin-Worley shape 128^3, Worley detail 32^3, weather map 512^2;
    // Schneider 2015 / GPU Pro 7 ch. 4.2); NoiseMode::Hash is the old per-sample hash FBM +
    // Worley, kept for A/B. Texture mode falls back to Hash until the bake has been uploaded.
    enum class CloudNoiseMode : uint32_t
    {
        Hash = 0,
        Texture = 1,
    };

    struct CloudNoiseShapeSettings
    {
        float shapeTileMetres = 9000.0f;    // horizontal and vertical period of the 128^3 shape tile
        float detailTileMetres = 900.0f;    // period of the 32^3 detail tile
        float weatherTileMetres = 60000.0f; // period of the weather map
        float erosion = 0.35f;              // detail erosion strength (GPU Pro 7 uses 0.2 at the base)
    };

    // Lighting and horizon handling of the texture mode (CL-1b / CL-1c / CL-2, 2026-12-10). Each has an
    // off value that gives back the CL-1 look: octaves=1, fadeMetres=0, temporalJitter=false, skyAmbient=false.
    // Hash mode always draws as before (one octave, no fade, fixed jitter, the constant ambient).
    struct CloudLightingSettings
    {
        uint32_t octaves = 3;         // sun scattering octaves (Wrenninge 2013 / Hillaire 2016, a = b = c = 0.5); 1..4
        float fadeMetres = 60000.0f;  // march ends here; samples fade to the sky from half of it (0 = off, 100 km march)
        bool temporalJitter = false;  // IGN start offset moves each frame (for TAA to average; flickers without it)
        bool skyAmbient = true;       // top / base ambient from the environment SH or render.skyambient, else constant
        float ambientScale = 1.0f;    // x the sky ambient (not the constant)
    };

    // Where the last frame's ambient came from.
    enum class CloudAmbientSource : uint32_t
    {
        Constant = 0,    // the CL-1 bluish constant
        EnvironmentSh,   // skybox diffuse SH: upper / lower hemisphere mean radiance
        Hemisphere,      // render.skyambient sky / ground colours x intensity
    };

    class VolumetricCloudRenderPass : public IRenderPass
    {
    public:
        std::string_view Tag()      const override { return "VolumetricCloud"; }
        std::string_view PhaseTag() const override { return "Scene"; }

        void BuildRequirements(RenderPassRequirementBuilder& builder) const override;
        void Setup(RenderGraphBuilder& builder) const override;
        bool Execute(const RenderPassContextView& context) const override;

        bool IsEnabled()       const { return m_enabled; }
        void SetEnabled(bool e)      { m_enabled = e; }

        // Cloud parameters.
        float GetCloudCover()   const { return m_cloudCover;   }
        float GetCloudDensity() const { return m_cloudDensity; }
        float GetWindSpeed()    const { return m_windSpeed;     }
        float GetCloudBaseAlt() const { return m_cloudBaseAlt; }
        float GetCloudTopAlt()  const { return m_cloudTopAlt;  }

        void SetCloudCover(float v)    { m_cloudCover    = v; }
        void SetCloudDensity(float v)  { m_cloudDensity  = v; }
        void SetWindSpeed(float v)     { m_windSpeed     = v; }
        void SetCloudBaseAlt(float v)  { m_cloudBaseAlt  = v; }
        void SetCloudTopAlt(float v)   { m_cloudTopAlt   = v; }

        CloudNoiseMode GetNoiseMode() const { return m_noiseMode; }
        void SetNoiseMode(CloudNoiseMode mode) { m_noiseMode = mode; }
        const CloudNoiseShapeSettings& GetNoiseShape() const { return m_noiseShape; }
        void SetNoiseShape(const CloudNoiseShapeSettings& s) { m_noiseShape = s; }
        const CloudLightingSettings& GetLighting() const { return m_lighting; }
        void SetLighting(const CloudLightingSettings& s) { m_lighting = s; }

        // Ambient of the last Execute: source and the top / base radiance sent to the shader.
        CloudAmbientSource GetLastAmbientSource() const { return m_lastAmbientSource; }
        const float* GetLastAmbientTop() const { return m_lastAmbientTop; }
        const float* GetLastAmbientBottom() const { return m_lastAmbientBottom; }

        // Owned here; the renderer initializes and ticks it (see Renderer::TickVolumetricCloudNoise).
        Clouds::CloudNoiseTextures& GetNoiseTextures() { return m_noise; }
        const Clouds::CloudNoiseTextures& GetNoiseTextures() const { return m_noise; }

        // True when the last Execute drew with the baked textures.
        bool UsedTextureNoiseLastFrame() const { return m_usedTextureNoise; }

    private:
        Clouds::CloudNoiseTextures m_noise;
        CloudNoiseMode m_noiseMode = CloudNoiseMode::Texture;
        CloudNoiseShapeSettings m_noiseShape;
        CloudLightingSettings m_lighting;
        mutable bool m_usedTextureNoise = false;
        mutable uint32_t m_jitterFrame = 0;
        mutable CloudAmbientSource m_lastAmbientSource = CloudAmbientSource::Constant;
        mutable float m_lastAmbientTop[3] = {};
        mutable float m_lastAmbientBottom[3] = {};
        bool  m_enabled      = false;
        float m_cloudCover   = 0.45f;
        float m_cloudDensity = 2.0f;
        float m_windSpeed    = 8.0f;
        float m_cloudBaseAlt = 1500.0f;
        float m_cloudTopAlt  = 5000.0f;
    };
}
