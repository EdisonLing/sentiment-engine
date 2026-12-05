# SPDX-License-Identifier: GPL-2.0-or-later

# builds the pinned libobs (no OBS UI) and installs it, with the DLLs it needs, into
# <SourceDir>\install_sentiment; point SENTIMENT_LIBOBS_DIR there. run in x64 Native Tools
# Command Prompt for VS. see BUILDING.md
param(
    # obs-studio checkout; cloned at the pinned tag if missing
    [string]$SourceDir = 'C:\dev\obs-studio'
)

$ErrorActionPreference = 'Stop'

# the OBS release the engine is built and tested against; bumping it is a reviewed change here
$Tag = '33.0.3'
$Commit = 'f2aa9ce69caa7239ef26660b5889de4f53d9880e'
$Config = 'RelWithDebInfo'
$Preset = 'sentiment-x64'

# runs a native command and stops the script if it fails
function Invoke-Checked {
    param([string]$Exe, [string[]]$Arguments)
    & $Exe @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "$Exe $($Arguments -join ' ') failed with exit code $LASTEXITCODE"
    }
}

foreach ($tool in 'git', 'cmake', 'dumpbin') {
    if (-not (Get-Command $tool -ErrorAction SilentlyContinue)) {
        throw "$tool not found: run this from x64 Native Tools Command Prompt for VS"
    }
}

if (-not (Test-Path $SourceDir)) {
    Invoke-Checked git @('clone', '--depth', '1', '--branch', $Tag, '--recurse-submodules',
        '--shallow-submodules', 'https://github.com/obsproject/obs-studio.git', $SourceDir)
}
$head = (& git -C $SourceDir rev-parse HEAD).Trim()
if ($head -ne $Commit) {
    throw "$SourceDir is at $head, expected $Tag ($Commit): check out $Tag or use a fresh folder"
}

# OBS's presets bring the build settings and download its prebuilt dependencies (obs-deps);
# ours turns off the UI and every plugin the engine doesn't use. obs.dll stops loading plugins
# at the first one in its built-in list that is missing, so plugins are trimmed here, never by
# deleting their folders after install
$userPresets = @'
{
  "version": 8,
  "configurePresets": [
    {
      "name": "sentiment-x64",
      "displayName": "libobs for sentiment-engine (no UI)",
      "inherits": ["windows-x64"],
      "binaryDir": "${sourceDir}/build_sentiment",
      "toolset": "v145",
      "cacheVariables": {
        "ENABLE_FRONTEND": false,
        "ENABLE_BROWSER": false,
        "ENABLE_SCRIPTING": false,
        "ENABLE_WEBSOCKET": false,
        "ENABLE_AJA": false,
        "ENABLE_VST": false,
        "ENABLE_DECKLINK": false,
        "ENABLE_VIRTUALCAM": false,
        "ENABLE_VLC": false,
        "ENABLE_WEBRTC": false
      }
    }
  ]
}
'@
[System.IO.File]::WriteAllText((Join-Path $SourceDir 'CMakeUserPresets.json'), $userPresets)

$buildDir = Join-Path $SourceDir 'build_sentiment'
$installDir = Join-Path $SourceDir 'install_sentiment'

Invoke-Checked cmake @('-S', $SourceDir, '--preset', $Preset)
Invoke-Checked cmake @('--build', $buildDir, '--config', $Config)

# a fresh install, so plugins trimmed since the last build don't linger
if (Test-Path $installDir) {
    Remove-Item -Recurse -Force $installDir
}
Invoke-Checked cmake @('--install', $buildDir, '--config', $Config, '--prefix', $installDir)
Invoke-Checked cmake @('--install', $buildDir, '--config', $Config, '--prefix', $installDir,
    '--component', 'Development')

# obs-deps' version comes from OBS's own presets at the pinned tag
$presets = Get-Content -Raw (Join-Path $SourceDir 'CMakePresets.json') | ConvertFrom-Json
$dependencies = $presets.configurePresets | Where-Object { $_.name -eq 'dependencies' }
$depsVersion = $dependencies.vendor.'obsproject.com/obs-studio'.dependencies.prebuilt.version
$depsBin = Join-Path $SourceDir ".deps\obs-deps-$depsVersion-x64\bin"
if (-not (Test-Path $depsBin)) {
    throw "obs-deps $depsVersion not found at $depsBin"
}

# copies only the obs-deps DLLs the installed binaries load, following DLLs that load others
$binDir = Join-Path $installDir 'bin\64bit'
$pending = [System.Collections.Generic.Queue[string]]::new()
Get-ChildItem $binDir, (Join-Path $installDir 'core') -Recurse -Include *.dll, *.exe |
    ForEach-Object { $pending.Enqueue($_.FullName) }
$copied = @{}
while ($pending.Count -gt 0) {
    $binary = $pending.Dequeue()
    $dependents = & dumpbin /nologo /dependents $binary
    if ($LASTEXITCODE -ne 0) {
        throw "dumpbin failed on $binary"
    }
    foreach ($line in $dependents) {
        if ($line -match '^\s+(\S+\.dll)\s*$') {
            $name = $Matches[1]
            $source = Join-Path $depsBin $name
            if (-not $copied.ContainsKey($name) -and (Test-Path $source)) {
                $copied[$name] = $true
                Copy-Item $source $binDir
                $pending.Enqueue((Join-Path $binDir $name))
            }
        }
    }
}

# libobs's CMake package needs SIMDe's headers (MIT), which only obs-deps has
Copy-Item -Recurse -Force (Join-Path $SourceDir ".deps\obs-deps-$depsVersion-x64\include\simde") (Join-Path $installDir 'include')

# the engine links FFmpeg's libavformat, libavcodec and libavutil (GPL-3.0-or-later, the build libobs
# uses) to take the audio out of a file: their headers and import libraries, next to libobs's
$depsRoot = Join-Path $SourceDir ".deps\obs-deps-$depsVersion-x64"
foreach ($library in 'libavformat', 'libavcodec', 'libavutil') {
    Copy-Item -Recurse -Force (Join-Path $depsRoot "include\$library") (Join-Path $installDir 'include')
}
foreach ($library in 'avformat', 'avcodec', 'avutil') {
    Copy-Item -Force (Join-Path $depsRoot "lib\$library.lib") (Join-Path $installDir 'lib')
}

Write-Host "copied from obs-deps: $(($copied.Keys | Sort-Object) -join ', '), SIMDe and FFmpeg headers"
Write-Host "libobs $Tag installed to $installDir"
Write-Host "set SENTIMENT_LIBOBS_DIR to that folder (once): setx SENTIMENT_LIBOBS_DIR `"$installDir`""
