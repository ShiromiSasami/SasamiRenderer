#pragma once
#include "Renderer/VirtualGeometry/ClusterDagGpuBuffer.h"
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace SasamiEngine::Renderer
{
    // 16 B, at page offset 0. Section offsets are derivable from this header:
    //   clusters   at 16
    //   vertexIds  at align16(16 + clusterCount * sizeof(GpuClusterDesc))
    //   triangles  at align16(vertexIdsOffset + vertexIdCount * 4)
    //   page size  = align16(trianglesOffset + triangleCount * 4)
    // GpuClusterDesc.vertexOffset/triangleOffset inside a page are rewritten to be ELEMENT
    // indices relative to that page's own vertex-id / triangle sections (not byte offsets, not
    // global indices), so a page is fully self-contained once copied into the GPU residency pool.
    struct ClusterPageHeader
    {
        uint32_t clusterCount   = 0;
        uint32_t vertexIdCount  = 0;
        uint32_t triangleCount  = 0;
        uint32_t group          = 0;
    };
    static_assert(sizeof(ClusterPageHeader) == 16);

    // Per group, into GetBytes().
    struct ClusterPageEntry
    {
        uint64_t offset       = 0;
        uint32_t size         = 0;
        uint32_t clusterCount = 0;
    };

    struct ClusterPageStoreStats
    {
        uint32_t pageCount           = 0;
        uint64_t totalBytes          = 0;
        uint32_t minPageBytes        = 0;
        uint32_t maxPageBytes        = 0;
        uint32_t avgPageBytes        = 0;
        uint32_t maxClustersPerPage  = 0;
        uint64_t clusterDescBytes    = 0;
        uint64_t vertexIdBytes       = 0;
        uint64_t triangleBytes       = 0;
        uint32_t skippedClusters     = 0;
        uint32_t oversizedPages      = 0;   // clusterCount > kMaxClustersPerPage (visible-entry index would wrap)
    };

    // Where the page bodies live once built (Phase 4b-3 (b), 2026-11-17).
    enum class ClusterPageBacking : uint8_t
    {
        Ram,    // one std::vector, as before
        Disk,   // a read-only memory-mapped page file; only the page table stays in process memory
    };

    // Header of a page file (*.spage, next to the .sdag DAG cache). Then pageCount ClusterPageEntry, then the
    // page bodies at bodyOffset (entry offsets are relative to bodyOffset). The file name carries contentHash,
    // so a scene whose pages are unchanged maps the existing file instead of writing it again.
    struct ClusterPageFileHeader
    {
        char     magic[4]    = { 'S', 'P', 'A', 'G' };
        uint32_t version     = 1;
        uint32_t pageCount   = 0;
        uint32_t reserved    = 0;
        uint64_t contentHash = 0;
        uint64_t bodyOffset  = 0;
        uint64_t bodyBytes   = 0;
        uint64_t reserved2   = 0;
    };
    static_assert(sizeof(ClusterPageFileHeader) == 48);

    struct ClusterPageBackingStats
    {
        ClusterPageBacking backing = ClusterPageBacking::Ram;
        std::string fileName;        // empty while in RAM
        bool        fileReused = false;  // an identical page file already existed and was mapped as is
        uint64_t    contentHash = 0;     // of the RAM pages the file was named after (Disk only)
        double      hashMs  = 0.0;
        double      writeMs = 0.0;   // 0 when reused
        double      mapMs   = 0.0;
        std::string lastError;       // why the last switch to Disk fell back to RAM (empty = no failure)
    };

    // Background page-in of mapped page bodies (Phase 4b-3 (c), 2026-11-18). Counters are cumulative since the
    // last Build / backing switch.
    struct ClusterPagePrefetchStats
    {
        bool     enabled = true;
        uint64_t requestedPages = 0;   // pages handed to a prefetch job
        uint64_t readyPages = 0;       // of which the job has finished
        uint64_t jobs = 0;
        uint32_t inFlightJobs = 0;
        double   jobMs = 0.0;          // summed worker time of the finished jobs
    };

    // Page store: one page per DAG group holding everything the cluster path needs for that group except the
    // mesh vertex buffer. Pages are the streaming unit (Karis 2021 streams fixed-size pages of clusters;
    // vk_lod_clusters streams per group). Build always assembles the pages in RAM; MoveToFile then writes them
    // to a page file and maps it read-only, so the bodies leave the process heap.
    // A mapped body is read once on a JobSystem worker (RequestPrefetch) before ClusterPagePool may copy it, so
    // the page faults that bring it in from the file happen there and not on the render thread. Nanite does
    // the same with its IO requests: a page is installed only in a frame after its read completed, and the
    // selection draws the resident parent meanwhile.
    class ClusterPageStore
    {
    public:
        ~ClusterPageStore();
        static constexpr uint32_t kAlignment = 16;
        // Mirrors kVisibleClusterBits in MeshShader_Common.hlsli: the visible-list entry carries
        // the in-page cluster index in 8 bits, the other 24 going to the instance index. A group
        // produced by ClusterDagBuilder holds a few dozen clusters (21 at most across Bistro's
        // 8023 pages, against a partitionSize target of 16), so this is still headroom rather
        // than a real constraint -- Build reports any page that would exceed it (stats
        // oversizedPages) instead of letting the index wrap.
        // Keep in step with kVisibleClusterBits: widening one without the other silently
        // reintroduces the wrap this counter exists to catch.
        static constexpr uint32_t kMaxClustersPerPage = 0xFFu;

        static constexpr uint32_t Align16(uint32_t value)
        {
            return (value + (kAlignment - 1u)) & ~(kAlignment - 1u);
        }

        static constexpr uint32_t VertexIdsOffset(uint32_t clusterCount)
        {
            return Align16(static_cast<uint32_t>(sizeof(ClusterPageHeader)) + clusterCount * static_cast<uint32_t>(sizeof(GpuClusterDesc)));
        }

        static constexpr uint32_t TrianglesOffset(uint32_t clusterCount, uint32_t vertexIdCount)
        {
            return Align16(VertexIdsOffset(clusterCount) + vertexIdCount * 4u);
        }

        static constexpr uint32_t PageSize(uint32_t clusterCount, uint32_t vertexIdCount, uint32_t triangleCount)
        {
            return Align16(TrianglesOffset(clusterCount, vertexIdCount) + triangleCount * 4u);
        }

        // One page per group, in group order; clusters of a group are contiguous in source (firstCluster..).
        // Leaves the bodies in RAM.
        void Build(const ClusterDagGpuBuffer& source);
        void Release();

        // RAM -> page file in directory (created if missing) -> mapped view; the RAM copy is freed. On any
        // failure the bodies stay in RAM, false is returned and the reason goes to GetBackingStats().lastError.
        // The bytes a page returns are identical either way, so this may run between frames while pages are
        // resident in the GPU pool (the pool only reads bodies on the CPU, inside ApplyResidency; prefetch jobs
        // are waited for before the view goes away).
        bool MoveToFile(const std::filesystem::path& directory);
        // Mapped view -> RAM, unmaps. No-op in RAM.
        void MoveToRam();
        // Hashes the bodies as GetPageBytes returns them now. In Disk mode false = the mapped file no longer
        // matches the RAM pages it was written from (MapFile checks the header and page table, not the bodies).
        bool VerifyContent(uint64_t& outHash) const;

        // SASAMI_PAGE_STORE=ram|disk; Disk when unset or unrecognised.
        static ClusterPageBacking DefaultBackingFromEnvironment();

        bool IsBuilt() const { return !m_pages.empty(); }

        size_t GetPageCount() const { return m_pages.size(); }
        const ClusterPageEntry& GetPage(uint32_t group) const { return m_pages[group]; }
        std::span<const uint8_t> GetPageBytes(uint32_t group) const;
        const ClusterPageStoreStats& GetStats() const { return m_stats; }
        const ClusterPageBackingStats& GetBackingStats() const { return m_backingStats; }
        // Page-body bytes held in process memory (0 when mapped).
        uint64_t GetRamBodyBytes() const { return m_bytes.capacity(); }

        // True when reading the page body will not fault it in from the page file on the calling thread: always
        // in RAM, with prefetch off, or without JobSystem workers; otherwise once a prefetch job has read it.
        bool IsPageReady(uint32_t group) const;
        // Queues worker jobs that read the given pages once. Pages already queued or ready are skipped, so the
        // pool can pass every page it is waiting on each frame. const because it only warms the OS page cache
        // and the per-page ready flags; the bodies are not changed.
        void RequestPrefetch(std::span<const uint32_t> groups) const;
        // render.pagestore async 0|1. Off = the old synchronous first read on the render thread (A/B).
        void SetPrefetchEnabled(bool enabled);
        bool IsPrefetchEnabled() const { return m_prefetchEnabled; }
        ClusterPagePrefetchStats GetPrefetchStats() const;

        std::string FormatReport() const;

    private:
        struct PrefetchJob;
        static void RunPrefetchJob(void* userdata);
        // Every call that unmaps the view or changes m_pages waits here first: a job reads both.
        void WaitForPrefetch() const;
        void ResetPrefetchState();

        const uint8_t* BodyData() const;
        bool MapFile(const std::filesystem::path& path, uint64_t expectedHash);
        void Unmap();

        std::vector<uint8_t>          m_bytes;
        std::vector<ClusterPageEntry> m_pages;
        ClusterPageStoreStats         m_stats{};

        const uint8_t*                m_mappedView = nullptr;   // whole file (MapViewOfFile), read-only
        uint64_t                      m_mappedBodyOffset = 0;
        ClusterPageBackingStats       m_backingStats{};

        // Per page: 0 = not read yet, 1 = queued on a job, 2 = read. Only the render thread moves 0 -> 1, only a
        // job moves 1 -> 2. Sized to m_pages while mapped, null in RAM.
        mutable std::unique_ptr<std::atomic<uint8_t>[]> m_pageState;
        mutable std::atomic<int32_t>  m_prefetchInFlight{ 0 };
        mutable std::atomic<uint64_t> m_prefetchRequested{ 0 };
        mutable std::atomic<uint64_t> m_prefetchReady{ 0 };
        mutable std::atomic<uint64_t> m_prefetchJobs{ 0 };
        mutable std::atomic<uint64_t> m_prefetchMicroseconds{ 0 };
        bool                          m_prefetchEnabled = true;
    };
}

namespace SasamiEngine { using namespace Renderer; }
