#define NOMINMAX
#include "Renderer/VirtualGeometry/ClusterPageStore.h"

#include "Common/Jobs/JobSystem.h"
#include "Common/Tools/DebugOutput.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <system_error>
#include <thread>

namespace SasamiEngine::Renderer
{
    namespace
    {
        double MillisecondsSince(std::chrono::steady_clock::time_point start)
        {
            return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        }

        // Cache key for the page file name, not a checksum against tampering. Four xxHash64-style lanes over
        // 8-byte words (Collet, xxHash spec: round = rotl(acc + w * P2, 31) * P1), so 50 MB hash in a few ms
        // rather than the ~50 ms a byte-wise FNV pass would take.
        uint64_t HashPageContent(const std::vector<ClusterPageEntry>& pages, const uint8_t* body, uint64_t bodyBytes, uint32_t version)
        {
            constexpr uint64_t kP1 = 11400714785074694791ull;
            constexpr uint64_t kP2 = 14029467366897019727ull;
            auto rotl = [](uint64_t v, int r) { return (v << r) | (v >> (64 - r)); };
            auto round = [&](uint64_t acc, uint64_t w) { return rotl(acc + w * kP2, 31) * kP1; };

            uint64_t lanes[4] = { kP1 + kP2, kP2, 0ull, 0ull - kP1 };
            auto consume = [&](const uint8_t* data, size_t size) {
                size_t i = 0;
                for (; i + 32 <= size; i += 32) {
                    uint64_t w[4];
                    std::memcpy(w, data + i, sizeof(w));
                    for (int lane = 0; lane < 4; ++lane) {
                        lanes[lane] = round(lanes[lane], w[lane]);
                    }
                }
                for (; i + 8 <= size; i += 8) {
                    uint64_t w;
                    std::memcpy(&w, data + i, sizeof(w));
                    lanes[0] = round(lanes[0], w);
                }
                for (; i < size; ++i) {
                    lanes[1] = round(lanes[1], data[i]);
                }
            };

            const uint64_t header[2] = { static_cast<uint64_t>(version), static_cast<uint64_t>(pages.size()) };
            consume(reinterpret_cast<const uint8_t*>(header), sizeof(header));
            if (!pages.empty()) {
                consume(reinterpret_cast<const uint8_t*>(pages.data()), pages.size() * sizeof(ClusterPageEntry));
            }
            if (bodyBytes > 0) {
                consume(body, static_cast<size_t>(bodyBytes));
            }

            uint64_t h = rotl(lanes[0], 1) + rotl(lanes[1], 7) + rotl(lanes[2], 12) + rotl(lanes[3], 18);
            h ^= h >> 33;
            h *= kP2;
            h ^= h >> 29;
            return h;
        }

        bool IsClusterRangeValid(const GpuClusterDesc& cluster, size_t vertexCount, size_t triangleCount)
        {
            if (cluster.vertexCount == 0 && cluster.triangleCount == 0) {
                return true;
            }
            const uint64_t vertexEnd   = static_cast<uint64_t>(cluster.vertexOffset) + cluster.vertexCount;
            const uint64_t triangleEnd = static_cast<uint64_t>(cluster.triangleOffset) + cluster.triangleCount;
            return vertexEnd <= vertexCount && triangleEnd <= triangleCount;
        }
    }

