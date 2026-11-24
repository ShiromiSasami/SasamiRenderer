param(
    # Processes to close. Either the ids, or the full exe path (every process started from it).
    [int[]]$ProcessId = @(),
    [string]$ExePath = "",
    # Seconds to wait for the app to leave its main loop before Stop-Process.
    [int]$TimeoutSec = 30
)

# Closes Sasami sample apps the way a user would, so they leave the main loop and flush their logs
# (the Vulkan validation layer writes its file only at exit), and kills them only as a fallback.
# taskkill without /F cannot do this for -Headless apps: their window is SW_HIDE, and taskkill
# refuses ("can only be terminated forcefully") when the process has no visible window.
# This script posts WM_CLOSE to every top-level "Sasami Engine App Window" of the process, hidden or not
# (EnumWindows lists hidden windows too), which the app logs as "[Exit] WM_CLOSE received".
# Output, one line per process:
#   close pid=<id> method=wm_close|forced|gone windows=<n> ms=<wait>
# method=forced means the app did not exit within TimeoutSec and was stopped with Stop-Process.
# Exit code: 0 = every process closed through WM_CLOSE (or was already gone), 2 = at least one was
# forced, 1 = at least one is still running after Stop-Process.

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$appWindowClass = "Sasami Engine App Window"

if (-not ("SasamiCloseApp.Native" -as [type])) {
    Add-Type -Namespace SasamiCloseApp -Name Native -MemberDefinition @'
public delegate bool EnumWindowsProc(System.IntPtr hwnd, System.IntPtr lParam);
[System.Runtime.InteropServices.DllImport("user32.dll")]
public static extern bool EnumWindows(EnumWindowsProc callback, System.IntPtr lParam);
[System.Runtime.InteropServices.DllImport("user32.dll")]
public static extern uint GetWindowThreadProcessId(System.IntPtr hwnd, out uint processId);
[System.Runtime.InteropServices.DllImport("user32.dll", CharSet = System.Runtime.InteropServices.CharSet.Unicode)]
public static extern int GetClassName(System.IntPtr hwnd, System.Text.StringBuilder name, int maxCount);
[System.Runtime.InteropServices.DllImport("user32.dll")]
public static extern bool PostMessage(System.IntPtr hwnd, uint msg, System.IntPtr wParam, System.IntPtr lParam);
'@
}

function Get-AppWindows([int]$processIdToFind) {
    $found = New-Object System.Collections.Generic.List[System.IntPtr]
    $callback = [SasamiCloseApp.Native+EnumWindowsProc]{
        param($hwnd, $lParam)
        $ownerPid = [uint32]0
        [void][SasamiCloseApp.Native]::GetWindowThreadProcessId($hwnd, [ref]$ownerPid)
        if ($ownerPid -eq $processIdToFind) {
            $name = New-Object System.Text.StringBuilder 256
            [void][SasamiCloseApp.Native]::GetClassName($hwnd, $name, $name.Capacity)
            if ($name.ToString() -eq $appWindowClass) { $found.Add($hwnd) }
        }
        return $true
    }
    [void][SasamiCloseApp.Native]::EnumWindows($callback, [System.IntPtr]::Zero)
    return , $found
}

$ids = New-Object System.Collections.Generic.List[int]
foreach ($id in $ProcessId) { $ids.Add($id) }
if ($ExePath) {
    $full = [System.IO.Path]::GetFullPath($ExePath)
    Get-CimInstance Win32_Process | Where-Object { $_.ExecutablePath -and $_.ExecutablePath -ieq $full } |
        ForEach-Object { $ids.Add([int]$_.ProcessId) }
}

$exitCode = 0
$WM_CLOSE = 0x0010
foreach ($id in $ids) {
    $proc = Get-Process -Id $id -ErrorAction SilentlyContinue
    if (-not $proc) {
        "close pid=$id method=gone windows=0 ms=0"
        continue
    }
    $windows = Get-AppWindows $id
    foreach ($hwnd in $windows) {
        [void][SasamiCloseApp.Native]::PostMessage($hwnd, $WM_CLOSE, [System.IntPtr]::Zero, [System.IntPtr]::Zero)
    }
    $timer = [System.Diagnostics.Stopwatch]::StartNew()
    $exited = $windows.Count -gt 0 -and $proc.WaitForExit($TimeoutSec * 1000)
    $ms = $timer.ElapsedMilliseconds
    if ($exited) {
        "close pid=$id method=wm_close windows=$($windows.Count) ms=$ms"
        continue
    }
    Stop-Process -Id $id -Force -ErrorAction SilentlyContinue
    $stopped = $proc.WaitForExit(5000)
    "close pid=$id method=forced windows=$($windows.Count) ms=$ms stopped=$([int]$stopped)"
    if (-not $stopped) { $exitCode = 1 } elseif ($exitCode -eq 0) { $exitCode = 2 }
}
exit $exitCode
