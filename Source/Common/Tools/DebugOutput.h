#pragma once
#ifndef SASAMI_COMMON_MODULE_INTERFACE
#error This header belongs to the Sasami.Common module; write "import Sasami.Common;" instead.
#endif

#include <exception>
#include <fstream>
#include <string>
#if defined(_WIN32)
#include <windows.h>
#endif

#include "Common/Tools/DebugLogSystem.h"

namespace SasamiEngine::inline Common::Logging
{
#if defined(_WIN32)
    using DialogFlags = UINT;
    inline constexpr DialogFlags kDialogInfoFlags = MB_OK | MB_ICONINFORMATION;
    inline constexpr DialogFlags kDialogErrorFlags = MB_OK | MB_ICONERROR;
#else
    // No message box outside Windows: the dialog functions only log.
    using DialogFlags = unsigned int;
    inline constexpr DialogFlags kDialogInfoFlags = 0;
    inline constexpr DialogFlags kDialogErrorFlags = 0;
#endif

    inline std::wstring NarrowToWideBestEffort(const char* text)
    {
        if (!text || *text == '\0') {
            return L"";
        }

#if !defined(_WIN32)
        // wchar_t is UTF-32 here. Decode UTF-8; an invalid byte becomes U+FFFD.
        std::wstring wide;
        const auto* p = reinterpret_cast<const unsigned char*>(text);
        while (*p) {
            const unsigned char lead = *p++;
            int extra = lead < 0x80 ? 0 : (lead >> 5) == 0x6 ? 1 : (lead >> 4) == 0xE ? 2 : (lead >> 3) == 0x1E ? 3 : -1;
            char32_t code = extra == 0 ? lead : extra == 1 ? (lead & 0x1Fu) : extra == 2 ? (lead & 0x0Fu) : (lead & 0x07u);
            for (; extra > 0; --extra, ++p) {
                if ((*p & 0xC0u) != 0x80u) {
                    extra = -1;
                    break;
                }
                code = (code << 6) | (*p & 0x3Fu);
            }
            // An overlong NUL (C0 80) would end the string at the logcat sink, so it is invalid too.
            wide.push_back(extra < 0 || code == 0 ? L'\xFFFD' : static_cast<wchar_t>(code));
        }
        return wide;
#else
        const int utf8Required = ::MultiByteToWideChar(CP_UTF8, 0, text, -1, nullptr, 0);
        if (utf8Required > 0) {
            std::wstring wide(static_cast<size_t>(utf8Required), L'\0');
            ::MultiByteToWideChar(CP_UTF8, 0, text, -1, wide.data(), utf8Required);
            if (!wide.empty() && wide.back() == L'\0') {
                wide.pop_back();
            }
            return wide;
        }

        const int acpRequired = ::MultiByteToWideChar(CP_ACP, 0, text, -1, nullptr, 0);
        if (acpRequired > 0) {
            std::wstring wide(static_cast<size_t>(acpRequired), L'\0');
            ::MultiByteToWideChar(CP_ACP, 0, text, -1, wide.data(), acpRequired);
            if (!wide.empty() && wide.back() == L'\0') {
                wide.pop_back();
            }
            return wide;
        }

        return L"(failed to convert exception message to wide string)";
#endif
    }

    inline int ShowMessageDialog(const wchar_t* message, const wchar_t* title, DialogFlags flags)
    {
#if defined(_WIN32)
        return ::MessageBoxW(nullptr, message, title, flags);
#else
        (void)message;
        (void)title;
        (void)flags;
        return 0;
#endif
    }

    inline void DebugLog(const char* message)
    {
        if (!message) {
            return;
        }
        DebugLogSystem::Instance().Log(DebugLogLevel::Info, message);
    }

    inline void DebugLog(const wchar_t* message)
    {
        if (!message) {
            return;
        }
        DebugLogSystem::Instance().Log(DebugLogLevel::Info, message);
    }

    inline int DebugLogDialog(const wchar_t* message,
                              const wchar_t* title = L"Sasami Engine Debug",
                              DialogFlags flags = kDialogInfoFlags)
    {
        if (!message) {
            return 0;
        }

        DebugLog(message);
        const wchar_t* dialogTitle = (title && *title) ? title : L"Sasami Engine Debug";
        return ShowMessageDialog(message, dialogTitle, flags);
    }

    inline int DebugLogDialog(const char* message,
                              const wchar_t* title = L"Sasami Engine Debug",
                              DialogFlags flags = kDialogInfoFlags)
    {
        if (!message) {
            return 0;
        }

        DebugLog(message);
        const std::wstring wideMessage = NarrowToWideBestEffort(message);
        const wchar_t* dialogTitle = (title && *title) ? title : L"Sasami Engine Debug";
        return ShowMessageDialog(wideMessage.c_str(), dialogTitle, flags);
    }

    inline void ReportException(const wchar_t* context, const std::exception& ex, bool showDialog)
    {
        std::wstring fullMessage = L"[Exception] ";
        if (context && *context) {
            fullMessage += context;
            fullMessage += L": ";
        }
        fullMessage += NarrowToWideBestEffort(ex.what());
        fullMessage += L"\n";

        DebugLog(fullMessage.c_str());

        if (showDialog) {
            ShowMessageDialog(fullMessage.c_str(), L"Sasami Engine Exception", kDialogErrorFlags);
        }
    }

    inline void ReportUnknownException(const wchar_t* context, bool showDialog)
    {
        std::wstring fullMessage = L"[Exception] ";
        if (context && *context) {
            fullMessage += context;
            fullMessage += L": ";
        }
        fullMessage += L"Unknown exception.\n";

        DebugLog(fullMessage.c_str());

        if (showDialog) {
            ShowMessageDialog(fullMessage.c_str(), L"Sasami Engine Exception", kDialogErrorFlags);
        }
    }

#if defined(_DEBUG)
    namespace Internal
    {
        inline unsigned int& GetDebugDrawCounter()
        {
            static unsigned int sCount = 0;
            return sCount;
        }
    }

    // Running count of Draw/DrawIndexed calls issued this frame. Lets RenderGraph
    // correlate a D3D12 GPU-based-validation "Draw Index: [N]" report back to the
    // render pass that issued it, without a PIX/RenderDoc GPU capture attached.
    inline void DebugResetDrawCount() { Internal::GetDebugDrawCounter() = 0; }
    inline void DebugIncrementDrawCount() { ++Internal::GetDebugDrawCounter(); }
    inline unsigned int DebugGetDrawCount() { return Internal::GetDebugDrawCounter(); }

    namespace Internal
    {
        inline unsigned int& GetDebugDispatchCounter()
        {
            static unsigned int sCount = 0;
            return sCount;
        }
    }

    // Running count of Dispatch calls issued this frame. Same purpose as the Draw
    // counter above, but for compute dispatches — correlates a GPU-based-validation
    // "Dispatch Index: [N]" report back to the compute pass that issued it.
    inline void DebugResetDispatchCount() { Internal::GetDebugDispatchCounter() = 0; }
    inline void DebugIncrementDispatchCount() { ++Internal::GetDebugDispatchCounter(); }
    inline unsigned int DebugGetDispatchCount() { return Internal::GetDebugDispatchCounter(); }
#endif
}

namespace SasamiEngine { using namespace Common::Logging; }
