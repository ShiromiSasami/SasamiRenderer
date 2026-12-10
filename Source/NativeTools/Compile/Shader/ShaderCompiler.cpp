#include "NativeTools/Compile/Shader/ShaderCompiler.h"

#include <cstring>
#include <d3dcompiler.h>
#include <dxcapi.h>
#include <filesystem>
#include <fstream>
#include <functional>
#include <optional>
#include <regex>
#include <string>
#include <system_error>
#include <thread>
#include <unordered_set>
#include <vector>
#include <windows.h>

import Sasami.Common;

#pragma comment(lib, "d3dcompiler.lib")

namespace
{
    namespace ShaderCompiler = SasamiEngine::NativeTools::Compile::ShaderCompiler;
    using namespace SasamiEngine::Common::Logging;
    using Microsoft::WRL::ComPtr;
    using FileTime = std::filesystem::file_time_type;

    static std::filesystem::path GetExecutableDir()
    {
        wchar_t exePath[MAX_PATH] = {};
        const DWORD len = GetModuleFileNameW(nullptr, exePath, MAX_PATH);
        if (len == 0 || len == MAX_PATH) {
            return std::filesystem::current_path();
        }
        return std::filesystem::path(exePath).parent_path();
    }

    static bool DirectoryExists(const std::filesystem::path& path)
    {
        std::error_code ec;
        return std::filesystem::exists(path, ec) &&
            std::filesystem::is_directory(path, ec);
    }

    static std::filesystem::path ResolveShaderSourceRootFromProjectRoot(const std::filesystem::path& projectRoot)
    {
        const std::filesystem::path shaderRoot = projectRoot / L"Shaders";
        if (DirectoryExists(shaderRoot)) {
            return shaderRoot;
        }

        const std::filesystem::path legacyShaderRoot = projectRoot / L"Source" / L"Renderer" / L"Shaders";
        if (DirectoryExists(legacyShaderRoot)) {
            return legacyShaderRoot;
        }

        return shaderRoot;
    }

    // Requires Source/ next to Shaders/: the exe folder has a Shaders/ of its own (the .cso
    // output), which must not be taken for the project root.
    static std::filesystem::path FindProjectRootWithShaders(const std::filesystem::path& startDir)
    {
        std::error_code ec;
        std::filesystem::path dir = std::filesystem::absolute(startDir, ec);
        if (ec) {
            dir = startDir;
        }

        for (;;) {
            if ((DirectoryExists(dir / L"Shaders") && DirectoryExists(dir / L"Source")) ||
                DirectoryExists(dir / L"Source" / L"Renderer" / L"Shaders")) {
                return dir;
            }

            const std::filesystem::path parent = dir.parent_path();
            if (parent.empty() || parent == dir) {
                break;
            }
            dir = parent;
        }

        return {};
    }

    static std::filesystem::path GetBundledDxcRoot()
    {
        const std::filesystem::path projectRoot = FindProjectRootWithShaders(GetExecutableDir());
        if (!projectRoot.empty()) {
            return projectRoot / L"Source" / L"NativeTools" / L"Compile" / L"DXC" / L"bin" / L"x64";
        }
        return GetExecutableDir() / L"Source" / L"NativeTools" / L"Compile" / L"DXC" / L"bin" / L"x64";
    }

    static std::optional<std::wstring> TryGetEnvironmentValue(const wchar_t* name)
    {
        const DWORD requiredLength = GetEnvironmentVariableW(name, nullptr, 0);
        if (requiredLength == 0) {
            return std::nullopt;
        }

        std::wstring value(requiredLength, L'\0');
        const DWORD copiedLength = GetEnvironmentVariableW(name, value.data(), requiredLength);
        if (copiedLength == 0) {
            return std::nullopt;
        }

        value.resize(copiedLength);
        return value;
    }

    static std::string NarrowAscii(const std::wstring& text)
    {
        std::string result;
        result.reserve(text.size());
        for (const wchar_t ch : text) {
            result.push_back(static_cast<char>(ch));
        }
        return result;
    }

