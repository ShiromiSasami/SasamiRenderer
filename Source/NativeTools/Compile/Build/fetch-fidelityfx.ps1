# fetch-fidelityfx.ps1
# Downloads the AMD FSR (FidelityFX) SDK files the FSR temporal upscaler needs into Libraries/FidelityFX
# (Docs/Notes/temporal-upscaling-prereqs.md, "アップスケーラ本体"). The SDK license allows redistribution
# in binary form only, so these files are not committed (.gitignore) and every checkout fetches them here.
# Without them the build still succeeds and render.upscaler fsr reports the SDK as missing.
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File Source/NativeTools/Compile/Build/fetch-fidelityfx.ps1 [-Force]
param(
    [switch]$Force
)

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'

# Pinned: the headers and the signed DLLs must come from the same SDK release (hashes below).
$tag = 'v2.4.0'
$base = "https://raw.githubusercontent.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/$tag"
$repoRoot = Resolve-Path (Join-Path $PSScriptRoot '..\..\..\..')
$dest = Join-Path $repoRoot 'Libraries\FidelityFX'

# Source path in the SDK -> path under Libraries/FidelityFX (the header layout is kept so their
# relative #includes resolve) and its SHA-256 at $tag (taken 2026-12-04; both DLLs carry a valid
# Authenticode signature of Advanced Micro Devices). A file that hashes otherwise is never used.
$files = [ordered]@{
    'Kits/FidelityFX/api/include/ffx_api.h'                 = @('api/include/ffx_api.h', '4D9DCF243EF5EFBF03340A02F16B51A22053243A22E8A9A0B3CE91C26982B4BF')
    'Kits/FidelityFX/api/include/ffx_api_types.h'           = @('api/include/ffx_api_types.h', '53F07C113A9BA493F297656E4481B6539AED0AFC9F3CC8DA682AA477D270C46C')
    'Kits/FidelityFX/api/include/ffx_api_loader.h'          = @('api/include/ffx_api_loader.h', '18D1901DBBC881E8131B91C65AD44BB3B4A1DE6C31435D5B75236F16727BA80E')
    'Kits/FidelityFX/api/include/dx12/ffx_api_dx12.h'       = @('api/include/dx12/ffx_api_dx12.h', 'C9AFBC3C4C673723E9E5369A666F0FF54560543B5A93537F8FF453BF1C3BF530')
    'Kits/FidelityFX/upscalers/include/ffx_upscale.h'       = @('upscalers/include/ffx_upscale.h', '13091E7FE5FD9C82B1FB7C044B9F08F664D9653F599D2EA500738709236FCA4D')
    'Kits/FidelityFX/signedbin/amd_fidelityfx_loader_dx12.dll'   = @('bin/amd_fidelityfx_loader_dx12.dll', 'E2191D3C0828BE45EB8AFFD4E3EC0378F2293ADC345B772A7170EDCF3B021ECB')
    'Kits/FidelityFX/signedbin/amd_fidelityfx_upscaler_dx12.dll' = @('bin/amd_fidelityfx_upscaler_dx12.dll', 'AAD4FCCCCB29084A655F9A4F9F613BD22C8C03FB4A0F8840148CC6543B4CCACE')
    'docs/license.md'                                       = @('license.md', '410F9C138E766E846ACF2DC93DB768198DEF0293A017D7E3296815B451688DBE')
}

function Test-Pinned($path, $hash) {
    (Test-Path $path) -and (Get-FileHash -Algorithm SHA256 $path).Hash -eq $hash
}

# Files already there are kept only when they hash as pinned, so a partial older SDK is not mixed in.
foreach ($entry in $files.GetEnumerator()) {
    $target = Join-Path $dest $entry.Value[0]
    if (-not $Force -and (Test-Pinned $target $entry.Value[1])) {
        Write-Output "skip  $($entry.Value[0]) (pinned hash)"
        continue
    }
    New-Item -ItemType Directory -Force -Path (Split-Path $target) | Out-Null
    $temp = "$target.download"
    Invoke-WebRequest -UseBasicParsing -Uri "$base/$($entry.Key)" -OutFile $temp
    # A changed upstream file, an HTML error page or a Git LFS pointer must not replace a good one.
    if (-not (Test-Pinned $temp $entry.Value[1])) {
        Remove-Item $temp
        throw "SHA-256 mismatch for $($entry.Key) at $tag"
    }
    Move-Item -Force $temp $target
    Write-Output "fetch $($entry.Value[0])"
}
Set-Content -Encoding ascii -Path (Join-Path $dest 'VERSION.txt') -Value "FidelityFX-SDK $tag"
Write-Output "OK FidelityFX SDK $tag in $dest"
