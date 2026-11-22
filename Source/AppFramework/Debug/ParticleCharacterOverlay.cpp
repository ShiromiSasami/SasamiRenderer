#include "AppFramework/Debug/ParticleCharacterOverlay.h"
#include "AppFramework/Viewport/EngineViewport.h"

#include "AppFramework/ApplicationCore.h"
#include "AppFramework/Debug/WindFlowOverlay.h"
#include "AppFramework/Debug/WindOverlayProjection.h"
#include "AppFramework/Object/Camera.h"
#include "Renderer/ParticleCharacter/GpuMolecularBodyStream.h"
#include "Renderer/Runtime/Renderer.h"
#include "Renderer/Scene/RenderCameraProxy.h"
#include "imgui.h"
#include "Foundation/Tools/ScopedPerfTimer.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <limits>
#include <sstream>

namespace SasamiEngine::App::Debug
{
    namespace
    {
        constexpr float MAX_STEP_DT = 1.0f / 20.0f;
        constexpr float POINT_WORLD_SIZE = 0.012f;  // world size of one particle square, clamped in pixels below
        constexpr float MIN_POINT_PIXELS = 1.0f;
        constexpr float MAX_POINT_PIXELS = 4.0f;

        using Foundation::MillisecondsSince;

        // Bonded = warm orange, free = cool blue.
        ImU32 BondColor(float bond)
        {
            const float b = (std::min)((std::max)(bond, 0.0f), 1.0f);
            const float r = 0.35f + 0.65f * b;
            const float g = 0.55f + 0.15f * b;
            const float bl = 1.0f - 0.75f * b;
            return IM_COL32(static_cast<int>(r * 255.0f), static_cast<int>(g * 255.0f), static_cast<int>(bl * 255.0f), 230);
        }

        // Texture colour while bonded; a free particle drifts halfway to the free blue of BondColor, so
        // release stays visible.
        ImU32 TextureBondColor(uint32_t sample, float bond)
        {
            const float b = (std::min)((std::max)(bond, 0.0f), 1.0f);
            const float w = 0.5f * (1.0f - b);
            const float r = ((sample >> 0) & 0xFF) / 255.0f;
            const float g = ((sample >> 8) & 0xFF) / 255.0f;
            const float bl = ((sample >> 16) & 0xFF) / 255.0f;
            auto mix = [w](float a, float target) { return a + (target - a) * w; };
            return IM_COL32(static_cast<int>(mix(r, 0.35f) * 255.0f), static_cast<int>(mix(g, 0.55f) * 255.0f),
                            static_cast<int>(mix(bl, 1.0f) * 255.0f), 230);
        }
    }

    const char* MolecularForceName(Render::ParticleCharacter::MolecularForce force)
    {
        switch (force) {
        case Render::ParticleCharacter::MolecularForce::Swirl: return "swirl";
        case Render::ParticleCharacter::MolecularForce::Melt: return "melt";
        case Render::ParticleCharacter::MolecularForce::Wind: return "wind";
        default: return "scatter";
        }
    }

    bool ParseMolecularForce(const std::string& text, Render::ParticleCharacter::MolecularForce& out)
    {
        if (text == "scatter") { out = Render::ParticleCharacter::MolecularForce::Scatter; return true; }
        if (text == "swirl") { out = Render::ParticleCharacter::MolecularForce::Swirl; return true; }
        if (text == "melt") { out = Render::ParticleCharacter::MolecularForce::Melt; return true; }
        if (text == "wind") { out = Render::ParticleCharacter::MolecularForce::Wind; return true; }
        return false;
    }

    ParticleCharacterOverlay::ParticleCharacterOverlay() = default;
    ParticleCharacterOverlay::~ParticleCharacterOverlay() = default;

