#pragma once

#include "Renderer/Config/RayTracingStats.h"
#include "Renderer/RayTracing/DxrRayTracer.h"
#include "Renderer/RayTracing/GpuSoftwareRayTracer.h"
#include "Renderer/RayTracing/RayTracingScene.h"
#include "Renderer/RayTracing/SWRTExecutor.h"

namespace SasamiEngine::Renderer
{
    // The ray-tracing objects the renderer drives: the scene both tracers read, the compute BVH tracer (SWRT),
    // the DXR tracer and its descriptor slots, the executor that schedules the SWRT / DXR passes, and the stats
    // those passes fill. The members point at each other (SWRTExecutor::InitParams, SceneSubmitter), so the
    // system is held by value and never moved.
    class RayTracingSystem
    {
    public:
        RayTracingSystem() = default;
        RayTracingSystem(const RayTracingSystem&) = delete;
        RayTracingSystem& operator=(const RayTracingSystem&) = delete;

        RayTracingScene& Scene() { return m_scene; }
        const RayTracingScene& Scene() const { return m_scene; }
        GpuSoftwareRayTracer& SoftwareTracer() { return m_softwareTracer; }
        const GpuSoftwareRayTracer& SoftwareTracer() const { return m_softwareTracer; }
        DxrRayTracer& HardwareTracer() { return m_hardwareTracer; }
        DxrRayTracer::DescriptorSet& HardwareDescriptors() { return m_hardwareDescriptors; }
        SWRTExecutor& Executor() { return m_executor; }
        const SWRTExecutor& Executor() const { return m_executor; }
        RayTracingStats& Stats() { return m_stats; }
        const RayTracingStats& Stats() const { return m_stats; }

    private:
        RayTracingScene m_scene;
        GpuSoftwareRayTracer m_softwareTracer;
        DxrRayTracer m_hardwareTracer;
        DxrRayTracer::DescriptorSet m_hardwareDescriptors{};
        SWRTExecutor m_executor;
        RayTracingStats m_stats{};
    };
}

namespace SasamiEngine { using namespace Renderer; }
