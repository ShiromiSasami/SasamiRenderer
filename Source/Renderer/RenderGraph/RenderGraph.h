#pragma once

#include "Renderer/RHI/GraphicsDevice.h"

#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace SasamiEngine::Renderer
{
    class GpuTimestampProfiler;
    class IRenderPass;
    struct RenderPassExecutionPolicy;
    struct RenderPassFrameInputs;
    struct RenderPassExecutionServices;
    struct RenderPassRequirements;
    class RenderPassContextView;
}

namespace SasamiEngine::Renderer::Graph
{
    class ResourceRegistry;

    struct ResourceHandle
    {
        size_t index = static_cast<size_t>(-1);
        bool IsValid() const { return index != static_cast<size_t>(-1); }
        bool operator==(const ResourceHandle& other) const { return index == other.index; }
        bool operator!=(const ResourceHandle& other) const { return index != other.index; }
    };

    struct ExternalRenderGraphResourceDesc
    {
        RhiResourceHandle rhiResource{};
        RhiResourceState rhiInitialState = RhiResourceState::Common;
        RhiResourceState rhiFinalState = RhiResourceState::Common;

        // Legacy D3D12 compatibility fields. Keep these only at the migration
        // boundary; new graph resources should populate the Rhi* fields above.
        ID3D12Resource* resource = nullptr;
        D3D12_RESOURCE_STATES initialState = D3D12_RESOURCE_STATE_COMMON;
        D3D12_RESOURCE_STATES finalState = D3D12_RESOURCE_STATE_COMMON;
        bool transitionToFinalState = false;

        RhiCpuDescriptorHandle rhiRtv{};
        RhiCpuDescriptorHandle rhiDsv{};
        RhiGpuDescriptorHandle rhiSrv{};

        CpuDescriptorHandle rtv{};
        bool hasRtv = false;
        CpuDescriptorHandle dsv{};
        bool hasDsv = false;
        // D3D12_DSV_FLAG_READ_ONLY_DEPTH view of the same resource, bound by passes that
        // declare UseReadOnlyDepthTarget so the depth can be sampled while it is depth tested.
        CpuDescriptorHandle readOnlyDsv{};
        bool hasReadOnlyDsv = false;
        GpuDescriptorHandle gpuSrv{};
        bool hasSrv = false;

        bool clearColorOnFirstUse = false;
        float clearColor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        bool clearDepthOnFirstUse = false;
        float clearDepth = 0.0f; // Reverse-Z: far plane clears to 0.0, near plane is 1.0
        UINT8 clearStencil = 0;
    };

    struct RenderGraphExecuteContext
    {
        const RenderPassExecutionPolicy*     executionPolicy      = nullptr;
        // Not const: at a genuine cross-queue join (see submitCurrentGraphicsNode
        // below), the graphics command list/encoder fields inside *frameInputs are
        // swapped in place so already-registered passes pick up the new Node's
        // command list the next time they dereference this pointer.
        RenderPassFrameInputs*                frameInputs          = nullptr;  // graphics CL
        RenderPassFrameInputs*                computeFrameInputs   = nullptr;  // compute CL (may be null)
        const RenderPassExecutionServices*   executionServices    = nullptr;
        const ResourceRegistry*              resources            = nullptr;

        // Optional per-pass GPU timing. Null disables timing entirely; the owner
        // (Renderer) is responsible for BeginFrame/EndFrame/UpdateResults around
        // the graph, since those straddle the frame boundary the graph cannot see.
        GpuTimestampProfiler*                gpuTimestampProfiler = nullptr;

        // Async compute cross-queue sync. All may be null if no compute queue.
        ID3D12CommandQueue*  graphicsQueueRaw   = nullptr;
        ID3D12CommandQueue*  computeQueueRaw    = nullptr;
        ID3D12Fence*         crossQueueFence    = nullptr;
        UINT64*              crossQueueFenceVal = nullptr;

        // Closes and submits the graphics command list used by the Node that just
        // finished (so its Signal below refers to actually-submitted work), then
        // opens a fresh graphics command list/allocator for the next Node and
        // updates *frameInputs in place to point at it. Returns false on failure.
        // Null if the owning Renderer has not wired up per-Node submission.
        std::function<bool()> submitCurrentGraphicsNode;
        // Waits for the previous frame's use of the about-to-be-reused Node command
        // list slot to finish, then Resets its allocator/command list. Called after
        // the graphics queue Waits on the compute queue's signal, immediately before
        // resuming graphics recording for the next Node. Null if per-Node submission
        // is not wired up.
        std::function<bool()> acquireNextGraphicsNode;

        RenderPassContextView CreateContextView(const RenderPassRequirements& requirements) const;
    };

