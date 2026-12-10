param(
    # Gradle task to run in android\ (assembleDebug builds app\build\outputs\apk\debug\app-debug.apk).
    [ValidatePattern("^[A-Za-z0-9:_-]+$")]
    [string]$Task = "assembleDebug"
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

# Runs android\gradlew.bat with the SDK in %LOCALAPPDATA%\Android\Sdk (ANDROID_HOME wins) and the JDK
# bundled with Android Studio (JAVA_HOME wins). Gradle configures the repo's root CMakeLists.txt with
# the NDK for arm64-v8a and x86_64. The log goes to Build\tmp\android_<Task>.log.
$repoRoot = [System.IO.Path]::GetFullPath((Join-Path $PSScriptRoot "..\..\..\.."))

if (-not $env:ANDROID_HOME) {
    $env:ANDROID_HOME = Join-Path $env:LOCALAPPDATA "Android\Sdk"
}
if (-not (Test-Path -LiteralPath (Join-Path $env:ANDROID_HOME "platforms"))) {
    throw "Android SDK not found at $env:ANDROID_HOME (set ANDROID_HOME)"
}
if (-not $env:JAVA_HOME) {
    $env:JAVA_HOME = "C:\Program Files\Android\Android Studio\jbr"
}
if (-not (Test-Path -LiteralPath (Join-Path $env:JAVA_HOME "bin\java.exe"))) {
    throw "JDK not found at $env:JAVA_HOME (set JAVA_HOME)"
}

$tmpDir = Join-Path $repoRoot "Build\tmp"
New-Item -ItemType Directory -Force -Path $tmpDir | Out-Null
$log = Join-Path $tmpDir ("android_{0}.log" -f ($Task -replace ":", "_"))
$androidDir = Join-Path $repoRoot "android"

$watch = [System.Diagnostics.Stopwatch]::StartNew()
Push-Location $androidDir
try {
    # cmd.exe does the redirection so stderr lines do not turn into PowerShell errors.
    # Push-Location does not move the process directory that cmd.exe starts in, and cmd.exe may not
    # look in the current directory for gradlew.bat (NoDefaultCurrentDirectoryInExePath).
    & cmd.exe /c "cd /d `"$androidDir`" && `"$androidDir\gradlew.bat`" $Task --console=plain > `"$log`" 2>&1"
    $exitCode = $LASTEXITCODE
} finally {
    Pop-Location
}
$watch.Stop()

$errors = @(Select-String -Path $log -Pattern " error: |FAILED|What went wrong" | Select-Object -First 20)
foreach ($e in $errors) { Write-Host $e.Line }
Write-Host ("[build-android] task={0} exit={1} time={2:N1}s log={3}" -f $Task, $exitCode, $watch.Elapsed.TotalSeconds, $log)
exit $exitCode
