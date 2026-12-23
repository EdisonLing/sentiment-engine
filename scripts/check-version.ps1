# SPDX-License-Identifier: GPL-2.0-or-later

# checks that a release tag, the version in CMakeLists.txt and the changelog agree, so the zips
# can't carry another version than their release. see docs\development\packaging.md
param(
    # the tag to release, e.g. v0.3.0
    [Parameter(Mandatory)][string]$Tag
)

$ErrorActionPreference = 'Stop'
$repo = Join-Path $PSScriptRoot '..'

if ((Get-Content (Join-Path $repo 'CMakeLists.txt') -Raw) -notmatch '(?m)^\s+VERSION (\d+\.\d+\.\d+)\s*$') {
    throw 'no version found in CMakeLists.txt'
}
$version = $Matches[1]
if ($Tag -cne "v$version") {
    throw "the tag is $Tag, but CMakeLists.txt says $version"
}
if ((Get-Content (Join-Path $repo 'CHANGELOG.md') -Raw) -notmatch "(?m)^## $([regex]::Escape($version)) - \d{4}-\d{2}-\d{2}\s*$") {
    throw "CHANGELOG.md has no dated section for $version"
}
Write-Host "version ok: $version"
