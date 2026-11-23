param(
    [ValidatePattern('^COM[0-9]+$')]
    [string]$PortName = 'COM10',
    [ValidateRange(1, 65496)]
    [UInt16]$SequenceStart = 1000,
    [ValidateRange(100, 10000)]
    [int]$TimeoutMs = 1500,
    [string]$LogDirectory = '',
    [switch]$Library,
    [switch]$Offline
)

$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
$soakLibraryMode = $Library
$soakPortName = $PortName
$soakTimeoutMs = $TimeoutMs
$soakLogDirectory = $LogDirectory
$soakOfflineMode = $Offline
. (Join-Path $PSScriptRoot 'rs485_h2_roundtrip.ps1') -Library
$PortName = $soakPortName
$TimeoutMs = $soakTimeoutMs
$LogDirectory = $soakLogDirectory
$Offline = $soakOfflineMode

function New-H2SoakPlan([UInt16]$FirstSequence) {
    $kinds = @('one', 'binary5', '32', '256')
    $plan = [System.Collections.Generic.List[object]]::new()
    [uint32]$sequence = $FirstSequence
    for ($cycle = 0; $cycle -lt 10; ++$cycle) {
        foreach ($kind in $kinds) {
            $index = $plan.Count
            $plan.Add([pscustomobject]@{
                Index = $index + 1
                Sequence = [UInt16]$sequence
                Kind = $kind
                Payload = New-H2Payload $kind
                DelayAfterMs = if ($index -lt 20) { 100 } else { 1000 }
            })
            ++$sequence
        }
    }
    return $plan.ToArray()
}

function Test-H2SoakExchange([byte[]]$Raw, [UInt16]$Sequence, [byte[]]$Payload) {
    $parsed = Find-H2Response $Raw $Sequence
    if ($null -eq $parsed.Frame) {
        $reason = if ($Raw.Length -eq 0) { 'timeout: no RX bytes' } else { $parsed.Reason }
        return [pscustomobject]@{ Valid = $false; Reason = $reason; Frame = $null }
    }
    if ($Raw.Length -ne $parsed.Frame.Length) {
        return [pscustomobject]@{ Valid = $false; Reason = 'unexpected bytes outside response frame'; Frame = $parsed.Frame }
    }
    $validation = Test-H2ResponseForPayload $parsed.Frame $Payload
    if (-not $validation.Valid) {
        return [pscustomobject]@{ Valid = $false; Reason = $validation.Reason; Frame = $parsed.Frame }
    }
    return [pscustomobject]@{ Valid = $true; Reason = 'verified'; Frame = $parsed.Frame }
}

function New-H2SoakMockResponse([UInt16]$Sequence, [byte[]]$Payload) {
    $body = [System.Collections.Generic.List[byte]]::new()
    $body.Add(1); $body.Add(0x90)
    $body.Add([byte]($Sequence -band 0xFF)); $body.Add([byte](($Sequence -shr 8) -band 0xFF))
    $body.Add(7); $body.Add(0); $body.Add(0)
    $body.Add([byte]($Payload.Length -band 0xFF)); $body.Add([byte](($Payload.Length -shr 8) -band 0xFF))
    [uint32]$payloadCrc = Get-Crc32 $Payload
    $body.Add([byte]($payloadCrc -band 0xFF)); $body.Add([byte](($payloadCrc -shr 8) -band 0xFF))
    $body.Add([byte](($payloadCrc -shr 16) -band 0xFF)); $body.Add([byte](($payloadCrc -shr 24) -band 0xFF))
    [uint32]$frameCrc = Get-Crc32 $body.ToArray()
    $frame = [System.Collections.Generic.List[byte]]::new()
    $frame.Add(0xA6); $frame.Add(0x59); $frame.AddRange($body)
    $frame.Add([byte]($frameCrc -band 0xFF)); $frame.Add([byte](($frameCrc -shr 8) -band 0xFF))
    $frame.Add([byte](($frameCrc -shr 16) -band 0xFF)); $frame.Add([byte](($frameCrc -shr 24) -band 0xFF))
    return $frame.ToArray()
}