    static std::wstring Widen(const char* text)
    {
        std::wstring result;
        if (!text) {
            return result;
        }

        while (*text != '\0') {
            result.push_back(static_cast<wchar_t>(*text));
            ++text;
        }
        return result;
    }

    static std::optional<std::filesystem::path> TryParseQuotedInclude(const std::string& line)
    {
        static const std::regex kIncludePattern("^\\s*#\\s*include\\s*\"([^\"]+)\"");
        std::smatch match;
        if (!std::regex_search(line, match, kIncludePattern)) {
            return std::nullopt;
        }
        if (match.size() < 2) {
            return std::nullopt;
        }
        return std::filesystem::path(match[1].str());
    }

    static std::filesystem::path NormalizePath(const std::filesystem::path& path)
    {
        std::error_code ec;
        std::filesystem::path absolutePath = std::filesystem::absolute(path, ec);
        if (ec) {
            absolutePath = path;
        }
        return absolutePath.lexically_normal();
    }

    static std::optional<std::filesystem::path> TryResolveIncludeFile(const std::filesystem::path& includingFile,
                                                                      const std::filesystem::path& includePath)
    {
        std::error_code ec;
        if (includePath.is_absolute()) {
            if (std::filesystem::exists(includePath, ec) && !ec) {
                return includePath;
            }
            return std::nullopt;
        }

        const std::filesystem::path parentRelative = includingFile.parent_path() / includePath;
        if (std::filesystem::exists(parentRelative, ec) && !ec) {
            return parentRelative;
        }

        const std::filesystem::path projectRoot = FindProjectRootWithShaders(GetExecutableDir());
        if (!projectRoot.empty()) {
            const std::filesystem::path shaderRootRelative =
                ResolveShaderSourceRootFromProjectRoot(projectRoot) / includePath;
            if (std::filesystem::exists(shaderRootRelative, ec) && !ec) {
                return shaderRootRelative;
            }
        }

        return std::nullopt;
    }

    static bool TryCollectLatestDependencyWriteTime(const std::filesystem::path& filePath,
                                                    FileTime& latestWriteTime,
                                                    std::unordered_set<std::wstring>& visitedFiles)
    {
        const std::filesystem::path normalizedPath = NormalizePath(filePath);
        const std::wstring visitKey = normalizedPath.native();
        if (!visitedFiles.insert(visitKey).second) {
            return true;
        }

        std::error_code ec;
        const FileTime fileWriteTime = std::filesystem::last_write_time(normalizedPath, ec);
        if (ec) {
            return false;
        }
        if (fileWriteTime > latestWriteTime) {
            latestWriteTime = fileWriteTime;
        }

        std::ifstream input(normalizedPath);
        if (!input.is_open()) {
            return false;
        }

        std::string line;
        while (std::getline(input, line)) {
            const auto includePath = TryParseQuotedInclude(line);
            if (!includePath.has_value()) {
                continue;
            }

            const auto includedFile = TryResolveIncludeFile(normalizedPath, *includePath);
            if (!includedFile.has_value()) {
                return false;
            }
            if (!TryCollectLatestDependencyWriteTime(*includedFile, latestWriteTime, visitedFiles)) {
                return false;
            }
        }

        return true;
    }

    static bool TryGetLatestDependencyWriteTime(const std::filesystem::path& sourcePath, FileTime& latestWriteTime)
    {
        latestWriteTime = (FileTime::min)();
        std::unordered_set<std::wstring> visitedFiles;
        return TryCollectLatestDependencyWriteTime(sourcePath, latestWriteTime, visitedFiles);
    }

    struct DxcCompileOptions
    {
        const char* logTag = nullptr;
        bool spirv = false;
        bool hlsl2021 = false;
    };