    std::string ParticleCharacterOverlay::Start(ApplicationCore& app, const ParticleCharacterViewSettings& settings)
    {
        Stop();
        if (!(settings.height > 0.0f) || settings.count == 0) {
            return "ERR height and count must be positive";
        }
        auto model = std::make_unique<ParticleCharacterModel>();
        std::string error;
        if (!LoadParticleCharacterModel(settings.model, settings.count, 1, settings.clip, *model, error, settings.even)) {
            return "ERR " + error;
        }
        m_model = std::move(model);
        m_view = settings;
        if (m_view.gpu) {
            m_view.sceneMesh = true;
        }

        // Model-space bounds of the first frame fix the world transform: feet on at[1], centred on at[0], at[2].
        m_scale = 1.0f;
        m_offset[0] = m_offset[1] = m_offset[2] = 0.0f;
        if (!EvaluateWorldTargets(0.0f)) {
            m_model.reset();
            return "ERR pose evaluation failed";
        }
        float bmin[3] = { (std::numeric_limits<float>::max)(), (std::numeric_limits<float>::max)(), (std::numeric_limits<float>::max)() };
        float bmax[3] = { -(std::numeric_limits<float>::max)(), -(std::numeric_limits<float>::max)(), -(std::numeric_limits<float>::max)() };
        for (size_t i = 0; i < m_targets.size(); i += 3) {
            for (int a = 0; a < 3; ++a) {
                bmin[a] = (std::min)(bmin[a], m_targets[i + a]);
                bmax[a] = (std::max)(bmax[a], m_targets[i + a]);
            }
        }
        const float modelHeight = bmax[1] - bmin[1];
        if (!(modelHeight > 0.0f)) {
            m_model.reset();
            return "ERR model has no height";
        }
        m_scale = settings.height / modelHeight;
        m_offset[0] = settings.at[0] - m_scale * 0.5f * (bmin[0] + bmax[0]);
        m_offset[1] = settings.at[1] - m_scale * bmin[1];
        m_offset[2] = settings.at[2] - m_scale * 0.5f * (bmin[2] + bmax[2]);
        EvaluateWorldTargets(0.0f);

        // Same parameterisation as pchar.sim, in world units of the scaled model.
        const float h = settings.height;
        m_settings = Render::ParticleCharacter::MolecularBodySettings{};
        m_settings.force = settings.force;
        m_settings.scatterSpeed = 1.5f * h;
        m_settings.gravity = 9.8f * h / 1.6f;
        m_settings.swirlRise = 0.5f * h;
        m_settings.floorY = settings.at[1];
        m_settings.centre[0] = settings.at[0];
        m_settings.centre[1] = settings.at[1];
        m_settings.centre[2] = settings.at[2];

        m_body.Reset(m_targets.data(), static_cast<uint32_t>(m_targets.size() / 3), 1);
        BuildParticleSampleColors(m_model->data, m_model->set, m_sampleColors, m_colorStats);
        m_time = 0.0f;
        m_sinceCycle = 0.0f;

        if (m_view.gpu) {
            Render::IRHIDevice* device = app.GetRenderer().GetRhiDevice();
            if (device == nullptr) {
                m_model.reset();
                return "ERR no RHI device";
            }
            const uint32_t n = m_body.Count();
            std::vector<Render::ParticleCharacter::MolecularParticleGpu> particles(n);
            for (uint32_t i = 0; i < n; ++i) {
                Render::ParticleCharacter::MolecularParticleGpu& p = particles[i];
                for (int a = 0; a < 3; ++a) {
                    p.position[a] = m_body.Positions()[static_cast<size_t>(i) * 3 + a];
                    p.velocity[a] = m_body.Velocities()[static_cast<size_t>(i) * 3 + a];
                }
                p.bond = m_body.Bonds()[i];
                p.delayHash = m_body.DelayHashes()[i];
                p.released = m_body.Released()[i];
                p.floorHits = 0;
                p.pad[0] = p.pad[1] = 0;
            }
            auto stream = std::make_unique<Render::ParticleCharacter::GpuMolecularBodyStream>();
            // + 2: ParticleCharacterSceneMesh's bounds vertices, so the buffer matches the mesh it replaces.
            if (!stream->Initialize(*device, particles, m_sampleColors.empty() ? nullptr : m_sampleColors.data(),
                                    n * Render::ParticleCharacter::GpuMolecularBodyStream::VERTICES_PER_PARTICLE + 2, error)) {
                m_model.reset();
                return "ERR " + error;
            }
            m_gpuStream = std::move(stream);
            m_gpuError.clear();
            m_gpuQueued = 0;
            m_gpuFieldUploads = 0;
            m_gpuStatsValid = false;
            m_gpuReadbackSequence = 0;
            m_goalChangedSinceQueue = false;
            m_hookApp = &app;
            app.GetRenderer().SetFrameComputeHook(Renderer::FrameComputeHookSlot::ParticleCharacter,
                                                  [this](Render::IRhiCommandEncoder& encoder) {
                                                      if (m_gpuStream) {
                                                          m_gpuStream->Record(encoder);
                                                      }
                                                  });
        }

        std::ostringstream out;
        out << std::fixed << std::setprecision(3);
        out << "OK model=" << settings.model << " particles=" << m_body.Count() << " scale=" << m_scale
            << " sampleMs=" << m_model->sampleMs << " bakeMs=" << m_model->bakeMs
            << " even=" << m_model->evenFactor << " candidates=" << m_model->elimination.candidates
            << " eliminateMs=" << m_model->elimination.eliminateMs
            << std::setprecision(5) << " nnMean=" << m_model->nnMean << " nnMin=" << m_model->nnMin
            << std::setprecision(3) << " clipDuration=" << m_model->clipDuration
            << " color=" << (m_view.textureColor ? "texture" : "bond") << " texturedMeshes=" << m_colorStats.texturedMeshes
            << " untexturedMeshes=" << m_colorStats.untexturedMeshes << " colorMs=" << m_colorStats.loadMs
            << " gpu=" << (m_view.gpu ? 1 : 0);
        return out.str();
    }