    void ClusterPageStore::Build(const ClusterDagGpuBuffer& source)
    {
        Release();

        const std::vector<GpuGroupDesc>&   groups          = source.GetGroups();
        const std::vector<GpuClusterDesc>& sourceClusters  = source.GetClusters();
        const std::vector<uint32_t>&       sourceVertices  = source.GetClusterVertices();
        const std::vector<uint32_t>&       sourceTriangles = source.GetClusterTriangles();

        const uint32_t groupCount = static_cast<uint32_t>(groups.size());
        m_pages.resize(groupCount);

        struct PageLayout
        {
            uint32_t clusterCount  = 0;
            uint32_t vertexIdCount = 0;
            uint32_t triangleCount = 0;
            uint32_t skipped       = 0;
        };
        std::vector<PageLayout> layouts(groupCount);

        uint64_t totalBytes = 0;
        for (uint32_t g = 0; g < groupCount; ++g) {
            const GpuGroupDesc& group = groups[g];
            PageLayout& layout = layouts[g];
            layout.clusterCount = group.clusterCount;

            for (uint32_t c = 0; c < group.clusterCount; ++c) {
                const uint64_t clusterIndex = static_cast<uint64_t>(group.firstCluster) + c;
                if (clusterIndex >= sourceClusters.size()) {
                    ++layout.skipped;
                    continue;
                }
                const GpuClusterDesc& cluster = sourceClusters[clusterIndex];
                if (!IsClusterRangeValid(cluster, sourceVertices.size(), sourceTriangles.size())) {
                    ++layout.skipped;
                    continue;
                }
                layout.vertexIdCount  += cluster.vertexCount;
                layout.triangleCount  += cluster.triangleCount;
            }

            const uint32_t pageSize = PageSize(layout.clusterCount, layout.vertexIdCount, layout.triangleCount);
            totalBytes += pageSize;
        }

        m_bytes.reserve(totalBytes);
        m_bytes.resize(totalBytes);

        uint64_t writeOffset = 0;
        for (uint32_t g = 0; g < groupCount; ++g) {
            const GpuGroupDesc& group   = groups[g];
            const PageLayout&   layout  = layouts[g];
            const uint32_t vertexIdsOffset = VertexIdsOffset(layout.clusterCount);
            const uint32_t trianglesOffset = TrianglesOffset(layout.clusterCount, layout.vertexIdCount);
            const uint32_t pageSize        = PageSize(layout.clusterCount, layout.vertexIdCount, layout.triangleCount);

            uint8_t* page = m_bytes.data() + writeOffset;

            ClusterPageHeader header{};
            header.clusterCount  = layout.clusterCount;
            header.vertexIdCount = layout.vertexIdCount;
            header.triangleCount = layout.triangleCount;
            header.group         = g;
            std::memcpy(page, &header, sizeof(header));

            GpuClusterDesc* pageClusters = reinterpret_cast<GpuClusterDesc*>(page + sizeof(ClusterPageHeader));
            uint32_t*       pageVertices = reinterpret_cast<uint32_t*>(page + vertexIdsOffset);
            uint32_t*       pageTriangles = reinterpret_cast<uint32_t*>(page + trianglesOffset);

            uint32_t vertexCursor   = 0;
            uint32_t triangleCursor = 0;
            for (uint32_t c = 0; c < group.clusterCount; ++c) {
                const uint64_t clusterIndex = static_cast<uint64_t>(group.firstCluster) + c;
                if (clusterIndex >= sourceClusters.size()) {
                    pageClusters[c] = GpuClusterDesc{};
                    continue;
                }
                const GpuClusterDesc& srcCluster = sourceClusters[clusterIndex];
                if (!IsClusterRangeValid(srcCluster, sourceVertices.size(), sourceTriangles.size())) {
                    pageClusters[c] = GpuClusterDesc{};
                    continue;
                }

                GpuClusterDesc dstCluster = srcCluster;
                if (srcCluster.vertexCount == 0 && srcCluster.triangleCount == 0) {
                    pageClusters[c] = dstCluster;
                    continue;
                }

                dstCluster.vertexOffset   = vertexCursor;
                dstCluster.triangleOffset = triangleCursor;
                pageClusters[c] = dstCluster;

                std::memcpy(pageVertices + vertexCursor, sourceVertices.data() + srcCluster.vertexOffset,
                    static_cast<size_t>(srcCluster.vertexCount) * sizeof(uint32_t));
                std::memcpy(pageTriangles + triangleCursor, sourceTriangles.data() + srcCluster.triangleOffset,
                    static_cast<size_t>(srcCluster.triangleCount) * sizeof(uint32_t));

                vertexCursor   += srcCluster.vertexCount;
                triangleCursor += srcCluster.triangleCount;
            }

            ClusterPageEntry& entry = m_pages[g];
            entry.offset       = writeOffset;
            entry.size         = pageSize;
            entry.clusterCount = layout.clusterCount;

            writeOffset += pageSize;

            m_stats.clusterDescBytes += static_cast<uint64_t>(layout.clusterCount) * sizeof(GpuClusterDesc);
            m_stats.vertexIdBytes    += static_cast<uint64_t>(layout.vertexIdCount) * sizeof(uint32_t);
            m_stats.triangleBytes    += static_cast<uint64_t>(layout.triangleCount) * sizeof(uint32_t);
            m_stats.skippedClusters  += layout.skipped;
            m_stats.maxClustersPerPage = std::max(m_stats.maxClustersPerPage, layout.clusterCount);
            if (layout.clusterCount > kMaxClustersPerPage) {
                // The visible-list entry cannot address this many clusters within one page;
                // the in-page index would wrap. Only reachable with an extreme partitionSize.
                ++m_stats.oversizedPages;
            }
            m_stats.minPageBytes = m_stats.minPageBytes == 0 ? pageSize : std::min(m_stats.minPageBytes, pageSize);
            m_stats.maxPageBytes = std::max(m_stats.maxPageBytes, pageSize);
        }

        m_stats.pageCount  = groupCount;
        m_stats.totalBytes = totalBytes;
        m_stats.avgPageBytes = groupCount > 0
            ? static_cast<uint32_t>(totalBytes / groupCount)
            : 0u;
    }

