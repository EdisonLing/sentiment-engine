# SPDX-License-Identifier: GPL-2.0-or-later

# checks the built programs working together for real: the launcher starting them, saving and
# recording, restarting after a crash, taking over after its own crash and quitting. it captures
# your screen for a few seconds and deletes the two files it makes, and swaps a broken file in for
# your settings for a moment. run it from anywhere, with the
# PC unlocked and nothing of Sentiment running:
#   powershell -ExecutionPolicy Bypass -File scripts\check-launcher.ps1
# add -PressKeys to also press your clip hotkey, as the keyboard would. the keys also reach
# whatever window has the focus, so leave the keyboard alone while it runs
param([string]$Config = "Debug", [switch]$PressKeys)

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

# runs the action and returns the first events that follow it
function Get-Events([scriptblock]$action, $count) {
    $out = New-TemporaryFile
    $watch = Start-Process $ctl "watch --count $count --timeout 20" -RedirectStandardOutput $out -PassThru -NoNewWindow
    try {
        Start-Sleep 1
        & $action | Out-Null
        if (-not $watch.WaitForExit(30000)) { throw "sentiment-ctl watch did not end" }
        return @(Get-Content $out | ForEach-Object { $_ | ConvertFrom-Json })
    }
    finally {
        # still running only if something above failed
        if (-not $watch.HasExited) { $watch.Kill(); $watch.WaitForExit() }
        Remove-Item $out
    }
}

# the brightness range of one frame; a flat frame (a black clip) has none
function Test-Picture($what, $file, $arguments, [switch]$ReportOnly) {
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
    if (-not $ReportOnly) { Assert-That "$what shows a picture" (($values.YMAX - $values.YMIN) -gt 10) }
}

# the Windows key codes for a hotkey written as in the settings file, modifiers first
function Get-KeyCodes($hotkey) {
    $named = @{ ctrl = 0x11; control = 0x11; alt = 0x12; shift = 0x10; win = 0x5B; space = 0x20; enter = 0x0D
        tab = 0x09; escape = 0x1B; esc = 0x1B; insert = 0x2D; delete = 0x2E; home = 0x24; end = 0x23
        pageup = 0x21; pagedown = 0x22; up = 0x26; down = 0x28; left = 0x25; right = 0x27; printscreen = 0x2C }
    $modifiers = @()
    $keys = @()
    foreach ($word in $hotkey.ToLower().Split("+").Trim()) {
        if ($word -in "ctrl", "control", "alt", "shift", "win") { $modifiers += $named[$word] }
        elseif ($named.ContainsKey($word)) { $keys += $named[$word] }
        elseif ($word -match "^f(\d{1,2})$") { $keys += 0x6F + [int]$Matches[1] }
        elseif ($word -match "^[a-z0-9]$") { $keys += [int][char]$word.ToUpper() }
        else { throw "unknown key '$word' in the hotkey" }
    }
    return $modifiers + $keys
}

# presses the keys together and lets them go again, as real keyboard input
function Send-Keys($codes) {
    if (-not ("Keyboard" -as [type])) {
        Add-Type -TypeDefinition 'public static class Keyboard {
            [System.Runtime.InteropServices.DllImport("user32.dll")]
            public static extern void keybd_event(byte key, byte scan, uint flags, System.UIntPtr extra);
        }'
    }
    try {
        foreach ($code in $codes) { [Keyboard]::keybd_event($code, 0, 0, [UIntPtr]::Zero) }
        Start-Sleep -Milliseconds 100
    }
    finally {
        # released even after an error, or a modifier would stay held down
        for ($i = $codes.Count - 1; $i -ge 0; $i--) { [Keyboard]::keybd_event($codes[$i], 0, 2, [UIntPtr]::Zero) }
    }
}

# the launcher relies on this exit code to not keep restarting an engine with a typo in its
# settings. the real settings file is set aside while a broken one takes its place
function Test-UnusableSettings {
    $settings = "$env:LOCALAPPDATA\Sentiment\engine-config$suffix.json"
    $kept = "$settings.kept-by-check"
    if (Test-Path $kept) { throw "$kept is left from an earlier run: restore your settings from it" }
    $existed = Test-Path $settings
    $out = New-TemporaryFile
    $err = New-TemporaryFile
    $moved = $false
    try {
        # absent on a PC where Sentiment never ran
        New-Item -ItemType Directory -Force (Split-Path $settings) | Out-Null
        if ($existed) {
            Move-Item $settings $kept
            $moved = $true
        }
        Set-Content $settings "{ not json" -Encoding ascii
        $engine = Start-Process (Join-Path $bin "sentiment-engine.exe") -PassThru -NoNewWindow -RedirectStandardOutput $out -RedirectStandardError $err
        # PowerShell 5.1 only keeps the exit code if the handle was asked for
        $null = $engine.Handle
        $ended = $engine.WaitForExit(20000)
        if (-not $ended) { $engine.Kill(); $engine.WaitForExit() }
        Assert-That "an engine with broken settings ends with code 4" ($ended -and $engine.ExitCode -eq 4)
    }
    finally {
        # the broken file is only removed once the real one is safely aside, or never existed
        if ($moved) { Move-Item $kept $settings -Force }
        elseif (-not $existed) { Remove-Item $settings -ErrorAction SilentlyContinue }
        Remove-Item $out, $err -ErrorAction SilentlyContinue
    }
}

