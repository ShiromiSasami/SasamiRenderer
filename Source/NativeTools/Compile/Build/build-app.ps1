param(
    # Which app to build (project name without .vcxproj): PBRApp, CinemaApp, FluidApp, ToonApp, CrowdApp, WaveApp, ...
    [string]$App = "PBRApp",
    [ValidateSet("Debug", "Release", "Release_DX11", "Release_Vulkan", "Release_OpenGL")]
    [string]$Configuration = "Release",
    # Clean build (msbuild /t:Rebuild); default is incremental.
    [switch]$Rebuild,
    # Parallel cl.exe processes per project (/MP), passed as SasamiMpCount; 0 = all logical cores.
    [int]$CompileJobs = 0,
    # Build without the precompiled header of SasamiRenderer/AppFramework (SasamiPch.targets), for A/B timing.
    [switch]$NoPch
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

# Builds only what the app links: the app project plus its ProjectReferences (SasamiCommon.lib,
# SasamiRenderer.lib, AppFramework.lib). MSBuild skips up-to-date projects and files, so an unchanged library costs
# only its dependency check. /m runs the projects in parallel, /MP (SasamiBuild.props) runs the
# .cpp files inside each project in parallel. The log goes to Build\tmp\build_<App>_<cfg>.log.
$repoRoot = [System.IO.Path]::GetFullPath((Join-Path $PSScriptRoot "..\..\..\.."))
$project = Join-Path $repoRoot "$App.vcxproj"
if (-not (Test-Path -LiteralPath $project)) {
    throw "Project not found: $project"
}

# Every vcxproj asks for the v145 toolset, which only VS 18 installs carry. vswhere -latest once
# returned VS2022 (no v145, MSB8020), and an install the Installer is updating fails to start
# ("MSBuild could not start: System.Memory"), so take the newest install that has the toolset
# folder and whose MSBuild answers -version. The toolset name must match <PlatformToolset> in the
# vcxproj files; the VC version folder (v180 for VS 18) is matched by wildcard.
$toolset = "v145"
$installs = @()
$vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
if (Test-Path -LiteralPath $vswhere) {
    $installs += @(& $vswhere -all -prerelease -sort -requires Microsoft.Component.MSBuild -property installationPath)
}
# Fallback when vswhere is missing or lists nothing; it goes through the same checks below.
$installs += "C:\Program Files\Microsoft Visual Studio\18\Community"

$msbuild = $null
foreach ($install in ($installs | Select-Object -Unique)) {
    $candidate = Join-Path $install "MSBuild\Current\Bin\MSBuild.exe"
    $toolsetPattern = Join-Path $install "MSBuild\Microsoft\VC\*\Platforms\x64\PlatformToolsets\$toolset"
    if (-not (Test-Path -Path $toolsetPattern) -or -not (Test-Path -LiteralPath $candidate)) {
        continue
    }
    # A native command writing to stderr throws under ErrorActionPreference Stop in Windows
    # PowerShell 5.1, so only the exit code decides here.
    $starts = $false
    $savedPreference = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    try {
        & $candidate -version -nologo *> $null
        $starts = ($LASTEXITCODE -eq 0)
    } catch {
        $starts = $false
    } finally {
        $ErrorActionPreference = $savedPreference
    }
    if ($starts) {
        $msbuild = $candidate
        break
    }
    Write-Host "Skipping MSBuild that does not start: $candidate"
}
if (-not $msbuild) {
    throw "No MSBuild with the $toolset toolset that starts was found (see Skipping lines above)"
}

$tmpDir = Join-Path $repoRoot "Build\tmp"
New-Item -ItemType Directory -Force -Path $tmpDir | Out-Null
$log = Join-Path $tmpDir ("build_{0}_{1}.log" -f $App, $Configuration)

$target = if ($Rebuild) { "Rebuild" } else { "Build" }
$args = @($project, "/t:$target", "/p:Configuration=$Configuration", "/p:Platform=x64",
          "/p:SasamiMpCount=$CompileJobs", "/p:SasamiPch=$(-not $NoPch)", "/m", "/nodeReuse:false", "/nologo", "/v:m")

$watch = [System.Diagnostics.Stopwatch]::StartNew()
& $msbuild @args *> $log
$code = $LASTEXITCODE
$watch.Stop()

Get-Content -LiteralPath $log | Select-String -Pattern " error | warning C" | Select-Object -First 20 | ForEach-Object { $_.Line }
$status = if ($code -eq 0) { "OK" } else { "FAILED" }
"{0} {1} {2} {3} in {4:N1} s (log: {5})" -f $status, $App, $Configuration, $target, $watch.Elapsed.TotalSeconds, $log
exit $code
