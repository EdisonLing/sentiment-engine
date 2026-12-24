# SPDX-License-Identifier: GPL-2.0-or-later

# checks an unpacked release package, so a mistake is found here and not by a user. run in x64
# Native Tools Command Prompt for VS (it needs dumpbin). see docs\development\packaging.md
#   - everything that has to be there is, and nothing that must not ship is
#   - every file belongs to a part listed in packaging\shipped-files.txt, which names its license
#   - every part in packaging\sources.csv is in THIRD-PARTY-NOTICES.txt
#   - every DLL a program needs is in the package or in Windows
#   - no program or text carries a path, user or computer name of the PC it was built on
param(
    [Parameter(Mandatory)][string]$Folder
)

$ErrorActionPreference = 'Stop'
$Folder = (Resolve-Path $Folder).Path
$repo = Join-Path $PSScriptRoot '..'
$problems = New-Object System.Collections.Generic.List[string]

# records a failed check
function Fail([string]$message) { $problems.Add($message) }

$files = Get-ChildItem $Folder -Recurse -File
$relative = @{}
foreach ($file in $files) { $relative[$file.FullName.Substring($Folder.Length + 1).Replace('\', '/')] = $file }

# --- what must be there
$required = @(
    'LICENSE', 'README.txt', 'SOURCE.txt', 'THIRD-PARTY-NOTICES.txt',
    'licenses/GPL-2.0.txt', 'licenses/GPL-3.0.txt', 'licenses/LGPL-2.1.txt', 'licenses/LGPL-3.0.txt',
    'licenses/obs-deps/FFmpeg/COPYING.GPLv2', 'licenses/obs-deps/x264/COPYING', 'licenses/obs-studio/COPYING',
    # its .LIB is easily taken for a library and left out of git
    'licenses/obs-studio/w32-pthreads/COPYING.LIB',
    'bin/64bit/sentiment-launcher.exe', 'bin/64bit/sentiment-engine.exe', 'bin/64bit/sentiment-overlay.exe',
    'bin/64bit/sentiment-ctl.exe', 'bin/64bit/obs.dll', 'bin/64bit/obs-ffmpeg-mux.exe',
    # libobs starts these to ask the hardware encoders what they can do
    'bin/64bit/obs-amf-test.exe', 'bin/64bit/obs-nvenc-test.exe', 'bin/64bit/obs-qsv-test.exe',
    'bin/64bit/avcodec-62.dll', 'bin/64bit/libx264-164.dll',
    # the Visual C++ runtime, so a PC without Microsoft's redistributable can start them
    'bin/64bit/vcruntime140.dll', 'bin/64bit/vcruntime140_1.dll', 'bin/64bit/msvcp140.dll',
    'bin/64bit/msvcp140_atomic_wait.dll'
)
foreach ($name in $required) { if (-not $relative.ContainsKey($name)) { Fail "missing: $name" } }
foreach ($folderName in 'data/libobs', 'core/obs-x264', 'core/win-capture', 'core/win-wasapi') {
    if (-not ($relative.Keys | Where-Object { $_.StartsWith("$folderName/") })) { Fail "missing folder: $folderName" }
}

# --- what must not ship
foreach ($name in $relative.Keys) {
    $leaf = $name.Split('/')[-1].ToLowerInvariant()
    if ($leaf -match '\.(pdb|obj|lib|ilk|exp)$' -and -not $name.StartsWith('licenses/')) { Fail "debug or build file: $name" }
    if ($leaf -match '-tests\.exe$|^gtest|^gmock') { Fail "test file: $name" }
    # the debug runtime may not be redistributed, and is for developers
    if ($leaf -match '140d\.dll$|^ucrtbased\.dll$|^vcruntime140_1d\.dll$') { Fail "debug runtime: $name" }
}

# --- every file belongs to a listed part
$parts = @()
foreach ($line in Get-Content (Join-Path $repo 'packaging\shipped-files.txt')) {
    if ($line.Trim() -eq '' -or $line.StartsWith('#')) { continue }
    $pattern, $component = $line.Split('|') | ForEach-Object { $_.Trim() }
    $parts += [pscustomobject]@{ Pattern = $pattern; Component = $component; Used = $false }
}
foreach ($name in $relative.Keys) {
    $match = $parts | Where-Object { $name -like $_.Pattern } | Select-Object -First 1
    if ($match) { $match.Used = $true } else { Fail "not in packaging\shipped-files.txt: $name" }
}
foreach ($part in $parts) { if (-not $part.Used) { Fail "listed but not in the package: $($part.Pattern)" } }

# --- every part of the sources list is named in the notices
$notices = Get-Content (Join-Path $Folder 'THIRD-PARTY-NOTICES.txt') -Raw
foreach ($row in Import-Csv (Join-Path $repo 'packaging\sources.csv')) {
    if ($row.name -ne 'Sentiment engine' -and -not $notices.Contains($row.name)) { Fail "not in the notices: $($row.name)" }
}

# --- every DLL needed is there
if (-not (Get-Command dumpbin -ErrorAction SilentlyContinue)) { throw 'dumpbin not found: run this in x64 Native Tools Command Prompt for VS' }
$present = @{}
foreach ($name in $relative.Keys) { $present[$name.Split('/')[-1].ToLowerInvariant()] = $true }
$system = Join-Path $env:windir 'System32'
# OBS's own tools plugin needs Qt, which isn't shipped: libobs logs that it didn't load it and goes on
$knownMissing = @{ 'core/frontend-tools/frontend-tools.dll' = @('qt6core.dll', 'qt6gui.dll', 'qt6widgets.dll') }
foreach ($name in ($relative.Keys | Where-Object { $_ -match '\.(exe|dll)$' })) {
    foreach ($line in (dumpbin /dependents $relative[$name].FullName)) {
        if ($line -notmatch '^\s+(\S+\.dll)\s*$') { continue }
        $needed = $Matches[1].ToLowerInvariant()
        if (($knownMissing[$name] -contains $needed) -or $present.ContainsKey($needed) -or $needed -like 'api-ms-win-*' -or $needed -like 'ext-ms-win-*' -or
            (Test-Path (Join-Path $system $needed))) { continue }
        Fail "$name needs $needed, which is neither in the package nor in Windows"
    }
}

# --- nothing of this PC in it. text is searched as it is, programs also as UTF-16
# the user name is looked for in programs only: the project page's address, in the text files, may be it
# the folder this repository is in (and the one above it) is looked for as it is on this PC
$folderAbove = Split-Path (Resolve-Path $repo).Path -Parent
$private = @($folderAbove, '\Users\', $env:COMPUTERNAME) | Where-Object { $_ -and $_.Length -gt 3 }
$binary = @('Edison', $env:USERNAME) + $private
foreach ($name in $relative.Keys) {
    $bytes = [System.IO.File]::ReadAllBytes($relative[$name].FullName)
    $ascii = [System.Text.Encoding]::GetEncoding(28591).GetString($bytes)
    $isProgram = $name -match '\.(exe|dll)$'
    $isText = $name -match '\.(txt|csv|md|json|ini|effect|hlsl|data|html|lua|py)$' -or -not ($name -match '\.')
    if (-not ($isProgram -or $isText)) { continue }
    $wide = if ($isProgram) { [System.Text.Encoding]::Unicode.GetString($bytes) } else { '' }
    foreach ($needle in $(if ($isProgram) { $binary } else { $private })) {
        if ($ascii.IndexOf($needle, [StringComparison]::OrdinalIgnoreCase) -ge 0 -or
            ($wide -and $wide.IndexOf($needle, [StringComparison]::OrdinalIgnoreCase) -ge 0)) {
            Fail "$name contains '$needle'"
        }
    }
}

if ($problems.Count -gt 0) {
    $problems | Sort-Object | ForEach-Object { Write-Host "FAIL: $_" }
    Write-Host "$($problems.Count) problem(s) in $Folder"
    exit 1
}
Write-Host "package ok: $($relative.Count) files in $Folder"