    class ResourceRegistry
    {
    public:
        struct ResourceRecord
        {
            std::string name;
            RhiResourceHandle rhiResource{};
            RhiResourceState rhiInitialState = RhiResourceState::Common;
            RhiResourceState rhiCurrentState = RhiResourceState::Common;
            RhiResourceState rhiFinalState = RhiResourceState::Common;

            bool hasExternalResource = false;
            // Legacy D3D12 compatibility fields.
            ID3D12Resource* resource = nullptr;
            D3D12_RESOURCE_STATES initialState = D3D12_RESOURCE_STATE_COMMON;
            D3D12_RESOURCE_STATES currentState = D3D12_RESOURCE_STATE_COMMON;
            D3D12_RESOURCE_STATES finalState = D3D12_RESOURCE_STATE_COMMON;
            bool transitionToFinalState = false;

            RhiCpuDescriptorHandle rhiRtv{};
            RhiCpuDescriptorHandle rhiDsv{};
            RhiGpuDescriptorHandle rhiSrv{};

            CpuDescriptorHandle rtv{};
            bool hasRtv = false;
            CpuDescriptorHandle dsv{};
            bool hasDsv = false;
            CpuDescriptorHandle readOnlyDsv{};
            bool hasReadOnlyDsv = false;
            GpuDescriptorHandle gpuSrv{};
            bool hasSrv = false;

            bool clearColorOnFirstUse = false;
            float clearColor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
            bool clearDepthOnFirstUse = false;
            float clearDepth = 0.0f; // Reverse-Z: far plane clears to 0.0, near plane is 1.0
            UINT8 clearStencil = 0;
            bool colorCleared = false;
            bool depthCleared = false;
        };

        ResourceHandle Register(std::string_view resourceName);
        ResourceHandle RegisterExternal(std::string_view resourceName, const ExternalRenderGraphResourceDesc& desc);
        ResourceHandle Find(std::string_view resourceName) const;
        std::string_view GetName(ResourceHandle handle) const;
        RhiGpuDescriptorHandle GetRhiSrv(ResourceHandle handle) const;
        GpuDescriptorHandle GetSrv(ResourceHandle handle) const;
        ResourceRecord* GetMutable(ResourceHandle handle);
        const ResourceRecord* Get(ResourceHandle handle) const;
        std::vector<ResourceRecord>& MutableRecords() { return m_records; }
        const std::vector<ResourceRecord>& Records() const { return m_records; }
        void Clear();

    private:
        std::unordered_map<std::string, size_t> m_nameToIndex;
        std::vector<ResourceRecord> m_records;
    };

    class RenderGraph
    {
    public:
        using ExecuteCallback = std::function<bool()>;
        enum class PhaseCompletionMode
        {
            Deterministic,
            Opportunistic
        };

        struct NodeHandle
        {
            size_t index = static_cast<size_t>(-1);
            bool IsValid() const { return index != static_cast<size_t>(-1); }
        };
        struct PhaseHandle
        {
            size_t index = static_cast<size_t>(-1);
            bool IsValid() const { return index != static_cast<size_t>(-1); }
        };

        NodeHandle AddNode(const IRenderPass& renderPass,
                           const RenderGraphExecuteContext& executeContext,
                           // Passed to RenderGraphBuilder for nodes that explicitly
                           // request pass-order dependency via DependsOnPrevious().
                           NodeHandle previousNode = {});
        bool AddPhaseCompletionNode(std::string_view phaseName,
                                    std::string_view nodeName,
                                    const ExecuteCallback& execute,
                                    PhaseCompletionMode mode);
        ResourceHandle ImportExternalResource(std::string_view resourceName, const ExternalRenderGraphResourceDesc& desc);
        void Read(NodeHandle node, ResourceHandle resource);
        void Write(NodeHandle node, ResourceHandle resource);
        // Same dependency edges as Read/Write, but the pass copies the resource rather than
        // sampling or rendering it, so PreparePassResources transitions it to COPY_SOURCE /
        // COPY_DEST instead of PIXEL_SHADER_RESOURCE / a render target. Declaring the copy this
        // way keeps the graph the single owner of the state: a pass that issues its own
        // ResourceBarrier desynchronises the tracker and the debug layer reports a before-state
        // mismatch on the next transition.
        void ReadAsCopySource(NodeHandle node, ResourceHandle resource);
        void WriteAsCopyDest(NodeHandle node, ResourceHandle resource);
        void UseColorTarget(NodeHandle node, ResourceHandle resource);
        void UseDepthTarget(NodeHandle node, ResourceHandle resource);
        // Depth test without depth writes while the pass also samples the depth: the resource
        // goes to DEPTH_READ | PIXEL_SHADER_RESOURCE | NON_PIXEL_SHADER_RESOURCE and the
        // read-only DSV is bound. Falls back to UseDepthTarget's DEPTH_WRITE path when the
        // import has no read-only DSV or the pass binds through the RHI encoder.
        void UseReadOnlyDepthTarget(NodeHandle node, ResourceHandle resource);
        void DependsOn(NodeHandle node, NodeHandle dependency);

