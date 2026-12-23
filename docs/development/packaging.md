# packaging
how the release zip is made and kept honest. for the build itself see [BUILDING.md](../../BUILDING.md)

## what a release is
three files on the GitHub release:
- `sentiment-<version>-windows-x64.zip`: what users download. unzip and run `bin\64bit\sentiment-launcher.exe`; nothing else to install
- `sentiment-<version>-windows-x64-symbols.zip`: the `.pdb` files, for reading a crash report. never in the user zip
- `sentiment-<version>-sources.zip`: the complete corresponding source of everything in the first (see [licenses](#licenses-and-source))

## making the package
in x64 Native Tools Command Prompt for VS:
```
powershell -ExecutionPolicy Bypass -File scripts\make-package.ps1
```
it configures, builds Release, makes the zip with CPack from the install rules in `packaging\packaging.cmake`, unpacks it into a folder with a space in its name (as a user's might be) and runs `scripts\check-package.ps1` on it. the files end up in `build\package`. a failed check stops it

the zip comes from `install()` rules and not from copying the build folder, because `build\rundir\Release` holds test programs and `.pdb` files, and helper programs that look like tests but are needed: libobs starts `obs-amf-test.exe`, `obs-nvenc-test.exe` and `obs-qsv-test.exe` to ask the hardware encoders what they can do, and `obs-ffmpeg-mux.exe` to write recordings. the same rules can later feed an installer (CPack has installer generators), so the zip isn't a dead end

## what the check guards
`scripts\check-package.ps1` fails when:
- a required file is missing, including the license texts and the Visual C++ runtime
- a `.pdb`, a test program, a debug runtime DLL or a build leftover is in
- a file isn't named by a line in `packaging\shipped-files.txt`, or a line there matches nothing. that is how a new library can't ship unnoticed
- a part in `packaging\sources.csv` isn't in `THIRD-PARTY-NOTICES.txt`
- a program or DLL needs a DLL that is neither in the package nor in Windows. one is allowed: OBS's tools plugin needs Qt, libobs logs that it didn't load it and goes on
- a program contains the project folder's name, `\Users\`, this PC's name or the user name. the build removes these on purpose: `/d1trimfile` for the paths of source files and `/PDBALTPATH` for the `.pdb`, both in the root `CMakeLists.txt`. Boost.JSON is compiled into our programs (`src/platform/boost_json_source.cpp`) because the DLL vcpkg builds can't be trimmed

## the Visual C++ runtime
every program, and `obs.dll`, needs `msvcp140.dll` and `vcruntime140.dll`. the package carries them (CMake's `InstallRequiredSystemLibraries`), so it starts on a PC that never installed Microsoft's redistributable. the debug versions are never shipped

## licenses and source
the package is GPL-3.0-or-later as a whole, because the FFmpeg in libobs's runtime is built with `--enable-gpl --enable-version3 --enable-libx264`; Sentiment's own code is GPL-2.0-or-later. this is standard practice for a GPL project, not legal advice

- `packaging\licenses` holds the license texts of everything shipped. `scripts\gather-licenses.ps1` fills it from the OBS and obs-deps checkouts and vcpkg. run it, and review the diff, whenever OBS, obs-deps or a library changes
- `packaging\sources.csv` lists each library with its version, license and the exact commit or archive its source is from, taken from obs-deps's scripts. `scripts\make-notices.ps1` writes `THIRD-PARTY-NOTICES.txt` from it
- `scripts\make-sources.ps1 -Tag v0.3.0` makes the sources zip: the Sentiment tag, OBS Studio at its commit, obs-deps's scripts and patches, and each library at its commit. it is attached to the release, so the source is where the program is and can't disappear with a link
- `packaging\SOURCE.txt` in the package says where all of this is

## to release
1. set the version, update the changelog and README, commit, tag (see AGENTS.md)
2. push the tag. GitHub checks that it matches the version in `CMakeLists.txt` and the changelog, runs the tests, makes and checks the three zips and puts them on a draft release ([ci.md](ci.md#a-version-tag)). to make them on a PC instead, run `scripts\make-package.ps1`, then `scripts\make-sources.ps1 -Tag vX.Y.Z`
3. try the draft's zip as a user would: on a PC or in Windows Sandbox that has none of the build tools, unzip it into a folder with a space in its name, run the launcher, and check that clipping works
4. write the release notes on the draft and publish it

## not done yet
- signing the programs: the zip shows a Windows SmartScreen warning until they are signed
- an installer
