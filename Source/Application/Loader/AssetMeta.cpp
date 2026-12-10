#include "Application/Loader/AssetMeta.h"

#include "Application/ApplicationResourcePaths.h"
#include "Application/Config/IniDocument.h"
#include "Application/Config/IniWriter.h"
#include "Application/Loader/SplitModelParts.h"

#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <system_error>
#include <unordered_map>

#include <windows.h>

import Sasami.Common;

namespace SasamiEngine::inline Application::Loader
{
    namespace AssetMeta
    {
        namespace
        {
            constexpr const char* kHeader = "# SasamiRenderer asset meta v1\n";
            constexpr wchar_t kExtension[] = L".meta";

            std::mutex g_indexMutex;
            std::unordered_map<std::string, std::string> g_pathByGuid; // GUID -> Assets/-relative path
            bool g_indexBuilt = false;

            std::filesystem::path MetaPathOf(const std::string& assetPath)
            {
                return std::filesystem::path(ApplicationResourcePaths::ResolveAssetPathWide(assetPath) + kExtension);
            }

            std::string ReadGuid(const std::filesystem::path& metaPath)
            {
                IniDocument doc;
                return doc.LoadFromFile(metaPath.string()) ? doc.GetString("asset", "guid") : std::string();
            }

            // The asset beside a .meta is there (a split model counts through its .part00 file).
            bool AssetExists(const std::filesystem::path& assetPath)
            {
                return !ResolveModelSourceFiles(assetPath.string()).empty();
            }

            // 32 lowercase hex digits, no braces or dashes.
            std::string NewGuid()
            {
                GUID guid{};
                if (FAILED(CoCreateGuid(&guid))) {
                    return {};
                }
                char text[33] = {};
                std::snprintf(text, sizeof(text), "%08lx%04x%04x%02x%02x%02x%02x%02x%02x%02x%02x",
                              static_cast<unsigned long>(guid.Data1), guid.Data2, guid.Data3,
                              guid.Data4[0], guid.Data4[1], guid.Data4[2], guid.Data4[3],
                              guid.Data4[4], guid.Data4[5], guid.Data4[6], guid.Data4[7]);
                return text;
            }

            // Caller holds g_indexMutex.
            void RebuildIndex()
            {
                g_pathByGuid.clear();
                g_indexBuilt = true;

                std::filesystem::path root(ApplicationResourcePaths::ResolveAssetPathWide(""));
                if (!root.has_filename()) {
                    root = root.parent_path(); // ".../Assets/" -> ".../Assets"
                }
                std::error_code ec;
                std::filesystem::recursive_directory_iterator it(
                    root, std::filesystem::directory_options::skip_permission_denied, ec);
                if (ec) {
                    DebugLog(("[AssetMeta] cannot scan " + root.string() + ": " + ec.message() + "\n").c_str());
                    return;
                }
                size_t metaCount = 0;
                for (; it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
                    if (ec) {
                        break;
                    }
                    try {
                        const std::filesystem::path& metaPath = it->path();
                        if (metaPath.extension() != kExtension || !it->is_regular_file()) {
                            continue;
                        }
                        ++metaCount;
                        const std::string guid = ReadGuid(metaPath);
                        if (guid.empty()) {
                            DebugLog(("[AssetMeta] no guid in " + metaPath.string() + "\n").c_str());
                            continue;
                        }
                        std::filesystem::path assetPath = metaPath;
                        assetPath.replace_extension(); // drop ".meta"
                        if (!AssetExists(assetPath)) {
                            // A .meta left behind (asset deleted, or copied folder whose model was removed)
                            // must not shadow the copy that still has its file.
                            DebugLog(("[AssetMeta] no asset beside " + metaPath.string() + "; skipped\n").c_str());
                            continue;
                        }
                        const std::string relative = assetPath.lexically_relative(root).generic_string();
                        const auto [entry, added] = g_pathByGuid.emplace(guid, relative);
                        if (!added) {
                            DebugLog(("[AssetMeta] duplicate guid " + guid + ": " + relative + " ignored, "
                                      + entry->second + " kept\n").c_str());
                        }
                    }
                    catch (const std::exception& e) {
                        DebugLog((std::string("[AssetMeta] skipped an entry: ") + e.what() + "\n").c_str());
                    }
                }
                DebugLog(("[AssetMeta] index: " + std::to_string(g_pathByGuid.size()) + " guids from "
                          + std::to_string(metaCount) + " .meta files under " + root.string() + "\n").c_str());
            }
        }

