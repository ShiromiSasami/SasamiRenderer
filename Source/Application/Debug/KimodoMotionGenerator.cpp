#include "Application/Debug/KimodoMotionGenerator.h"

#include <windows.h>

#include <ctime>
#include <iomanip>
#include <sstream>
#include <vector>

namespace SasamiEngine::inline Application::Debug
{
    namespace
    {
        std::wstring Widen(const std::string& text)
        {
            if (text.empty()) {
                return {};
            }
            const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
            std::wstring wide(static_cast<size_t>(length), L'\0');
            MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), length);
            return wide;
        }

        // Keeps the last `maxLines` non-empty lines, joined with " | " (debug replies are one line).
        std::string TailLines(const std::string& text, size_t maxLines)
        {
            std::vector<std::string> lines;
            std::istringstream in(text);
            std::string line;
            while (std::getline(in, line)) {
                while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) {
                    line.pop_back();
                }
                if (!line.empty()) {
                    lines.push_back(line);
                }
            }
            std::string joined;
            const size_t first = lines.size() > maxLines ? lines.size() - maxLines : 0;
            for (size_t i = first; i < lines.size(); ++i) {
                if (!joined.empty()) {
                    joined += " | ";
                }
                joined += lines[i];
            }
            return joined;
        }

        std::string TimeStamp()
        {
            const std::time_t now = std::time(nullptr);
            std::tm local{};
            localtime_s(&local, &now);
            std::ostringstream out;
            out << std::put_time(&local, "%Y%m%d-%H%M%S");
            return out.str();
        }
    }

    KimodoMotionGenerator::~KimodoMotionGenerator()
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_process != nullptr) {
                TerminateProcess(static_cast<HANDLE>(m_process), 1);
            }
        }
        if (m_thread.joinable()) {
            m_thread.join();
        }
    }

    std::filesystem::path KimodoMotionGenerator::FindRepoRoot()
    {
        wchar_t buffer[MAX_PATH] = {};
        const DWORD length = GetModuleFileNameW(nullptr, buffer, MAX_PATH);
        const std::filesystem::path exeDir = length > 0 ? std::filesystem::path(buffer).parent_path() : std::filesystem::current_path();
        for (std::filesystem::path p = exeDir; !p.empty() && p.has_parent_path() && p != p.parent_path(); p = p.parent_path()) {
            if (std::filesystem::exists(p / L"Source" / L"NativeTools" / L"Kimodo" / L"kimodo-gen.sh")) {
                return p;
            }
        }
        return {};
    }

    bool KimodoMotionGenerator::Start(const Request& request, std::string& error)
    {
        if (m_running.load()) {
            error = "a generation is already running";
            return false;
        }
        if (m_thread.joinable()) {
            m_thread.join();
        }
        const bool convert = !request.convertNpz.empty();
        if (!convert && request.prompt.empty()) {
            error = "empty prompt";
            return false;
        }
        const std::string& checked = convert ? request.convertNpz : request.prompt;
        if (checked.find_first_of("\"\\") != std::string::npos) {
            error = "the prompt/path must not contain '\"' or '\\'";
            return false;
        }
        const std::filesystem::path repoRoot = FindRepoRoot();
        if (repoRoot.empty()) {
            error = "repo root with Source/NativeTools/Kimodo/kimodo-gen.sh not found above the exe";
            return false;
        }

        const std::string stem = "Build/tmp/kimodo/" + TimeStamp() + (convert ? "_convert" : "_gen");
        std::wostringstream command;
        command << L"wsl.exe --cd \"" << repoRoot.wstring() << L"\" --exec bash Source/NativeTools/Kimodo/kimodo-gen.sh ";
        if (convert) {
            command << L"--convert \"" << Widen(request.convertNpz) << L"\" \"" << Widen(stem) << L"\"";
        } else {
            std::ostringstream numbers;
            numbers << request.durationSec << ' ' << request.seed;
            command << L"\"" << Widen(stem) << L"\" " << Widen(numbers.str()) << L" \"" << Widen(request.prompt) << L"\"";
        }

        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_finished = false;
            m_result = {};
            m_outputStem = stem;
            m_start = std::chrono::steady_clock::now();
        }
        m_running.store(true);
        std::filesystem::path bvhPath = repoRoot / std::filesystem::path(stem + ".bvh");
        bvhPath.make_preferred();
        m_thread = std::thread(&KimodoMotionGenerator::Run, this, command.str(), repoRoot, bvhPath);
        return true;
    }

    void KimodoMotionGenerator::Run(std::wstring commandLine, std::filesystem::path repoRoot, std::filesystem::path bvhPath)
    {
        Result result;
        result.bvhPath = bvhPath;

        SECURITY_ATTRIBUTES inherit{ sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE };
        HANDLE readPipe = nullptr;
        HANDLE writePipe = nullptr;
        std::string output;
        if (!CreatePipe(&readPipe, &writePipe, &inherit, 0)) {
            result.message = "CreatePipe failed";
        } else {
            SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);
            STARTUPINFOW startup{};
            startup.cb = sizeof(startup);
            startup.dwFlags = STARTF_USESTDHANDLES;
            startup.hStdInput = nullptr;
            startup.hStdOutput = writePipe;
            startup.hStdError = writePipe;
            PROCESS_INFORMATION process{};
            std::vector<wchar_t> mutableLine(commandLine.begin(), commandLine.end());
            mutableLine.push_back(L'\0');
            const std::wstring workDir = repoRoot.wstring();
            const BOOL created = CreateProcessW(nullptr, mutableLine.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
                                                nullptr, workDir.c_str(), &startup, &process);
            CloseHandle(writePipe);
            if (!created) {
                result.message = "CreateProcess(wsl.exe) failed, error " + std::to_string(GetLastError());
            } else {
                {
                    std::lock_guard<std::mutex> lock(m_mutex);
                    m_process = process.hProcess;
                }
                char chunk[4096];
                DWORD readBytes = 0;
                while (ReadFile(readPipe, chunk, sizeof(chunk), &readBytes, nullptr) && readBytes > 0) {
                    output.append(chunk, readBytes);
                }
                WaitForSingleObject(process.hProcess, INFINITE);
                DWORD exitCode = 1;
                GetExitCodeProcess(process.hProcess, &exitCode);
                {
                    std::lock_guard<std::mutex> lock(m_mutex);
                    m_process = nullptr;
                }
                CloseHandle(process.hThread);
                CloseHandle(process.hProcess);
                std::error_code ec;
                result.ok = exitCode == 0 && std::filesystem::exists(bvhPath, ec);
                result.message = "exit=" + std::to_string(exitCode) + " " + TailLines(output, 4);
            }
            CloseHandle(readPipe);
        }

        std::lock_guard<std::mutex> lock(m_mutex);
        result.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - m_start).count();
        m_result = std::move(result);
        m_finished = true;
        m_running.store(false);
    }

    bool KimodoMotionGenerator::TakeFinished(Result& out)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (!m_finished) {
            return false;
        }
        m_finished = false;
        out = m_result;
        return true;
    }

    double KimodoMotionGenerator::RunningSeconds() const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_running.load() ? std::chrono::duration<double>(std::chrono::steady_clock::now() - m_start).count() : 0.0;
    }

    std::string KimodoMotionGenerator::LastOutputStem() const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_outputStem;
    }
}
