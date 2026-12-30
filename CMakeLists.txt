# SPDX-License-Identifier: GPL-2.0-or-later

cmake_minimum_required(VERSION 3.28)

project(sentiment-engine
    VERSION 0.3.0
    LANGUAGES CXX
)

if(NOT WIN32)
    message(FATAL_ERROR "sentiment-engine currently supports Windows only")
endif()

option(SENTIMENT_BUILD_TESTS "Build the test suite" ON)
option(SENTIMENT_ASAN "Build with AddressSanitizer, to find memory errors while the tests run" OFF)
option(SENTIMENT_ANALYZE "Check our code with MSVC's /analyze and clang-tidy while building" OFF)

# what is built is shared with other people, so it carries no folder names from this PC: file
# names in assertions start below the project folder, and a program names its .pdb by file name
# alone
if(MSVC)
    file(TO_NATIVE_PATH "${PROJECT_SOURCE_DIR}/" sentiment_native_source_dir)
    add_compile_options("/d1trimfile:${sentiment_native_source_dir}")
    add_link_options("/PDBALTPATH:%_PDB%")
endif()

if(SENTIMENT_ASAN)
    # the runtime checks of a Debug build can't be combined with AddressSanitizer
    string(REPLACE "/RTC1" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
    add_compile_options(/fsanitize=address)
    # vcpkg's libraries are built without it, and the two kinds of containers can't be linked together
    add_compile_definitions(_DISABLE_STRING_ANNOTATION _DISABLE_VECTOR_ANNOTATION)
    add_link_options(/INCREMENTAL:NO)
endif()

if(SENTIMENT_ANALYZE)
    # only our own code: the headers of libraries count as external. every warning is an error,
    # so a finding fails the build
    add_compile_options(/analyze /analyze:external- /WX)
    find_program(SENTIMENT_CLANG_TIDY clang-tidy REQUIRED
        HINTS "$ENV{VCINSTALLDIR}/Tools/Llvm/x64/bin")
    set(CMAKE_CXX_CLANG_TIDY "${SENTIMENT_CLANG_TIDY}")
    # nothing here uses modules, and looking for them slows the build down
    set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
endif()

find_package(boost_beast CONFIG REQUIRED)
find_package(boost_json CONFIG REQUIRED)

# Boost.JSON is compiled into our programs (src/platform/boost_json_source.cpp), not used as the DLL
# vcpkg builds: the DLL carries the paths of the PC it was built on. what the imported target says
# about include folders and the libraries it needs is used without its DLL
get_target_property(sentiment_json_includes Boost::json INTERFACE_INCLUDE_DIRECTORIES)
get_target_property(sentiment_json_needs Boost::json INTERFACE_LINK_LIBRARIES)
add_library(sentiment-json-source STATIC src/platform/boost_json_source.cpp)
target_compile_features(sentiment-json-source PUBLIC cxx_std_20)
target_include_directories(sentiment-json-source PUBLIC ${sentiment_json_includes})
target_link_libraries(sentiment-json-source PUBLIC ${sentiment_json_needs})
# a build that is neither a DLL nor an import library
target_compile_definitions(sentiment-json-source PUBLIC BOOST_JSON_STATIC_LINK)
add_library(sentiment-json INTERFACE)
target_link_libraries(sentiment-json INTERFACE sentiment-json-source)

# libobs, built and installed by scripts/build-libobs.ps1 (see BUILDING.md); the default preset
# passes the SENTIMENT_LIBOBS_DIR environment variable on every configure
set(SENTIMENT_LIBOBS_DIR "" CACHE PATH "libobs install made by scripts/build-libobs.ps1")
if(NOT EXISTS "${SENTIMENT_LIBOBS_DIR}/cmake/libobsConfig.cmake")
    message(FATAL_ERROR
        "libobs not found at '${SENTIMENT_LIBOBS_DIR}': run scripts/build-libobs.ps1 and set "
        "SENTIMENT_LIBOBS_DIR to its install folder (see BUILDING.md)")
endif()
list(APPEND CMAKE_PREFIX_PATH "${SENTIMENT_LIBOBS_DIR}")
find_package(libobs CONFIG REQUIRED)

# libobs is built once, as RelWithDebInfo; every config of ours uses that build. it's a C API, so
# a Debug engine can use it safely
foreach(obs_target IN ITEMS OBS::libobs OBS::w32-pthreads)
    set_target_properties(${obs_target} PROPERTIES
        MAP_IMPORTED_CONFIG_DEBUG RelWithDebInfo
        MAP_IMPORTED_CONFIG_RELEASE RelWithDebInfo
        MAP_IMPORTED_CONFIG_MINSIZEREL RelWithDebInfo
    )
endforeach()

# FFmpeg's libraries from obs-deps (GPL-3.0-or-later, like the build libobs uses), copied next to
# libobs by scripts/build-libobs.ps1; the engine uses them to take the audio out of a file. their
# DLLs ship in the libobs runtime
foreach(ffmpeg_library IN ITEMS avformat avcodec avutil)
    add_library(ffmpeg::${ffmpeg_library} UNKNOWN IMPORTED)
    set_target_properties(ffmpeg::${ffmpeg_library} PROPERTIES
        IMPORTED_LOCATION "${SENTIMENT_LIBOBS_DIR}/lib/${ffmpeg_library}.lib"
        INTERFACE_INCLUDE_DIRECTORIES "${SENTIMENT_LIBOBS_DIR}/include"
    )
endforeach()

# libobs finds its data and plugins relative to the working directory (../../data, ../../core),
# so executables that load it run from bin/64bit inside a copy of its install layout. the copy is
# per build config, and only changed files are copied again
set(SENTIMENT_OBS_RUNDIR "${CMAKE_BINARY_DIR}/rundir/$<CONFIG>")
add_custom_target(sentiment-obs-runtime
    COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
        "${SENTIMENT_LIBOBS_DIR}/bin/64bit" "${SENTIMENT_OBS_RUNDIR}/bin/64bit"
    COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
        "${SENTIMENT_LIBOBS_DIR}/data" "${SENTIMENT_OBS_RUNDIR}/data"
    COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
        "${SENTIMENT_LIBOBS_DIR}/core" "${SENTIMENT_OBS_RUNDIR}/core"
    COMMENT "Copying the libobs runtime"
    VERBATIM
)

# builds target into the libobs runtime folder, next to the DLLs it loads. every program we ship
# goes there too, so they sit together as an installed copy would and can find each other
function(sentiment_use_obs_runtime target)
    set_target_properties(${target} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${SENTIMENT_OBS_RUNDIR}/bin/64bit")
    add_dependencies(${target} sentiment-obs-runtime)
endfunction()

add_library(sentiment-core INTERFACE)

target_include_directories(sentiment-core INTERFACE src)

target_compile_features(sentiment-core INTERFACE cxx_std_20)

add_library(sentiment-platform STATIC
    src/platform/audio_devices_windows.cpp
    src/platform/filesystem_windows.cpp
    src/platform/hotkey_tracker_windows.cpp
    src/platform/hotkey_windows.cpp
    src/platform/instance_lock_windows.cpp
    src/platform/named_event_windows.cpp
    src/platform/login_item_windows.cpp
    src/platform/monitors_windows.cpp
    src/platform/process_windows.cpp
    src/platform/processes_windows.cpp
    src/platform/program_log.cpp
    src/platform/program_window_windows.cpp
    src/platform/secure_random_windows.cpp
    src/platform/sound_player_windows.cpp
    src/platform/visible_app_windows.cpp
)

target_include_directories(sentiment-platform PUBLIC src)

target_compile_features(sentiment-platform PUBLIC cxx_std_20)

target_compile_definitions(sentiment-platform PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)

target_link_libraries(sentiment-platform PRIVATE advapi32 bcrypt dwmapi ole32 shell32 user32 version winmm)

add_library(sentiment-app STATIC
    src/app/clip_sound_listener.cpp
    src/app/console_listener.cpp
    src/app/settings_applier.cpp
    src/app/size_change_watch.cpp
)

target_include_directories(sentiment-app PUBLIC src)

target_compile_features(sentiment-app PUBLIC cxx_std_20)

target_link_libraries(sentiment-app PUBLIC sentiment-core sentiment-config)

add_library(sentiment-overlay-lib STATIC
    src/overlay/badge_image_windows.cpp
    src/overlay/border_animation.cpp
    src/overlay/border_window_windows.cpp
    src/overlay/overlay_options.cpp
    src/overlay/overlay_state.cpp
    src/overlay/overlay_window_windows.cpp
)

target_include_directories(sentiment-overlay-lib PUBLIC src)

target_compile_features(sentiment-overlay-lib PUBLIC cxx_std_20)

target_link_libraries(sentiment-overlay-lib PUBLIC sentiment-json sentiment-platform PRIVATE sentiment-ipc gdiplus gdi32 user32)

target_compile_definitions(sentiment-overlay-lib PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)

# the manifest makes the overlay DPI aware, so it places and sizes itself in real pixels
add_executable(sentiment-overlay
    src/overlay/main.cpp
    src/sentiment-engine.manifest
)

target_link_libraries(sentiment-overlay PRIVATE sentiment-overlay-lib sentiment-ipc sentiment-platform sentiment-json)

target_compile_definitions(sentiment-overlay PRIVATE
    WIN32_LEAN_AND_MEAN NOMINMAX $<$<CONFIG:Debug>:SENTIMENT_DEV_BUILD>)

sentiment_use_obs_runtime(sentiment-overlay)

add_library(sentiment-launcher-lib STATIC
    src/launcher/command_line_windows.cpp
    src/launcher/engine_activity.cpp
    src/launcher/engine_commands.cpp
    src/launcher/launcher_controller.cpp
    src/launcher/launcher_settings.cpp
    src/launcher/program_supervisor.cpp
    src/launcher/restart_policy.cpp
    src/launcher/tray_icon_windows.cpp
    src/launcher/windows_program.cpp
)

target_include_directories(sentiment-launcher-lib PUBLIC src)

target_compile_features(sentiment-launcher-lib PUBLIC cxx_std_20)

target_link_libraries(sentiment-launcher-lib PUBLIC sentiment-platform sentiment-json PRIVATE sentiment-ipc gdi32 shell32 user32)

target_compile_definitions(sentiment-launcher-lib PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)

# a windowed program, so no console appears at login
add_executable(sentiment-launcher WIN32
    src/launcher/main.cpp
    src/sentiment-engine.manifest
)

target_link_libraries(sentiment-launcher PRIVATE sentiment-launcher-lib sentiment-ipc sentiment-platform sentiment-json shell32)

target_compile_definitions(sentiment-launcher PRIVATE
    WIN32_LEAN_AND_MEAN NOMINMAX $<$<CONFIG:Debug>:SENTIMENT_DEV_BUILD>)

sentiment_use_obs_runtime(sentiment-launcher)

# it starts these from its own folder
add_dependencies(sentiment-launcher sentiment-overlay)

add_library(sentiment-config STATIC
    src/config/engine_config.cpp
)

target_include_directories(sentiment-config PUBLIC src)

target_compile_features(sentiment-config PUBLIC cxx_std_20)

target_link_libraries(sentiment-config PUBLIC sentiment-obs PRIVATE sentiment-json sentiment-platform)

# dev and release builds keep separate config files, like their discovery files
target_compile_definitions(sentiment-config PUBLIC $<$<CONFIG:Debug>:SENTIMENT_DEV_BUILD>)

add_library(sentiment-ipc STATIC
    src/ipc/discovery.cpp
    src/ipc/engine_client.cpp
    src/ipc/engine_follower.cpp
    src/ipc/event_publisher.cpp
    src/ipc/handshake.cpp
    src/ipc/json_rpc.cpp
    src/ipc/server.cpp
    src/ipc/translator.cpp
    src/ipc/wire_format.cpp
)

target_include_directories(sentiment-ipc PUBLIC src)

target_compile_features(sentiment-ipc PUBLIC cxx_std_20)

target_link_libraries(sentiment-ipc PUBLIC Boost::beast sentiment-json sentiment-core PRIVATE sentiment-platform)

target_compile_definitions(sentiment-ipc PUBLIC $<$<CONFIG:Debug>:SENTIMENT_DEV_BUILD>)

if(WIN32)
    target_compile_definitions(sentiment-ipc PUBLIC _WIN32_WINNT=0x0A00)
endif()

add_library(sentiment-obs STATIC
    src/obs/app_audio.cpp
    src/obs/divided_sound.cpp
    src/obs/audio_choice.cpp
    src/obs/audio_extractor.cpp
    src/obs/capture_sources.cpp
    src/obs/clip_folder.cpp
    src/obs/clip_name.cpp
    src/obs/clip_save_lifecycle.cpp
    src/obs/desktop_sound_source.cpp
    src/obs/encoder_choice.cpp
    src/obs/encoder_load.cpp
    src/obs/monitor_choice.cpp
    src/obs/monitor_size.cpp
    src/obs/encoder_set.cpp
    src/obs/file_finisher.cpp
    src/obs/event_thread.cpp
    src/obs/obs_context.cpp
    src/obs/libobs_output.cpp
    src/obs/libobs_recording_output.cpp
    src/obs/libobs_replay_output.cpp
    src/obs/obs_engine.cpp
    src/obs/mp4_duration.cpp
    src/obs/output_lifecycle.cpp
    src/obs/output_reaper.cpp
    src/obs/process_sound_capture.cpp
    src/obs/recording_path.cpp
    src/obs/sound_mixer.cpp
    src/obs/stop_reason.cpp
    src/obs/target_capture.cpp
    src/obs/target_view.cpp
)

target_include_directories(sentiment-obs PUBLIC src)

target_compile_features(sentiment-obs PUBLIC cxx_std_20)

target_link_libraries(sentiment-obs PUBLIC sentiment-core PRIVATE OBS::libobs ffmpeg::avformat ffmpeg::avcodec ffmpeg::avutil sentiment-platform avrt mmdevapi ole32)

# the manifest makes the engine DPI aware, which libobs's screen capture needs; MSVC embeds it
add_executable(sentiment-engine
    src/main.cpp
    src/sentiment-engine.manifest
)

target_link_libraries(sentiment-engine PRIVATE sentiment-app sentiment-config sentiment-control sentiment-ipc sentiment-obs sentiment-platform)

# libobs finds its data and plugins relative to the executable, so the engine runs from the libobs
# runtime folder: build/rundir/<config>/bin/64bit/sentiment-engine.exe
sentiment_use_obs_runtime(sentiment-engine)

target_compile_definitions(sentiment-engine PRIVATE SENTIMENT_VERSION="${PROJECT_VERSION}")

add_library(sentiment-control STATIC
    src/ctl/control.cpp
)

target_link_libraries(sentiment-control PUBLIC sentiment-ipc PRIVATE sentiment-platform)

add_executable(sentiment-ctl
    src/ctl/main.cpp
)

target_link_libraries(sentiment-ctl PRIVATE sentiment-control)

sentiment_use_obs_runtime(sentiment-ctl)

# a tool of this repository, which the analysis checks too
if(SENTIMENT_BUILD_TESTS OR SENTIMENT_ANALYZE)
    add_subdirectory(benchmarks)
endif()

if(SENTIMENT_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

# the release package
include(packaging/packaging.cmake)