        std::string EnsureModelMeta(const std::string& assetPath, const char* format, float uniformScale)
        {
            if (assetPath.empty()) {
                return {};
            }
            // Also keeps two threads of this process from sharing the temporary file below.
            std::lock_guard lock(g_indexMutex);
            try {
                const std::filesystem::path metaPath = MetaPathOf(assetPath);
                std::error_code ec;
                if (std::filesystem::exists(metaPath, ec)) {
                    const std::string guid = ReadGuid(metaPath);
                    if (guid.empty()) {
                        DebugLog(("[AssetMeta] " + metaPath.string() + " has no [asset] guid; left as is\n").c_str());
                    }
                    return guid;
                }

                const std::string guid = NewGuid();
                if (guid.empty()) {
                    DebugLog("[AssetMeta] CoCreateGuid failed\n");
                    return {};
                }
                // Written to a temporary file and published without overwriting, so a cut-short write never
                // leaves a .meta without a GUID and a second process loading the same asset keeps the first GUID.
                std::filesystem::path tempPath = metaPath;
                tempPath += L"." + std::to_wstring(GetCurrentProcessId()) + L".tmp";
                {
                    std::ofstream out(tempPath);
                    if (!out.is_open()) {
                        DebugLog(("[AssetMeta] cannot write " + tempPath.string() + "\n").c_str());
                        return {};
                    }
                    out << kHeader;
                    IniWriter writer(out);
                    writer.BeginSection("asset");
                    writer.WriteAlwaysString("guid", guid);
                    writer.BeginSection("model");
                    writer.WriteAlwaysString("format", format);
                    writer.WriteAlwaysString("uniform_scale", IniWriter::FormatFloat(uniformScale));
                    out.close();
                    if (!out) {
                        DebugLog(("[AssetMeta] write failed for " + tempPath.string() + "\n").c_str());
                        std::filesystem::remove(tempPath, ec);
                        return {};
                    }
                }
                if (!MoveFileExW(tempPath.c_str(), metaPath.c_str(), MOVEFILE_WRITE_THROUGH)) {
                    const DWORD error = GetLastError();
                    std::filesystem::remove(tempPath, ec);
                    if (error == ERROR_ALREADY_EXISTS || error == ERROR_FILE_EXISTS) {
                        return ReadGuid(metaPath); // another process published first
                    }
                    DebugLog(("[AssetMeta] cannot publish " + metaPath.string() + " (error "
                              + std::to_string(error) + ")\n").c_str());
                    return {};
                }
                DebugLog(("[AssetMeta] wrote " + metaPath.string() + " guid=" + guid + "\n").c_str());
                return guid;
            }
            catch (const std::exception& e) {
                DebugLog(("[AssetMeta] " + assetPath + ": " + e.what() + "\n").c_str());
                return {};
            }
        }

        std::string FindPathByGuid(const std::string& guid, const std::string& storedPath)
        {
            if (guid.empty()) {
                return {};
            }
            std::lock_guard lock(g_indexMutex);
            if (!storedPath.empty() && ReadGuid(MetaPathOf(storedPath)) == guid
                && AssetExists(ApplicationResourcePaths::ResolveAssetPathWide(storedPath))) {
                return storedPath;
            }
            if (g_indexBuilt) {
                // A hit still has to hold this GUID with its asset beside it: the files may have moved, and
                // another asset with its own .meta may sit at the old path now.
                const auto it = g_pathByGuid.find(guid);
                if (it != g_pathByGuid.end() && ReadGuid(MetaPathOf(it->second)) == guid
                    && AssetExists(ApplicationResourcePaths::ResolveAssetPathWide(it->second))) {
                    return it->second;
                }
            }
            RebuildIndex();
            const auto it = g_pathByGuid.find(guid);
            return it != g_pathByGuid.end() ? it->second : std::string();
        }
    }
}
