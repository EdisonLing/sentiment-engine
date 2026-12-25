# SPDX-License-Identifier: GPL-2.0-or-later

# fails when a file in src/ includes a header from a layer its own layer may not depend on, so a
# layer can't quietly start using one above it. run by ctest as LayerIncludes:
#   cmake -DSOURCE_DIR=<repo>/src -P check_layer_includes.cmake
cmake_minimum_required(VERSION 3.28)

if(NOT IS_DIRECTORY "${SOURCE_DIR}")
    message(FATAL_ERROR "SOURCE_DIR must be the repo's src folder, got '${SOURCE_DIR}'")
endif()

# layers each layer may include from, itself included; mirrors the library links in
# CMakeLists.txt. a new folder in src/ fails until it gets a rule here
set(layers core platform ipc ctl obs config app overlay launcher)
set(allowed_core core)
set(allowed_platform platform)
set(allowed_ipc ipc platform core)
set(allowed_ctl ctl ipc platform)
set(allowed_obs obs core platform)
set(allowed_config config obs core platform)
set(allowed_app app config core)
set(allowed_overlay overlay ipc platform core)
set(allowed_launcher launcher ipc platform core)

file(GLOB_RECURSE files RELATIVE "${SOURCE_DIR}"
    "${SOURCE_DIR}/*.cpp" "${SOURCE_DIR}/*.hpp" "${SOURCE_DIR}/*.h"
)

set(violations "")
foreach(file IN LISTS files)
    # files at the top of src/ (main.cpp) wire every layer together, so they may include any
    if(NOT file MATCHES "^([^/]+)/")
        continue()
    endif()
    set(layer "${CMAKE_MATCH_1}")
    if(NOT layer IN_LIST layers)
        list(APPEND violations "${file}: folder '${layer}' has no layer rule")
        continue()
    endif()

    file(STRINGS "${SOURCE_DIR}/${file}" includes REGEX "^[ \t]*#[ \t]*include")
    foreach(line IN LISTS includes)
        # a relative path could reach any layer without naming it
        if(line MATCHES "\\.\\./")
            list(APPEND violations "${file}: relative include: ${line}")
        # quoted or angled, so <ipc/server.hpp> can't slip past; other folders (boost/) are external
        elseif(line MATCHES "include[ \t]*[\"<]([^/\">]+)/")
            set(target "${CMAKE_MATCH_1}")
            if(target IN_LIST layers AND NOT target IN_LIST allowed_${layer})
                list(APPEND violations "${file}: ${layer} may not include ${target}: ${line}")
            endif()
        endif()
    endforeach()
endforeach()

if(violations)
    list(JOIN violations "\n" report)
    message(FATAL_ERROR "layer include rules broken:\n${report}")
endif()

list(LENGTH files count)
message(STATUS "layer includes ok (${count} files)")
