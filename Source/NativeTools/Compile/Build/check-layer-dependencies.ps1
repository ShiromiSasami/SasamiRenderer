param(
    [ValidateSet("Both", "Sample", "Renderer")]
    [string]$Layer = "Both",
    [string]$SampleApp
)

$ErrorActionPreference = "Stop"
$repoRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot "..\..\..\.."))
$sampleDirectory = Join-Path $repoRoot "Sample"
$sourceExtensions = @(".cpp", ".cc", ".cxx", ".h", ".hpp", ".hxx", ".inl", ".ixx")
$tokenPattern = @'
(?m)^[\t ]*#[\t ]*include\s*[<"](?<include>[^>"\r\n]+)[>"]|//[^\r\n]*|/\*[\s\S]*?\*/|(?:u8|u|U|L)?R"(?<delimiter>[^ ()\\\r\n\t]{0,16})\([\s\S]*?\)\k<delimiter>"|"(?:\\[\s\S]|[^"\\])*"|'(?:\\[\s\S]|[^'\\])*'|(?<sampleQualifier>\b(?:SasamiEngine\s*::\s*)?Sample\s*::\s*(?<name>\w+))|(?<identifier>\b(?:Renderer\s*::|Application\s*::\s*Internal\b|SasamiEngine\s*::\s*(?:Renderer|Sample)\b|Sample\s*::|RenderEngine\b|RendererAccess\b|GetRenderer\b|GetSceneVoxelization\b|I(?:Rhi|RHI)Device\b))|\b(?:using\s+namespace|namespace\s+\w+\s*=)\s*(?:::\s*)?(?:SasamiEngine\s*::\s*)?(?<layerAlias>Renderer|Sample)\b(?!\s*::)
'@
$tokens = [regex]::new($tokenPattern)
$violations = @()
$roots = @()
if ($Layer -ne "Renderer") {
    $sampleNames = @(Get-ChildItem -LiteralPath $sampleDirectory -Directory | Select-Object -ExpandProperty Name)
    $sampleRoot = if ($SampleApp) { Join-Path $repoRoot "Sample\$SampleApp" } else { Join-Path $repoRoot "Sample" }
    $roots += @{ Name = "Sample"; Path = $sampleRoot }
}
if ($Layer -ne "Sample") {
    $roots += @{ Name = "Renderer"; Path = (Join-Path $repoRoot "Source\Renderer") }
}

foreach ($root in $roots) {
    foreach ($file in Get-ChildItem -LiteralPath $root.Path -Recurse -File) {
        if ($file.Extension -notin $sourceExtensions) { continue }
        $owner = $null
        if ($root.Name -eq "Sample") {
            $owner = $file.FullName.Substring($sampleDirectory.Length + 1).Split('\')[0]
        }
        $source = [IO.File]::ReadAllText($file.FullName)
        foreach ($token in $tokens.Matches($source)) {
            $include = $token.Groups["include"].Value
            $identifier = $token.Groups["identifier"].Value
            $layerAlias = $token.Groups["layerAlias"].Value
            $qualifiedSample = $token.Groups["sampleQualifier"].Success
            if ($root.Name -eq "Sample") {
                $forbidden = $include -match '(?:^|[/\\])(?:Renderer|Internal|NativeTools)[/\\]' -or
                             ($identifier -and $identifier -notmatch '(?:^|::\s*)Sample\s*(?:::|$)') -or
                             $layerAlias -cin @("Renderer", "Sample")
                $dependency = "Renderer or engine-internal code"
                if ($include -or $qualifiedSample) {
                    $includeSegments = $include -split '[/\\]'
                    $sibling = $sampleNames | Where-Object {
                        $_ -ne $owner -and ($_ -in $includeSegments -or
                            ($qualifiedSample -and ($_ -replace 'App$', '') -eq $token.Groups["name"].Value))
                    } | Select-Object -First 1
                    if ($sibling) {
                        $forbidden = $true
                        $dependency = "another Sample ($sibling)"
                    }
                }
            } else {
                $forbidden = $include -match '(?:^|[/\\])Sample[/\\]' -or
                             $identifier -match '(?:^|::\s*)Sample\s*(?:::|$)' -or
                             $layerAlias -ceq "Sample" -or $qualifiedSample
                $dependency = "Sample code"
            }
            if ($forbidden) {
                $line = 1 + [regex]::Matches($source.Substring(0, $token.Index), "\n").Count
                $violations += "$($file.FullName)($line): error SASAMI001: $($root.Name) directly references $dependency ($($token.Value.Trim()))."
            }
        }
    }
}

if ($violations.Count) {
    $violations | Write-Output
    exit 1
}