    void ParticleCharacterOverlay::StopGpu()
    {
        if (m_hookApp != nullptr) {
            // DX12 frees at once and the frames in flight still read the buffers.
            if (Render::IRHIDevice* device = m_hookApp->GetRenderer().GetRhiDevice()) {
                device->WaitForRhiIdle();
            }
            m_sceneMesh.DetachGpuGeometry(*m_hookApp);
            m_hookApp->GetRenderer().SetFrameComputeHook(Renderer::FrameComputeHookSlot::ParticleCharacter, nullptr);
            m_hookApp = nullptr;
        }
        m_gpuField.Release();
        m_gpuFieldGeneration = UINT64_MAX;
        m_gpuStream.reset();
    }

    void ParticleCharacterOverlay::SyncGpuWindField()
    {
        const WindFlowOverlay* wind = m_hookApp != nullptr ? &m_hookApp->GetWindFlowOverlay() : nullptr;
        const Render::Voxel::ProjectedWindField* projected = wind != nullptr ? wind->ProjectedField() : nullptr;
        const bool want = m_view.force == Render::ParticleCharacter::MolecularForce::Wind && projected != nullptr
                          && wind->Sdf() != nullptr;
        if (want && m_gpuField.IsValid() && m_gpuFieldGeneration == wind->Generation()) {
            return;
        }
        if (!want && !m_gpuField.IsValid()) {
            return;
        }
        Render::IRHIDevice* device = m_hookApp->GetRenderer().GetRhiDevice();
        if (device == nullptr) {
            return;
        }
        if (m_gpuField.IsValid()) {
            // DX12 frees at once and the frames in flight still read the old field.
            device->WaitForRhiIdle();
            m_gpuStream->SetWindField(nullptr);
            m_gpuField.Release();
        }
        m_gpuFieldGeneration = UINT64_MAX;
        if (!want) {
            return;
        }
        std::string error;
        if (!m_gpuField.Upload(*device, *wind->Sdf(), projected->Grid(), wind->Desc(), error)) {
            m_gpuError = error;
            return;
        }
        RhiGpuAddress addresses[Render::Voxel::GpuWindFieldBuffers::BUFFER_COUNT];
        for (uint32_t i = 0; i < Render::Voxel::GpuWindFieldBuffers::BUFFER_COUNT; ++i) {
            addresses[i] = m_gpuField.Address(i);
        }
        m_gpuStream->SetWindField(addresses);
        m_gpuFieldGeneration = wind->Generation();
        ++m_gpuFieldUploads;
    }