    // The one DXC invocation. Arguments: source, -E (omitted when entry is empty, for
    // lib_6_x), -T, -I <shader root>, [-HV 2021], -WX, [SPIR-V flags], -Zi -Od or -O3.
    static ComPtr<IDxcBlob> CompileWithDxc(const std::filesystem::path& sourcePath,
                                           const char* entry,
                                           const char* target,
                                           const DxcCompileOptions& options)
    {
        const std::string tag = options.logTag;
        // IDxcCompiler3/IDxcUtils instances are not documented thread-safe, so each
        // thread keeps its own; this also avoids one DxcCreateInstance call per shader.
        thread_local ComPtr<IDxcUtils> utils;
        thread_local ComPtr<IDxcCompiler3> compiler;
        if (!utils && FAILED(ShaderCompiler::CreateDxcInstance(
                          CLSID_DxcUtils, IID_PPV_ARGS(&utils)))) {
            DebugLog((tag + ": failed to create DXC utils.\n").c_str());
            return nullptr;
        }
        if (!compiler && FAILED(ShaderCompiler::CreateDxcInstance(
                             CLSID_DxcCompiler, IID_PPV_ARGS(&compiler)))) {
            DebugLog((tag + ": failed to create DXC compiler.\n").c_str());
            return nullptr;
        }

        ComPtr<IDxcBlobEncoding> sourceBlob;
        if (FAILED(utils->LoadFile(sourcePath.c_str(), nullptr, &sourceBlob))) {
            DebugLog((tag + ": failed to load source file: " + sourcePath.string() + "\n").c_str());
            return nullptr;
        }

        ComPtr<IDxcIncludeHandler> includeHandler;
        if (FAILED(utils->CreateDefaultIncludeHandler(&includeHandler))) {
            DebugLog((tag + ": failed to create DXC include handler.\n").c_str());
            return nullptr;
        }

        const std::wstring sourceArg = sourcePath.native();
        const std::wstring entryArg = Widen(entry);
        const std::wstring targetArg = Widen(target);
        const std::wstring includeArg = ShaderCompiler::GetShaderSourceRoot().native();

        std::vector<LPCWSTR> arguments{ sourceArg.c_str() };
        if (!entryArg.empty()) {
            arguments.push_back(L"-E");
            arguments.push_back(entryArg.c_str());
        }
        arguments.insert(arguments.end(), {
            L"-T", targetArg.c_str(),
            L"-I", includeArg.c_str(),
        });
        if (options.hlsl2021) {
            arguments.push_back(L"-HV");
            arguments.push_back(L"2021");
        }
        arguments.push_back(L"-WX");

        if (options.spirv) {
            arguments.insert(arguments.end(), {
                L"-spirv",
                L"-fvk-use-dx-layout",
                L"-fvk-use-dx-position-w",
                L"-fvk-b-shift", L"0", L"0",
                L"-fvk-t-shift", L"100", L"0",
                L"-fvk-s-shift", L"200", L"0",
                L"-fvk-u-shift", L"300", L"0",
            });
        }

#if defined(_DEBUG)
        arguments.push_back(L"-Zi");
        arguments.push_back(L"-Od");
#else
        arguments.push_back(L"-O3");
#endif

        DxcBuffer sourceBuffer{};
        sourceBuffer.Ptr = sourceBlob->GetBufferPointer();
        sourceBuffer.Size = sourceBlob->GetBufferSize();
        sourceBuffer.Encoding = DXC_CP_ACP;

        ComPtr<IDxcResult> result;
        if (FAILED(compiler->Compile(&sourceBuffer,
                                     arguments.data(),
                                     static_cast<UINT32>(arguments.size()),
                                     includeHandler.Get(),
                                     IID_PPV_ARGS(&result))) || !result) {
            DebugLog((tag + ": DXC compile invocation failed.\n").c_str());
            return nullptr;
        }

        ComPtr<IDxcBlobUtf8> errorText;
        if (SUCCEEDED(result->GetOutput(DXC_OUT_ERRORS, IID_PPV_ARGS(&errorText), nullptr)) &&
            errorText &&
            errorText->GetStringLength() > 0) {
            DebugLog(errorText->GetStringPointer());
            DebugLog("\n");
        }

        HRESULT compileStatus = S_OK;
        if (FAILED(result->GetStatus(&compileStatus)) || FAILED(compileStatus)) {
            DebugLog((tag + ": shader compilation failed: " + sourcePath.string() + "\n").c_str());
            return nullptr;
        }

        ComPtr<IDxcBlob> objectBlob;
        if (FAILED(result->GetOutput(DXC_OUT_OBJECT, IID_PPV_ARGS(&objectBlob), nullptr)) || !objectBlob) {
            DebugLog((tag + ": DXC object output is missing.\n").c_str());
            return nullptr;
        }
        return objectBlob;
    }

} // anonymous namespace

