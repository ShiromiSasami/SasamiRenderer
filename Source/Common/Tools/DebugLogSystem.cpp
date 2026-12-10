module;

#if defined(_WIN32)
#define NOMINMAX
#include <windows.h>
#elif defined(__ANDROID__)
#include <android/log.h>
#endif

#include <atomic>
#include <chrono>
#include <cstdint>
#include <ctime>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

module Sasami.Common;

#define SASAMI_COMPILE_LOG_SINKS
#include "../../NativeTools/Logging/LogSinks.inl"
#undef SASAMI_COMPILE_LOG_SINKS

namespace SasamiEngine::inline Common::Logging
{
    using namespace NativeTools::Logging;

    DebugLogSystem& DebugLogSystem::Instance()
    {
        static DebugLogSystem instance;
        return instance;
    }

    DebugLogSystem::DebugLogSystem()
    {
        AddSink([](DebugLogLevel, std::wstring_view message) {
            WriteToDebugger(message);
        }, DebugLogLevel::Info);

        AddSink([](DebugLogLevel, std::wstring_view message) {
            WriteToLogFile(message);
        }, DebugLogLevel::Info);
    }

    DebugLogSystem::SinkHandle DebugLogSystem::AddSink(Sink sink, DebugLogLevel minLevel)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        const SinkHandle handle = m_nextHandle++;
        m_sinks.push_back(RegisteredSink{ handle, minLevel, std::move(sink) });
        return handle;
    }

    void DebugLogSystem::RemoveSink(SinkHandle handle)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        std::erase_if(m_sinks, [handle](const RegisteredSink& entry) { return entry.handle == handle; });
    }

    bool DebugLogSystem::IsCategoryEnabledLocked(std::string_view category) const
    {
        const auto it = m_categoryEnabled.find(std::string(category));
        if (it == m_categoryEnabled.end()) {
            // Unregistered categories default to enabled: a missing SetCategoryEnabled()
            // call should never silently drop log output.
            return true;
        }
        return it->second;
    }

    void DebugLogSystem::Dispatch(DebugLogLevel level, std::wstring_view message, std::string_view category)
    {
        // Logging is called from worker threads (asset loading, init tasks) while the
        // main thread logs every frame. The sink list and the sinks themselves -- the
        // file stream in particular -- are not individually thread-safe, and concurrent
        // std::ofstream writes corrupt its internal state rather than merely interleaving
        // output. One lock around dispatch keeps each message atomic and the list stable.
        std::lock_guard<std::mutex> lock(m_mutex);

        const bool explicitCategory = !category.empty();
        const std::string_view filterKey = explicitCategory ? category : kDefaultCategory;
        if (!IsCategoryEnabledLocked(filterKey)) {
            return;
        }

        std::wstring prefix;
        if (m_timestampEnabled.load(std::memory_order_relaxed)) {
            prefix += FormatTimestampPrefix();
        }
        if (explicitCategory) {
            prefix += FormatCategoryPrefix(category);
        }

        std::wstring formatted;
        std::wstring_view outMessage = message;
        if (!prefix.empty()) {
            formatted.reserve(prefix.size() + 1 + message.size());
            formatted += prefix;
            formatted += L' ';
            formatted += message;
            outMessage = formatted;
        }

        for (const auto& entry : m_sinks) {
            if (level >= entry.minLevel) {
                entry.sink(level, outMessage);
            }
        }
    }

    void DebugLogSystem::Log(DebugLogLevel level, const wchar_t* message)
    {
        Log(level, message, std::string_view{});
    }

    void DebugLogSystem::Log(DebugLogLevel level, const char* message)
    {
        Log(level, message, std::string_view{});
    }

    void DebugLogSystem::Log(DebugLogLevel level, const wchar_t* message, std::string_view category)
    {
        if (!message) {
            return;
        }
        Dispatch(level, message, category);
    }

    void DebugLogSystem::Log(DebugLogLevel level, const char* message, std::string_view category)
    {
        if (!message) {
            return;
        }
        const std::wstring wideMessage = NarrowToWideBestEffort(message);
        Dispatch(level, wideMessage, category);
    }

    void DebugLogSystem::SetTimestampEnabled(bool enabled)
    {
        m_timestampEnabled.store(enabled, std::memory_order_relaxed);
    }

    bool DebugLogSystem::IsTimestampEnabled() const
    {
        return m_timestampEnabled.load(std::memory_order_relaxed);
    }

    void DebugLogSystem::SetCategoryEnabled(std::string_view category, bool enabled)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_categoryEnabled[std::string(category)] = enabled;
    }

    bool DebugLogSystem::IsCategoryEnabled(std::string_view category) const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return IsCategoryEnabledLocked(category);
    }

    void DebugLogSystem::SetLogRotationEnabled(bool enabled)
    {
        GetRotationConfig().enabled.store(enabled, std::memory_order_relaxed);
    }

    void DebugLogSystem::SetLogRotationLimits(std::size_t maxFileSizeBytes, std::size_t maxGenerations)
    {
        auto& rotation = GetRotationConfig();
        rotation.maxSizeBytes.store(maxFileSizeBytes, std::memory_order_relaxed);
        rotation.maxGenerations.store(maxGenerations, std::memory_order_relaxed);
    }
}
