param(
    [ValidatePattern('^COM[0-9]+$')]
    [string]$PortName = 'COM10',
    [ValidateSet('one', 'binary5', '32', '256', 'sequence', 'badcrc', 'partial', 'badlength')]
    [string]$Case = 'one',
    [ValidateRange(1, 65535)]
    [UInt16]$Sequence = 1,
    [ValidateRange(100, 10000)]
    [int]$TimeoutMs = 1500,
    [string]$LogDirectory = '',
    [switch]$Library
)

$ErrorActionPreference = 'Stop'
$marker = [byte[]]@(0xA6, 0x59)
$attempts = [System.Collections.Generic.List[object]]::new()
$result = $null
$failure = $null

function ConvertTo-Hex([byte[]]$Bytes) {
    if ($null -eq $Bytes -or $Bytes.Length -eq 0) { return '' }
    return ([BitConverter]::ToString($Bytes)).Replace('-', ' ')
}

function Get-Crc32([byte[]]$Bytes) {
    [uint32]$crc = [uint32]::MaxValue
    [uint32]$polynomial = [Convert]::ToUInt32('EDB88320', 16)
    foreach ($byte in $Bytes) {
        $crc = $crc -bxor [uint32]$byte
        for ($bit = 0; $bit -lt 8; ++$bit) {
            if (($crc -band 1) -ne 0) { $crc = [uint32](($crc -shr 1) -bxor $polynomial) }
            else { $crc = $crc -shr 1 }
        }
    }
    return [uint32]($crc -bxor [uint32]::MaxValue)
}

function Get-UInt16Le([byte[]]$Bytes, [int]$Offset) {
    if ($null -eq $Bytes -or $Offset -lt 0 -or $Offset + 2 -gt $Bytes.Length) {
        throw 'u16-le field is outside the byte array'
    }
    return [BitConverter]::ToUInt16($Bytes, $Offset)
}

function Find-H2Response([byte[]]$Raw, [UInt16]$ExpectedSequence) {
    for ($start = 0; $start -le $Raw.Length - 8; ++$start) {
        if ($Raw[$start] -ne 0xA6 -or $Raw[$start + 1] -ne 0x59 -or
            $Raw[$start + 2] -ne 1 -or $Raw[$start + 3] -ne 0x90) { continue }
        [int]$length = ([int]$Raw[$start + 6]) -bor (([int]$Raw[$start + 7]) -shl 8)
        [int]$frameLength = 2 + 1 + 1 + 2 + 2 + $length + 4
        if ($Raw.Length - $start -lt $frameLength) { continue }
        [byte[]]$frame = $Raw[$start..($start + $frameLength - 1)]
        [uint32]$receivedCrc = [BitConverter]::ToUInt32($frame, $frameLength - 4)
        [uint32]$actualCrc = Get-Crc32 $frame[2..($frameLength - 5)]
        if ($actualCrc -ne $receivedCrc) {
            return [pscustomobject]@{ Frame = $null; Reason = 'invalid response CRC' }
        }
        [UInt16]$sequence = Get-UInt16Le $frame 4
        if ($sequence -ne $ExpectedSequence) { continue } # Local echo cannot be a response type 0x90.
        return [pscustomobject]@{ Frame = $frame; Reason = 'accepted response' }
    }
    return [pscustomobject]@{ Frame = $null; Reason = 'no complete matching response' }
}

function Test-H2ResponseForPayload([byte[]]$Frame, [byte[]]$Payload) {
    if ($null -eq $Frame -or $Frame.Length -ne 19) {
        return [pscustomobject]@{ Valid = $false; Reason = 'unexpected response size' }
    }
    [UInt16]$reportedLength = Get-UInt16Le $Frame 9
    [uint32]$reportedCrc = [BitConverter]::ToUInt32($Frame, 11)
    [uint32]$localCrc = Get-Crc32 $Payload
    if ($Frame[8] -ne 0) { return [pscustomobject]@{ Valid = $false; Reason = 'STM32 response status is not OK' } }
    if ($reportedLength -ne $Payload.Length) { return [pscustomobject]@{ Valid = $false; Reason = 'STM32 response length does not verify received payload' } }
    if ($reportedCrc -ne $localCrc) { return [pscustomobject]@{ Valid = $false; Reason = 'STM32 response CRC does not verify received payload' } }
    return [pscustomobject]@{ Valid = $true; Reason = 'verified'; ReceivedLength = $reportedLength; PayloadCrc32 = $localCrc }
}

