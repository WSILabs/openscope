# Frame-time benchmark: the pan benchmark with vsync (as people see it) and
# without (the headroom), at a few annotation counts, then a table.
#
#   powershell -File tools\frame-bench.ps1 -Slide D:\slides\scan_616_.svs
#   powershell -File tools\frame-bench.ps1 -Slide ... -Canvas full -Counts 0,100000
#
# Holding a refresh rate needs the uncapped p99 frame time under its period:
# 60 Hz 16.7 ms, 120 Hz 8.3 ms, 144 Hz 6.9 ms. Uncapped runs keep the GPU
# busy (laptops may throttle) and bypass the compositor's pacing; the capped
# run on a high-refresh monitor is the final check (0 frames over 50 ms).
#
# OpenScope's settings are backed up and restored around the runs (a
# benchmark changes none on purpose, but a crash could leave some).
param(
    [Parameter(Mandatory = $true)][string]$Slide,
    [string]$Exe = '',             # default: build\openscope.exe in this checkout
    [string]$Out = (Join-Path $env:TEMP 'openscope-frame-bench'),
    [int[]]$Counts = @(0, 100000),
    [string]$Canvas = '',          # WxH logical px, or full; default 1380x790
    [switch]$UncappedOnly
)
if (-not $Exe) { $Exe = Join-Path (Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)) 'build\openscope.exe' }
$Exe = (Resolve-Path $Exe).Path
New-Item -ItemType Directory -Force $Out | Out-Null
$reg = 'HKCU\Software\WSILabs\OpenScope'
$backup = Join-Path $Out 'settings-backup.reg'
& reg.exe export $reg $backup /y 2>$null | Out-Null
$hadSettings = $LASTEXITCODE -eq 0
$ErrorActionPreference = 'Stop'
$rows = @()
try {
    $modes = if ($UncappedOnly) { @($false) } else { @($true, $false) }
    foreach ($vsync in $modes) {
        foreach ($n in $Counts) {
            $tag = "{0}-{1}" -f ($(if ($vsync) { 'vsync' } else { 'novsync' })), $n
            $json = Join-Path $Out "pan-$tag.json"
            Remove-Item $json -ErrorAction SilentlyContinue
            $argv = @("`"$Slide`"", '--bench', 'pan', '--annotations', $n, '--out', "`"$json`"")
            if (-not $vsync) { $argv += '--novsync' }
            if ($Canvas) { $argv += @('--canvas', $Canvas) }
            $p = Start-Process -FilePath $Exe -ArgumentList $argv -PassThru
            if (-not $p.WaitForExit(300000)) { Stop-Process -Id $p.Id -Force; Write-Warning "$tag timed out"; continue }
            if (-not (Test-Path $json)) { Write-Warning "$tag wrote no result (exit $($p.ExitCode))"; continue }
            $j = Get-Content $json -Raw | ConvertFrom-Json
            $rows += [pscustomobject]@{
                vsync       = $vsync
                annotations = $n
                canvas      = '{0}x{1} @{2}' -f $j.viewport[0], $j.viewport[1], $j.viewport[2]
                fps         = $j.fps
                'p50 ms'    = $j.frameMs.p50
                'p95 ms'    = $j.frameMs.p95
                'p99 ms'    = $j.frameMs.p99
                'gpu p99'   = $j.gpuMs.p99
                'cpu p99'   = $j.renderCpuMs.p99
                '>50 ms'    = $j.over50
            }
        }
    }
} finally {
    $ErrorActionPreference = 'Continue'  # reg.exe reports success on stderr
    & reg.exe delete $reg /f 2>$null | Out-Null
    if ($hadSettings) { & reg.exe import $backup 2>$null | Out-Null }
}
$rows | Format-Table -AutoSize
"JSON results in $Out"
