#include "Renderer/VirtualShadow/GpuVirtualShadowSelfTest.h"

#include "Renderer/VirtualShadow/GpuVirtualShadowPageBuilder.h"
#include "Renderer/VirtualShadow/VirtualShadowClipmap.h"
#include "Renderer/VirtualShadow/VirtualShadowPageMarker.h"
#include "Renderer/VirtualShadow/VirtualShadowPageTable.h"
#include "Renderer/VirtualShadow/VirtualShadowSyntheticView.h"
#include "Common/Tools/ScopedPerfTimer.h"

#include <iomanip>
#include <sstream>

namespace SasamiEngine::Renderer::VirtualShadow
{
    namespace
    {
        struct CaseResult
        {
            bool ok = false;
            std::string text;
        };

        CaseResult RunCase(GpuVirtualShadowPageBuilder& builder, const SyntheticGroundView& view,
                           const float lightForward[3], uint32_t poolPagesPerAxis, const char* name)
        {
            CaseResult result;
            VirtualShadowSettings settings{};
            settings.poolPagesPerAxis = poolPagesPerAxis;
            VirtualShadowClipmap clipmap;
            clipmap.Build(settings, lightForward, view.cameraPos, view.pixelAngle);

            PageMarkingInput input{};
            input.depth = view.depth.data();
            input.width = view.width;
            input.height = view.height;
            input.invViewProjection = view.invViewProjection;
            input.cameraPos = view.cameraPos;

            const auto cpuStart = Common::Performance::ScopedPerfTimer::Now();
            VirtualShadowPageTable cpu;
            cpu.Reset(settings.LevelCount(), settings.PoolPageCount());
            const PageMarkingStats cpuStats = MarkVisiblePages(input, clipmap, cpu);
            cpu.Allocate();
            const double cpuMs = Common::Performance::MillisecondsSince(cpuStart);

            const auto gpuStart = Common::Performance::ScopedPerfTimer::Now();
            GpuPageBuildResult gpu;
            std::string error;
            if (!builder.BuildAndReadback(input, clipmap, gpu, error)) {
                result.text = std::string(name) + ":ERR " + error;
                return result;
            }
            const double gpuMs = Common::Performance::MillisecondsSince(gpuStart);

            // The allocator is integer logic: the CPU allocation of the GPU's own flags must equal
            // the GPU table exactly, whatever the marking did.
            VirtualShadowPageTable fromGpuFlags;
            fromGpuFlags.Reset(settings.LevelCount(), settings.PoolPageCount());
            uint32_t flagMismatch = 0;
            uint32_t tableMismatch = 0;
            uint32_t allocMismatch = 0;
            const int levelCount = settings.LevelCount();
            for (int l = 0; l < levelCount; ++l) {
                for (uint32_t p = 0; p < PAGES_PER_LEVEL; ++p) {
                    const size_t i = static_cast<size_t>(l) * PAGES_PER_LEVEL + p;
                    const uint32_t px = p % PAGES_PER_AXIS;
                    const uint32_t py = p / PAGES_PER_AXIS;
                    flagMismatch += (gpu.flags[i] != 0) != cpu.IsRequested(l, px, py) ? 1u : 0u;
                    if (gpu.flags[i] != 0) {
                        fromGpuFlags.Request(l, px, py);
                    }
                }
            }
            fromGpuFlags.Allocate();
            for (int l = 0; l < levelCount; ++l) {
                for (uint32_t p = 0; p < PAGES_PER_LEVEL; ++p) {
                    const size_t i = static_cast<size_t>(l) * PAGES_PER_LEVEL + p;
                    const uint32_t px = p % PAGES_PER_AXIS;
                    const uint32_t py = p / PAGES_PER_AXIS;
                    tableMismatch += gpu.pageTable[i] != cpu.Lookup(l, px, py) ? 1u : 0u;
                    allocMismatch += gpu.pageTable[i] != fromGpuFlags.Lookup(l, px, py) ? 1u : 0u;
                }
            }
            const bool countsOk = gpu.requested == fromGpuFlags.RequestedCount() && gpu.mapped == fromGpuFlags.MappedCount()
                                  && gpu.geometryPixels == cpuStats.geometryPixels;
            result.ok = flagMismatch == 0 && tableMismatch == 0 && allocMismatch == 0 && countsOk
                        && gpu.outOfRangePixels == cpuStats.outOfRangePixels;

            std::ostringstream out;
            out << std::fixed << std::setprecision(2);
            out << name << ":pool=" << settings.PoolPageCount() << " requested=" << cpu.RequestedCount() << "/" << gpu.requested
                << " mapped=" << cpu.MappedCount() << "/" << gpu.mapped << " pixels=" << cpuStats.geometryPixels << "/"
                << gpu.geometryPixels << " outOfRange=" << cpuStats.outOfRangePixels << "/" << gpu.outOfRangePixels
                << " flagMismatch=" << flagMismatch << " tableMismatch=" << tableMismatch << " allocMismatch=" << allocMismatch
                << " cpuMs=" << cpuMs << " gpuMs=" << gpuMs;
            result.text = out.str();
            return result;
        }
    }

    std::string RunGpuVirtualShadowCheck(IRhiDevice& device, uint32_t width, uint32_t height)
    {
        GpuVirtualShadowPageBuilder builder;
        std::string error;
        if (!builder.Initialize(device, error)) {
            return "ERR " + error;
        }
        const SyntheticGroundView view(width, height);
        const float slanted[3] = { 0.4f, -0.8f, 0.3f };
        const float grazing[3] = { -0.9f, -0.15f, 0.4f };
        const CaseResult cases[] = {
            RunCase(builder, view, slanted, 64, "slanted"),
            RunCase(builder, view, grazing, 64, "grazing"),
            RunCase(builder, view, slanted, 8, "overflow"),
        };
        bool ok = true;
        std::ostringstream out;
        for (const CaseResult& c : cases) {
            ok &= c.ok;
        }
        out << (ok ? "OK" : "ERR mismatch") << " size=" << width << "x" << height;
        for (const CaseResult& c : cases) {
            out << " | " << c.text;
        }
        return out.str();
    }
}
