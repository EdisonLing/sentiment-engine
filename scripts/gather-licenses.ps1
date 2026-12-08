# SPDX-License-Identifier: GPL-2.0-or-later

# copies the license texts of everything the release package ships into packaging\licenses, from
# the OBS and obs-deps checkouts that libobs was built from and from vcpkg. run it again, and
# review the diff, whenever OBS, obs-deps or a vcpkg library changes. see
# docs\development\packaging.md
param(
    [string]$ObsSource = 'C:\dev\obs-studio',
    [string]$ObsDeps = 'C:\dev\obs-studio\.deps\obs-deps-2026-10-23-x64',
    [string]$VcpkgShare = (Join-Path $PSScriptRoot '..\build\vcpkg_installed\x64-windows\share')
)

$ErrorActionPreference = 'Stop'
$out = Join-Path $PSScriptRoot '..\packaging\licenses'

# copies the files of one folder under a name in the package's licenses folder
function Copy-Licenses {
    param([string]$From, [string]$Name)
    if (-not (Test-Path $From)) { throw "$From not found" }
    $to = Join-Path $out $Name
    New-Item -ItemType Directory -Force $to | Out-Null
    Copy-Item -Path (Join-Path $From '*') -Destination $to -Recurse -Force
}

# a single file
function Copy-LicenseFile {
    param([string]$From, [string]$Name, [string]$File)
    if (-not (Test-Path $From)) { throw "$From not found" }
    $to = Join-Path $out $Name
    New-Item -ItemType Directory -Force $to | Out-Null
    Copy-Item -Path $From -Destination (Join-Path $to $File) -Force
}

if (Test-Path $out) { Remove-Item -Recurse -Force $out }
New-Item -ItemType Directory -Force $out | Out-Null

# everything obs-deps built the libraries (FFmpeg and what is built into it, x264, curl, SRT, ...) from
Copy-Licenses (Join-Path $ObsDeps 'licenses') 'obs-deps'

# libobs and the code OBS builds into its own DLLs and plugins
Copy-LicenseFile "$ObsSource\COPYING" 'obs-studio' 'COPYING'
Copy-LicenseFile "$ObsSource\deps\blake2\LICENSE.blake2" 'obs-studio\blake2' 'LICENSE.blake2'
Copy-LicenseFile "$ObsSource\deps\json11\LICENSE.txt" 'obs-studio\json11' 'LICENSE.txt'
Copy-LicenseFile "$ObsSource\deps\libcaption\LICENSE.txt" 'obs-studio\libcaption' 'LICENSE.txt'
Copy-LicenseFile "$ObsSource\deps\libdshowcapture\src\COPYING" 'obs-studio\libdshowcapture' 'COPYING'
Copy-LicenseFile "$ObsSource\deps\libdshowcapture\src\external\capture-device-support\LICENSE" 'obs-studio\capture-device-support' 'LICENSE'
Copy-LicenseFile "$ObsSource\deps\w32-pthreads\COPYING" 'obs-studio\w32-pthreads' 'COPYING'
Copy-LicenseFile "$ObsSource\deps\w32-pthreads\COPYING.LIB" 'obs-studio\w32-pthreads' 'COPYING.LIB'
Copy-LicenseFile "$ObsSource\libobs\graphics\libnsgif\LICENSE.libnsgif" 'obs-studio\libnsgif' 'LICENSE.libnsgif'
Copy-LicenseFile "$ObsSource\shared\media-playback\LICENSE.media-playback" 'obs-studio\media-playback' 'LICENSE.media-playback'
Copy-LicenseFile "$ObsSource\plugins\obs-outputs\librtmp\COPYING" 'obs-studio\librtmp' 'COPYING'
Copy-LicenseFile "$ObsSource\plugins\obs-filters\rnnoise\COPYING" 'obs-studio\rnnoise' 'COPYING'

# Boost, which Sentiment's own programs use
foreach ($library in 'boost-json', 'boost-beast', 'boost-asio', 'boost-core') {
    Copy-LicenseFile (Join-Path $VcpkgShare "$library\copyright") "boost\$library" 'copyright'
}

# the GNU texts that apply to the package as a whole
Invoke-WebRequest 'https://www.gnu.org/licenses/gpl-3.0.txt' -OutFile (Join-Path $out 'GPL-3.0.txt')
Invoke-WebRequest 'https://www.gnu.org/licenses/gpl-2.0.txt' -OutFile (Join-Path $out 'GPL-2.0.txt')
Invoke-WebRequest 'https://www.gnu.org/licenses/lgpl-2.1.txt' -OutFile (Join-Path $out 'LGPL-2.1.txt')
Invoke-WebRequest 'https://www.gnu.org/licenses/lgpl-3.0.txt' -OutFile (Join-Path $out 'LGPL-3.0.txt')

(Get-ChildItem $out -Recurse -File).Count.ToString() + " license files in packaging\licenses"
