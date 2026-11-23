param(
    [string]$CaptureDirectory = ''
)

$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
if (-not $CaptureDirectory) {
    $CaptureDirectory = Join-Path $projectRoot 'artifacts\stage-4a2-h2-r2-exchange-20261123'
}

. (Join-Path $projectRoot 'tools\rs485_h2_roundtrip.ps1') -Library

function Assert-True([bool]$Condition, [string]$Message) {
    if (-not $Condition) { throw "ASSERT: $Message" }
}

function Test-ByteArrayEqual([byte[]]$Left, [byte[]]$Right) {
    if ($Left.Length -ne $Right.Length) { return $false }
    for ($index = 0; $index -lt $Left.Length; ++$index) {
        if ($Left[$index] -ne $Right[$index]) { return $false }
    }
    return $true
}

function Read-Capture([string]$Name) {
    $path = Join-Path $CaptureDirectory $Name
    if (-not (Test-Path -LiteralPath $path)) { throw "Missing H2-R2 capture: $path" }
    return [IO.File]::ReadAllBytes($path)
}

$cases = @(
    @{ Name = 'one'; Sequence = 1; PayloadBytes = 1 },
    @{ Name = 'binary5'; Sequence = 2; PayloadBytes = 5 },
    @{ Name = '32'; Sequence = 3; PayloadBytes = 32 },
    @{ Name = '256'; Sequence = 4; PayloadBytes = 256 }
)

foreach ($testCase in $cases) {
    [byte[]]$request = Read-Capture "h2-$($testCase.Name)-01-request.bin"
    [byte[]]$raw = Read-Capture "h2-$($testCase.Name)-01-rx.bin"
    [UInt16]$payloadLength = Get-UInt16Le $request 6
    Assert-True ($payloadLength -eq $testCase.PayloadBytes) "$($testCase.Name): request payload length"
    [byte[]]$payload = $request[8..(7 + $payloadLength)]
    $parsed = Find-H2Response $raw ([UInt16]$testCase.Sequence)
    Assert-True ($null -ne $parsed.Frame) "$($testCase.Name): response was not parsed"
    Assert-True ($parsed.Reason -eq 'accepted response') "$($testCase.Name): unexpected parse reason"
    Assert-True ((Get-UInt16Le $parsed.Frame 4) -eq $testCase.Sequence) "$($testCase.Name): sequence"
    Assert-True ($parsed.Frame[8] -eq 0) "$($testCase.Name): status"
    $validation = Test-H2ResponseForPayload $parsed.Frame $payload
    Assert-True $validation.Valid "$($testCase.Name): $($validation.Reason)"
    Assert-True ($validation.ReceivedLength -eq $testCase.PayloadBytes) "$($testCase.Name): received length"
}

[byte[]]$response32 = Read-Capture 'h2-32-01-rx.bin'
$fragmented = Find-H2Response $response32[0..11] 3
Assert-True ($null -eq $fragmented.Frame -and $fragmented.Reason -eq 'no complete matching response') 'fragmented response'

[byte[]]$corrupted = $response32.Clone()
$corrupted[$corrupted.Length - 1] = $corrupted[$corrupted.Length - 1] -bxor 1
$badCrc = Find-H2Response $corrupted 3
Assert-True ($null -eq $badCrc.Frame -and $badCrc.Reason -eq 'invalid response CRC') 'corrupted response CRC'

[byte[]]$partial = $response32[0..10]
[byte[]]$partialBefore = $partial.Clone()
$timedOut = Find-H2Response $partial 3
Assert-True ($null -eq $timedOut.Frame -and $timedOut.Reason -eq 'no complete matching response') 'partial response timeout classification'
Assert-True (Test-ByteArrayEqual $partial $partialBefore) 'partial raw RX preservation'

[byte[]]$noise = [byte[]]@(0x00, 0xFF, 0x13) + $response32
$withNoise = Find-H2Response $noise 3
Assert-True ($null -ne $withNoise.Frame) 'foreign bytes before response'

[byte[]]$requestOne = Read-Capture 'h2-one-01-request.bin'
$echoOnly = Find-H2Response $requestOne 1
Assert-True ($null -eq $echoOnly.Frame) 'local echo was falsely accepted as a response'
[byte[]]$responseOne = Read-Capture 'h2-one-01-rx.bin'
[byte[]]$echoThenResponse = $requestOne + $responseOne
$afterEcho = Find-H2Response $echoThenResponse 1
Assert-True ($null -ne $afterEcho.Frame) 'response after local echo'
$wrongSequence = Find-H2Response $responseOne 2
Assert-True ($null -eq $wrongSequence.Frame -and $wrongSequence.Reason -eq 'no complete matching response') 'wrong sequence'

Write-Output 'PASS rs485_h2_roundtrip_offline_test: H2-R2 captures 1/5/32/256, fragmented, CRC, partial, noise, echo and sequence checks'