namespace SasamiEngine::NativeTools::Compile::ShaderCompiler
{
    std::string GetConfiguredShaderModel()
    {
        const auto configuredShaderModel = TryGetEnvironmentValue(L"RENDERER_SHADER_MODEL");
        if (configuredShaderModel.has_value() && !configuredShaderModel->empty()) {
            return NarrowAscii(*configuredShaderModel);
        }
        // MUST stay in sync with <RendererShaderModel> in SasamiRenderer.vcxproj. The build
        // precompiles every shader as <name>.<entry>.<profile>_<model>.cso and the runtime looks
        // the file up by that exact name, so if the two disagree the precompiled shaders are
        // never found and each machine recompiles all of them on first launch.
        //
        // Deliberately the highest non-beta model (6_9), per the project's target: the app should
        // use the best shader model the device offers rather than pin itself to a lower one.
        //
        // The cost is known and accepted: ResolveEffectiveShaderModel clamps this request down to
        // whatever the device reports, so on any device below 6_9 the resolved profile (e.g. 6_8)
        // will not match the *_6_9.cso the build precompiled, and every shader is compiled once at
        // runtime and cached under the resolved name. Subsequent launches hit that cache. Lowering
        // this to the minimum supported device model would make precompilation effective, at the
        // cost of never using newer shader model features.
        return "6_9";
    }

    std::filesystem::path GetShaderSourceRoot()
    {
        static const std::filesystem::path shaderRoot = []() {
            const std::filesystem::path projectRoot = FindProjectRootWithShaders(GetExecutableDir());
            if (!projectRoot.empty()) {
                return ResolveShaderSourceRootFromProjectRoot(projectRoot);
            }
            return std::filesystem::path(L"Shaders");
        }();

        return shaderRoot;
    }

    std::filesystem::path ResolveShaderPath(const wchar_t* fileName)
    {
        return GetShaderSourceRoot() / fileName;
    }

    std::filesystem::path ResolveCompiledShaderPath(const std::filesystem::path& sourcePath,
                                                    const char* entry,
                                                    const char* target)
    {
        const std::filesystem::path shaderRoot = NormalizePath(GetShaderSourceRoot());
        const std::filesystem::path normalizedSource = NormalizePath(sourcePath);

        std::error_code ec;
        std::filesystem::path relativeSource = std::filesystem::relative(normalizedSource, shaderRoot, ec);
        if (ec || relativeSource.empty()) {
            relativeSource = normalizedSource.filename();
        }

        std::filesystem::path compiledFileName = relativeSource.filename().stem();
        compiledFileName += L".";
        compiledFileName += Widen(entry);
        compiledFileName += L".";
        compiledFileName += Widen(target);
        compiledFileName += L".cso";

        return GetExecutableDir() / L"Shaders" / relativeSource.parent_path() / compiledFileName;
    }

    bool IsCompiledShaderUpToDate(const std::filesystem::path& compiledPath,
                                  const std::filesystem::path& sourcePath)
    {
        std::error_code ec;
        if (!std::filesystem::exists(compiledPath, ec) || ec) {
            return false;
        }

        FileTime latestDependencyWriteTime{};
        if (!TryGetLatestDependencyWriteTime(sourcePath, latestDependencyWriteTime)) {
            return false;
        }

        const FileTime compiledWriteTime = std::filesystem::last_write_time(compiledPath, ec);
        if (ec) {
            return false;
        }
        return compiledWriteTime >= latestDependencyWriteTime;
    }

