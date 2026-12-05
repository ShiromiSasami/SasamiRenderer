# Takes an Nsight Graphics GPU Trace of one app from the command line (ngfx.exe, no GUI).
# The app is launched under ngfx with SASAMI_DEBUG_REMOTE=1, so debug commands (pipe.ps1) can set up the scene
# during -StartAfterMs. With -AutoExport (default on) ngfx also writes the metrics next to the .ngfx-gputrace file.
# Output: <OutDir>\ngfx.log (ngfx console output) and the trace files. Exit code 0 = trace written,
# 2 = GPU performance counters are admin-only (see Docs/Notes/build-and-debug-tools.md), 1 = other failure.
param(
    [ValidateSet("Debug", "Release", "Release_DX11", "Release_Vulkan", "Release_OpenGL")]
    [string]$Configuration = "Release",
    [string]$App = "PBRApp",
    # Wait before the trace starts (loading Bistro takes about 10 s).
    [int]$StartAfterMs = 20000,
    [int]$Frames = 1,
    # Default: Build\tmp\nsight\<App>_<time>.
    [string]$OutDir = "",
    # Ada metric set: "Throughput Metrics", "Top-Level Triage", "Async Compute Triage". Empty = ngfx default.
    [string]$MetricSet = "",
    [switch]$MultiPassMetrics,
    [bool]$AutoExport = $true,
    [int]$TimeoutSec = 300
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$repoRoot = [System.IO.Path]::GetFullPath((Join-Path $PSScriptRoot "..\..\.."))
$binDir = switch ($Configuration) {
    "Release_DX11" { "Release\DirectX11" }
    "Release_Vulkan" { "Release\Vulkan" }
    "Release_OpenGL" { "Release\OpenGL" }
    default { $Configuration }
}
$exePath = Join-Path $repoRoot ("Build\bin\x64\{0}\{1}.exe" -f $binDir, $App)
if (-not (Test-Path -LiteralPath $exePath)) { throw "Executable not found (build it first): $exePath" }

# Newest installed Nsight Graphics.
$ngfx = Get-ChildItem "C:\Program Files\NVIDIA Corporation\Nsight Graphics *\host\windows-desktop-nomad-x64\ngfx.exe" -ErrorAction SilentlyContinue |
    Sort-Object { $_.Directory.Parent.Parent.Name } -Descending | Select-Object -First 1
if ($null -eq $ngfx) { throw "ngfx.exe not found (install Nsight Graphics)" }

if (-not $OutDir) { $OutDir = Join-Path $repoRoot ("Build\tmp\nsight\{0}_{1}" -f $App, (Get-Date -Format "yyyyMMdd_HHmmss")) }
$OutDir = [System.IO.Path]::GetFullPath($OutDir)
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null

# Do not pass --platform: ngfx hands it to Qt as -platform and fails to start.
$argList = @(
    '--activity "GPU Trace Profiler"',
    ('--exe "{0}"' -f $exePath),
    ('--dir "{0}"' -f $repoRoot),
    '--env "SASAMI_DEBUG_REMOTE=1;"',
    ('--start-after-ms {0}' -f $StartAfterMs),
    ('--limit-to-frames {0}' -f $Frames),
    ('--output-dir "{0}"' -f $OutDir)
)
if ($AutoExport) { $argList += '--auto-export' }
if ($MetricSet) { $argList += @('--architecture Ada', ('--metric-set-name "{0}"' -f $MetricSet)) }
if ($MultiPassMetrics) { $argList += '--multi-pass-metrics' }

$logPath = Join-Path $OutDir "ngfx.log"
$startTime = Get-Date
Write-Output ("[NsightTrace] start ngfx={0} app={1} config={2} out={3}" -f $ngfx.FullName, $App, $Configuration, $OutDir)
$proc = Start-Process -FilePath $ngfx.FullName -ArgumentList ($argList -join " ") -RedirectStandardOutput $logPath `
    -RedirectStandardError (Join-Path $OutDir "ngfx.err.log") -PassThru -WindowStyle Hidden
if (-not $proc.WaitForExit($TimeoutSec * 1000)) {
    Stop-Process -Id $proc.Id -Force -Confirm:$false
    Write-Output "[NsightTrace] fail: ngfx did not finish within $TimeoutSec s (log: $logPath)"
    exit 1
}

$log = (@($logPath, (Join-Path $OutDir "ngfx.err.log")) | ForEach-Object { Get-Content -LiteralPath $_ -Raw -ErrorAction SilentlyContinue }) -join "`n"
# The traced app normally ends with the session; report it if it is still running.
$left = Get-Process -Name $App -ErrorAction SilentlyContinue
if ($left) { Write-Output ("[NsightTrace] note: {0} still running (pid {1}); close it with close-app.ps1" -f $App, ($left.Id -join ",")) }

if ($log -match "GPU Performance Counters unavailable") {
    Write-Output "[NsightTrace] fail: GPU performance counters are admin-only. Allow them for all users (NVIDIA Control Panel > Developer > Manage GPU Performance Counters, or HKLM NVTweak RmProfilingAdminOnly=0 and reboot)."
    exit 2
}
# Only traces written by this run count (an -OutDir reused from an earlier run may hold old ones).
$traces = @(Get-ChildItem -LiteralPath $OutDir -Recurse -Filter "*.ngfx-gputrace" -ErrorAction SilentlyContinue |
    Where-Object { $_.LastWriteTime -ge $startTime })
if ($traces.Count -eq 0) {
    Write-Output "[NsightTrace] fail: no .ngfx-gputrace written. Last ngfx lines:"
    ($log -split "`r?`n" | Where-Object { $_ } | Select-Object -Last 10) | ForEach-Object { Write-Output "  $_" }
    exit 1
}
Get-ChildItem -LiteralPath $OutDir -Recurse -File | ForEach-Object {
    Write-Output ("  {0} ({1} bytes)" -f $_.FullName.Substring($OutDir.Length + 1), $_.Length)
}
Write-Output ("[NsightTrace] done trace={0}" -f $traces[0].FullName)
exit 0