function Save-H2SoakAttempt([string]$Directory, [object]$Attempt) {
    $base = Join-Path $Directory ('h3-{0:D2}-seq-{1}' -f $Attempt.Item.Index, $Attempt.Item.Sequence)
    [IO.File]::WriteAllBytes("$base-request.bin", $Attempt.Request)
    [IO.File]::WriteAllBytes("$base-rx.bin", $Attempt.Raw)
    $rawSha = if ($Attempt.Raw.Length -ne 0) { (Get-FileHash -Algorithm SHA256 "$base-rx.bin").Hash } else { '' }
    $trace = [ordered]@{
        index = $Attempt.Item.Index
        sequence = $Attempt.Item.Sequence
        payload_kind = $Attempt.Item.Kind
        payload_bytes = $Attempt.Item.Payload.Length
        write_start_utc = $Attempt.WriteStartUtc.ToString('o')
        write_end_utc = $Attempt.WriteEndUtc.ToString('o')
        first_rx_utc = if ($null -eq $Attempt.FirstRxUtc) { '' } else { $Attempt.FirstRxUtc.ToString('o') }
        completed_utc = $Attempt.CompletedUtc.ToString('o')
        response_duration_ms = [Math]::Round(($Attempt.CompletedUtc - $Attempt.WriteEndUtc).TotalMilliseconds, 3)
        request_bytes = $Attempt.Request.Length
        request_hex = ConvertTo-Hex $Attempt.Request
        raw_rx_bytes = $Attempt.Raw.Length
        raw_rx_hex = ConvertTo-Hex $Attempt.Raw
        response_bytes = if ($null -eq $Attempt.Result.Frame) { 0 } else { $Attempt.Result.Frame.Length }
        response_hex = if ($null -eq $Attempt.Result.Frame) { '' } else { ConvertTo-Hex $Attempt.Result.Frame }
        outcome = $Attempt.Result.Reason
        raw_rx_sha256 = $rawSha
    }
    [IO.File]::WriteAllText("$base-trace.txt", ($trace | Format-List | Out-String))
}

function New-H2SoakSummary([object[]]$Attempts, [int]$PlannedCount) {
    $durations = @($Attempts | Where-Object { $_.Result.Valid } |
        ForEach-Object { ($_.CompletedUtc - $_.WriteEndUtc).TotalMilliseconds })
    $failure = @($Attempts | Where-Object { -not $_.Result.Valid } | Select-Object -First 1)
    return [ordered]@{
        planned = $PlannedCount
        attempted = $Attempts.Count
        passed = @($Attempts | Where-Object { $_.Result.Valid }).Count
        failed = @($Attempts | Where-Object { -not $_.Result.Valid }).Count
        sent = $Attempts.Count
        successful = @($Attempts | Where-Object { $_.Result.Valid }).Count
        timeouts = @($Attempts | Where-Object { $_.Result.Reason -like 'timeout*' }).Count
        crc_errors = @($Attempts | Where-Object { $_.Result.Reason -like '*CRC*' }).Count
        sequence_errors = @($Attempts | Where-Object { $_.Result.Reason -like '*sequence*' }).Count
        incomplete_responses = @($Attempts | Where-Object { $_.Result.Reason -like '*complete*' -or $_.Result.Reason -like '*size*' }).Count
        first_failure = if ($failure.Count -eq 0) { '' } else { $failure[0].Result.Reason }
        min_response_ms = if ($durations.Count -eq 0) { $null } else { [Math]::Round(($durations | Measure-Object -Minimum).Minimum, 3) }
        avg_response_ms = if ($durations.Count -eq 0) { $null } else { [Math]::Round(($durations | Measure-Object -Average).Average, 3) }
        max_response_ms = if ($durations.Count -eq 0) { $null } else { [Math]::Round(($durations | Measure-Object -Maximum).Maximum, 3) }
    }
}

