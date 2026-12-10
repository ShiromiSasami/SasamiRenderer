#pragma once

#include <cstdio>
#include <windows.h>
#include <DbgHelp.h>

#pragma comment(lib, "Dbghelp.lib")

// Unhandled-exception handler (task 20261205-crash-handler-minidump): writes <exe>.dmp next to <exe>.log and
// appends a "[Crash] code=... dump=..." line to that log. The dump is written by a thread started at install time,
// so a stack overflow (no stack left on the faulting thread) still gets one. The log line bypasses DebugLogSystem:
// the faulting thread may hold its mutex. Not caught: crashes under a debugger, abort() / std::terminate and CRT
// invalid-parameter / purecall handlers (they do not raise an SEH exception).
namespace SasamiEngine::inline Application::Runtime::CrashHandler
{
    struct State
    {
        HANDLE crashEvent = nullptr;
        HANDLE doneEvent = nullptr;
        volatile LONG claimed = 0;
        EXCEPTION_POINTERS* pointers = nullptr;
        DWORD threadId = 0;
        wchar_t exePath[MAX_PATH] = {};
    };

    inline State& GetState()
    {
        static State state;
        return state;
    }

    // Appends one line to <exe>.log. The log's std::ofstream is opened shareable (_SH_DENYNO) and flushed after
    // every line, so an append handle lands after the last line the app wrote.
    inline void AppendToExeLog(const wchar_t* exePath, const char* line, size_t length)
    {
        wchar_t logPath[MAX_PATH + 8] = {};
        swprintf_s(logPath, L"%s.log", exePath);
        HANDLE file = CreateFileW(logPath, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) {
            return;
        }
        DWORD written = 0;
        WriteFile(file, line, static_cast<DWORD>(length), &written, nullptr);
        CloseHandle(file);
    }

    inline DWORD WINAPI WriterThread(void*)
    {
        State& state = GetState();
        WaitForSingleObject(state.crashEvent, INFINITE);

        // Written to <exe>.dmp.tmp and renamed once complete, so a failed write keeps the previous crash's dump.
        wchar_t dumpPath[MAX_PATH + 8] = {};
        wchar_t tempPath[MAX_PATH + 16] = {};
        swprintf_s(dumpPath, L"%s.dmp", state.exePath);
        swprintf_s(tempPath, L"%s.tmp", dumpPath);
        BOOL dumped = FALSE;
        DWORD error = 0;
        HANDLE file = CreateFileW(tempPath, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file != INVALID_HANDLE_VALUE) {
            MINIDUMP_EXCEPTION_INFORMATION info{ state.threadId, state.pointers, FALSE };
            const auto type = static_cast<MINIDUMP_TYPE>(MiniDumpWithIndirectlyReferencedMemory |
                MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules);
            dumped = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), file, type, &info, nullptr, nullptr);
            if (!dumped) {
                error = GetLastError();
            }
            CloseHandle(file);
            if (dumped && !MoveFileExW(tempPath, dumpPath, MOVEFILE_REPLACE_EXISTING)) {
                dumped = FALSE;
                error = GetLastError();
            }
        } else {
            error = GetLastError();
        }

        // Stack buffers only: the faulting thread may hold the heap lock.
        char dumpPathUtf8[MAX_PATH * 3] = {};
        WideCharToMultiByte(CP_UTF8, 0, dumpPath, -1, dumpPathUtf8, static_cast<int>(sizeof(dumpPathUtf8)), nullptr, nullptr);
        const EXCEPTION_RECORD* record = state.pointers ? state.pointers->ExceptionRecord : nullptr;
        char line[MAX_PATH * 3 + 160] = {};
        const int length = snprintf(line, sizeof(line), "[Crash] code=0x%08lX address=%p thread=%lu dump=%s written=%d error=0x%08lX\n",
            record ? record->ExceptionCode : 0ul, record ? record->ExceptionAddress : nullptr,
            state.threadId, dumpPathUtf8, dumped ? 1 : 0, error);
        if (length > 0) {
            OutputDebugStringA(line);
            AppendToExeLog(state.exePath, line, (static_cast<size_t>(length) < sizeof(line)) ? static_cast<size_t>(length) : sizeof(line) - 1);
        }

        SetEvent(state.doneEvent);
        return 0;
    }

    inline LONG WINAPI UnhandledFilter(EXCEPTION_POINTERS* pointers)
    {
        State& state = GetState();
        // The first faulting thread hands its exception to the writer; any other one only waits for the dump.
        if (InterlockedCompareExchange(&state.claimed, 1, 0) == 0) {
            state.pointers = pointers;
            state.threadId = GetCurrentThreadId();
            SetEvent(state.crashEvent);
        }
        WaitForSingleObject(state.doneEvent, 30000);
        return EXCEPTION_EXECUTE_HANDLER;
    }

    // Call once at startup, before the app creates its window. Later calls do nothing.
    inline void Install()
    {
        State& state = GetState();
        if (state.crashEvent) {
            return;
        }
        GetModuleFileNameW(nullptr, state.exePath, MAX_PATH);
        state.crashEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        state.doneEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!state.crashEvent || !state.doneEvent) {
            return;
        }
        HANDLE thread = CreateThread(nullptr, 0, WriterThread, nullptr, 0, nullptr);
        if (!thread) {
            return;
        }
        SetThreadDescription(thread, L"CrashDumpWriter");
        CloseHandle(thread);
        SetUnhandledExceptionFilter(UnhandledFilter);
    }
}
