#include "Application/Debug/DebugOverlays.h"

#include "Application/Debug/FrameRecorder.h"
#include "Application/Debug/ParticleCharacterOverlay.h"
#include "Application/Debug/SmokeSolidLink.h"
#include "Application/Debug/SmokeSurfaceOverlay.h"
#include "Application/Debug/VoxelOccupancyViewer.h"
#include "Application/Debug/VoxelStreamOverlay.h"
#include "Application/Debug/VoxelWindFluidLink.h"
#include "Application/Debug/WindEffectsOverlay.h"
#include "Application/Debug/WindFlowOverlay.h"
#include "UI/ImGuiCoordinator.h"

namespace SasamiEngine::Application::Debug
{
    DebugOverlays::DebugOverlays()
        : m_voxelViewer(std::make_unique<VoxelOccupancyViewer>())
        , m_windFlowOverlay(std::make_unique<WindFlowOverlay>())
        , m_windEffectsOverlay(std::make_unique<WindEffectsOverlay>())
        , m_frameRecorder(std::make_unique<FrameRecorder>())
        , m_voxelStreamOverlay(std::make_unique<VoxelStreamOverlay>())
        , m_particleCharacterOverlay(std::make_unique<ParticleCharacterOverlay>())
        , m_smokeSurfaceOverlay(std::make_unique<SmokeSurfaceOverlay>())
        , m_voxelWindFluidLink(std::make_unique<VoxelWindFluidLink>())
        , m_smokeSolidLink(std::make_unique<SmokeSolidLink>())
    {
    }

    DebugOverlays::~DebugOverlays() = default;

    void DebugOverlays::RegisterDraws(ApplicationCore& app)
    {
        ImGuiCoordinator& imgui = ImGuiCoordinator::Instance();
        imgui.RegisterOverlay([this, &app]() { m_voxelViewer->Draw(app); });
        imgui.RegisterOverlay([this, &app]() { m_windFlowOverlay->Draw(app); });
        // After the wind overlay: it reads that overlay's frame dt.
        imgui.RegisterOverlay([this, &app]() { m_windEffectsOverlay->Draw(app); });
        imgui.RegisterOverlay([this, &app]() { m_voxelStreamOverlay->Draw(app); });
        imgui.RegisterOverlay([this, &app]() { m_particleCharacterOverlay->Draw(app); });
    }

    void DebugOverlays::Tick(ApplicationCore& app, float deltaTime)
    {
        m_frameRecorder->Tick(app);
        m_voxelStreamOverlay->Tick(app);
        m_particleCharacterOverlay->Tick(deltaTime, m_windFlowOverlay->Field(), m_windFlowOverlay->Sdf(),
                                         &m_windFlowOverlay->Desc());
        m_particleCharacterOverlay->PushSceneMesh(app);
        m_smokeSurfaceOverlay->Tick(app);
        m_voxelWindFluidLink->Tick(app);
        m_smokeSolidLink->Tick(app);
    }

    void DebugOverlays::Stop(ApplicationCore& app)
    {
        m_voxelStreamOverlay->Stop();
        m_particleCharacterOverlay->Stop();
        m_voxelWindFluidLink->Stop(app);
    }
}
