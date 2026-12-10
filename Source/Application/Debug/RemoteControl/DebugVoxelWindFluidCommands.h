#pragma once

namespace SasamiEngine::inline Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;

    namespace Debug
    {
        class DebugCommandRegistry;

        // fluid.voxelwind [on|off] [scale=S] | status - the projected voxel wind (voxel.wind.overlay) added to
        // the smoke and water fog wind (VoxelWindFluidLink). `app` must outlive the registry.
        void RegisterVoxelWindFluidCommands(DebugCommandRegistry& registry, ApplicationCore& app);
    }
}
