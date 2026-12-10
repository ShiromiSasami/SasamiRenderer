#pragma once

#include <atomic>
#include <chrono>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>

namespace SasamiEngine::inline Application::Debug
{
    // Runs Source/NativeTools/Kimodo/kimodo-gen.sh in WSL on a worker thread (`wsl.exe --cd <repo> --exec bash ...`,
    // hidden console) and reports the BVH it wrote. One job at a time; the caller polls TakeFinished()
    // from the main thread and loads the file itself. The repo root is found from the exe
    // (Build/bin/<platform>/<config>[/<rhi>]); outputs go to Build/tmp/kimodo/.
    class KimodoMotionGenerator
    {
    public:
        struct Request
        {
            std::string prompt;          // no '"' or '\' (they would need escaping on the wsl.exe command line)
            float durationSec = 5.0f;
            int seed = 0;
            std::string convertNpz;      // non-empty: kimodo_convert this repo-relative Kimodo NPZ instead of generating
        };

        struct Result
        {
            bool ok = false;
            std::filesystem::path bvhPath;
            std::string message;         // last lines of the script's stderr/stdout
            double seconds = 0.0;
        };

        ~KimodoMotionGenerator();

        bool Start(const Request& request, std::string& error);
        bool IsRunning() const { return m_running.load(); }
        // True once per finished job; fills `out`.
        bool TakeFinished(Result& out);
        double RunningSeconds() const;
        std::string LastOutputStem() const;

        static std::filesystem::path FindRepoRoot();

    private:
        void Run(std::wstring commandLine, std::filesystem::path repoRoot, std::filesystem::path bvhPath);

        std::thread m_thread;
        std::atomic<bool> m_running{ false };
        mutable std::mutex m_mutex;
        bool m_finished = false;
        Result m_result;
        std::string m_outputStem;
        std::chrono::steady_clock::time_point m_start;
        void* m_process = nullptr;   // HANDLE of wsl.exe while running (terminated on destruction)
    };
}
