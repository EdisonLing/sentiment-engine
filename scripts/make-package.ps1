# SPDX-License-Identifier: GPL-2.0-or-later

# builds the release zip and checks it: a Release build, the zip from the install rules in
# packaging\packaging.cmake, then scripts\check-package.ps1 on the unpacked result, and the debug
# symbols into their own zip. run in x64 Native Tools Command Prompt for VS. the files end up in
# build\package. see docs\development\packaging.md
$ErrorActionPreference = 'Stop'
Set-Location (Join-Path $PSScriptRoot '..')

# runs a native command and stops the script if it fails
function Invoke-Checked {
    param([string]$Exe, [string[]]$Arguments)
    & $Exe @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$Exe $($Arguments -join ' ') failed with exit code $LASTEXITCODE" }
}

# a stale configuration would package the old install rules
Invoke-Checked cmake @('--preset', 'default')
Invoke-Checked cmake @('--build', '--preset', 'release')
if (Test-Path build\package) { Remove-Item -Recurse -Force build\package }
Invoke-Checked cpack @('--config', 'build\CPackConfig.cmake', '-C', 'Release')

$zip = Get-ChildItem build\package -Filter 'sentiment-*-windows-x64.zip' | Select-Object -First 1
if (-not $zip) { throw 'cpack made no zip' }

# checked as a user would get it: unpacked, in a folder with a space in its name
$check = Join-Path $env:TEMP 'sentiment package check'
if (Test-Path $check) { Remove-Item -Recurse -Force $check }
Expand-Archive $zip.FullName $check
$unpacked = (Get-ChildItem $check -Directory | Select-Object -First 1).FullName
& powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'check-package.ps1') -Folder $unpacked
if ($LASTEXITCODE -ne 0) { throw 'the package failed its check' }

# the .pdb files, for reading a crash report, never for users
$symbols = Join-Path build\package ($zip.BaseName -replace 'windows-x64$', 'windows-x64-symbols.zip')
$pdbs = Get-ChildItem build\rundir\Release\bin\64bit -Filter '*.pdb'
Compress-Archive -Path $pdbs.FullName -DestinationPath $symbols
Remove-Item -Recurse -Force $check
Get-ChildItem build\package -Filter '*.zip' | ForEach-Object { '{0}  {1:N1} MB' -f $_.FullName, ($_.Length / 1MB) }