# a refused second copy must not make a log, or repeated ones would push the real logs out
function Test-SecondCopy($name) {
    $logs = "$env:LOCALAPPDATA\Sentiment\logs"
    $before = @(Get-ChildItem $logs -Filter "$name$suffix-2*.log" | ForEach-Object Name) -join ","
    $second = Start-Process (Join-Path $bin "sentiment-$name.exe") -PassThru -WindowStyle Hidden
    # asked for now, or PowerShell 5.1 loses the exit code
    $null = $second.Handle
    if (-not $second.WaitForExit(20000)) { $second.Kill(); $second.WaitForExit() }
    $after = @(Get-ChildItem $logs -Filter "$name$suffix-2*.log" | ForEach-Object Name) -join ","
    Assert-That "a second $name is refused with code 3" ($second.ExitCode -eq 3)
    Assert-That "and leaves the $name logs alone" ($before -eq $after)
}

if (Get-Process sentiment-engine, sentiment-overlay, sentiment-launcher -ErrorAction SilentlyContinue) {
    Write-Host "Sentiment is already running; close it first"
    exit 2
}

try {
    # from another folder, as a login entry starts it
    Set-Location $env:TEMP
    Test-UnusableSettings
    Start-Process $launcher
    Assert-That "the launcher starts an armed engine" (Wait-Until { Test-Armed })
    Assert-That "and the overlay" (Wait-Until { Get-Id "overlay" })

    # a second dev engine takes the place of the first instead of being refused
    $refused = if ($Config -eq "Debug") { "launcher", "overlay" } else { "engine", "launcher", "overlay" }
    foreach ($name in $refused) { Test-SecondCopy $name }

    Start-Sleep 3
    # clip.saving, then how the save ended
    $saved = @(Get-Events { & $ctl save } 2)
    $clip = $saved[1].params.path
    Assert-That "saving writes a clip" ($saved[0].method -eq "clip.saving" -and $saved[1].method -eq "clip.saved" -and
        (Test-Path -LiteralPath $clip))
    if ($saved[1].method -eq "clip.saved") {
        # the first frame is only reported: the last one says whether capture works
        if (Get-Command ffmpeg -ErrorAction SilentlyContinue) {
            Test-Picture "the clip's start" $clip @() -ReportOnly
        }
        Test-Picture "the clip's end" $clip @("-sseof", "-0.5")
        Remove-Item -LiteralPath $clip
    }

    if ($PressKeys) {
        $settings = Get-Content "$env:LOCALAPPDATA\Sentiment\engine-config$suffix.json" -Raw | ConvertFrom-Json
        $hotkey = if ($settings.save_clip_hotkey) { $settings.save_clip_hotkey } else { "ctrl+alt+f10" }
        $codes = Get-KeyCodes $hotkey
        # kept as a list: PowerShell 5.1 gives a single event back as one object with no Count
        $pressed = @(Get-Events { Send-Keys $codes } 2)
        $saved = $pressed.Count -gt 1 -and $pressed[1].method -eq "clip.saved"
        Assert-That "pressing $hotkey saves a clip" $saved
        if ($saved) { Remove-Item -LiteralPath $pressed[1].params.path }
    } else {
        Write-Host "skip  the clip hotkey: run with -PressKeys"
    }

    $started = & $ctl start-recording | ConvertFrom-Json
    Start-Sleep 3
    $stopped = @(Get-Events { & $ctl stop-recording } 1)
    Assert-That "a recording starts and stops as asked" (
        $stopped[0].method -eq "recording.stopped" -and $stopped[0].params.reason -eq "requested" -and
        (Test-Path -LiteralPath $started.path))
    if ($started.path -and (Test-Path -LiteralPath $started.path)) { Remove-Item -LiteralPath $started.path }

    $engine = Get-Id "engine"
    if ($engine) { Stop-Process -Id $engine -Force }
    Assert-That "a crashed engine is restarted" (Wait-Until { $engine -and (Get-Id "engine") -and (Get-Id "engine") -ne $engine -and (Test-Armed) })

    $engine = Get-Id "engine"
    Stop-Process -Name sentiment-launcher -Force
    Assert-That "the overlay ends with a crashed launcher" (Wait-Until { -not (Get-Id "overlay") })
    Wait-Until { -not (Get-Id "launcher") } | Out-Null
    Assert-That "the engine keeps running" ($engine -and (Get-Id "engine") -eq $engine)

    Start-Process $launcher
    Assert-That "a new launcher starts the overlay again" (Wait-Until { Get-Id "overlay" })
    Start-Sleep 3
    Assert-That "and takes over the same engine" ($engine -and @(Get-Process sentiment-engine -ErrorAction SilentlyContinue).Count -eq 1 -and (Get-Id "engine") -eq $engine)

    & $launcher --quit
    Assert-That "quitting ends all three" (Wait-Until { -not (Get-Process sentiment-engine, sentiment-overlay, sentiment-launcher -ErrorAction SilentlyContinue) } 40)
    Assert-That "and removes the discovery file" (-not (Test-Path $discovery))
}
catch {
    # without this an error skips the remaining checks and the run still counts as passed
    Assert-That "the check ran to the end ($_)" $false
}
finally {
    if (Get-Process sentiment-launcher -ErrorAction SilentlyContinue) { & $launcher --quit; Wait-Until { -not (Get-Process sentiment-engine, sentiment-launcher -ErrorAction SilentlyContinue) } 40 | Out-Null }
}

if ($script:failed) { Write-Host "$($script:failed) check(s) failed"; exit 1 }
Write-Host "all checks passed"
