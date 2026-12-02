# SPDX-License-Identifier: GPL-2.0-or-later

# guards against: the engine losing its DPI-awareness manifest, which turns every clip black, since
# Windows refuses screen duplication to a process that isn't DPI aware. the test run is
# ctest -> cmake -P with -DENGINE_EXE=<path>; the embedded manifest is plain text in the exe
file(READ "${ENGINE_EXE}" exe_hex HEX)
string(HEX "PerMonitorV2" wanted)
string(FIND "${exe_hex}" "${wanted}" found)
if(found EQUAL -1)
    message(FATAL_ERROR "${ENGINE_EXE} has no PerMonitorV2 DPI awareness in its manifest")
endif()
