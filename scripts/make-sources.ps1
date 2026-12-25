# SPDX-License-Identifier: GPL-2.0-or-later

# makes the sources archive that goes with a release: the complete corresponding source of what the
# package ships, so anyone can get it from the same place as the program. it holds Sentiment at the
# given tag, OBS Studio at the commit libobs is built from, the obs-deps scripts and patches, and
# the source of every library in packaging\sources.csv at the exact version used. it needs git and
# a network, and takes a few minutes. see docs\development\packaging.md
param(
    # the Sentiment tag the package was built from, e.g. v0.3.0
    [Parameter(Mandatory)][string]$Tag,
    # where the zip goes (default: build\package)
    [string]$Output
)

$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
if (-not $Output) { $Output = Join-Path $repo 'build\package' }
# short, because OBS's submodules nest deeply and Windows paths are limited
$work = Join-Path $env:TEMP 'ss'
$name = "sentiment-$($Tag.TrimStart('v'))-sources"
$stage = Join-Path $work $name
# Windows's own tar; a GNU tar found first (Git for Windows) reads C: as a computer name
$windowsTar = Join-Path $env:windir 'System32\tar.exe'

# runs a native command and stops the script if it fails
function Invoke-Checked {
    param([string]$Exe, [string[]]$Arguments)
    & $Exe @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$Exe $($Arguments -join ' ') failed with exit code $LASTEXITCODE" }
}

# runs git and says whether it worked; what it prints on the way to a failure doesn't stop the script
function Test-Git {
    param([string[]]$Arguments)
    $ErrorActionPreference = 'Continue'
    & git @Arguments 2>$null
    $LASTEXITCODE -eq 0
}

# fetches from a repository; a server that is briefly down is asked again
function Invoke-Fetch {
    param([string[]]$Arguments)
    foreach ($wait in 5, 20, 60) {
        if (Test-Git $Arguments) { return }
        Start-Sleep -Seconds $wait
    }
    Invoke-Checked git $Arguments
}

# a folder of a repository at one commit or tag, without its history
function Save-Checkout {
    param([string]$Uri, [string]$Ref, [string]$To, [switch]$Submodules)
    New-Item -ItemType Directory -Force $To | Out-Null
    Invoke-Checked git @('init', '-q', $To)
    Invoke-Checked git @('-C', $To, 'config', 'core.longpaths', 'true')
    # a server that won't give out a commit by its hash is cloned whole instead
    if (Test-Git @('-C', $To, 'fetch', '-q', '--depth', '1', $Uri, $Ref)) {
        Invoke-Checked git @('-C', $To, 'checkout', '-q', 'FETCH_HEAD')
    } else {
        Invoke-Fetch @('-C', $To, 'fetch', '-q', $Uri)
        Invoke-Checked git @('-C', $To, 'checkout', '-q', $Ref)
    }
    if ($Submodules) { Invoke-Checked git @('-c', 'core.longpaths=true', '-C', $To, 'submodule', 'update', '-q', '--init', '--recursive', '--depth', '1') }
    # the history isn't source, and is large
    Get-ChildItem $To -Recurse -Force -Filter '.git*' | Where-Object { $_.Name -in '.git' } |
        Remove-Item -Recurse -Force
}

if (Test-Path $work) { Remove-Item -Recurse -Force $work }
New-Item -ItemType Directory -Force $stage | Out-Null

# Sentiment itself, exactly as tagged
$sentiment = Join-Path $stage 'sentiment-engine'
New-Item -ItemType Directory -Force $sentiment | Out-Null
$tar = Join-Path $work 'sentiment.tar'
Invoke-Checked git @('-C', $repo, 'archive', '--format=tar', "--output=$tar", $Tag)
Invoke-Checked $windowsTar @('-xf', $tar, '-C', $sentiment)

$listing = New-Object System.Text.StringBuilder
[void]$listing.AppendLine("Sources of Sentiment $Tag, as the release package was built.")
[void]$listing.AppendLine('Each folder is the source of one part, at the version named here.')
[void]$listing.AppendLine('')
[void]$listing.AppendLine("sentiment-engine: https://github.com/EdisonLing/sentiment-engine, tag $Tag")

foreach ($row in Import-Csv (Join-Path $repo 'packaging\sources.csv')) {
    if ($row.name -eq 'Sentiment engine') { continue }
    $folder = Join-Path $stage (($row.name -replace '\(.*\)', '' -replace '[^A-Za-z0-9._-]+', '-').Trim('-'))
    Write-Host "fetching $($row.name) $($row.version)"
    if ($row.ref -and $row.source -like '*.git') {
        Save-Checkout -Uri $row.source -Ref $row.ref -To $folder -Submodules:($row.name -like 'OBS Studio*')
    } else {
        # a release archive, kept as it was downloaded, with its hash
        New-Item -ItemType Directory -Force $folder | Out-Null
        $file = Join-Path $folder ([System.IO.Path]::GetFileName(([uri]$row.source).LocalPath))
        Invoke-WebRequest -Uri $row.source -OutFile $file
        $hash = (Get-FileHash $file -Algorithm SHA256).Hash.ToLowerInvariant()
        [void]$listing.AppendLine("  sha256 $hash  $([System.IO.Path]::GetFileName($file))")
    }
    [void]$listing.AppendLine("$($row.name) $($row.version): $($row.source) $($row.ref)")
}

[System.IO.File]::WriteAllText((Join-Path $stage 'SOURCES.txt'), ($listing.ToString() -replace "`r`n", "`n"),
    (New-Object System.Text.UTF8Encoding($false)))

New-Item -ItemType Directory -Force $Output | Out-Null
$zip = Join-Path (Resolve-Path $Output).Path "$name.zip"
if (Test-Path $zip) { Remove-Item $zip }
Invoke-Checked $windowsTar @('-a', '-cf', $zip, '-C', $work, $name)
Remove-Item -Recurse -Force $work
'{0}  {1:N0} MB' -f $zip, ((Get-Item $zip).Length / 1MB)
