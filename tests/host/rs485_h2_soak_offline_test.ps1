param(
    [string]$CaptureDirectory = ''
)

$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
if (-not $CaptureDirectory) {
    $CaptureDirectory = Join-Path $projectRoot 'artifacts\stage-4a2-h2-r2-exchange-20261123'
}

. (Join-Path $projectRoot 'tools\rs485_h2_soak.ps1') -Library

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

$plan = New-H2SoakPlan 1000
Assert-True ($plan.Count -eq 40) 'plan count is not 40'
Assert-True (@($plan.Sequence | Select-Object -Unique).Count -eq 40) 'sequences are not unique'
foreach ($kind in @('one', 'binary5', '32', '256')) {
    Assert-True (@($plan | Where-Object { $_.Kind -eq $kind }).Count -eq 10) "plan count for $kind"
}
for ($index = 1; $index -lt $plan.Count; ++$index) {
    Assert-True ($plan[$index].Kind -ne $plan[$index - 1].Kind) 'adjacent payload kinds are equal'
}
for ($index = 0; $index -lt $plan.Count; ++$index) {
    $expectedDelay = if ($index -lt 20) { 100 } else { 1000 }
    Assert-True ($plan[$index].DelayAfterMs -eq $expectedDelay) "delay at plan index $index"
    [byte[]]$request = New-Request $plan[$index].Sequence $plan[$index].Payload
    Assert-True ((Get-UInt16Le $request 4) -eq $plan[$index].Sequence) "request sequence at plan index $index"
    Assert-True ((Get-UInt16Le $request 6) -eq $plan[$index].Payload.Length) "request length at plan index $index"
    Assert-True ((Get-Crc32 $request[2..($request.Length - 5)]) -eq [BitConverter]::ToUInt32($request, $request.Length - 4)) "request CRC at plan index $index"
}

$captureCases = @(
    @{ Name = 'one'; Sequence = 1 },
    @{ Name = 'binary5'; Sequence = 2 },
    @{ Name = '32'; Sequence = 3 },
    @{ Name = '256'; Sequence = 4 }
)
foreach ($capture in $captureCases) {
    [byte[]]$request = Read-Capture "h2-$($capture.Name)-01-request.bin"
    [byte[]]$raw = Read-Capture "h2-$($capture.Name)-01-rx.bin"
    [UInt16]$payloadLength = Get-UInt16Le $request 6
    [byte[]]$payload = $request[8..(7 + $payloadLength)]
    $checked = Test-H2SoakExchange $raw ([UInt16]$capture.Sequence) $payload
    Assert-True $checked.Valid "$($capture.Name): $($checked.Reason)"
}

[byte[]]$request32 = Read-Capture 'h2-32-01-request.bin'
[byte[]]$payload32 = $request32[8..39]
[byte[]]$response32 = Read-Capture 'h2-32-01-rx.bin'
$timeout = Test-H2SoakExchange ([byte[]]@()) 3 $payload32
Assert-True (-not $timeout.Valid -and $timeout.Reason -eq 'timeout: no RX bytes') 'timeout handling'

[byte[]]$corrupted = $response32.Clone()
$corrupted[$corrupted.Length - 1] = $corrupted[$corrupted.Length - 1] -bxor 1
$badCrc = Test-H2SoakExchange $corrupted 3 $payload32
Assert-True (-not $badCrc.Valid -and $badCrc.Reason -eq 'invalid response CRC') 'corrupted CRC handling'

$wrongSequence = Test-H2SoakExchange $response32 4 $payload32
Assert-True (-not $wrongSequence.Valid -and $wrongSequence.Reason -eq 'no complete matching response') 'wrong sequence handling'

[byte[]]$partial = $response32[0..10]
[byte[]]$partialBefore = $partial.Clone()
$incomplete = Test-H2SoakExchange $partial 3 $payload32
Assert-True (-not $incomplete.Valid -and $incomplete.Reason -eq 'no complete matching response') 'partial response handling'
Assert-True (Test-ByteArrayEqual $partial $partialBefore) 'partial raw response was changed'