function Invoke-H2SoakPlan([object[]]$Plan, [scriptblock]$Exchange) {
    $attempts = [System.Collections.Generic.List[object]]::new()
    foreach ($item in $Plan) {
        $attempt = & $Exchange $item
        $attempts.Add($attempt)
        if (-not $attempt.Result.Valid) { break }
    }
    return $attempts.ToArray()
}

if ($soakLibraryMode) { return }

if (-not $LogDirectory) {
    $LogDirectory = Join-Path $projectRoot ('artifacts\stage-4a2-h3-' + [DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss'))
}
[IO.Directory]::CreateDirectory($LogDirectory) | Out-Null
$plan = New-H2SoakPlan $SequenceStart
if ($plan.Count -ne 40) { throw 'H3 plan must contain exactly 40 requests' }
$attempts = [System.Collections.Generic.List[object]]::new()

if ($Offline) {
    foreach ($item in $plan) {
        [byte[]]$request = New-Request $item.Sequence $item.Payload
        $writeStartUtc = [DateTime]::UtcNow
        $writeEndUtc = [DateTime]::UtcNow
        [byte[]]$raw = New-H2SoakMockResponse $item.Sequence $item.Payload
        $completedUtc = [DateTime]::UtcNow
        $result = Test-H2SoakExchange $raw $item.Sequence $item.Payload
        $attempt = [pscustomobject]@{
            Item = $item; Request = $request; Raw = $raw; Result = $result
            WriteStartUtc = $writeStartUtc; WriteEndUtc = $writeEndUtc
            FirstRxUtc = $completedUtc; CompletedUtc = $completedUtc
        }
        $attempts.Add($attempt)
        Save-H2SoakAttempt $LogDirectory $attempt
        if (-not $result.Valid) { break }
    }
    $summary = New-H2SoakSummary $attempts.ToArray() $plan.Count
    [IO.File]::WriteAllText((Join-Path $LogDirectory 'h3-summary.json'), ($summary | ConvertTo-Json))
    $summary
    if ($summary.successful -ne 40) { throw "H3 offline simulation stopped after $($summary.sent) request(s): $($summary.first_failure)" }
    return
}

$port = [System.IO.Ports.SerialPort]::new($PortName, 115200, [System.IO.Ports.Parity]::None, 8, [System.IO.Ports.StopBits]::One)
$port.Handshake = [System.IO.Ports.Handshake]::None
$port.DtrEnable = $false; $port.RtsEnable = $false
$port.ReadTimeout = 100; $port.WriteTimeout = 100

try {
    $port.Open()
    foreach ($item in $plan) {
        [byte[]]$request = New-Request $item.Sequence $item.Payload
        $writeStartUtc = [DateTime]::UtcNow
        $port.Write($request, 0, $request.Length)
        $writeEndUtc = [DateTime]::UtcNow
        $answer = Read-Response $port $item.Sequence $TimeoutMs
        $result = Test-H2SoakExchange $answer.Raw $item.Sequence $item.Payload
        $attempt = [pscustomobject]@{
            Item = $item; Request = $request; Raw = $answer.Raw; Result = $result
            WriteStartUtc = $writeStartUtc; WriteEndUtc = $writeEndUtc
            FirstRxUtc = $answer.FirstRxUtc; CompletedUtc = $answer.WaitEndUtc
        }
        $attempts.Add($attempt)
        Save-H2SoakAttempt $LogDirectory $attempt
        if (-not $result.Valid) { break }
        if ($item.Index -lt $plan.Count) { Start-Sleep -Milliseconds $item.DelayAfterMs }
    }
} finally {
    if ($port.IsOpen) { $port.Close() }
    $port.Dispose()
    $summary = New-H2SoakSummary $attempts.ToArray() $plan.Count
    [IO.File]::WriteAllText((Join-Path $LogDirectory 'h3-summary.json'), ($summary | ConvertTo-Json))
}

$summary
if ($summary.successful -ne 40) { throw "H3 stopped after $($summary.sent) request(s): $($summary.first_failure)" }