    std::string ParticleCharacterOverlay::Stop()
    {
        const bool wasRunning = IsRunning();
        StopGpu();
        m_model.reset();
        return wasRunning ? "OK stopped" : "OK not running";
    }

    std::string ParticleCharacterOverlay::Status() const
    {
        if (!IsRunning()) {
            return "OK running=0";
        }
        std::ostringstream out;
        out << std::fixed << std::setprecision(3);
        out << "OK running=1 model=" << m_view.model << " particles=" << m_body.Count()
            << " mode=" << MolecularForceName(m_view.force) << " color=" << (m_view.textureColor ? "texture" : "bond")
            << " goal=" << m_body.BondGoal();
        if (m_view.gpu) {
            // From the latest readback (every GPU_READBACK_INTERVAL steps, READ_LAG or more steps old).
            if (m_gpuStatsValid) {
                out << " meanBond=" << m_gpuMeanBond;
            } else {
                out << " meanBond=n/a";
            }
            out << " cycle=" << m_view.cycle << " time=" << m_time << " maxTargetDist=";
            if (m_gpuStatsValid && m_gpuMaxTargetDist >= 0.0f) {
                out << m_gpuMaxTargetDist;
            } else {
                out << "n/a";
            }
        } else {
            double bondSum = 0.0;
            for (float b : m_body.Bonds()) {
                bondSum += b;
            }
            const double meanBond = m_body.Count() > 0 ? bondSum / static_cast<double>(m_body.Count()) : 0.0;
            out << " meanBond=" << meanBond << " cycle=" << m_view.cycle << " time=" << m_time
                << " maxTargetDist=" << m_body.MaxTargetDistance(m_targets.data());
        }
        out << " stepMs=" << m_lastStepMs << " drawMs=" << m_lastDrawMs << " drawn=" << m_lastDrawn;
        out << " gpu=" << (m_view.gpu ? 1 : 0);
        if (m_view.gpu && m_gpuStream) {
            out << " gpuSteps=" << m_gpuStream->RecordedSteps() << " gpuDropped=" << m_gpuStream->DroppedSteps()
                << " gpuAttached=" << (m_sceneMesh.GpuAttached() ? 1 : 0) << " gpuReadbacks=" << m_gpuStream->ReadbackCount()
                << " gpuReadbackSeq=" << m_gpuReadbackSequence << " gpuReleased=" << m_gpuReleased
                << " gpuFloorHits=" << m_gpuFloorHits;
            if (!m_gpuError.empty()) {
                out << " gpuError=" << m_gpuError;
            }
        }
        out << " draw=" << (m_view.sceneMesh ? "mesh" : "imgui");
        if (m_view.sceneMesh && !m_view.gpu) {   // GPU mode never pushes (the value would be stale)
            out << " meshPushMs=" << m_sceneMesh.LastPushMs() << " meshPending=" << m_sceneMesh.PendingFrames();
        }
        if (m_view.chunk > 0.0f) {
            out << " chunk=" << m_view.chunk << " stiff=" << m_view.chunkStiffness << " clusters=" << m_chunks.ClusterCount()
                << " clustered=" << m_chunks.ClusteredParticles();
            if (m_view.gpu) {
                out << " rigidErr=";
                if (m_gpuRigidErr >= 0.0f) {
                    out << m_gpuRigidErr;
                } else {
                    out << "n/a";
                }
                out << " gpuChunkClusters=" << (m_gpuStream ? m_gpuStream->ChunkClusters() : 0u)
                    << " captureMs=" << m_lastChunkMs;
            } else {
                out << " rigidErr=" << m_lastChunkError << " chunkMs=" << m_lastChunkMs;
            }
        }
        if (m_view.force == Render::ParticleCharacter::MolecularForce::Wind) {
            out << " wind=" << m_view.wind[0] << "," << m_view.wind[1] << "," << m_view.wind[2];
            if (m_view.gpu) {
                const bool gusts = m_hookApp != nullptr && m_hookApp->GetWindFlowOverlay().GustSettings() != nullptr;
                out << " fieldSamples=n/a gpuField=" << (m_gpuField.IsValid() ? 1 : 0) << " gpuFieldUploads=" << m_gpuFieldUploads
                    << " gpuGusts=" << (m_gpuField.IsValid() && gusts ? 1 : 0);
            } else {
                out << " fieldSamples=" << m_lastFieldSamples << " uniformSamples=" << m_lastUniformSamples;
            }
        }
        return out.str();
    }

