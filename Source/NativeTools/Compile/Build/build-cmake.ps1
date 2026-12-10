param(
    # Configure preset from CMakePresets.json; the build tree is Build\cmake\<Preset>.
    [ValidateSet("debug", "release", "release-dx11", "release-vulkan", "release-opengl")]
    [string]$Preset = "release",
    # CMake target to build (SasamiCommon, SasamiRenderer, AppFramework, PBRApp, ...); "all" builds everything.
    # It goes into a cmd.exe line and the log name, so only target-name characters are accepted.
    [ValidatePattern("^[A-Za-z0-9_.-]+$")]
    [string]$Target = "all",
    # Clean the target's outputs before building (cmake --build --clean-first).
    [switch]$Rebuild,
    # Parallel compile jobs for Ninja; 0 lets Ninja pick.
    [int]$Jobs = 0
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

# Ninja needs cl.exe, the Windows SDK and the module-scanning tools on PATH, so this loads vcvars64.bat
# of the VS 18 install (the one that carries the v145 toolset, like build-app.ps1 requires) into this
# process and uses the CMake / Ninja shipped with that install. The log goes to
# Build\tmp\cmake_<Preset>_<Target>.log.
$repoRoot = [System.IO.Path]::GetFullPath((Join-Path $PSScriptRoot "..\..\..\.."))

$installs = @()
$vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
if (Test-Path -LiteralPath $vswhere) {
    $installs += @(& $vswhere -all -prerelease -sort -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath)
}
$installs += "C:\Program Files\Microsoft Visual Studio\18\Community"

$vsRoot = $null
foreach ($install in ($installs | Select-Object -Unique)) {
    $hasToolset = Test-Path -Path (Join-Path $install "VC\Auxiliary\Build\Microsoft.VCToolsVersion.v145.default.txt")
    $hasCMake = Test-Path -LiteralPath (Join-Path $install "Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe")
    if ($hasToolset -and $hasCMake) {
        $vsRoot = $install
        break
    }
}
if (-not $vsRoot) {
    throw "No Visual Studio install with the v145 toolset and its bundled CMake was found"
}

if (Test-Path -LiteralPath $vswhere) {
    # vcvars64.bat calls vswhere.exe by name.
    $env:PATH = (Split-Path -Parent $vswhere) + ";" + $env:PATH
}
$vcvars = Join-Path $vsRoot "VC\Auxiliary\Build\vcvars64.bat"
$envLines = & cmd.exe /c "`"$vcvars`" >nul && set"
if ($LASTEXITCODE -ne 0) {
    throw "vcvars64.bat failed: $vcvars"
}
foreach ($line in $envLines) {
    $eq = $line.IndexOf("=")
    if ($eq -gt 0) {
        [System.Environment]::SetEnvironmentVariable($line.Substring(0, $eq), $line.Substring($eq + 1), "Process")
    }
}
$cmakeDir = Join-Path $vsRoot "Common7\IDE\CommonExtensions\Microsoft\CMake"
$env:PATH = (Join-Path $cmakeDir "CMake\bin") + ";" + (Join-Path $cmakeDir "Ninja") + ";" + $env:PATH
$cmake = Join-Path $cmakeDir "CMake\bin\cmake.exe"

$tmpDir = Join-Path $repoRoot "Build\tmp"
New-Item -ItemType Directory -Force -Path $tmpDir | Out-Null
$log = Join-Path $tmpDir ("cmake_{0}_{1}.log" -f $Preset, $Target)

$buildArgs = @("--build", "--preset", $Preset, "--target", $Target)
if ($Rebuild) { $buildArgs += "--clean-first" }
if ($Jobs -gt 0) { $buildArgs += @("--parallel", "$Jobs") }

$watch = [System.Diagnostics.Stopwatch]::StartNew()
Push-Location $repoRoot
try {
    # cmd.exe does the redirection so the log stays in the tools' own encoding (PowerShell 5.1's
    # *> would write UTF-16) and stderr lines do not turn into PowerShell errors.
    & cmd.exe /c "`"$cmake`" --preset $Preset > `"$log`" 2>&1"
    $exitCode = $LASTEXITCODE
    if ($exitCode -eq 0) {
        & cmd.exe /c "`"$cmake`" $($buildArgs -join ' ') >> `"$log`" 2>&1"
        $exitCode = $LASTEXITCODE
    }
} finally {
    Pop-Location
}
$watch.Stop()

$errors = @(Select-String -Path $log -Pattern "error|FAILED:" -CaseSensitive:$false | Select-Object -First 20)
foreach ($e in $errors) { Write-Host $e.Line }
Write-Host ("[build-cmake] preset={0} target={1} exit={2} time={3:N1}s log={4}" -f $Preset, $Target, $exitCode, $watch.Elapsed.TotalSeconds, $log)
exit $exitCode