function New-Request([UInt16]$Id, [byte[]]$Payload, [bool]$CorrectCrc = $true) {
    $body = [System.Collections.Generic.List[byte]]::new()
    $body.Add(1); $body.Add(0x10)
    $body.Add([byte]($Id -band 0xFF)); $body.Add([byte](($Id -shr 8) -band 0xFF))
    $body.Add([byte]($Payload.Length -band 0xFF)); $body.Add([byte](($Payload.Length -shr 8) -band 0xFF))
    $body.AddRange($Payload)
    [uint32]$crc = Get-Crc32 $body.ToArray()
    if (-not $CorrectCrc) { $crc = $crc -bxor 1 }
    $frame = [System.Collections.Generic.List[byte]]::new()
    $frame.AddRange($marker); $frame.AddRange($body)
    $frame.Add([byte]($crc -band 0xFF)); $frame.Add([byte](($crc -shr 8) -band 0xFF))
    $frame.Add([byte](($crc -shr 16) -band 0xFF)); $frame.Add([byte](($crc -shr 24) -band 0xFF))
    return $frame.ToArray()
}

function New-H2Payload([ValidateSet('one', 'binary5', '32', '256')] [string]$Case) {
    switch ($Case) {
        'one' { return [byte[]]@(0x42) }
        'binary5' { return [byte[]]@(0x00, 0xFF, 0xA6, 0x59, 0x42) }
        '32' { return [byte[]](0..31 | ForEach-Object { [byte](0xA5 -bxor (($_ * 37) -band 0xFF)) }) }
        '256' { return [byte[]](0..255 | ForEach-Object { [byte](0x3C -bxor (($_ * 73) -band 0xFF)) }) }
    }
}

function Read-Response([System.IO.Ports.SerialPort]$Port, [UInt16]$ExpectedSequence, [int]$WaitMs) {
    $raw = [System.Collections.Generic.List[byte]]::new()
    $deadline = [DateTime]::UtcNow.AddMilliseconds($WaitMs)
    $firstRxUtc = $null
    $buffer = New-Object byte[] 256
    while ([DateTime]::UtcNow -lt $deadline) {
        if ($Port.BytesToRead -eq 0) { Start-Sleep -Milliseconds 5; continue }
        $count = $Port.Read($buffer, 0, [Math]::Min($Port.BytesToRead, $buffer.Length))
        if ($null -eq $firstRxUtc) { $firstRxUtc = [DateTime]::UtcNow }
        for ($i = 0; $i -lt $count; ++$i) { $raw.Add($buffer[$i]) }
        $parsed = Find-H2Response $raw.ToArray() $ExpectedSequence
        if ($null -ne $parsed.Frame -or $parsed.Reason -eq 'invalid response CRC') {
            return [pscustomobject]@{ Frame = $parsed.Frame; Raw = $raw.ToArray(); FirstRxUtc = $firstRxUtc; WaitEndUtc = [DateTime]::UtcNow; Reason = $parsed.Reason }
        }
    }
    $reason = if ($raw.Count -eq 0) { 'timeout: no RX bytes' } else { 'timeout: no complete matching response' }
    return [pscustomobject]@{ Frame = $null; Raw = $raw.ToArray(); FirstRxUtc = $firstRxUtc; WaitEndUtc = [DateTime]::UtcNow; Reason = $reason }
}

if ($Library) { return }

function Invoke-One([System.IO.Ports.SerialPort]$Port, [UInt16]$Id, [byte[]]$Payload,
                    [bool]$CorrectCrc = $true, [switch]$Partial) {
    $request = New-Request $Id $Payload $CorrectCrc
    $writeStartUtc = [DateTime]::UtcNow
    if ($Partial) {
        $Port.Write($request, 0, 5)
        $writeEndUtc = [DateTime]::UtcNow
        Start-Sleep -Milliseconds 50
        $answer = [pscustomobject]@{ Frame = $null; Raw = [byte[]]@(); FirstRxUtc = $null; WaitEndUtc = [DateTime]::UtcNow; Reason = 'partial request intentionally sent' }
    } else {
        $Port.Write($request, 0, $request.Length)
        $writeEndUtc = [DateTime]::UtcNow
        $answer = Read-Response $Port $Id $TimeoutMs
    }
    $attempt = [pscustomobject]@{ Sequence = $Id; Request = $request; Response = $answer; WriteStartUtc = $writeStartUtc; WriteEndUtc = $writeEndUtc }
    $attempts.Add($attempt)
    return $attempt
}

if ($LogDirectory) { [IO.Directory]::CreateDirectory($LogDirectory) | Out-Null }
$port = [System.IO.Ports.SerialPort]::new($PortName, 115200, [System.IO.Ports.Parity]::None, 8, [System.IO.Ports.StopBits]::One)
$port.Handshake = [System.IO.Ports.Handshake]::None
$port.DtrEnable = $false; $port.RtsEnable = $false
$port.ReadTimeout = 100; $port.WriteTimeout = 100