    HRESULT CreateDxcInstance(REFCLSID clsid, REFIID iid, void** outObject)
    {
        using DxcCreateInstanceFn = HRESULT(WINAPI*)(REFCLSID, REFIID, LPVOID*);
        static const DxcCreateInstanceFn dxcCreateInstance = []() -> DxcCreateInstanceFn {
            // A candidate that loads but lacks the export (wrong DLL in DXC_DLL) falls through to the next one.
            const auto tryLoad = [](const wchar_t* path) -> DxcCreateInstanceFn {
                HMODULE module = LoadLibraryW(path);
                if (!module) {
                    return nullptr;
                }
                if (auto fn = reinterpret_cast<DxcCreateInstanceFn>(GetProcAddress(module, "DxcCreateInstance"))) {
                    return fn;
                }
                FreeLibrary(module);
                return nullptr;
            };

            if (const auto explicitDllPath = TryGetEnvironmentValue(L"DXC_DLL"); explicitDllPath.has_value()) {
                if (auto fn = tryLoad(explicitDllPath->c_str())) {
                    return fn;
                }
            }

            if (const auto dxcExecutablePath = TryGetEnvironmentValue(L"DXC_EXECUTABLE"); dxcExecutablePath.has_value()) {
                const std::filesystem::path siblingDllPath =
                    std::filesystem::path(*dxcExecutablePath).parent_path() / L"dxcompiler.dll";
                if (auto fn = tryLoad(siblingDllPath.c_str())) {
                    return fn;
                }
            }

            const std::filesystem::path bundledDllPath = GetBundledDxcRoot() / L"dxcompiler.dll";
            if (auto fn = tryLoad(bundledDllPath.c_str())) {
                return fn;
            }

            const std::filesystem::path localDllPath = GetExecutableDir() / L"dxcompiler.dll";
            if (auto fn = tryLoad(localDllPath.c_str())) {
                return fn;
            }

            return tryLoad(L"dxcompiler.dll");
        }();

        if (!dxcCreateInstance) {
            return HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND);
        }

