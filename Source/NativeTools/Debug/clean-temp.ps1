# clean-temp.ps1
# Deletes temporary outputs that pile up under the repository (test recordings, screenshots, build logs,
# stale cluster-DAG caches). Only the locations listed below are touched, and only entries whose last write
# is older than -Days (the DAG cache uses -CacheDays and the later of write/access time). Anything tracked by
# git is skipped. Build/obj, binaries, compiled shaders, regular .smesh caches, Golden baselines and Assets are
# never touched. Put files you want to keep in Build/keep/.
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File Source\NativeTools\Debug\clean-temp.ps1 -DryRun
#   powershell -NoProfile -ExecutionPolicy Bypass -File Source\NativeTools\Debug\clean-temp.ps1 [-Days 3] [-CacheDays 14]
#   ... -TmpDays 0                   empties Build/tmp regardless of age (other places still use -Days)
#   ... -RegisterDaily [-At 04:00]   registers a Windows scheduled task "SasamiRenderer clean-temp"
#   ... -Unregister                  removes that task
param(
    [double]$Days = 3,
    [double]$CacheDays = 14,
    [double]$TmpDays = -1,          # age limit for Build/tmp only; -1 = same as -Days

    [switch]$DryRun,
    [switch]$RegisterDaily,
    [string]$At = "04:00",
    [switch]$Unregister
)

$ErrorActionPreference = "Stop"
$root = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
$taskName = "SasamiRenderer clean-temp"

