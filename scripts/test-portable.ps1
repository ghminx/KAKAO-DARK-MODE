$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$testRoot = Join-Path $root 'measurements\portable-check'
$exe = Join-Path $root 'build\Release\WindowShade.exe'
$key = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
$originalStartup = (Get-ItemProperty -Path $key -Name KakaoDark -ErrorAction SilentlyContinue).KakaoDark
Add-Type @'
using System;
using System.Runtime.InteropServices;
using System.Text;
public static class PortableCheck {
    public delegate bool Callback(IntPtr window, IntPtr parameter);
    [DllImport("user32.dll")] public static extern bool EnumWindows(Callback callback, IntPtr parameter);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr window, out uint pid);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr window, StringBuilder value, int length);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr window, uint message, IntPtr wparam, IntPtr lparam);
    public static IntPtr Control(int processId) {
        IntPtr found = IntPtr.Zero;
        EnumWindows((window, parameter) => {
            uint pid; GetWindowThreadProcessId(window, out pid);
            var name = new StringBuilder(128); GetClassName(window, name, name.Capacity);
            if (pid == processId && name.ToString() == "KakaoDarkControl") { found = window; return false; }
            return true;
        }, IntPtr.Zero);
        return found;
    }
}
'@
function Stop-App($process) {
    $control = [PortableCheck]::Control($process.Id)
    if ($control -eq [IntPtr]::Zero) { throw "Control unavailable: $($process.Id)" }
    [void][PortableCheck]::PostMessage($control, 273, 205, 0)
    if (-not $process.WaitForExit(5000)) { throw "Exit timeout: $($process.Id)" }
}
$original = @(Get-Process KakaoDark -ErrorAction SilentlyContinue)
$running = $null
try {
    foreach ($process in $original) { Stop-App $process }
    foreach ($name in @('first folder', 'moved folder')) {
        $folder = Join-Path $testRoot $name
        New-Item -ItemType Directory -Force $folder | Out-Null
        Copy-Item $exe (Join-Path $folder 'KakaoDark.exe') -Force
        if ($name -eq 'first folder') {
            @('KakaoDark 1', 'dark 1', 'startup 0') | Set-Content (Join-Path $folder 'automatic.txt')
        } else {
            Copy-Item (Join-Path $testRoot 'first folder\automatic.txt') $folder -Force
        }
        $running = Start-Process (Join-Path $folder 'KakaoDark.exe') -ArgumentList '--background' -WorkingDirectory $env:SystemRoot -WindowStyle Hidden -PassThru
        $deadline = [DateTime]::UtcNow.AddSeconds(10)
        do { Start-Sleep -Milliseconds 100; $control = [PortableCheck]::Control($running.Id) } until ($control -ne [IntPtr]::Zero -or $running.HasExited -or [DateTime]::UtcNow -gt $deadline)
        if ($running.HasExited -or $control -eq [IntPtr]::Zero) { throw "Portable launch failed: $name" }
        if (-not (Test-Path (Join-Path $folder 'diagnostics.jsonl'))) { throw "Portable diagnostics missing: $name" }
        if (-not (Select-String -Quiet -Path (Join-Path $folder 'automatic.txt') -Pattern '^startup 0$')) { throw "Portable settings changed: $name" }
        Start-Sleep -Seconds 2
        $running.Refresh()
        [pscustomobject]@{ location=$name; responsive=$running.Responding; working_set_bytes=$running.WorkingSet64; settings='preserved' } | ConvertTo-Json -Compress
        Stop-App $running
        $running = $null
    }
} finally {
    if ($running -and -not $running.HasExited) { Stop-App $running }
    if ($null -ne $originalStartup) { Set-ItemProperty -Path $key -Name KakaoDark -Value $originalStartup }
    if ($original.Count) { Start-Process (Join-Path $root 'dist\KakaoDark\KakaoDark.exe') -ArgumentList '--background' -WindowStyle Hidden | Out-Null }
}