        bool Execute();
        void Clear();
        const ResourceRegistry& GetResourceRegistry() const { return m_resources; }

    private:
        struct PassNode;
        struct PhaseCompletionNode;
        struct PhaseNode;

        NodeHandle AddPassInternal(const std::string& name, const ExecuteCallback& execute, PhaseHandle phase);
        PhaseHandle FindOrAddPhase(std::string_view phaseName);
        bool ExecutePhaseCompletionNodes(size_t phaseIndex, PhaseCompletionMode mode) const;
        bool BuildExecutionOrder(std::vector<size_t>& outOrder) const;
        // Group nodes in topological order into parallel levels. Same-level nodes
        // have no phase, explicit node, or resource-hazard dependency.
        std::vector<std::vector<size_t>> BuildExecutionLevels(const std::vector<size_t>& topoOrder) const;
        CommandList* GetCommandList() const;
        IRhiCommandEncoder* GetCommandEncoder() const;
        bool TransitionResource(ResourceRegistry::ResourceRecord& resource, D3D12_RESOURCE_STATES requiredState);
        bool PreparePassResources(const PassNode& pass);
        // Moves a compute-preferred pass's declared resources into compute-legal states, recorded
        // on the graphics command list (see the definition for why there).
        bool PrepareComputePassResources(const PassNode& pass);
        void FinalizeExternalResources();

        struct PassNode
        {
            std::string name;
            ExecuteCallback execute;
            size_t phaseIndex = static_cast<size_t>(-1);
            std::vector<ResourceHandle> reads;
            std::vector<ResourceHandle> writes;
            // Subsets of reads/writes above. Membership only changes which state
            // PreparePassResources transitions the resource to; the handle stays in reads/writes
            // so every existing hazard and ordering rule keeps seeing it.
            std::vector<ResourceHandle> copySources;
            std::vector<ResourceHandle> copyDests;
            std::vector<ResourceHandle> colorTargets;
            ResourceHandle depthTarget{};
            bool depthReadOnly = false;
            std::vector<size_t> explicitDependencies;
            bool preferCompute = false; // cached from IRenderPass::PreferredQueue()
        };
        struct PhaseCompletionNode
        {
            std::string name;
            ExecuteCallback execute;
        };
        struct PhaseNode
        {
            std::string name;
            size_t passCount = 0;
            std::vector<PhaseCompletionNode> deterministicNodes;
            std::vector<PhaseCompletionNode> opportunisticNodes;
        };

        std::vector<PassNode> m_passes;
        std::unordered_map<std::string, size_t> m_phaseNameToIndex;
        std::vector<PhaseNode> m_phases;
        ResourceRegistry m_resources;
        RenderGraphExecuteContext m_executeContext{};
        bool m_hasExecuteContext = false;
    };

    class RenderGraphBuilder
    {
    public:
        RenderGraphBuilder(RenderGraph& renderGraph,
                           ResourceRegistry& resources,
                           RenderGraph::NodeHandle pass,
                           RenderGraph::NodeHandle previousPass);

        ResourceHandle Import(std::string_view resourceName);
        ResourceHandle Read(std::string_view resourceName);
        ResourceHandle Read(ResourceHandle handle);
        ResourceHandle Write(std::string_view resourceName);
        ResourceHandle Write(ResourceHandle handle);
        // For passes whose access is a CopyResource rather than a shader read or a draw.
        ResourceHandle ReadAsCopySource(std::string_view resourceName);
        ResourceHandle WriteAsCopyDest(std::string_view resourceName);
        ResourceHandle UseColorTarget(std::string_view resourceName);
        ResourceHandle UseColorTarget(ResourceHandle handle);
        ResourceHandle UseDepthTarget(std::string_view resourceName);
        ResourceHandle UseDepthTarget(ResourceHandle handle);
        ResourceHandle UseReadOnlyDepthTarget(std::string_view resourceName);
        ResourceHandle UseReadOnlyDepthTarget(ResourceHandle handle);
        void DependsOnPrevious();

    private:
        RenderGraph* m_renderGraph = nullptr;
        ResourceRegistry* m_resources = nullptr;
        RenderGraph::NodeHandle m_pass{};
        RenderGraph::NodeHandle m_previousPass{};
    };

}

// Same reason as the Foundation headers: the directive sits on
// SasamiEngine so that anything nested under it finds these names by enclosing-namespace lookup.
namespace SasamiEngine { using namespace Renderer; }

namespace SasamiEngine::Renderer { using namespace Graph; }