$temporaryLogDirectory = Join-Path ([IO.Path]::GetTempPath()) ('tl-h3-soak-test-' + [Guid]::NewGuid().ToString('N'))
[IO.Directory]::CreateDirectory($temporaryLogDirectory) | Out-Null
try {
    $failedAttempt = [pscustomobject]@{
        Item = $plan[2]; Request = $request32; Raw = $partial; Result = $incomplete
        WriteStartUtc = [DateTime]::UtcNow; WriteEndUtc = [DateTime]::UtcNow
        FirstRxUtc = $null; CompletedUtc = [DateTime]::UtcNow
    }
    Save-H2SoakAttempt $temporaryLogDirectory $failedAttempt
    $savedRaw = [IO.File]::ReadAllBytes((Join-Path $temporaryLogDirectory 'h3-03-seq-1002-rx.bin'))
    Assert-True (Test-ByteArrayEqual $savedRaw $partial) 'partial raw response was not logged'
    Assert-True ((Get-Content -Raw (Join-Path $temporaryLogDirectory 'h3-03-seq-1002-trace.txt')) -match 'no complete matching response') 'failure reason was not logged'
} finally {
    [IO.Directory]::Delete($temporaryLogDirectory, $true)
}

$callCount = 0
$stopped = Invoke-H2SoakPlan $plan[0..4] {
    param($item)
    ++$script:callCount
    $valid = $script:callCount -lt 3
    [pscustomobject]@{
        Item = $item
        Result = [pscustomobject]@{ Valid = $valid; Reason = if ($valid) { 'verified' } else { 'timeout: simulated' } }
    }
}
Assert-True ($callCount -eq 3 -and $stopped.Count -eq 3) 'series did not stop after first failure'

$summaryStart = [DateTime]::UtcNow
$summaryAttempts = @(
    [pscustomobject]@{
        Result = [pscustomobject]@{ Valid = $true; Reason = 'verified' }
        WriteEndUtc = $summaryStart; CompletedUtc = $summaryStart.AddMilliseconds(10)
    },
    [pscustomobject]@{
        Result = [pscustomobject]@{ Valid = $false; Reason = 'timeout: simulated' }
        WriteEndUtc = $summaryStart; CompletedUtc = $summaryStart.AddMilliseconds(20)
    }
)
$summary = New-H2SoakSummary $summaryAttempts 40
Assert-True ($summary.planned -eq 40) 'summary planned'
Assert-True ($summary.attempted -eq 2 -and $summary.passed -eq 1 -and $summary.failed -eq 1) 'summary attempted/passed/failed'

$normalModeDirectory = Join-Path ([IO.Path]::GetTempPath()) ('tl-h3-normal-mode-' + [Guid]::NewGuid().ToString('N'))
try {
    & powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $projectRoot 'tools\rs485_h2_soak.ps1') -Offline -LogDirectory $normalModeDirectory
    Assert-True ($LASTEXITCODE -eq 0) 'normal H3 path in offline mode failed'
    $normalSummary = Get-Content -Raw (Join-Path $normalModeDirectory 'h3-summary.json') | ConvertFrom-Json
    Assert-True ($normalSummary.planned -eq 40 -and $normalSummary.attempted -eq 40) 'normal offline planned/attempted'
    Assert-True ($normalSummary.passed -eq 40 -and $normalSummary.failed -eq 0) 'normal offline passed/failed'
    Assert-True (@(Get-ChildItem -LiteralPath $normalModeDirectory -Filter '*-trace.txt').Count -eq 40) 'normal offline did not write 40 traces'
} finally {
    if (Test-Path -LiteralPath $normalModeDirectory) { [IO.Directory]::Delete($normalModeDirectory, $true) }
}

Write-Output 'PASS rs485_h2_soak_offline_test: 40-request plan, CRC, captures, timeout, CRC/sequence failure and stop-after-first-failure'
