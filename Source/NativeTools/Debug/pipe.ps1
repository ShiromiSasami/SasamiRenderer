param([string]$Script, [string]$Pipe = 'SasamiRenderer.Debug')
# PowerShell names are case-insensitive: the stream must not be called $pipe.
$client = New-Object System.IO.Pipes.NamedPipeClientStream('.', $Pipe, [System.IO.Pipes.PipeDirection]::InOut)
try { $client.Connect(5000) } catch { Write-Output "CONNECT_FAILED: $($_.Exception.Message)"; exit 1 }
$writer = New-Object System.IO.StreamWriter($client); $writer.AutoFlush = $true
$reader = New-Object System.IO.StreamReader($client)
foreach ($c in ($Script -split ';;')) {
    if ([string]::IsNullOrWhiteSpace($c)) { continue }
    $writer.WriteLine($c.Trim())
    Write-Output "> $($c.Trim())"
    Write-Output "< $($reader.ReadLine())"
}
$client.Dispose()
