# SPDX-License-Identifier: GPL-2.0-or-later

# writes packaging\THIRD-PARTY-NOTICES.txt from packaging\sources.csv, so the list of what is in
# the package and the list of what the source archive holds are one list. see
# docs\development\packaging.md
$ErrorActionPreference = 'Stop'
$root = Join-Path $PSScriptRoot '..'
$rows = Import-Csv (Join-Path $root 'packaging\sources.csv')

$text = New-Object System.Text.StringBuilder
[void]$text.AppendLine('Third-party software in this package')
[void]$text.AppendLine('====================================')
[void]$text.AppendLine('')
[void]$text.AppendLine('Sentiment itself is GPL-2.0-or-later (see LICENSE). The package as a whole is')
[void]$text.AppendLine('GPL-3.0-or-later, because the FFmpeg that is built into it is (its configuration:')
[void]$text.AppendLine('--enable-gpl --enable-version3 --enable-libx264). The texts are in the licenses')
[void]$text.AppendLine('folder: GPL-2.0.txt, GPL-3.0.txt, LGPL-2.1.txt and LGPL-3.0.txt, and the license')
[void]$text.AppendLine('files of each library under licenses\obs-deps, licenses\obs-studio and licenses\boost.')
[void]$text.AppendLine('')
[void]$text.AppendLine('Where the source of each is: SOURCE.txt, and the sources archive of the release.')
[void]$text.AppendLine('')
[void]$text.AppendLine('Libraries (built by OBS''s obs-deps, or part of OBS Studio)')
[void]$text.AppendLine('---------------------------------------------------------')
foreach ($row in $rows) {
    if ($row.name -eq 'Sentiment engine') { continue }
    $version = if ($row.version) { " $($row.version)" } else { '' }
    [void]$text.AppendLine("$($row.name)$version")
    [void]$text.AppendLine("    license: $($row.license)")
    [void]$text.AppendLine("    source:  $($row.source)")
}
[void]$text.AppendLine('')
[void]$text.AppendLine('Code built into OBS''s own programs and plugins')
[void]$text.AppendLine('---------------------------------------------')
[void]$text.AppendLine('blake2, json11, libcaption, libdshowcapture, libnsgif, media-playback, librtmp,')
[void]$text.AppendLine('rnnoise and w32-pthreads: their license files are in licenses\obs-studio. all of them')
[void]$text.AppendLine('are part of the OBS Studio source in the sources archive.')
[void]$text.AppendLine('')
[void]$text.AppendLine('Boost')
[void]$text.AppendLine('-----')
[void]$text.AppendLine('Boost 1.92 (Beast, Asio, JSON and what they use), license BSL-1.0, in licenses\boost.')
[void]$text.AppendLine('It is built into Sentiment''s programs.')
[void]$text.AppendLine('Source: https://www.boost.org, and the vcpkg port named in the Sentiment source.')
[void]$text.AppendLine('')
[void]$text.AppendLine('Microsoft Visual C++ runtime')
[void]$text.AppendLine('----------------------------')
[void]$text.AppendLine('msvcp140*.dll and vcruntime140*.dll in bin\64bit are Microsoft''s redistributable files,')
[void]$text.AppendLine('included so the programs start on a PC without them. They are not covered by the GPL;')
[void]$text.AppendLine('they are system libraries under Microsoft''s redistribution terms.')

$path = Join-Path $root 'packaging\THIRD-PARTY-NOTICES.txt'
[System.IO.File]::WriteAllText($path, ($text.ToString() -replace "`r`n", "`n"), (New-Object System.Text.UTF8Encoding($false)))
"wrote $path"
