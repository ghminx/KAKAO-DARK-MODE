param([ValidateSet('Sizes', 'Cycles')][string]$Scenario = 'Sizes')
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
$fixtureExe = Join-Path $projectRoot 'build\Release\WindowShade.Fixture.exe'
$pocExe = Join-Path $projectRoot 'build\Release\WindowShade.Poc.exe'
$reportDir = Join-Path $projectRoot 'measurements'
New-Item -ItemType Directory -Path $reportDir -Force | Out-Null
$fixtureArgs = @('--automated')
if ($Scenario -eq 'Sizes') { $fixtureArgs += '--sizes' }
$fixtureProcess = Start-Process -FilePath $fixtureExe -ArgumentList $fixtureArgs -WorkingDirectory $projectRoot -WindowStyle Hidden -PassThru
$pocProcess = $null
try {
    if (-not $fixtureProcess.WaitForInputIdle(10000)) { throw 'Fixture did not initialize' }
    $reportPath = Join-Path $reportDir ($Scenario.ToLowerInvariant() + '.jsonl')
    $duration = if ($Scenario -eq 'Sizes') { '80' } else { '180' }
    $pocArgs = @('--fixture-pid', $fixtureProcess.Id, '--benchmark', '--seconds', $duration, '--report', $reportPath)
    if ($Scenario -eq 'Cycles') { $pocArgs += @('--cycles', '100') }
    $pocProcess = Start-Process -FilePath $pocExe -ArgumentList $pocArgs -WorkingDirectory $projectRoot -WindowStyle Hidden -PassThru
    $pocProcess.WaitForExit()
    if ($pocProcess.ExitCode -ne 0) { throw "PoC failed with exit code $($pocProcess.ExitCode)" }
    $records = @(Get-Content -LiteralPath $reportPath | ForEach-Object { $_ | ConvertFrom-Json })
    if (@($records | Where-Object event -eq 'error').Count) { throw 'Graphics error in report' }
    if ($Scenario -eq 'Sizes') {
        foreach ($size in @(@(640,720), @(1600,1200), @(3840,2160))) {
            $valid = @($records | Where-Object { $_.event -eq 'sample' -and $_.width -eq $size[0] -and $_.height -eq $size[1] -and $_.frames_submitted -gt 0 })
            if ($valid.Count -lt 8) { throw "Insufficient rendered samples at $($size[0])x$($size[1])" }
            $progress = $valid | Measure-Object frames_submitted -Minimum -Maximum
            if ($progress.Maximum -le $progress.Minimum) { throw "No frame progress at $($size[0])x$($size[1])" }
        }
    } else {
        if (@($records | Where-Object event -eq 'cycle_complete').Count -ne 100) { throw 'Expected 100 completed capture cycles' }
        if (-not @($records | Where-Object event -eq 'cycles_complete').Count) { throw 'Missing cycle completion marker' }
    }
    & "$PSScriptRoot\measure.ps1" -Report $reportPath -Output (Join-Path $reportDir ($Scenario.ToLowerInvariant() + '-summary.json'))
    Write-Output "PASS: $Scenario (synthetic capture/render only; physical input not tested)"
} finally {
    if ($pocProcess -and -not $pocProcess.HasExited) { $pocProcess.Kill(); $pocProcess.WaitForExit() }
    if (-not $fixtureProcess.HasExited) { $fixtureProcess.Kill(); $fixtureProcess.WaitForExit() }
}