    bool ParticleCharacterOverlay::SetForce(Render::ParticleCharacter::MolecularForce force)
    {
        m_view.force = force;
        m_settings.force = force;
        return true;
    }

    void ParticleCharacterOverlay::SetBondGoal(float goal)
    {
        if (IsRunning()) {
            m_body.SetBondGoal(goal);
            m_goalChangedSinceQueue = true;
            m_sinceCycle = 0.0f;
        }
    }

    void ParticleCharacterOverlay::QueueGpuStep(float dt)
    {
        // Params as MolecularBody::Step would see them; the CPU body only keeps the goal clock.
        SyncGpuWindField();
        Render::ParticleCharacter::MolecularStepParamsGpu params = Render::ParticleCharacter::MakeMolecularStepParamsGpu(
            m_settings, dt, m_body.BondGoal(), m_body.SinceGoalChange(), m_body.Count(), m_goalChangedSinceQueue,
            m_view.wind);   // used outside the field
        if (m_gpuField.IsValid()) {
            const Render::Voxel::VoxelGridDesc& desc = m_gpuField.Desc();
            params.useField = 1;
            for (int c = 0; c < 3; ++c) {
                params.fieldOrigin[c] = desc.origin[c];
            }
            params.fieldVoxelSize = desc.voxelSize;
            params.fieldInvVoxelSize = 1.0f / desc.voxelSize;   // as GpuWindParticleStepper::MakeGpuParams
            params.fieldDimX = desc.dimX;
            params.fieldDimY = desc.dimY;
            params.fieldDimZ = desc.dimZ;
            if (const Render::Voxel::SdfWindSettings* gusts = m_hookApp->GetWindFlowOverlay().GustSettings()) {
                params.useGusts = 1;
                for (int c = 0; c < 3; ++c) {
                    params.gustWind[c] = gusts->wind[c];
                }
                params.gustRampWidth = gusts->rampWidth;
                params.gustTurbulence = gusts->turbulence;
                params.gustNoiseScale = gusts->noiseScale;
                params.gustTime = gusts->time;
                params.gustMaxSpeedScale = gusts->maxSpeedScale;
            }
        }
        Render::ParticleCharacter::MolecularExpandParamsGpu expand{};
        expand.count = m_body.Count();
        expand.radius = m_view.meshRadius;
        expand.textureColor = m_view.textureColor && !m_sampleColors.empty() ? 1u : 0u;
        std::string error;
        // Chunks (2b-3b): capture at the first released step, from the targets (the GPU positions are not on
        // the CPU; bonded particles sit within the spring lag of them), drop on re-forming.
        float chunkStiffness = 0.0f;
        if (m_view.chunk > 0.0f && m_body.BondGoal() < 0.5f) {
            if (!m_chunks.IsCaptured()) {
                const auto start = std::chrono::steady_clock::now();
                m_chunks.Capture(m_targets.data(), m_body.Count(), m_view.chunk);
                if (!m_gpuStream->SetChunks(m_chunks, error)) {
                    m_gpuError = error;
                }
                m_lastChunkMs = MillisecondsSince(start);
            }
            chunkStiffness = m_gpuStream->ChunkClusters() > 0 ? m_view.chunkStiffness : 0.0f;
        } else {
            m_chunks.Clear();
        }
        if (m_gpuStream->QueueStep(m_targets.data(), m_normals.data(), params, expand, error, chunkStiffness)) {
            m_goalChangedSinceQueue = false;
            m_gpuError.clear();
            if (++m_gpuQueued % GPU_READBACK_INTERVAL == 0) {
                const uint64_t sequence = m_gpuStream->RequestReadback();
                if (sequence != Render::ParticleCharacter::GpuMolecularBodyStream::NO_READBACK) {
                    m_readbackTargets[sequence % Render::ParticleCharacter::GpuMolecularBodyStream::READBACK_SLOTS] = m_targets;
                }
            }
        } else {
            m_gpuError = error;
        }
        m_body.AdvanceGoalClock(dt);
        ReadGpuStats();
    }

