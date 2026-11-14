param(
    [Parameter(Mandatory = $true)][string]$Report,
    [string]$Output
)
$ErrorActionPreference = 'Stop'
$records = @(Get-Content -LiteralPath $Report | ForEach-Object { $_ | ConvertFrom-Json })
$samples = @($records | Where-Object event -eq 'sample')
if (-not $samples.Count) { throw 'No memory samples in report' }
$summary = @($samples | Group-Object state, width, height, mode | ForEach-Object {
    $group = $_.Group
    $workingSet = $group | Measure-Object -Property working_set_bytes -Minimum -Maximum -Average
    $privateCommit = $group | Measure-Object -Property private_commit_bytes -Minimum -Maximum -Average
    $gpuLocal = @($group | Where-Object { $null -ne $_.gpu_local_bytes })
    $gpuNonlocal = @($group | Where-Object { $null -ne $_.gpu_nonlocal_bytes })
    [ordered]@{
        state = $group[0].state
        width = $group[0].width
        height = $group[0].height
        mode = $group[0].mode
        samples = $group.Count
        firstElapsedMs = $group[0].elapsed_ms
        lastElapsedMs = $group[-1].elapsed_ms
        workingSetMiB = [ordered]@{
            min = [math]::Round($workingSet.Minimum / 1MB, 2)
            mean = [math]::Round($workingSet.Average / 1MB, 2)
            max = [math]::Round($workingSet.Maximum / 1MB, 2)
        }
        privateCommitMiB = [ordered]@{
            min = [math]::Round($privateCommit.Minimum / 1MB, 2)
            mean = [math]::Round($privateCommit.Average / 1MB, 2)
            max = [math]::Round($privateCommit.Maximum / 1MB, 2)
        }
        gpuLocalMiBMean = $(if ($gpuLocal.Count) { [math]::Round(($gpuLocal | Measure-Object gpu_local_bytes -Average).Average / 1MB, 2) } else { $null })
        gpuNonlocalMiBMean = $(if ($gpuNonlocal.Count) { [math]::Round(($gpuNonlocal | Measure-Object gpu_nonlocal_bytes -Average).Average / 1MB, 2) } else { $null })
        overlayVisibleSamples = @($group | Where-Object overlay_visible -eq $true).Count
        maxHandles = ($group | Measure-Object handles -Maximum).Maximum
    }
})
$result = [ordered]@{
    schemaVersion = 1
    unit = 'MiB = 1048576 bytes'
    scope = 'WindowShade.Poc process only; GPU metrics are separate and must not be added to RAM'
    groups = $summary
    errors = @($records | Where-Object event -eq 'error')
}
$json = $result | ConvertTo-Json -Depth 8
if ($Output) { $json | Set-Content -LiteralPath $Output -Encoding utf8 }
$json
