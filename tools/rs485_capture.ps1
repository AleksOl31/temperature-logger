param(
    [Parameter(Mandatory = $true)]
    [string]$PortName,
    [Parameter(Mandatory = $true)]
    [string]$OutputPath,
    [ValidateRange(1, 10500000)]
    [int]$Baud = 115200,
    [ValidateRange(1, 120)]
    [int]$TimeoutSeconds = 15
)

$port = [System.IO.Ports.SerialPort]::new($PortName, $Baud,
    [System.IO.Ports.Parity]::None, 8, [System.IO.Ports.StopBits]::One)
$port.Handshake = [System.IO.Ports.Handshake]::None
$port.ReadTimeout = 100
$port.WriteTimeout = 100
$port.DtrEnable = $false
$port.RtsEnable = $false
$received = [System.Collections.Generic.List[byte]]::new()
$scratch = New-Object byte[] 512

try {
    $port.Open()
    $until = [DateTime]::UtcNow.AddSeconds($TimeoutSeconds)
    while ([DateTime]::UtcNow -lt $until) {
        $available = $port.BytesToRead
        if ($available -eq 0) {
            Start-Sleep -Milliseconds 10
            continue
        }
        $count = $port.Read($scratch, 0, [Math]::Min($available, $scratch.Length))
        for ($index = 0; $index -lt $count; ++$index) { $received.Add($scratch[$index]) }
    }
}
finally {
    if ($port.IsOpen) { $port.Close() }
    $port.Dispose()
}

[System.IO.File]::WriteAllBytes($OutputPath, $received.ToArray())
$expected = [System.Collections.Generic.List[byte]]::new()
$expected.Add(0xD3)
[byte[]]@(0x9A, 0x00, 0xFF, 0x5C, 0xE1) | ForEach-Object { $expected.Add($_) }
0..31 | ForEach-Object { $expected.Add([byte](0xA5 -bxor (($_ * 37) -band 0xFF))) }
0..255 | ForEach-Object { $expected.Add([byte](0x3C -bxor (($_ * 73) -band 0xFF))) }
$matches = $received.Count -eq $expected.Count
if ($matches) {
    for ($index = 0; $index -lt $expected.Count; ++$index) {
        if ($received[$index] -ne $expected[$index]) { $matches = $false; break }
    }
}

[pscustomobject]@{
    Port = $PortName
    Baud = $Baud
    ReceivedBytes = $received.Count
    ExpectedBytes = $expected.Count
    ExactMatch = $matches
    OutputPath = $OutputPath
}
if (-not $matches) { exit 2 }