    void ParticleCharacterOverlay::ReadGpuStats()
    {
        uint64_t sequence = 0;
        if (!m_gpuStream->ReadLatest(m_gpuReadback, sequence)) {
            return;
        }
        const std::vector<float>& targets =
            m_readbackTargets[sequence % Render::ParticleCharacter::GpuMolecularBodyStream::READBACK_SLOTS];
        double bondSum = 0.0;
        float maxDist = 0.0f;
        uint32_t released = 0;
        uint64_t floorHits = 0;
        const bool haveTargets = targets.size() == m_gpuReadback.size() * 3;
        for (size_t i = 0; i < m_gpuReadback.size(); ++i) {
            const Render::ParticleCharacter::MolecularParticleGpu& p = m_gpuReadback[i];
            bondSum += p.bond;
            released += p.released != 0 ? 1u : 0u;
            floorHits += p.floorHits;
            if (haveTargets) {
                const float dx = p.position[0] - targets[i * 3 + 0];
                const float dy = p.position[1] - targets[i * 3 + 1];
                const float dz = p.position[2] - targets[i * 3 + 2];
                maxDist = (std::max)(maxDist, std::sqrt(dx * dx + dy * dy + dz * dz));
            }
        }
        m_gpuMeanBond = m_gpuReadback.empty() ? 0.0 : bondSum / static_cast<double>(m_gpuReadback.size());
        m_gpuMaxTargetDist = haveTargets ? maxDist : -1.0f;
        m_gpuReleased = released;
        m_gpuFloorHits = floorHits;
        m_gpuReadbackSequence = sequence;
        m_gpuStatsValid = true;
        // Chunks: how far the read-back particles are from their rigid cluster fit (the CPU path's rigidErr).
        m_gpuRigidErr = -1.0f;
        if (m_chunks.IsCaptured() && m_gpuReadback.size() == m_body.Count()) {
            m_rigidPositions.resize(m_gpuReadback.size() * 3);
            for (size_t i = 0; i < m_gpuReadback.size(); ++i) {
                for (int c = 0; c < 3; ++c) {
                    m_rigidPositions[i * 3 + c] = m_gpuReadback[i].position[c];
                }
            }
            m_chunkGoals.resize(m_rigidPositions.size());
            m_gpuRigidErr = m_chunks.Solve(m_rigidPositions.data(), m_chunkGoals.data());
        }
    }

