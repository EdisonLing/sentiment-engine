# SPDX-License-Identifier: GPL-2.0-or-later

# checks the built programs working together for real: the launcher starting them, saving and
# recording, restarting after a crash, taking over after its own crash and quitting. it captures
# your screen for a few seconds and deletes the two files it makes. run it from anywhere, with the
# PC unlocked and nothing of Sentiment running:
#   powershell -ExecutionPolicy Bypass -File scripts\check-launcher.ps1
param([string]$Config = "Debug")

$bin = Join-Path (Split-Path $PSScriptRoot) "build\rundir\$Config\bin\64bit"
$ctl = Join-Path $bin "sentiment-ctl.exe"
$launcher = Join-Path $bin "sentiment-launcher.exe"
$suffix = if ($Config -eq "Debug") { "-dev" } else { "" }
$discovery = "$env:LOCALAPPDATA\Sentiment\engine$suffix.json"
$script:failed = 0

# reports one check
function Assert-That($what, $ok) {
    if ($ok) { Write-Host "ok    $what" } else { Write-Host "FAIL  $what"; $script:failed++ }
}

# the process id of one of our programs, or nothing
function Get-Id($name) {
    (Get-Process "sentiment-$name" -ErrorAction SilentlyContinue | Select-Object -First 1).Id
}

# waits up to the given seconds for the condition to hold
function Wait-Until($condition, $seconds = 20) {
    $end = (Get-Date).AddSeconds($seconds)
    while ((Get-Date) -lt $end) {
        if (& $condition) { return $true }
        Start-Sleep -Milliseconds 200
    }
    return $false
}

# true when the engine answers and its buffer is armed
function Test-Armed {
    (& $ctl status 2>$null) -match '"buffer":"active"'
}

# runs a command and returns the first events that follow it
function Get-Events($command, $count) {
    $out = New-TemporaryFile
    $watch = Start-Process $ctl "watch --count $count --timeout 20" -RedirectStandardOutput $out -PassThru -NoNewWindow
    Start-Sleep 1
    if ($command) { & $ctl $command | Out-Null }
    $watch.WaitForExit()
    $events = @(Get-Content $out | ForEach-Object { $_ | ConvertFrom-Json })
    Remove-Item $out
    return $events
}

# the brightness range of one frame; a flat frame (a black clip) has none
function Test-Picture($what, $file, $arguments) {
    if (-not (Get-Command ffmpeg -ErrorAction SilentlyContinue)) {
        Write-Host "skip  $what shows a picture: ffmpeg not found"
        return
    }
    $stats = & ffmpeg -v error @arguments -i $file -frames:v 1 -vf "signalstats,metadata=print:file=-" -f null -
    $values = @{}
    foreach ($line in $stats) {
        if ($line -match "signalstats\.(YMIN|YMAX|YAVG)=([\d.]+)") { $values[$Matches[1]] = [double]$Matches[2] }
    }
    Write-Host "      $what brightness: min $($values.YMIN), average $($values.YAVG), max $($values.YMAX)"
    Assert-That "$what shows a picture" (($values.YMAX - $values.YMIN) -gt 10)
}

if (Get-Process sentiment-engine, sentiment-overlay, sentiment-launcher -ErrorAction SilentlyContinue) {
    Write-Host "Sentiment is already running; close it first"
    exit 2
}

try {
    # from another folder, as a login entry starts it
    Set-Location $env:TEMP
    Start-Process $launcher
    Assert-That "the launcher starts an armed engine" (Wait-Until { Test-Armed })
    Assert-That "and the overlay" (Wait-Until { Get-Id "overlay" })

    Start-Sleep 3
    $saved = Get-Events "save" 1
    $clip = $saved[0].params.path
    Assert-That "saving writes a clip" ($saved[0].method -eq "clip.saved" -and (Test-Path -LiteralPath $clip))
    if ($saved[0].method -eq "clip.saved") {
        # the first frame is only reported: the last one says whether capture works
        if (Get-Command ffmpeg -ErrorAction SilentlyContinue) {
            Write-Host "      first frame:"
            Test-Picture "the clip's start" $clip @()
        }
        Test-Picture "the clip's end" $clip @("-sseof", "-0.5")
        Remove-Item -LiteralPath $clip
    }

    $started = & $ctl start-recording | ConvertFrom-Json
    Start-Sleep 3
    $stopped = Get-Events "stop-recording" 1
    Assert-That "a recording starts and stops as asked" (
        $stopped[0].method -eq "recording.stopped" -and $stopped[0].params.reason -eq "requested" -and
        (Test-Path -LiteralPath $started.path))
    if ($started.path -and (Test-Path -LiteralPath $started.path)) { Remove-Item -LiteralPath $started.path }

    $engine = Get-Id "engine"
    Stop-Process -Id $engine -Force
    Assert-That "a crashed engine is restarted" (Wait-Until { (Get-Id "engine") -and (Get-Id "engine") -ne $engine -and (Test-Armed) })

    $engine = Get-Id "engine"
    Stop-Process -Name sentiment-launcher -Force
    Assert-That "the overlay ends with a crashed launcher" (Wait-Until { -not (Get-Id "overlay") })
    Assert-That "the engine keeps running" ((Get-Id "engine") -eq $engine)

    Start-Process $launcher
    Assert-That "a new launcher starts the overlay again" (Wait-Until { Get-Id "overlay" })
    Start-Sleep 3
    Assert-That "and takes over the same engine" (@(Get-Process sentiment-engine).Count -eq 1 -and (Get-Id "engine") -eq $engine)

    & $launcher --quit
    Assert-That "quitting ends all three" (Wait-Until { -not (Get-Process sentiment-engine, sentiment-overlay, sentiment-launcher -ErrorAction SilentlyContinue) } 40)
    Assert-That "and removes the discovery file" (-not (Test-Path $discovery))
}
finally {
    if (Get-Process sentiment-launcher -ErrorAction SilentlyContinue) { & $launcher --quit; Start-Sleep 5 }
}

if ($script:failed) { Write-Host "$($script:failed) check(s) failed"; exit 1 }
Write-Host "all checks passed"
