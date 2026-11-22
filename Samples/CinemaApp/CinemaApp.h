#pragma once

#include "IApplication.h"
#include "Object/Camera.h"
#include "Object/StaticModel.h"
#include "../WaveApp/GerstnerWaveSet.h"
#include "../WaveApp/OceanSurfaceMesh.h"
#include "CameraPathKeyEditor.h"
#include "CameraSpline.h"
#include "CinemaCharacter.h"
#include "CinemaShot.h"
#include "CinemaDayCycle.h"
#include "CinemaSkyBaker.h"
#include "CinemaSunsetSky.h"
#include "LoopedRippleField.h"
#include "Renderer/Passes/Fluid/OceanSurfaceRenderPass.h"
#include "SurfFoamMesh.h"
#include "SurfFoamParticles.h"
#include "SurfFoamSprites.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
#include <boost/signals2/connection.hpp>

namespace SasamiEngine::Sample::Cinema
{
    // PV/movie sample (Discord 2026-10-27): a figure seated on the beach looking at the sea, filmed
    // from the side and recorded as a seamless loop. Stage 1: the frame of the app only -- beach,
    // a looping Gerstner sea (reused from WaveApp, wavelengths quantised to the loop), a placeholder
    // seat, the fixed side camera, a low sun, bloom, and `cinema.record`, which warms the foam up for
    // one loop and records exactly loopSeconds * fps frames with the UI hidden. The FFT sea, foam,
    // caustics and the character replace the placeholders in later stages.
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
        std::string SurfCommand(ApplicationCore& app, const std::vector<std::string>& args);
        std::string CharacterCommand(ApplicationCore& app, const std::vector<std::string>& args);
        bool BuildCharacter(ApplicationCore& app, std::string& error);
        void WriteSurfFoamVertices(ApplicationCore& app);
        void ApplySky(ApplicationCore& app);
        std::string SkyCommand(ApplicationCore& app, const std::vector<std::string>& args);
        std::string PathCommand(ApplicationCore& app, const std::vector<std::string>& args);
        // Stage E2-1: the current camera as a path key.
        void LoadStarCatalog(ApplicationCore& app);
        CameraKey CurrentCameraKey(const ApplicationCore& app) const;
        // Moves the camera along the path at the loop time (outside Edit mode, while the path is on).
        void FollowCameraPath(ApplicationCore& app);
        // Stage E2-2a: the path as ImGui background lines + key markers (Edit mode, or always with m_cameraPathShow).
        void DrawCameraPath(ApplicationCore& app);
        void ConfigureRipples(ApplicationCore& app);
        void PushRipples(ApplicationCore& app);
        std::string RippleCommand(ApplicationCore& app, const std::vector<std::string>& args);
        std::string CausticCommand(ApplicationCore& app, const std::vector<std::string>& args);
        std::string OceanCommand(const std::vector<std::string>& args);
        std::string TimeCommand(ApplicationCore& app, const std::vector<std::string>& args);
        void TickDayCycle(ApplicationCore& app, float deltaTime);
        void ApplyDayLight(ApplicationCore& app, const DayCycleLight& light);
        void ApplyBakedSky(ApplicationCore& app, SunsetSky&& sky, float hour);
        SkyBakeRequest MakeSkyRequest(float hour) const;
        // Stage TD-2: the GPU atmosphere settings for this hour (sun + moon + stars), sent every frame.
        void ApplyGpuSky(ApplicationCore& app, float hour);
        void DisableGpuSky(ApplicationCore& app);
        void SetGpuSky(ApplicationCore& app, bool on);
        void SetDayCycle(ApplicationCore& app, bool on);
        static std::string UnderwaterCommand(ApplicationCore& app, const std::vector<std::string>& args);

        std::vector<boost::signals2::scoped_connection> m_inputConnections;
        Camera* m_camera = nullptr;
        // Stage E2-1: closed camera path, one lap per wave loop (m_shot.loopSeconds), so a recording of one loop
        // is a seamless camera loop too. Saved next to the exe by default.
        CameraSpline m_cameraPath;
        bool m_cameraPathOn = false;
        bool m_cameraPathShow = false;   // also outside Edit mode (hidden in recordings unless set)
        std::string m_cameraPathFile = "CinemaCameraPath.txt";
        // Stage E2-2b: click a key marker in Edit mode, then move/turn it with a gizmo.
        CameraPathKeyEditor m_keyEditor;
        StaticModel* m_beachModel = nullptr;
        StaticModel* m_waterModel = nullptr;
        StaticModel* m_seatModel = nullptr;
        // A VRoid avatar posed seated on the bench, looking out to sea (baked on the CPU, static).
        CinemaCharacter m_character;
        SitPoseParams m_sitPose = SitPoseParams::HugKnees();
        bool m_characterOn = true;
        float m_characterYawDeg = 0.0f;   // added to the seaward direction (downhill of the sand)
        // Knees hugged, on the sand ~4 m in front of the shot camera (Discord 2026-11-03); false = on the bench.
        bool m_characterOnGround = true;
        float m_characterGround[2] = { 19.6f, -5.0f };   // x, z on the sand
        std::string m_characterError;
        // Stage 4b: rocks in the surf and the whitewater grains thrown off them (SurfFoamParticles).
        StaticModel* m_rockModel = nullptr;
        StaticModel* m_surfFoamModel = nullptr;
        SurfFoamParticles m_surfFoam;
        SurfFoamMesh m_surfFoamMesh;
        size_t m_surfFoamMeshIndex = SIZE_MAX;
        bool m_surfFoamEnabled = true;
        float m_surfFoamPushMs = 0.0f;
        // Stage 4b-2: grains drawn as Akinci 2013-style sprites (FoamSpriteRenderPass); false = the 4b-1 octahedra.
        SurfFoamSprites m_surfFoamSprites;
        bool m_surfFoamUseSprites = true;
        bool m_surfFoamSpritesReady = false;