try {
    $port.Open()
    $payload = if ($Case -in @('one', 'binary5', '32', '256')) { New-H2Payload $Case } else { [byte[]]@(0x55) }
    if ($Case -eq 'badlength') {
        # Valid marker/header with length 257: STM32 must discard it without an answer.
        [byte[]]$invalid = 0xA6, 0x59, 1, 0x10, 0, 0, 1, 1
        $writeStartUtc = [DateTime]::UtcNow
        $port.Write($invalid, 0, $invalid.Length)
        $writeEndUtc = [DateTime]::UtcNow
        $answer = Read-Response $port 0xFFFF $TimeoutMs
        $attempts.Add([pscustomobject]@{ Sequence = 0; Request = $invalid; Response = $answer; WriteStartUtc = $writeStartUtc; WriteEndUtc = $writeEndUtc })
        $result = [pscustomobject]@{ Case = $Case; ExpectedResponse = $false; ReceivedBytes = $answer.Raw.Length }
    } elseif ($Case -eq 'sequence') {
        $all = @()
        foreach ($offset in 0..2) { $all += Invoke-One $port ([UInt16]($Sequence + $offset)) ([byte[]]@($offset, 0, 0xFF)) }
        $result = [pscustomobject]@{ Case = $Case; ExpectedResponse = $true; Requests = $all.Count; Responses = @($all | Where-Object { $_.Response.Frame }).Count }
    } elseif ($Case -eq 'badcrc') {
        $one = Invoke-One $port $Sequence $payload $false
        $result = [pscustomobject]@{ Case = $Case; ExpectedResponse = $false; ReceivedResponse = ($null -ne $one.Response.Frame) }
    } elseif ($Case -eq 'partial') {
        $one = Invoke-One $port $Sequence $payload $true -Partial
        $result = [pscustomobject]@{ Case = $Case; ExpectedResponse = $false; RequestBytes = $one.Request.Length; SentBytes = 5 }
    } else {
        $one = Invoke-One $port $Sequence $payload
        if ($null -eq $one.Response.Frame) { throw $one.Response.Reason }
        $frame = $one.Response.Frame
        $validation = Test-H2ResponseForPayload $frame $payload
        if (-not $validation.Valid) { throw $validation.Reason }
        $result = [pscustomobject]@{ Case = $Case; ExpectedResponse = $true; Sequence = $Sequence; PayloadBytes = $payload.Length; PayloadCrc32 = ('0x{0:X8}' -f $validation.PayloadCrc32); ResponseBytes = $frame.Length; Verified = $true }
    }
} catch {
    $failure = $_.Exception.Message
}
finally {
    if ($port.IsOpen) { $port.Close() }
    $port.Dispose()
    if ($LogDirectory) {
        $summary = [ordered]@{ Case = $Case; Failure = $failure; Result = ($result | Out-String).Trim() }
        [IO.File]::WriteAllText((Join-Path $LogDirectory "h2-$Case-result.txt"), ($summary | Format-List | Out-String))
        $number = 0
        foreach ($attempt in $attempts) {
            ++$number
            $base = Join-Path $LogDirectory ('h2-{0}-{1:D2}' -f $Case, $number)
            [IO.File]::WriteAllBytes("$base-request.bin", $attempt.Request)
            [IO.File]::WriteAllBytes("$base-rx.bin", $attempt.Response.Raw)
            $rxSha = if ($attempt.Response.Raw.Length -ne 0) { (Get-FileHash -Algorithm SHA256 "$base-rx.bin").Hash } else { '' }
            $trace = [ordered]@{
                sequence = $attempt.Sequence
                write_start_utc = $attempt.WriteStartUtc.ToString('o')
                write_end_utc = $attempt.WriteEndUtc.ToString('o')
                first_rx_utc = if ($null -eq $attempt.Response.FirstRxUtc) { '' } else { $attempt.Response.FirstRxUtc.ToString('o') }
                wait_end_utc = $attempt.Response.WaitEndUtc.ToString('o')
                request_bytes = $attempt.Request.Length
                request_hex = ConvertTo-Hex $attempt.Request
                raw_rx_bytes = $attempt.Response.Raw.Length
                raw_rx_hex = ConvertTo-Hex $attempt.Response.Raw
                response_bytes = if ($null -eq $attempt.Response.Frame) { 0 } else { $attempt.Response.Frame.Length }
                response_hex = if ($null -eq $attempt.Response.Frame) { '' } else { ConvertTo-Hex $attempt.Response.Frame }
                outcome = $attempt.Response.Reason
                raw_rx_sha256 = $rxSha
            }
            [IO.File]::WriteAllText("$base-trace.txt", ($trace | Format-List | Out-String))
        }
    }
}
if ($null -ne $result) { $result }
if ($null -ne $failure) { throw $failure }
