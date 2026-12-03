# Downloads the portable RenderDoc 1.47 (x64 zip, no installer, no admin rights) into
# Build\keep\tools\RenderDoc_1.47_64 and checks the zip's SHA256. run-wsl.ps1 -RenderDoc loads its
# renderdoc.dll into the app; renderdoccmd.exe / qrenderdoc.exe open the .rdc files debug.gpucapture writes.
# Vulkan captures also need RenderDoc's layer registered (renderdoccmd vulkanlayer --register --user),
# which writes to the registry, so this script does not do it.
Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$version = "1.47"
# SHA256 of RenderDoc_1.47_64.zip as downloaded from renderdoc.org on 2026-12-03.
$expectedHash = "B51712E58D40066B34CA30C7869D15F72E4B5C001B2D92232F6783A636D5A3C1"

$repoRoot = [System.IO.Path]::GetFullPath((Join-Path $PSScriptRoot "..\..\.."))
$toolsDir = Join-Path $repoRoot "Build\keep\tools"
$targetDir = Join-Path $toolsDir "RenderDoc_${version}_64"
if ((Test-Path -LiteralPath (Join-Path $targetDir "renderdoc.dll")) -and (Test-Path -LiteralPath (Join-Path $targetDir "renderdoccmd.exe"))) {
    Write-Output "OK already present: $targetDir"
    return
}
New-Item -ItemType Directory -Force -Path $toolsDir | Out-Null
$zipPath = Join-Path $toolsDir "RenderDoc_${version}_64.zip"
Invoke-WebRequest -UseBasicParsing "https://renderdoc.org/stable/$version/RenderDoc_${version}_64.zip" -OutFile $zipPath
$hash = (Get-FileHash -LiteralPath $zipPath -Algorithm SHA256).Hash
if ($hash -ne $expectedHash) {
    Remove-Item -LiteralPath $zipPath -Force
    throw "SHA256 mismatch for RenderDoc_${version}_64.zip: expected $expectedHash, got $hash"
}
# The zip holds a single RenderDoc_<version>_64 folder.
Expand-Archive -LiteralPath $zipPath -DestinationPath $toolsDir -Force
Write-Output "OK extracted: $targetDir"
