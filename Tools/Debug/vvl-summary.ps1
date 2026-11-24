param(
    # Khronos validation layer log (run-wsl.ps1 -VulkanValidation prints its path).
    [Parameter(Mandatory = $true)]
    [string]$Path
)

# Counts validation layer messages per severity and VUID / message name, most frequent first.
# Each message starts with a header line such as
#   Validation Error: [ VUID-VkMappedMemoryRange-size-01390 ] | MessageID = 0xdd4e6d8b
# (older layers put the rest of the message on the same line; the header part is the same).
# Output: one "<count> <severity> <id>" line per id, then "total=<n> ids=<m>".

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

if (-not (Test-Path -LiteralPath $Path)) {
    throw "Validation log not found: $Path"
}

$pattern = '^\s*Validation (Error|Warning|Performance Warning|Information|Verbose)[^:]*:\s*\[\s*([^\]\s]+)\s*\]'
$counts = @{}
$total = 0
# FileShare.ReadWrite: the layer keeps the file open for writing while the app runs, and
# File.ReadLines (FileShare.Read) then fails with a sharing violation.
$stream = [System.IO.FileStream]::new((Resolve-Path -LiteralPath $Path).Path, [System.IO.FileMode]::Open,
    [System.IO.FileAccess]::Read, [System.IO.FileShare]::ReadWrite)
$reader = [System.IO.StreamReader]::new($stream)
try {
    while ($null -ne ($line = $reader.ReadLine())) {
        $m = [regex]::Match($line, $pattern)
        if (-not $m.Success) { continue }
        $key = "{0}`t{1}" -f $m.Groups[1].Value, $m.Groups[2].Value
        if ($counts.ContainsKey($key)) { $counts[$key]++ } else { $counts[$key] = 1 }
        $total++
    }
} finally {
    $reader.Dispose()
}

$counts.GetEnumerator() |
    Sort-Object @{ Expression = { $_.Value }; Descending = $true }, @{ Expression = { $_.Key } } |
    ForEach-Object {
        $parts = $_.Key -split "`t"
        "{0} {1} {2}" -f $_.Value, $parts[0], $parts[1]
    }
"total=$total ids=$($counts.Count)"
