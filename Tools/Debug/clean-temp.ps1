# Compatibility entry point for the installed cleanup task.
$script = Join-Path $PSScriptRoot "..\..\Source\NativeTools\Debug\clean-temp.ps1"
& powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -File $script @args
exit $LASTEXITCODE
