param(
    # Release_DX11 / Release_Vulkan / Release_OpenGL live in Build\bin\x64\Release\<backend> (2026-11-01).
    [ValidateSet("Debug", "Release", "Release_DX11", "Release_Vulkan", "Release_OpenGL")]
    [string]$Configuration = "Debug",
    # Which app to launch (exe name without .exe): PBRApp, FluidApp, ToonApp, CrowdApp, WaveApp, RayMarchApp, ...
    [string]$App = "PBRApp",
    [switch]$Headless,
    # Sets SASAMI_DX11_DEBUG_LAYER=1: the D3D11 debug layer in Release_DX11 (there is no DX11 Debug build).
    [switch]$Dx11DebugLayer,
    # Sets SASAMI_DEBUG_PIPE: debug pipe name, for a second instance while another app holds the
    # default SasamiRenderer.Debug (use the same name with pipe.ps1 -Pipe).
    [string]$Pipe = "",
    # Turns on the Khronos validation layer (Vulkan SDK) through VK_INSTANCE_LAYERS and logs errors and
    # warnings to -ValidationLog. Meant for Release_Vulkan; the layer only writes for Vulkan instances.
    [switch]$VulkanValidation,
    # Validation log file (relative paths are under the repo root). Default: Build\tmp\vvl\<App>_<time>.txt.
    # An existing file is deleted first. The layer may keep it at 0 bytes until the app exits.
    # Count the messages per VUID with Source\NativeTools\Debug\vvl-summary.ps1 -Path <file>.
    [string]$ValidationLog = "",
    # Sets SASAMI_RENDERDOC to the portable RenderDoc from fetch-renderdoc.ps1, so debug.gpucapture works.
    [switch]$RenderDoc,
    # Sets SASAMI_TEXTURE_MAX_SIZE: largest top mip a BC (DDS) texture keeps, larger top levels are
    # dropped at load while the next level stays a multiple of 4 on both axes (0 = no limit, even under
    # VRAM pressure). -1 leaves it unset.
    [int]$TextureMaxSize = -1,
    # Prints the cmd.exe command line and does not start anything.
    [switch]$PrintCommand,
    # Launches the CMake build in Build\cmake\<preset>\bin (build-cmake.ps1) instead of the MSBuild one;
    # -Configuration is then ignored.
    [ValidateSet("", "debug", "release", "release-dx11", "release-vulkan", "release-opengl")]
    [string]$CMakePreset = ""
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

# A Windows process started directly through WSL interop is terminated together with the
# interop command tree. Win32_Process.Create asks the Windows CIM provider to create the
# launcher outside that tree, so the app remains alive after this script and powershell.exe exit.
#
# The launcher console is created HIDDEN (ShowWindow = SW_HIDE) and the app is started with
# "start /b" so it shares that hidden console. Without this, every launch opened two console
# windows (cmd + the app's own console) that Windows Terminal, as the default terminal, keeps
# open and empty after the app exits.
$repoRoot = [System.IO.Path]::GetFullPath((Join-Path $PSScriptRoot "..\..\.."))
$binDir = switch ($Configuration) {
    "Release_DX11" { "Release\DirectX11" }
    "Release_Vulkan" { "Release\Vulkan" }
    "Release_OpenGL" { "Release\OpenGL" }
    default { $Configuration }
}
$exePath = Join-Path $repoRoot ("Build\bin\x64\{0}\{1}.exe" -f $binDir, $App)
# Build name shown in the messages below ("cmake-<preset>" for a CMake build) and whether it is the Vulkan backend.
$buildName = $Configuration
$isVulkanBuild = $Configuration -eq "Release_Vulkan"
if ($CMakePreset) {
    $exePath = Join-Path $repoRoot ("Build\cmake\{0}\bin\{1}.exe" -f $CMakePreset, $App)
    $buildName = "cmake-$CMakePreset"
    $isVulkanBuild = $CMakePreset -eq "release-vulkan"
}
if (-not $PrintCommand -and -not (Test-Path -LiteralPath $exePath)) {
    throw "Executable not found (build it first): $exePath"
}

$envs = "set SASAMI_DEBUG_REMOTE=1&&"
if ($Headless) { $envs += " set SASAMI_HEADLESS=1&&" }
if ($Dx11DebugLayer) { $envs += " set SASAMI_DX11_DEBUG_LAYER=1&&" }
if ($Pipe) { $envs += " set SASAMI_DEBUG_PIPE=$Pipe&&" }
if ($TextureMaxSize -ge 0) { $envs += " set SASAMI_TEXTURE_MAX_SIZE=$TextureMaxSize&&" }
if ($RenderDoc) {
    $renderDocDll = Join-Path $repoRoot "Build\keep\tools\RenderDoc_1.47_64\renderdoc.dll"
    if (-not $PrintCommand -and -not (Test-Path -LiteralPath $renderDocDll)) {
        throw "RenderDoc not found (run Source\NativeTools\Debug\fetch-renderdoc.ps1): $renderDocDll"
    }
    $envs += " set `"SASAMI_RENDERDOC=$renderDocDll`"&&"
}
$validationLogPath = ""
if ($VulkanValidation) {
    if (-not $isVulkanBuild) {
        Write-Warning "-VulkanValidation only has an effect on a Vulkan build (build is $buildName)."
    }
    if ($ValidationLog) {
        $validationLogPath = if ([System.IO.Path]::IsPathRooted($ValidationLog)) { $ValidationLog } else { Join-Path $repoRoot $ValidationLog }
    } else {
        $validationLogPath = Join-Path $repoRoot ("Build\tmp\vvl\{0}_{1}.txt" -f $App, (Get-Date -Format "yyyyMMdd_HHmmss"))
    }
    $validationLogPath = [System.IO.Path]::GetFullPath($validationLogPath)
    if (-not $PrintCommand) {
        $logDir = Split-Path -Parent $validationLogPath
        if (-not (Test-Path -LiteralPath $logDir)) { New-Item -ItemType Directory -Force -Path $logDir | Out-Null }
        if (Test-Path -LiteralPath $validationLogPath) { Remove-Item -LiteralPath $validationLogPath -Force }
    }
    # "set "NAME=value"" keeps a path with spaces intact and drops nothing at the "&&".
    $envs += " set VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation&&"
    $envs += " set `"VK_KHRONOS_VALIDATION_LOG_FILENAME=$validationLogPath`"&&"
    $envs += " set VK_KHRONOS_VALIDATION_DEBUG_ACTION=VK_DBG_LAYER_ACTION_LOG_MSG&&"
    $envs += " set VK_KHRONOS_VALIDATION_REPORT_FLAGS=error,warn&&"
}
$commandLine = 'cmd.exe /d /c "{0} start "" /b "{1}""' -f $envs, $exePath
if ($PrintCommand) {
    Write-Output $commandLine
    return
}
$startup = New-CimInstance -ClassName Win32_ProcessStartup -ClientOnly -Property @{ ShowWindow = [uint16]0 }
$result = Invoke-CimMethod -ClassName Win32_Process -MethodName Create -Arguments @{
    CommandLine = $commandLine
    CurrentDirectory = $repoRoot
    ProcessStartupInformation = $startup
}

if ($null -eq $result -or $result.ReturnValue -ne 0) {
    $returnValue = if ($null -eq $result) { "no result" } else { $result.ReturnValue }
    throw "Win32_Process.Create failed: $returnValue"
}

$headlessValue = if ($Headless) { 1 } else { 0 }
Write-Output "OK launch requested ($App, $buildName, headless=$headlessValue)"
if ($VulkanValidation) { Write-Output "validation log: $validationLogPath" }
