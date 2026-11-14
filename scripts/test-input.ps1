param([switch]$WaitForFocus, [switch]$ImeOnly)
$ErrorActionPreference = 'Stop'
if ($WaitForFocus -and $ImeOnly) { throw 'Select one mode' }
$projectRoot = Split-Path -Parent $PSScriptRoot
$executable = Join-Path $projectRoot 'build\Release\WindowShade.InputCheck.exe'
$reportDir = Join-Path $projectRoot 'measurements'
New-Item -ItemType Directory -Path $reportDir -Force | Out-Null
$suffix = Get-Date -Format 'yyyyMMdd-HHmmss-fff'
$report = Join-Path $reportDir "input-$suffix.jsonl"
$arguments = @()
if ($WaitForFocus) { $arguments += '--wait-for-focus' }
if ($ImeOnly) { $arguments += '--ime-only' }
Push-Location $projectRoot
try {
    & $executable @arguments | Tee-Object -FilePath $report
    $exitCode = $LASTEXITCODE
    if (-not $ImeOnly -and (Test-Path -LiteralPath 'measurements\input-engine.jsonl')) {
        Copy-Item -LiteralPath 'measurements\input-engine.jsonl' -Destination (Join-Path $reportDir "input-engine-$suffix.jsonl")
    }
    if ($exitCode -eq 3) { throw "NOT RUN: foreground activation or IME support required. Report: $report" }
    if ($exitCode) { throw "Input check failed ($exitCode). Report: $report" }
    Write-Output "Completed: $report (review any NOT_SUPPORTED cases)"
} finally { Pop-Location }