    bool ParticleCharacterOverlay::EvaluateWorldTargets(float t)
    {
        if (!EvaluateParticleCharacterPose(*m_model, t, m_poseP, m_poseN)) {
            return false;
        }
        const size_t n = m_model->set.samples.size();
        m_targets.resize(n * 3);
        m_normals.resize(n * 3);
        Render::ParticleCharacter::InterpolateSamples(m_model->set, m_poseP.data(), m_poseN.data(), 3,
                                                      m_targets.data(), m_normals.data());
        for (size_t i = 0; i < n * 3; i += 3) {
            for (int a = 0; a < 3; ++a) {
                m_targets[i + a] = m_targets[i + a] * m_scale + m_offset[a];
            }
        }
        return true;
    }

    void ParticleCharacterOverlay::SampleAir(const Render::Voxel::IWindVelocityField* field)
    {
        const uint32_t n = m_body.Count();
        m_air.resize(static_cast<size_t>(n) * 3);
        const std::vector<float>& positions = m_body.Positions();
        const std::vector<float>& bonds = m_body.Bonds();
        uint32_t fromField = 0;
        uint32_t fromUniform = 0;
        for (uint32_t i = 0; i < n; ++i) {
            float* air = &m_air[static_cast<size_t>(i) * 3];
            const float* p = &positions[static_cast<size_t>(i) * 3];
            // Fully bonded particles ignore the air (free = 0), so skip the field lookup for them.
            if (bonds[i] < 1.0f && field != nullptr && field->Contains(p)) {
                field->Velocity(p, air);
                ++fromField;
            } else {
                air[0] = m_view.wind[0];
                air[1] = m_view.wind[1];
                air[2] = m_view.wind[2];
                fromUniform += bonds[i] < 1.0f ? 1u : 0u;
            }
        }
        m_lastFieldSamples = fromField;
        m_lastUniformSamples = fromUniform;
    }

    void ParticleCharacterOverlay::StepChunks(float dt)
    {
        // The rest shape is the pose at release; re-forming drops it so the next release captures anew.
        if (!(m_view.chunk > 0.0f) || m_body.BondGoal() >= 0.5f) {
            m_chunks.Clear();
            return;
        }
        const auto start = std::chrono::steady_clock::now();
        if (!m_chunks.IsCaptured()) {
            m_chunks.Capture(m_body.Positions().data(), m_body.Count(), m_view.chunk);   // positions are in world metres
        }
        m_chunkGoals.resize(m_body.Positions().size());
        m_lastChunkError = m_chunks.Solve(m_body.Positions().data(), m_chunkGoals.data());
        m_body.PullTowardGoals(m_chunkGoals.data(), m_view.chunkStiffness, dt);
        m_lastChunkMs = MillisecondsSince(start);
    }

    void ParticleCharacterOverlay::Tick(float deltaTime, const Render::Voxel::IWindVelocityField* field)
    {
        if (!IsRunning() || !(deltaTime > 0.0f)) {
            return;
        }
        const float dt = (std::min)(deltaTime, MAX_STEP_DT);
        const auto start = std::chrono::steady_clock::now();
        if (m_view.cycle > 0.0f) {
            m_sinceCycle += dt;
            if (m_sinceCycle >= m_view.cycle) {
                m_body.SetBondGoal(m_body.BondGoal() < 0.5f ? 1.0f : 0.0f);
                m_goalChangedSinceQueue = true;
                m_sinceCycle = 0.0f;
            }
        }
        m_time += dt;
        if (m_model->clipDuration > 0.0f) {
            m_time = std::fmod(m_time, m_model->clipDuration);
        }
        if (EvaluateWorldTargets(m_time)) {
            if (m_gpuStream) {
                QueueGpuStep(dt);
            } else {
                const bool wind = m_settings.force == Render::ParticleCharacter::MolecularForce::Wind;
                if (wind) {
                    SampleAir(field);
                }
                m_body.Step(m_targets.data(), m_normals.data(), dt, m_settings, true, wind ? m_air.data() : nullptr);
                StepChunks(dt);
            }
        }
        m_lastStepMs = MillisecondsSince(start);
    }