        return dxcCreateInstance(clsid, iid, outObject);
    }

    void LogShaderResolveMessage(const std::filesystem::path& sourcePath,
                                 const char* entry,
                                 const char* target,
                                 const char* action,
                                 const std::filesystem::path& compiledPath)
    {
        std::string message = "RenderPipelineStateCache::ResolveShader ";
        message += sourcePath.filename().string();
        message += " (";
        message += entry;
        message += "/";
        message += target;
        message += "): ";
        message += action;
        message += " -> ";
        message += compiledPath.string();
        message += "\n";
        DebugLog(message.c_str());
    }

    bool CompileShader(const std::filesystem::path& sourcePath,
                       const char* entry,
                       const char* target,
                       Microsoft::WRL::ComPtr<ID3DBlob>& outShader,
                       bool spirv)
    {
        DxcCompileOptions options;
        options.logTag = "RenderPipelineStateCache::CompileShader";
        options.spirv = spirv;
        const ComPtr<IDxcBlob> objectBlob = CompileWithDxc(sourcePath, entry, target, options);
        if (!objectBlob) {
            return false;
        }

        const HRESULT hr = D3DCreateBlob(objectBlob->GetBufferSize(), outShader.ReleaseAndGetAddressOf());
        if (FAILED(hr) || !outShader) {
            DebugLog("RenderPipelineStateCache::CompileShader: failed to allocate shader blob.\n");
            return false;
        }

        std::memcpy(outShader->GetBufferPointer(), objectBlob->GetBufferPointer(), objectBlob->GetBufferSize());
        return true;
    }

    // Stateless aside from filesystem I/O: source-root resolution, cache-path derivation
    // and staleness checks are all pure functions of the file system. Concurrent duplicate
    // compiles of the same shader from multiple threads are benign: each writes its own
    // temporary and renames it into place, so the cache ends up holding one whole blob
    // (last writer wins) rather than an interleaved one. Callers that need to avoid
    // redundant compiles entirely should add a blob cache above this layer.
    bool GetOrCompileShaderBytecodeDxc(const char* logTag,
                                       const wchar_t* relPath,
                                       const char* entry,
                                       const char* profile,
                                       std::vector<uint8_t>& outBytecode)
    {
        const std::filesystem::path sourcePath = GetShaderSourceRoot() / relPath;
        const char* cacheEntry = (entry && entry[0] != '\0') ? entry : "lib";
        const std::filesystem::path compiledPath = ResolveCompiledShaderPath(sourcePath, cacheEntry, profile);

        if (IsCompiledShaderUpToDate(compiledPath, sourcePath)) {
            std::ifstream input(compiledPath, std::ios::binary | std::ios::ate);
            if (input) {
                const std::streamsize size = input.tellg();
                if (size > 0) {
                    outBytecode.resize(static_cast<size_t>(size));
                    input.seekg(0);
                    if (input.read(reinterpret_cast<char*>(outBytecode.data()), size)) {
                        LogShaderResolveMessage(sourcePath, cacheEntry, profile, "loaded precompiled shader", compiledPath);
                        return true;
                    }
                }
            }

            LogShaderResolveMessage(sourcePath, cacheEntry, profile,
                                    "failed to read precompiled shader, falling back to runtime compile", compiledPath);
        } else {
            LogShaderResolveMessage(sourcePath, cacheEntry, profile,
                                    "precompiled shader missing or stale, runtime compiling", compiledPath);
        }

        outBytecode.clear();
        DxcCompileOptions options;
        options.logTag = logTag;
        options.hlsl2021 = true;
        const ComPtr<IDxcBlob> code = CompileWithDxc(sourcePath, entry, profile, options);
        if (!code) {
            return false;
        }
        outBytecode.resize(code->GetBufferSize());
        std::memcpy(outBytecode.data(), code->GetBufferPointer(), code->GetBufferSize());

        std::error_code ec;
        std::filesystem::create_directories(compiledPath.parent_path(), ec);
        if (ec) {
            LogShaderResolveMessage(sourcePath, cacheEntry, profile,
                                    "cache directory creation failed; keeping runtime blob only", compiledPath);
            return true;
        }

        // Write to a per-thread temporary and rename, matching StaticMeshCache::Save. Two
        // worker threads compiling the same shader would otherwise interleave into one
        // truncated .cso, and IsCompiledShaderUpToDate() only compares timestamps -- a torn
        // blob would be read back as valid bytecode on the next run.
        std::filesystem::path tempPath = compiledPath;
        tempPath += ".tmp." + std::to_string(std::hash<std::thread::id>{}(std::this_thread::get_id()));

        bool written = false;
        {
            std::ofstream output(tempPath, std::ios::binary | std::ios::trunc);
            if (output) {
                output.write(reinterpret_cast<const char*>(outBytecode.data()),
                             static_cast<std::streamsize>(outBytecode.size()));
                // Flush explicitly: a failure inside the destructor's flush would otherwise
                // go unnoticed and rename a short blob into the cache.
                output.flush();
                written = static_cast<bool>(output);
            }
        }

        if (written) {
            ec.clear();
            std::filesystem::remove(compiledPath, ec);
            ec.clear();
            std::filesystem::rename(tempPath, compiledPath, ec);
            written = !ec;
        }

        if (written) {
            LogShaderResolveMessage(sourcePath, cacheEntry, profile, "runtime compiled shader and updated cache", compiledPath);
        } else {
            std::error_code cleanupEc;
            std::filesystem::remove(tempPath, cleanupEc);
            LogShaderResolveMessage(sourcePath, cacheEntry, profile, "compiled shader could not be written", compiledPath);
        }

        return true;
    }
} // namespace SasamiEngine::NativeTools::Compile::ShaderCompiler
