#ifndef SASAMI_COMPILE_LOG_SINKS
#error LogSinks.inl is private to the engine logging implementation.
#endif

namespace SasamiEngine::NativeTools::Logging
{
    namespace
    {
        constexpr std::string_view kDefaultCategory = "General";

        // --- Timestamp formatting -------------------------------------------------
        // Wall-clock time (not process-uptime) so log lines can be cross-referenced
        // with other logs / external tools.
        std::wstring FormatTimestampPrefix()
        {
            const auto now = std::chrono::system_clock::now();
            const std::time_t nowTimeT = std::chrono::system_clock::to_time_t(now);
            const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;

            std::tm localTm{};
            localtime_s(&localTm, &nowTimeT);

            wchar_t buffer[32] = {};
            swprintf_s(buffer, L"[%02d:%02d:%02d.%03lld]", localTm.tm_hour, localTm.tm_min, localTm.tm_sec, static_cast<long long>(ms.count()));
            return buffer;
        }

        // --- Category tagging -------------------------------------------------------
        std::wstring FormatCategoryPrefix(std::string_view category)
        {
            const std::string narrowCategory(category);
            return L"[" + NarrowToWideBestEffort(narrowCategory.c_str()) + L"]";
        }

        // --- File-sink rotation ------------------------------------------------------
        struct LogRotationConfig
        {
            std::atomic<bool> enabled{ true };
            std::atomic<std::size_t> maxSizeBytes{ 10ull * 1024ull * 1024ull };
            std::atomic<std::size_t> maxGenerations{ 3 };
        };

        LogRotationConfig& GetRotationConfig()
        {
            static LogRotationConfig sConfig;
            return sConfig;
        }

        std::filesystem::path MakeGenerationPath(const std::filesystem::path& activePath, std::size_t generation)
        {
            if (generation == 0) {
                return activePath;
            }

            wchar_t genSuffix[16] = {};
            swprintf_s(genSuffix, L"%zu", generation);

            const std::wstring stem = activePath.stem().wstring();
            const std::wstring ext = activePath.extension().wstring();
            return activePath.parent_path() / (stem + L"." + genSuffix + ext);
        }

        // Best-effort: failures are swallowed so a broken filesystem never takes the
        // logging path (and therefore the app) down with it.
        void RotateLogFile(const std::filesystem::path& activePath, std::size_t maxGenerations)
        {
            std::error_code ec;

            if (maxGenerations == 0) {
                std::filesystem::remove(activePath, ec);
                return;
            }

            const auto oldest = MakeGenerationPath(activePath, maxGenerations);
            ec.clear();
            if (std::filesystem::exists(oldest, ec)) {
                ec.clear();
                std::filesystem::remove(oldest, ec);
            }

            for (std::size_t generation = maxGenerations; generation >= 1; --generation) {
                const auto dst = MakeGenerationPath(activePath, generation);
                const auto src = MakeGenerationPath(activePath, generation - 1);
                ec.clear();
                if (std::filesystem::exists(src, ec)) {
                    ec.clear();
                    std::filesystem::rename(src, dst, ec);
                }
            }
        }

        bool ShouldRotate(const std::filesystem::path& activePath, std::size_t pendingBytes, std::size_t maxSizeBytes)
        {
            if (maxSizeBytes == 0) {
                return false;
            }

            std::error_code ec;
            const auto currentSize = std::filesystem::file_size(activePath, ec);
            if (ec) {
                return false;
            }

            return (static_cast<std::uintmax_t>(currentSize) + pendingBytes) > maxSizeBytes;
        }

        struct DebugLogFileState
        {
            std::ofstream stream;
            std::filesystem::path path;
        };

        DebugLogFileState& GetDebugLogFileState()
        {
            static DebugLogFileState sState = []() {
                DebugLogFileState state;
                wchar_t exePath[MAX_PATH] = {};
                GetModuleFileNameW(nullptr, exePath, MAX_PATH);
                state.path = std::wstring(exePath) + L".log";
                state.stream.open(state.path, std::ios::out | std::ios::trunc);
                return state;
            }();
            return sState;
        }

        // Rotation happens here, guarded by the same lock the caller (Dispatch) already
        // holds around sink invocation -- see the m_mutex comment in the header.
        void WriteToDebugger(std::wstring_view message)
        {
            const std::wstring nullTerminated(message);
            ::OutputDebugStringW(nullTerminated.c_str());
        }

        void WriteToLogFile(std::wstring_view message)
        {
            auto& state = GetDebugLogFileState();
            auto& f = state.stream;
            if (!f.is_open() || message.empty()) {
                return;
            }

            const int utf8Required = ::WideCharToMultiByte(CP_UTF8, 0, message.data(), static_cast<int>(message.size()), nullptr, 0, nullptr, nullptr);
            if (utf8Required <= 0) {
                return;
            }

            std::string utf8(static_cast<size_t>(utf8Required), '\0');
            ::WideCharToMultiByte(CP_UTF8, 0, message.data(), static_cast<int>(message.size()), utf8.data(), utf8Required, nullptr, nullptr);

            auto& rotation = GetRotationConfig();
            if (rotation.enabled.load(std::memory_order_relaxed)) {
                const std::size_t maxBytes = rotation.maxSizeBytes.load(std::memory_order_relaxed);
                const std::size_t maxGenerations = rotation.maxGenerations.load(std::memory_order_relaxed);
                if (ShouldRotate(state.path, utf8.size(), maxBytes)) {
                    f.close();
                    RotateLogFile(state.path, maxGenerations);
                    f.open(state.path, std::ios::out | std::ios::trunc);
                }
            }

            if (!f.is_open()) {
                return;
            }

            f << utf8;
            f.flush();
        }
    }
}

