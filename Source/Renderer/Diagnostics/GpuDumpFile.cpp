// GpuDumpFile.cpp
// DirectX Dump Files: enables the app blob and the copy of the .dxdmp into Build\tmp\dxdump\.
#include "Renderer/Diagnostics/GpuDumpFile.h"

#include <windows.h>
#include <wrl/client.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <system_error>

import Sasami.Common;

namespace SasamiEngine::inline Renderer::Diagnostics::GpuDumpFile
{
    namespace
    {
        constexpr UINT64 APP_BLOB_METADATA = 0x5341534153414D49ull;  // "SASASAMI", shown in PIX's Application Blobs view
        constexpr uint32_t RECENT_PASS_COUNT = 64;
        constexpr size_t PASS_NAME_CAPACITY = 64;
        constexpr DWORD DUMP_WAIT_MS = 15000;

        // Written by the render / command threads and read by the runtime's dump thread without a lock: the
        // callbacks must not wait on anything a thread may hold while it releases the device (spec). Each char
        // goes through atomic_ref (StoreText / LoadText) so this is no data race; a torn name is the worst
        // outcome, acceptable for a post-mortem hint.
        std::atomic<uint64_t> s_submittedFrames{ 0 };
        std::atomic<uint32_t> s_passCursor{ 0 };
        char s_recentPasses[RECENT_PASS_COUNT][PASS_NAME_CAPACITY] = {};
        char s_lastDebugCommand[256] = {};

        ID3D12DeviceDumpFile* s_dumpFile = nullptr;  // non-owning: the callbacks may not AddRef / Release
        wchar_t s_copyFolder[MAX_PATH] = {};
        char s_blob[RECENT_PASS_COUNT * (PASS_NAME_CAPACITY + 4) + 1024] = {};
        HANDLE s_dumpDoneEvent = nullptr;
        std::atomic<bool> s_waitedForDump{ false };

        // Build\tmp\dxdump\ when the exe sits under the repo's Build\ (Build\bin\x64\<cfg>\), else <exeDir>\dxdump\.
        std::filesystem::path ResolveCopyFolder()
        {
            wchar_t exePath[MAX_PATH] = {};
            GetModuleFileNameW(nullptr, exePath, MAX_PATH);
            const std::filesystem::path exeDir = std::filesystem::path(exePath).parent_path();
            for (std::filesystem::path dir = exeDir; dir.has_relative_path(); dir = dir.parent_path()) {
                if (_wcsicmp(dir.filename().c_str(), L"Build") == 0) {
                    return dir / L"tmp" / L"dxdump";
                }
            }
            return exeDir / L"dxdump";
        }

        template <size_t N>
        void StoreText(char (&dst)[N], std::string_view src)
        {
            const size_t length = (src.size() < N - 1) ? src.size() : N - 1;
            for (size_t i = 0; i < length; ++i) {
                std::atomic_ref<char>(dst[i]).store(src[i], std::memory_order_relaxed);
            }
            std::atomic_ref<char>(dst[length]).store('\0', std::memory_order_relaxed);
        }

        template <size_t N>
        void LoadText(char (&src)[N], char (&out)[N])
        {
            for (size_t i = 0; i < N - 1; ++i) {
                out[i] = std::atomic_ref<char>(src[i]).load(std::memory_order_relaxed);
                if (out[i] == '\0') {
                    return;
                }
            }
            out[N - 1] = '\0';
        }

        UINT BeginCallback(UINT64 /*flags*/)
        {
            const uint32_t cursor = s_passCursor.load(std::memory_order_relaxed);
            const uint32_t count = (cursor < RECENT_PASS_COUNT) ? cursor : RECENT_PASS_COUNT;
            char command[sizeof(s_lastDebugCommand)] = {};
            LoadText(s_lastDebugCommand, command);
            int length = std::snprintf(s_blob, sizeof(s_blob),
                "SasamiRenderer dump context\nsubmittedFrames=%llu\nlastDebugCommand=%s\n"
                "recentPasses (CPU recording order, oldest first, %u of %u):\n",
                static_cast<unsigned long long>(s_submittedFrames.load(std::memory_order_relaxed)),
                command, count, cursor);
            for (uint32_t i = cursor - count; i != cursor && length > 0 && static_cast<size_t>(length) < sizeof(s_blob); ++i) {
                char pass[PASS_NAME_CAPACITY] = {};
                LoadText(s_recentPasses[i % RECENT_PASS_COUNT], pass);
                length += std::snprintf(s_blob + length, sizeof(s_blob) - static_cast<size_t>(length), "  %s\n", pass);
            }
            if (length < 0) {
                length = 0;
            }
            const UINT size = static_cast<UINT>((static_cast<size_t>(length) < sizeof(s_blob)) ? length : sizeof(s_blob) - 1);
            const HRESULT hr = (size > 0) ? s_dumpFile->AddBlobToDumpFile(s_blob, size, APP_BLOB_METADATA) : E_INVALIDARG;
            char line[128] = {};
            std::snprintf(line, sizeof(line), "[DumpFile] begin: attached %u bytes of app context (hr=0x%08lX).\n",
                size, static_cast<unsigned long>(hr));
            DebugLog(line);
            return 1;
        }