        CinemaShot m_shot;
        Wave::GerstnerWaveSet m_waves;
        Wave::OceanSurfaceMesh m_ocean;
        float m_loopError = 0.0f;     // MeasureLoopHeightError of m_waves, m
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
        // Stage 4d: single-scattering sunset sky baked into the skybox; the sun light colour is the same
        // atmosphere's transmittance toward the sun. Only the stats are kept, the pixels go to the renderer.
        SunsetSkySettings m_skySettings;
        float m_sunElevation = 0.16f;           // rad above the horizon (= DirectionalLight pitch)
        float m_skyTransmittance[3] = {};
        float m_skyMaxRadiance = 0.0f;
        float m_skyBuildMs = 0.0f;
        bool m_skyApplied = false;
        // Stage TD-1: time of day. Off by default (the fixed sunset above). While on, the light, exposure
        // and sky follow m_hour; the sky is re-baked in the background whenever the sun has moved.
        SunsetSkyAtmosphere m_atmosphere;
        CinemaDayCycle m_dayCycle;
        bool m_dayCycleOn = false;
        bool m_timePlaying = false;
        float m_hour = 17.6f;
        float m_dayStartHour = 6.0f;       // where an editor Play starts the day cycle (cinema.time start=)
        // Stage E1: the edit timeline, kept while an editor Play runs from the head of the shot.
        float m_editTime = 0.0f;
        float m_editHour = 17.6f;
        bool m_editScrubbed = false;       // the timeline moved in Edit: re-evaluate the waves
        float m_skyHour = -100.0f;         // hour of the sky currently in the skybox
        float m_skyMean = 0.0f;            // its mean luminance (exposure input)
        float m_skyApplyMs = 0.0f;
        float m_skyIblMs = 0.0f;           // background IBL generation of the last swapped sky         // CPU time of the last skybox swap (upload + refresh)
        float m_skyBakeLatencyMs = 100.0f; // wall time of the last background bake (prediction)
        uint32_t m_skySwaps = 0;
        CinemaSkyBaker m_skyBaker;         // after m_atmosphere: destroyed (joined) first
        // Stage TD-2: while the day cycle runs, the sky is the renderer's GPU atmosphere (re-rendered every frame,
        // no bake, no swap); false = the TD-1 background CPU bakes. The exposure needs a sky mean: since TD-3 it is
        // read back from the GPU sky cube (AtmosphereSkyStats::meanLuminance, a few frames old). m_gpuSkyMeanCpu
        // (cinema.sky mean cpu) brings back the 64x32 CPU single-scattering bake every kGpuSkyMeanHours, which
        // lacks the GPU's multiple scattering and reads darker; it also fills in until the first readback.
        bool m_gpuSky = true;
        bool m_gpuSkyMeanCpu = false;
        float m_starBrightness = 0.6f;
        uint32_t m_iblFacesPerFrame = 6;   // TD-3c: IBL convolution time slice (cinema.sky iblfaces=N)
        float m_starTwinkle = 0.15f;
        // TD-4a: per-pixel moon (cinema.sky moon ...): lit sphere with maria instead of a glowing disc in the cube.
        bool m_moonPerPixel = true;
        // rad: 2.2 deg across, ~4x the real 0.52 deg (a telephoto-sized moon for the shot; at the real size it
        // reads as a dot in the wide CinemaApp view).
        float m_moonRadius = 0.0192f;
        float m_moonRadiance = 2.0f;
        // TD-3e: BSC5 catalogue stars instead of the hashed field (cinema.sky catalog 0|1).
        bool m_starCatalog = true;
        bool m_starCatalogLoaded = false;
        std::string m_starCatalogInfo = "not loaded";      // TD-3b: scintillation sigma at the zenith (cinema.sky twinkle=)
        float m_gpuSkyMeanHour = -100.0f;
        float m_cpuSkyMean = 0.0f;         // last CPU 64x32 bake mean (A/B and fallback)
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