    ClusterPageStore::~ClusterPageStore()
    {
        Unmap();
    }

    void ClusterPageStore::Release()
    {
        Unmap();
        m_bytes.clear();
        m_bytes.shrink_to_fit();
        m_pages.clear();
        m_stats = ClusterPageStoreStats{};
        m_backingStats = ClusterPageBackingStats{};
        ResetPrefetchState();
    }

    struct ClusterPageStore::PrefetchJob
    {
        const ClusterPageStore* store = nullptr;
        std::vector<uint32_t> groups;
    };

    void ClusterPageStore::RunPrefetchJob(void* userdata)
    {
        std::unique_ptr<PrefetchJob> job(static_cast<PrefetchJob*>(userdata));
        const ClusterPageStore& store = *job->store;
        const auto start = std::chrono::steady_clock::now();
        const uint8_t* body = store.BodyData();

        // One batched read request for the whole job; the loop below then finds most of it in memory and
        // faults in whatever the hint did not cover.
        std::vector<WIN32_MEMORY_RANGE_ENTRY> ranges;
        ranges.reserve(job->groups.size());
        for (uint32_t group : job->groups) {
            const ClusterPageEntry& entry = store.m_pages[group];
            ranges.push_back(WIN32_MEMORY_RANGE_ENTRY{ const_cast<uint8_t*>(body + entry.offset), entry.size });
        }
        PrefetchVirtualMemory(GetCurrentProcess(), ranges.size(), ranges.data(), 0);

        // One byte per 4 KB system page plus the last byte touches every page the body spans.
        constexpr uint32_t kSystemPageBytes = 4096u;
        uint8_t sink = 0;
        for (uint32_t group : job->groups) {
            const ClusterPageEntry& entry = store.m_pages[group];
            const volatile uint8_t* bytes = body + entry.offset;
            for (uint32_t offset = 0; offset < entry.size; offset += kSystemPageBytes) {
                sink ^= bytes[offset];
            }
            if (entry.size > 0u) {
                sink ^= bytes[entry.size - 1u];
            }
            store.m_pageState[group].store(2u, std::memory_order_release);
        }
        static_cast<void>(sink);

        const auto micros = std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now() - start).count();
        store.m_prefetchMicroseconds.fetch_add(static_cast<uint64_t>(micros), std::memory_order_relaxed);
        store.m_prefetchReady.fetch_add(job->groups.size(), std::memory_order_relaxed);
        job.reset();
        // Last access to the store: WaitForPrefetch may return, and the view be unmapped, right after it.
        store.m_prefetchInFlight.fetch_sub(1, std::memory_order_release);
    }

    void ClusterPageStore::WaitForPrefetch() const
    {
        // Spin with yield instead of an atomic wait: a notify after the job's decrement would touch the
        // store after the waiter may already have freed it. Jobs are ~1 MB of reads, and the waits come only
        // from a rebuild, a backing switch or shutdown.
        while (m_prefetchInFlight.load(std::memory_order_acquire) > 0) {
            std::this_thread::yield();
        }
    }

    void ClusterPageStore::ResetPrefetchState()
    {
        WaitForPrefetch();
        m_pageState = m_mappedView && !m_pages.empty()
            ? std::make_unique<std::atomic<uint8_t>[]>(m_pages.size())
            : nullptr;
        m_prefetchRequested.store(0, std::memory_order_relaxed);
        m_prefetchReady.store(0, std::memory_order_relaxed);
        m_prefetchJobs.store(0, std::memory_order_relaxed);
        m_prefetchMicroseconds.store(0, std::memory_order_relaxed);
    }

    bool ClusterPageStore::IsPageReady(uint32_t group) const
    {
        if (!m_pageState || !m_prefetchEnabled || group >= m_pages.size() || JobSystem::GetWorkerCount() == 0u) {
            return true;
        }
        return m_pageState[group].load(std::memory_order_acquire) == 2u;
    }

    void ClusterPageStore::RequestPrefetch(std::span<const uint32_t> groups) const
    {
        if (!m_pageState || !m_prefetchEnabled || JobSystem::GetWorkerCount() == 0u) {
            return;
        }

        // ~1 MB per job: a Bistro boot fill (51 MB) becomes ~50 jobs spread over the workers, a 256-page
        // steady-state swap (~600 KB) one.
        constexpr uint64_t kBytesPerJob = 1ull << 20;
        auto job = std::make_unique<PrefetchJob>();
        job->store = this;
        uint64_t jobBytes = 0;
        auto kick = [&]() {
            if (job->groups.empty()) {
                return;
            }
            m_prefetchRequested.fetch_add(job->groups.size(), std::memory_order_relaxed);
            m_prefetchJobs.fetch_add(1, std::memory_order_relaxed);
            m_prefetchInFlight.fetch_add(1, std::memory_order_acq_rel);
            JobSystem::Kick(&ClusterPageStore::RunPrefetchJob, job.release());
            job = std::make_unique<PrefetchJob>();
            job->store = this;
            jobBytes = 0;
        };

        for (uint32_t group : groups) {
            if (group >= m_pages.size()) {
                continue;
            }
            // Only this thread moves a page out of 0, so a plain load/store is enough.
            if (m_pageState[group].load(std::memory_order_relaxed) != 0u) {
                continue;
            }
            m_pageState[group].store(1u, std::memory_order_relaxed);
            job->groups.push_back(group);
            jobBytes += m_pages[group].size;
            if (jobBytes >= kBytesPerJob) {
                kick();
            }
        }
        kick();
    }

    void ClusterPageStore::SetPrefetchEnabled(bool enabled)
    {
        m_prefetchEnabled = enabled;
    }

    ClusterPagePrefetchStats ClusterPageStore::GetPrefetchStats() const
    {
        ClusterPagePrefetchStats stats{};
        stats.enabled        = m_prefetchEnabled;
        stats.requestedPages = m_prefetchRequested.load(std::memory_order_relaxed);
        stats.readyPages     = m_prefetchReady.load(std::memory_order_relaxed);
        stats.jobs           = m_prefetchJobs.load(std::memory_order_relaxed);
        stats.inFlightJobs   = static_cast<uint32_t>((std::max)(0, m_prefetchInFlight.load(std::memory_order_acquire)));
        stats.jobMs          = static_cast<double>(m_prefetchMicroseconds.load(std::memory_order_relaxed)) / 1000.0;
        return stats;
    }

    const uint8_t* ClusterPageStore::BodyData() const
    {
        return m_mappedView ? m_mappedView + m_mappedBodyOffset : m_bytes.data();
    }

    std::span<const uint8_t> ClusterPageStore::GetPageBytes(uint32_t group) const
    {
        const ClusterPageEntry& entry = m_pages[group];
        return std::span<const uint8_t>(BodyData() + entry.offset, entry.size);
    }

    ClusterPageBacking ClusterPageStore::DefaultBackingFromEnvironment()
    {
        char value[16] = {};
        size_t length = 0;
        if (getenv_s(&length, value, sizeof(value), "SASAMI_PAGE_STORE") == 0 && length > 0) {
            if (_stricmp(value, "ram") == 0) {
                return ClusterPageBacking::Ram;
            }
        }
        return ClusterPageBacking::Disk;
    }

    void ClusterPageStore::Unmap()
    {
        if (m_mappedView) {
            WaitForPrefetch();
            UnmapViewOfFile(m_mappedView);
            m_mappedView = nullptr;
            m_mappedBodyOffset = 0;
        }
    }

    bool ClusterPageStore::MapFile(const std::filesystem::path& path, uint64_t expectedHash)
    {
        // FILE_SHARE_DELETE so clean-temp.ps1 (or another instance) can still unlink a file we have mapped.
        HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_RANDOM_ACCESS, nullptr);
        if (file == INVALID_HANDLE_VALUE) {
            return false;
        }
        LARGE_INTEGER fileSize{};
        const bool sized = GetFileSizeEx(file, &fileSize) != 0;
        HANDLE mapping = sized && fileSize.QuadPart >= static_cast<LONGLONG>(sizeof(ClusterPageFileHeader))
            ? CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr)
            : nullptr;
        // The view keeps the file and the section alive on its own.
        CloseHandle(file);
        if (!mapping) {
            return false;
        }
        const void* view = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0);
        CloseHandle(mapping);
        if (!view) {
            return false;
        }

        const auto* base = static_cast<const uint8_t*>(view);
        ClusterPageFileHeader header{};
        std::memcpy(&header, base, sizeof(header));
        const uint64_t size = static_cast<uint64_t>(fileSize.QuadPart);
        const uint64_t tableBytes = static_cast<uint64_t>(m_pages.size()) * sizeof(ClusterPageEntry);
        const bool valid =
            std::memcmp(header.magic, "SPAG", 4) == 0 &&
            header.version == ClusterPageFileHeader{}.version &&
            header.pageCount == m_pages.size() &&
            header.contentHash == expectedHash &&
            header.bodyBytes == m_stats.totalBytes &&
            header.bodyOffset >= sizeof(header) + tableBytes &&
            header.bodyOffset + header.bodyBytes <= size &&
            (tableBytes == 0 || std::memcmp(base + sizeof(header), m_pages.data(), tableBytes) == 0);
        if (!valid) {
            UnmapViewOfFile(view);
            return false;
        }

        Unmap();
        m_mappedView = base;
        m_mappedBodyOffset = header.bodyOffset;
        return true;
    }

    bool ClusterPageStore::MoveToFile(const std::filesystem::path& directory)
    {
        if (m_mappedView) {
            return true;
        }
        if (!IsBuilt()) {
            return false;
        }

        ClusterPageBackingStats stats{};
        auto fail = [&](std::string reason) {
            stats.backing = ClusterPageBacking::Ram;
            stats.fileName.clear();
            stats.lastError = std::move(reason);
            m_backingStats = stats;
            DebugLog(("ClusterPageStore: page file not used, pages stay in RAM: " + m_backingStats.lastError + "\n").c_str());
            return false;
        };
        if (directory.empty()) {
            return fail("no cache directory");
        }

        const auto hashStart = std::chrono::steady_clock::now();
        const uint64_t hash = HashPageContent(m_pages, m_bytes.data(), m_bytes.size(), ClusterPageFileHeader{}.version);
        stats.hashMs = MillisecondsSince(hashStart);

        char name[40] = {};
        std::snprintf(name, sizeof(name), "pages-%016llx.spage", static_cast<unsigned long long>(hash));
        const std::filesystem::path path = directory / name;
        stats.fileName = name;

        std::error_code ec;
        std::filesystem::create_directories(directory, ec);

        bool mapped = false;
        if (std::filesystem::exists(path, ec)) {
            // Mark it used for clean-temp.ps1, which drops caches by their last write/access time.
            std::filesystem::last_write_time(path, std::filesystem::file_time_type::clock::now(), ec);
            const auto mapStart = std::chrono::steady_clock::now();
            mapped = MapFile(path, hash);
            stats.mapMs = MillisecondsSince(mapStart);
            stats.fileReused = mapped;
        }

        if (!mapped) {
            ClusterPageFileHeader header{};
            header.pageCount   = static_cast<uint32_t>(m_pages.size());
            header.contentHash = hash;
            header.bodyOffset  = Align16(static_cast<uint32_t>(sizeof(header) + m_pages.size() * sizeof(ClusterPageEntry)));
            header.bodyBytes   = m_stats.totalBytes;

            // Written under a per-process name and renamed, so two instances starting on the same scene
            // never map a half-written file.
            std::filesystem::path tempPath = path;
            tempPath += "." + std::to_string(GetCurrentProcessId()) + ".tmp";
            const auto writeStart = std::chrono::steady_clock::now();
            {
                std::ofstream out(tempPath, std::ios::binary | std::ios::trunc);
                if (!out) {
                    return fail("cannot open " + tempPath.string());
                }
                out.write(reinterpret_cast<const char*>(&header), sizeof(header));
                out.write(reinterpret_cast<const char*>(m_pages.data()),
                          static_cast<std::streamsize>(m_pages.size() * sizeof(ClusterPageEntry)));
                const uint64_t padding = header.bodyOffset - sizeof(header) - m_pages.size() * sizeof(ClusterPageEntry);
                const char zeros[16] = {};
                out.write(zeros, static_cast<std::streamsize>(padding));
                out.write(reinterpret_cast<const char*>(m_bytes.data()), static_cast<std::streamsize>(m_bytes.size()));
                if (!out) {
                    out.close();
                    std::filesystem::remove(tempPath, ec);
                    return fail("write failed for " + tempPath.string());
                }
            }
            std::filesystem::rename(tempPath, path, ec);
            if (ec) {
                // Most likely another instance published (and mapped) the same file meanwhile: use that one.
                std::error_code removeEc;
                std::filesystem::remove(tempPath, removeEc);
            }
            stats.writeMs = MillisecondsSince(writeStart);

            const auto mapStart = std::chrono::steady_clock::now();
            mapped = MapFile(path, hash);
            stats.mapMs = MillisecondsSince(mapStart);
            if (!mapped) {
                return fail("cannot map " + path.string() + (ec ? " (rename: " + ec.message() + ")" : std::string()));
            }
        }

        m_bytes.clear();
        m_bytes.shrink_to_fit();
        stats.backing = ClusterPageBacking::Disk;
        stats.contentHash = hash;
        m_backingStats = stats;
        ResetPrefetchState();
        return true;
    }

    bool ClusterPageStore::VerifyContent(uint64_t& outHash) const
    {
        outHash = HashPageContent(m_pages, BodyData(), m_stats.totalBytes, ClusterPageFileHeader{}.version);
        return m_backingStats.backing != ClusterPageBacking::Disk || outHash == m_backingStats.contentHash;
    }

    void ClusterPageStore::MoveToRam()
    {
        if (!m_mappedView) {
            return;
        }
        const uint8_t* body = BodyData();
        m_bytes.assign(body, body + m_stats.totalBytes);
        Unmap();
        m_backingStats = ClusterPageBackingStats{};
        ResetPrefetchState();
    }

    std::string ClusterPageStore::FormatReport() const
    {
        const ClusterPagePrefetchStats prefetch = GetPrefetchStats();
        char buffer[768] = {};
        std::snprintf(buffer, sizeof(buffer),
            "OK pages=%u bytes=%.2fMB min=%u max=%u avg=%u maxClusters=%u descBytes=%llu vertexIdBytes=%llu triBytes=%llu skipped=%u oversizedPages=%u"
            " backing=%s ramBodyMB=%.2f file=%s reused=%d hashMs=%.1f writeMs=%.1f mapMs=%.2f"
            " async=%d prefetched=%llu/%llu jobs=%llu inFlight=%u prefetchMs=%.1f%s%s",
            m_stats.pageCount, static_cast<double>(m_stats.totalBytes) / (1024.0 * 1024.0),
            m_stats.minPageBytes, m_stats.maxPageBytes, m_stats.avgPageBytes, m_stats.maxClustersPerPage,
            static_cast<unsigned long long>(m_stats.clusterDescBytes),
            static_cast<unsigned long long>(m_stats.vertexIdBytes),
            static_cast<unsigned long long>(m_stats.triangleBytes),
            m_stats.skippedClusters, m_stats.oversizedPages,
            m_backingStats.backing == ClusterPageBacking::Disk ? "disk" : "ram",
            static_cast<double>(GetRamBodyBytes()) / (1024.0 * 1024.0),
            m_backingStats.fileName.empty() ? "-" : m_backingStats.fileName.c_str(),
            m_backingStats.fileReused ? 1 : 0,
            m_backingStats.hashMs, m_backingStats.writeMs, m_backingStats.mapMs,
            prefetch.enabled ? 1 : 0,
            static_cast<unsigned long long>(prefetch.readyPages),
            static_cast<unsigned long long>(prefetch.requestedPages),
            static_cast<unsigned long long>(prefetch.jobs),
            prefetch.inFlightJobs, prefetch.jobMs,
            m_backingStats.lastError.empty() ? "" : " error=",
            m_backingStats.lastError.c_str());
        return buffer;
    }
}
