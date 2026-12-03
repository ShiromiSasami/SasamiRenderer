#pragma once

namespace SasamiEngine::Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;
}

namespace SasamiEngine::Application::Debug
{
    // `cloud.voxel selftest | synth [...] | scene [...] | set key=value... | render <png> [w h] [view=frame|camera]
    // [key=value...] | status`: the Nubis^3-style voxel cloud CPU reference (Renderer/Clouds/VoxelCloud*).
    // The cloud is built either from a synthetic cumulus or from the latest voxel.scene grid; render
    // ray-marches it on the CPU and writes a PNG. Nothing is drawn in the frame.
    void RegisterVoxelCloudCommand(Application::ApplicationCore& app);
}
