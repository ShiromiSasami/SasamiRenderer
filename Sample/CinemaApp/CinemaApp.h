#pragma once

#include "IApplication.h"
#include "Object/Camera.h"
#include "Object/StaticModel.h"
#include "Application/RenderTypes/Ocean.h"
#include "CinemaCameraPath.h"
#include "CinemaCharacter.h"
#include "CinemaMotionActor.h"
#include "CinemaShot.h"
#include "CinemaSkyController.h"
#include "CinemaSurfFoam.h"
#include "LoopedRippleField.h"
#include "Application/RenderTypes/Graphics.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
#include <boost/signals2/connection.hpp>

namespace SasamiEngine::Sample::Cinema
{
    // PV/movie sample (Discord 2026-10-27): a figure seated on the beach looking at the sea, filmed
    // from the side and recorded as a seamless loop. Stage 1: the frame of the app only -- beach,
    // a looping Gerstner sea (from the common ocean module, wavelengths quantised to the loop), a placeholder
    // seat, the fixed side camera, a low sun, bloom, and `cinema.record`, which warms the foam up for
    // one loop and records exactly loopSeconds * fps frames with the UI hidden. The FFT sea, foam,
    // caustics and the character replace the placeholders in later stages. The sky / time of day
    // (CinemaSkyController), the surf foam (CinemaSurfFoam) and the camera path (CinemaCameraPath) are parts
    // of their own; this class owns the shot, the sea, the character and the models.
    class CinemaApp : public IApplication
    {
    public:
        void OnInit(ApplicationCore& app) override;
        void OnUpdate(ApplicationCore& app, float deltaTime) override;
        void OnRender(ApplicationCore& app) override;
        void OnShutdown(ApplicationCore& app) override;
        void OnEditorModeChanged(ApplicationCore& app, EditorMode from, EditorMode to) override;

    private:
        void ApplyShotCamera();
        void RebuildWaves();
        void StepOcean(float dt);
        void PushWaterMesh(ApplicationCore& app);
        bool WriteWaterVertices(ApplicationCore& app);
        // Stage 4e-2: the displaced heights of the ocean grid for the receiver-side caustics.
        bool UploadWaterHeights(ApplicationCore& app);
        void WarmUpOcean();
        void RegisterCommands(ApplicationCore& app);
        std::string StatusLine() const;
        std::string RecordCommand(ApplicationCore& app, const std::vector<std::string>& args);
        void DrawCinemaTab(ApplicationCore& app);
        std::string WaterCommand(ApplicationCore& app, const std::vector<std::string>& args);
        std::string CharacterCommand(ApplicationCore& app, const std::vector<std::string>& args);
        bool BuildCharacter(ApplicationCore& app, std::string& error);
        std::string MotionCommand(ApplicationCore& app, const std::vector<std::string>& args);
        void ConfigureRipples(ApplicationCore& app);
        void PushRipples(ApplicationCore& app);
        std::string RippleCommand(ApplicationCore& app, const std::vector<std::string>& args);
        std::string CausticCommand(ApplicationCore& app, const std::vector<std::string>& args);
        std::string OceanCommand(const std::vector<std::string>& args);
        std::string WavesCommand(const std::vector<std::string>& args);
        CinemaSkyController::LoopClock SkyClock() const { return { m_time, m_shot.loopSeconds }; }
        static std::string UnderwaterCommand(ApplicationCore& app, const std::vector<std::string>& args);

        std::vector<boost::signals2::scoped_connection> m_inputConnections;
        Camera* m_camera = nullptr;
        // Stage E2: closed camera path, one lap per wave loop (m_shot.loopSeconds).
        CinemaCameraPath m_cameraPath;
        StaticModel* m_beachModel = nullptr;
        StaticModel* m_waterModel = nullptr;
        StaticModel* m_seatModel = nullptr;
        // A VRoid avatar posed seated on the bench, looking out to sea (baked on the CPU, static).
        CinemaCharacter m_character;
        CinemaMotionActor m_motion;   // cinema.motion: Kimodo BVH on the avatar (hides the seated one)
        SitPoseParams m_sitPose = SitPoseParams::HugKnees();
        bool m_characterOn = true;
        float m_characterYawDeg = 0.0f;   // added to the seaward direction (downhill of the sand)
        // Knees hugged, on the sand ~4 m in front of the shot camera (Discord 2026-11-03); false = on the bench.
        bool m_characterOnGround = true;
        float m_characterGround[2] = { 19.6f, -5.0f };   // x, z on the sand
        std::string m_characterError;
        // Stage 4b: rocks in the surf and the whitewater grains thrown off them.
        StaticModel* m_rockModel = nullptr;
        CinemaSurfFoam m_surfFoam;

        CinemaShot m_shot;
        Application::Ocean::GerstnerWaveSet m_waves;
        Application::Ocean::OceanSurfaceMesh m_ocean;
        float m_loopError = 0.0f;     // MeasureLoopHeightError of m_waves, m
        // 2026-11-11 (Work Hub "FF16-like sea"): JONSWAP bins split over Donelan-Banner directions with random
        // phases (WindWaveSpectrumSettings::directionalSamples); false = the older 4 swell waves, fixed directions.
        bool m_naturalWaves = true;
        uint32_t m_waveBins = 8;
        uint32_t m_waveDirections = 4;
        float m_waveSteepness = 0.75f;
        float m_waveChop = 0.0f;   // Tessendorf choppiness added to Finch's steepness/N (GerstnerWaveSet::SetChoppiness)
        uint32_t m_waveSeed = 1;
        float m_time = 0.0f;          // seconds within [0, loopSeconds)
        bool m_paused = false;
        size_t m_waterMeshIndex = SIZE_MAX;   // index in SceneSubmitter::GetMeshes(), found after the first submit
        float m_updateMs = 0.0f;
        float m_oceanMs = 0.0f;              // OceanSurfaceMesh::Update part of m_updateMs
        float m_pushMs = 0.0f;
        uint32_t m_fullPushes = 0;
        // Stage 4a: the sea is drawn by the renderer's forward OceanSurfaceRenderPass (Fresnel sky reflection,
        // GGX sun glint, refraction with Beer-Lambert depth absorption, foam). false = the stage-1 opaque
        // deferred mesh, kept for A/B (`cinema.water deferred`).
        bool m_forwardWater = true;
        bool m_forwardWaterFailed = false;     // SetOceanSurfaceMesh failed; do not retry every frame
        std::vector<Vertex> m_shadingVertices;  // PackOceanShadingVertices output
        std::vector<float> m_surfaceHeights;    // (resolution + 1)^2 vertex heights, row-major in z
        // Stage 4d / TD: sky, sun and time of day.
        CinemaSkyController m_sky;
        // Stage E1: the edit timeline, kept while an editor Play runs from the head of the shot.
        float m_editTime = 0.0f;
        bool m_editScrubbed = false;       // the timeline moved in Edit: re-evaluate the waves
        // Stage 4c: looping FFT ripples (LoopedRippleField) for per-pixel water normals; the Gerstner
        // mesh keeps the swell, which the foam grains and rocks sample.
        LoopedRippleField m_ripples;
        LoopedRippleSettings m_rippleSettings;
        OceanRippleParams m_rippleParams = MakeDefaultRippleParams();
        float m_ripplePushMs = 0.0f;
        bool m_rippleUploadFailed = false;

        static OceanRippleParams MakeDefaultRippleParams()
        {
            OceanRippleParams p;
            p.enabled = true;
            p.causticEnabled = true;   // stage 4e
            return p;
        }
    };
}
