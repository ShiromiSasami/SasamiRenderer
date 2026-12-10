#pragma once

namespace SasamiEngine::inline Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;
}

namespace SasamiEngine::inline Application::Debug
{
    // `cloud.voxel selftest | synth [...] | scene [...] | set key=value... | render <png> [w h] [view=frame|camera]
    // [key=value...] | gpu on|off | compare <prefix> [w h] [view=frame|camera] [key=value...] | status`: the
    // Nubis^3-style voxel cloud (Renderer/Clouds/VoxelCloud*). The cloud is built either from a synthetic cumulus
    // or from the latest voxel.scene grid; render ray-marches it on the CPU and writes a PNG. `gpu on` draws the
    // GPU twin in the frame (VoxelCloudRenderPass, D3D12 only); compare renders the same camera on the CPU and
    // the GPU and reports the difference.
    void RegisterVoxelCloudCommand(Application::ApplicationCore& app);

    // Releases the GPU cloud's textures. Call from the app's OnShutdown, while the device is alive.
    void ShutdownVoxelCloudCommand();
}
