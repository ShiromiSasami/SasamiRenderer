#pragma once

#include "Renderer/Passes/Core/IRenderPass.h"
#include "Renderer/Passes/Core/RenderPassSetupContext.h"
#include "Renderer/Clouds/CloudNoiseTextures.h"

namespace SasamiEngine::Renderer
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

        // Owned here; the renderer initializes and ticks it (see Renderer::TickVolumetricCloudNoise).
        Clouds::CloudNoiseTextures& GetNoiseTextures() { return m_noise; }
        const Clouds::CloudNoiseTextures& GetNoiseTextures() const { return m_noise; }

        // True when the last Execute drew with the baked textures.
        bool UsedTextureNoiseLastFrame() const { return m_usedTextureNoise; }

    private:
        Clouds::CloudNoiseTextures m_noise;
        CloudNoiseMode m_noiseMode = CloudNoiseMode::Texture;
        CloudNoiseShapeSettings m_noiseShape;
        mutable bool m_usedTextureNoise = false;
        bool  m_enabled      = false;
        float m_cloudCover   = 0.45f;
        float m_cloudDensity = 2.0f;
        float m_windSpeed    = 8.0f;
        float m_cloudBaseAlt = 1500.0f;
        float m_cloudTopAlt  = 5000.0f;
    };
}

// Same reason as the Foundation headers: the directive sits on
// SasamiEngine so that anything nested under it finds these names by enclosing-namespace lookup.
namespace SasamiEngine { using namespace Renderer; }
