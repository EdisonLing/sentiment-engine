# SPDX-License-Identifier: GPL-2.0-or-later

# fails when the programs are not built into one folder, where they look for each other. run by
# ctest as ProgramFolder:
#   cmake "-DPROGRAMS=<exe>|<exe>..." -P check_program_folder.cmake
cmake_minimum_required(VERSION 3.28)

string(REPLACE "|" ";" programs "${PROGRAMS}")
set(folders "")
foreach(program IN LISTS programs)
    if(NOT EXISTS "${program}")
        message(FATAL_ERROR "not built: ${program}")
    endif()
    get_filename_component(folder "${program}" DIRECTORY)
    list(APPEND folders "${folder}")
endforeach()
list(REMOVE_DUPLICATES folders)
list(LENGTH folders count)
if(NOT count EQUAL 1)
    message(FATAL_ERROR "the programs are spread over several folders: ${folders}")
endif()
message(STATUS "all programs in ${folders}")