    void ParticleCharacterOverlay::PushSceneMesh(ApplicationCore& app)
    {
        const bool want = IsRunning() && m_view.sceneMesh;
        if (!want) {
            if (m_sceneMesh.IsEnabled(app)) {
                m_sceneMesh.Disable(app);
            }
            return;
        }
        if (!m_sceneMesh.IsEnabled(app) || m_sceneMesh.Capacity() != m_body.Count()) {
            // Generous box: released particles fly, swirl or ride the wind well away from the body.
            const float reach = (std::max)(20.0f, 8.0f * m_view.height);
            const float boundsMin[3] = { m_view.at[0] - reach, m_view.at[1] - 1.0f, m_view.at[2] - reach };
            const float boundsMax[3] = { m_view.at[0] + reach, m_view.at[1] + reach, m_view.at[2] + reach };
            m_sceneMesh.Enable(app, m_body.Count(), boundsMin, boundsMax);
        }
        if (m_gpuStream) {
            // Drawn from the stream's vertex buffer once a step has been recorded (before that it is unwritten).
            if (m_gpuStream->RecordedSteps() > 0) {
                m_sceneMesh.AttachGpuGeometry(app, m_gpuStream->VertexBuffer(), m_gpuStream->ArgsBuffer());
            }
            return;
        }
        const std::vector<float>& bonds = m_body.Bonds();
        m_meshColors.resize(m_body.Count());
        for (uint32_t i = 0; i < m_body.Count(); ++i) {
            m_meshColors[i] = m_view.textureColor && i < m_sampleColors.size() ? TextureBondColor(m_sampleColors[i], bonds[i])
                                                                                : BondColor(bonds[i]);
        }
        m_sceneMesh.Update(app, m_body.Positions().data(), m_meshColors.data(), m_body.Count(), m_view.meshRadius);
    }

    void ParticleCharacterOverlay::Draw(ApplicationCore& app)
    {
        if (m_view.sceneMesh) {
            return;   // drawn in the frame by PushSceneMesh
        }
        if (!IsRunning()) {
            return;
        }
        const EngineViewport view = app.GetActiveView();
        Camera* camera = view.camera;
        if (camera == nullptr) {
            return;
        }
        const auto start = std::chrono::steady_clock::now();
        const ImVec2 viewPos(view.x, view.y);
        const ImVec2 viewSize(view.width, view.height);
        const Render::RenderCameraProxy proxy = camera->BuildRenderCameraProxy(viewSize.x, viewSize.y);
        ImDrawList* drawList = ImGui::GetBackgroundDrawList();

        const std::vector<float>& positions = m_body.Positions();
        const std::vector<float>& bonds = m_body.Bonds();
        uint32_t drawn = 0;
        for (uint32_t i = 0; i < m_body.Count(); ++i) {
            ImVec2 screen;
            float depth = 0.0f;
            if (!ProjectToOverlay(proxy, viewPos, viewSize, &positions[static_cast<size_t>(i) * 3], screen, &depth)) {
                continue;
            }
            const float pixels = (std::min)((std::max)(POINT_WORLD_SIZE * OverlayPixelsPerUnit(proxy, viewSize, depth),
                                                       MIN_POINT_PIXELS), MAX_POINT_PIXELS);
            const float half = 0.5f * pixels;
            drawList->AddRectFilled(ImVec2(screen.x - half, screen.y - half), ImVec2(screen.x + half, screen.y + half),
                                    m_view.textureColor && i < m_sampleColors.size()
                                        ? TextureBondColor(m_sampleColors[i], bonds[i])
                                        : BondColor(bonds[i]));
            ++drawn;
        }
        m_lastDrawn = drawn;
        m_lastDrawMs = MillisecondsSince(start);
    }
}