        void EndCallback(const wchar_t* dumpPath)
        {
            // The runtime deletes its file once this returns unless RetainDumpFile is on, so copy it here.
            wchar_t line[MAX_PATH * 3] = {};
            if (!dumpPath || !dumpPath[0]) {
                DebugLog("[DumpFile] written: the runtime reported no path.\n");
            } else {
                const wchar_t* slash = std::wcsrchr(dumpPath, L'\\');
                wchar_t copyPath[MAX_PATH * 2] = {};
                _snwprintf_s(copyPath, _TRUNCATE, L"%s\\%s", s_copyFolder, slash ? slash + 1 : dumpPath);
                const BOOL copied = s_copyFolder[0] ? CopyFileW(dumpPath, copyPath, FALSE) : FALSE;
                const DWORD error = copied ? 0 : GetLastError();
                _snwprintf_s(line, _TRUNCATE, L"[DumpFile] written: %s copy=%s copied=%d error=0x%08lX\n",
                    dumpPath, copyPath, copied ? 1 : 0, error);
                DebugLog(line);
            }
            if (s_dumpDoneEvent) {
                SetEvent(s_dumpDoneEvent);
            }
        }
    }

    void Enable(ID3D12Device* device)
    {
        // A recreated device starts clean: no pointer into the old device, and OnDeviceRemoved may wait again.
        s_dumpFile = nullptr;
        s_waitedForDump = false;
        if (s_dumpDoneEvent) {
            ResetEvent(s_dumpDoneEvent);
        }
        if (!device) {
            return;
        }
        D3D12_FEATURE_DATA_DUMP_FILE support{};
        const HRESULT supportHr = device->CheckFeatureSupport(D3D12_FEATURE_DUMP_FILE, &support, sizeof(support));
        char line[512] = {};
        if (FAILED(supportHr)) {
            std::snprintf(line, sizeof(line),
                "[DumpFile] unavailable: CheckFeatureSupport(DUMP_FILE) hr=0x%08lX (D3D12 runtime older than Agility "
                "SDK 1.620, e.g. D3D12\\D3D12Core.dll was not loaded). Rendering is unaffected.\n",
                static_cast<unsigned long>(supportHr));
            DebugLog(line);
            return;
        }
        if (!support.SupportedByOS) {
            DebugLog("[DumpFile] unavailable: this Windows build does not write dump files (needs Windows 11 "
                     "24H2 / 25H2 build 26100.8524 / 26200.8524 or later). Rendering is unaffected.\n");
            return;
        }
        Microsoft::WRL::ComPtr<ID3D12DeviceDumpFile> dumpFile;
        const HRESULT queryHr = device->QueryInterface(IID_PPV_ARGS(&dumpFile));
        if (FAILED(queryHr)) {
            std::snprintf(line, sizeof(line), "[DumpFile] unavailable: QueryInterface(ID3D12DeviceDumpFile) hr=0x%08lX.\n",
                static_cast<unsigned long>(queryHr));
            DebugLog(line);
            return;
        }

        const std::filesystem::path folder = ResolveCopyFolder();
        std::error_code ec;
        std::filesystem::create_directories(folder, ec);
        wcsncpy_s(s_copyFolder, folder.c_str(), _TRUNCATE);
        if (!s_dumpDoneEvent) {
            s_dumpDoneEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        }

        // The pointer stays valid while the device lives; a recreated device replaces it (callbacks of a
        // destroyed device never start).
        s_dumpFile = dumpFile.Get();
        dumpFile->SetDumpFileCallbacks(BeginCallback, EndCallback);
        // Keep the runtime's copy in %LOCALAPPDATA%\CrashDumps too, so a failed copy loses nothing.
        dumpFile->RetainDumpFile(TRUE);

        wchar_t wideLine[MAX_PATH + 192] = {};
        _snwprintf_s(wideLine, _TRUNCATE,
            L"[DumpFile] enabled: driverTier=%d driverOptionsMask=0x%X (tier 0 = runtime data only, no GPU state) "
            L"copyFolder=%s%s\n",
            static_cast<int>(support.DumpFileDriverTier), support.DumpFileDriverOptionsMask, s_copyFolder,
            ec ? L" (create failed)" : L"");
        DebugLog(wideLine);
    }

    void NoteFrameSubmitted()
    {
        s_submittedFrames.fetch_add(1, std::memory_order_relaxed);
    }

    void NotePass(const char* name)
    {
        if (!name) {
            return;
        }
        const uint32_t slot = s_passCursor.fetch_add(1, std::memory_order_relaxed) % RECENT_PASS_COUNT;
        StoreText(s_recentPasses[slot], name);
    }

    void NoteDebugCommand(std::string_view line)
    {
        StoreText(s_lastDebugCommand, line);
    }

    void OnDeviceRemoved(HRESULT removedReason)
    {
        if (!s_dumpFile || s_waitedForDump.exchange(true)) {
            return;
        }
        char line[256] = {};
        const bool timeout = (removedReason == DXGI_ERROR_DEVICE_HUNG || removedReason == DXGI_ERROR_DEVICE_RESET);
        std::snprintf(line, sizeof(line), "[DumpFile] device removed: errorCode=0x%08X (7 = hung, 9 = page fault)%s\n",
            static_cast<unsigned int>(s_dumpFile->GetDeviceErrorCode()),
            timeout ? "; waiting for the dump" : "; not a GPU timeout, no dump expected");
        DebugLog(line);
        if (!timeout || !s_dumpDoneEvent) {
            return;
        }
        const DWORD waited = WaitForSingleObject(s_dumpDoneEvent, DUMP_WAIT_MS);
        std::snprintf(line, sizeof(line), "[DumpFile] dump %s.\n",
            (waited == WAIT_OBJECT_0) ? "finished (see the written: line)" : "not written within 15 s");
        DebugLog(line);
    }
}