if ($Unregister) {
    Unregister-ScheduledTask -TaskName $taskName -Confirm:$false
    Write-Output "OK unregistered $taskName"
    exit 0
}
if ($RegisterDaily) {
    $script = Join-Path $PSScriptRoot "clean-temp.ps1"
    $arguments = "-NoProfile -NonInteractive -WindowStyle Hidden -ExecutionPolicy Bypass -File `"$script`" -Days $Days -CacheDays $CacheDays"
    $action = New-ScheduledTaskAction -Execute "powershell.exe" -Argument $arguments -WorkingDirectory $root
    $trigger = New-ScheduledTaskTrigger -Daily -At $At
    # StartWhenAvailable: a run missed while the PC was off happens at the next boot.
    $settings = New-ScheduledTaskSettingsSet -StartWhenAvailable -ExecutionTimeLimit (New-TimeSpan -Hours 1)
    Register-ScheduledTask -TaskName $taskName -Action $action -Trigger $trigger -Settings $settings -Force | Out-Null
    Write-Output "OK registered $taskName daily at $At (Days=$Days CacheDays=$CacheDays)"
    exit 0
}

$now = Get-Date
$cutoff = $now.AddDays(-$Days)
$cacheCutoff = $now.AddDays(-$CacheDays)
$tmpCutoff = if ($TmpDays -ge 0) { $now.AddDays(-$TmpDays) } else { $cutoff }

# git-tracked files (relative, forward slashes); skipped whatever their age.
$tracked = @{}
if (Get-Command git -ErrorAction SilentlyContinue) {
    foreach ($f in (& git -C $root ls-files 2>$null)) { $tracked[$f] = $true }
}

$candidates = New-Object System.Collections.Generic.List[object]

function Get-RelPath([string]$path) {
    return $path.Substring($root.Length).TrimStart('\').Replace('\', '/')
}

# Newest write time inside a directory (the directory's own time does not change when files inside change).
function Get-LatestWrite($item) {
    if (-not $item.PSIsContainer) { return $item.LastWriteTime }
    $latest = $item.LastWriteTime
    foreach ($f in (Get-ChildItem -LiteralPath $item.FullName -Recurse -Force -File -ErrorAction SilentlyContinue)) {
        if ($f.LastWriteTime -gt $latest) { $latest = $f.LastWriteTime }
    }
    return $latest
}

function Test-ContainsTracked($item) {
    $rel = Get-RelPath $item.FullName
    if (-not $item.PSIsContainer) { return $tracked.ContainsKey($rel) }
    $prefix = $rel + "/"
    foreach ($k in $tracked.Keys) { if ($k.StartsWith($prefix)) { return $true } }
    return $false
}

function Add-IfOld($item, [datetime]$limit, [string]$reason) {
    if (Test-ContainsTracked $item) { return }
    if ((Get-LatestWrite $item) -ge $limit) { return }
    $candidates.Add([pscustomobject]@{ Item = $item; Reason = $reason })
}

$build = Join-Path $root "Build"

# 1. Build/tmp: scratch outputs (recordings, screenshots, logs). Every entry.
$tmp = Join-Path $build "tmp"
if (Test-Path -LiteralPath $tmp) {
    foreach ($e in (Get-ChildItem -LiteralPath $tmp -Force)) { Add-IfOld $e $tmpCutoff "Build/tmp" }
}

# 2. Build top level: ad-hoc recording folders and loose files. Kept: bin, obj, keep, tmp (handled above),
#    PerfLab (CSV baselines read by the regression check), shadercheck.
$keepTop = @("bin", "obj", "keep", "tmp", "PerfLab", "shadercheck")
if (Test-Path -LiteralPath $build) {
    foreach ($e in (Get-ChildItem -LiteralPath $build -Force)) {
        if ($keepTop -contains $e.Name) { continue }
        Add-IfOld $e $cutoff "Build top level"
    }
}

# 3. Build/bin/x64/<config>/: loose debug outputs next to the exe, and the in-app Screenshots folder.
$looseExt = @(".png", ".log", ".err", ".bak", ".spv", ".done", ".mp4")
foreach ($cfg in (Get-ChildItem -LiteralPath (Join-Path $build "bin\x64") -Directory -ErrorAction SilentlyContinue)) {
    foreach ($f in (Get-ChildItem -LiteralPath $cfg.FullName -File -Force)) {
        if ($looseExt -contains $f.Extension.ToLowerInvariant() -or $f.Name -match '\.(bak|deleted)_') {
            Add-IfOld $f $cutoff "bin loose file"
        }
    }
    $shots = Join-Path $cfg.FullName "Screenshots"
    if (Test-Path -LiteralPath $shots) {
        foreach ($e in (Get-ChildItem -LiteralPath $shots -Force)) { Add-IfOld $e $cutoff "bin Screenshots" }
    }
    # 4. AssetCache: cluster DAGs (.sdag) and virtual-geometry page files (.spage, 2026-11-17) are keyed by
    #    content hash, so old ones are never reused; rebuilt on demand. Both count as "stale sdag".
    $dag = Join-Path $cfg.FullName "AssetCache\dag"
    if (Test-Path -LiteralPath $dag) {
        foreach ($f in (Get-ChildItem -LiteralPath $dag -File -Force | Where-Object { $_.Extension -in '.sdag', '.spage' })) {
            $used = $f.LastWriteTime
            if ($f.LastAccessTime -gt $used) { $used = $f.LastAccessTime }
            if ($used -lt $cacheCutoff) { $candidates.Add([pscustomobject]@{ Item = $f; Reason = "stale sdag" }) }
        }
    }
    # Mesh caches of files that lived in temporary folders (their source is gone).
    $cache = Join-Path $cfg.FullName "AssetCache"
    if (Test-Path -LiteralPath $cache) {
        foreach ($f in (Get-ChildItem -LiteralPath $cache -File -Filter *.smesh -Force)) {
            if ($f.Name -match 'wsl\.localhost|_tmp_|scratchpad') { Add-IfOld $f $cutoff "temp-source smesh" }
        }
    }
}

# 5. Source/NativeTools/Debug/Screenshots: untracked captures (.gitkeep is tracked and therefore skipped).
$toolShots = Join-Path $root "Source\NativeTools\Debug\Screenshots"
if (Test-Path -LiteralPath $toolShots) {
    foreach ($e in (Get-ChildItem -LiteralPath $toolShots -Force)) { Add-IfOld $e $cutoff "Source/NativeTools/Debug/Screenshots" }
}

$totalBytes = 0L
$deleted = 0
$failed = 0
foreach ($c in $candidates) {
    $item = $c.Item
    $bytes = 0L
    if ($item.PSIsContainer) {
        $bytes = (Get-ChildItem -LiteralPath $item.FullName -Recurse -Force -File -ErrorAction SilentlyContinue |
                  Measure-Object -Property Length -Sum).Sum
        if (-not $bytes) { $bytes = 0L }
    } else {
        $bytes = $item.Length
    }
    $totalBytes += $bytes
    $rel = Get-RelPath $item.FullName
    if ($DryRun) {
        if ($c.Reason -ne "stale sdag") { Write-Output ("  would delete {0,10:N1} MB  {1}  [{2}]" -f ($bytes / 1MB), $rel, $c.Reason) }
        continue
    }
    try {
        Remove-Item -LiteralPath $item.FullName -Recurse -Force
        $deleted++
    } catch {
        $failed++
        Write-Output "  FAILED $rel : $($_.Exception.Message)"
    }
}

$sdagCount = @($candidates | Where-Object { $_.Reason -eq "stale sdag" }).Count
$mode = if ($DryRun) { "DRYRUN" } else { "OK" }
$line = "{0} {1} entries ({2} stale sdag), {3:N2} GB, deleted={4} failed={5}, Days={6} CacheDays={7}" -f `
    $mode, $candidates.Count, $sdagCount, ($totalBytes / 1GB), $deleted, $failed, $Days, $CacheDays
Write-Output $line

# Keep a short history of real runs (DryRun does not write it).
if (-not $DryRun) {
    $logDir = Join-Path $build "keep"
    New-Item -ItemType Directory -Force -Path $logDir | Out-Null
    Add-Content -LiteralPath (Join-Path $logDir "clean-temp.log") -Value ("{0:yyyy-MM-dd HH:mm} {1}" -f $now, $line)
}
