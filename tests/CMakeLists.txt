# SPDX-License-Identifier: GPL-2.0-or-later

find_package(GTest CONFIG REQUIRED)

include(GoogleTest)

# the entry point every test program gets: failures are printed, never shown in a dialog
add_library(sentiment-test-main OBJECT test_main.cpp)
target_link_libraries(sentiment-test-main PUBLIC GTest::gtest)
target_compile_definitions(sentiment-test-main PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)

# one test executable per engine layer, linking only that layer and what its tests call directly;
# every test is labeled with the layer, so ctest -L <layer> runs it. options:
#   NAME        executable is sentiment-<NAME>-tests instead of sentiment-<layer>-tests, for a
#               layer split over several executables
#   LABELS      labels added to the layer's, e.g. live for tests that need real capture hardware
#   PROPERTIES  test properties as key value pairs, overriding the defaults (TIMEOUT 30)
#   OBS_RUNTIME builds into the libobs runtime folder
# tests are listed when ctest runs instead of after linking: a machine that is busy building can take
# long to start a program, and a build shouldn't depend on loading libobs
function(sentiment_add_layer_tests layer)
    cmake_parse_arguments(PARSE_ARGV 1 arg "OBS_RUNTIME" "NAME" "SOURCES;LIBRARIES;LABELS;PROPERTIES")
    if(arg_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR
            "sentiment_add_layer_tests(${layer}): unknown arguments: ${arg_UNPARSED_ARGUMENTS}")
    endif()
    if(NOT arg_NAME)
        set(arg_NAME ${layer})
    endif()
    set(target sentiment-${arg_NAME}-tests)

    add_executable(${target} ${arg_SOURCES})

    target_link_libraries(${target} PRIVATE ${arg_LIBRARIES} sentiment-test-main)

    target_compile_definitions(${target} PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)

    if(arg_OBS_RUNTIME)
        sentiment_use_obs_runtime(${target})
    endif()

    # a list inside PROPERTIES would split into separate key value pairs, so escape it
    set(labels ${layer} ${arg_LABELS})
    string(REPLACE ";" "\;" labels "${labels}")
    gtest_discover_tests(${target}
        DISCOVERY_MODE PRE_TEST
        DISCOVERY_TIMEOUT 60
        PROPERTIES TIMEOUT 30 LABELS "${labels}" ${arg_PROPERTIES}
    )
endfunction()

# a stand-in the tests start and stop in place of the real programs
add_executable(sentiment-test-program test_program.cpp)
target_link_libraries(sentiment-test-program PRIVATE sentiment-platform gdi32 user32)
target_compile_definitions(sentiment-test-program PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)

sentiment_add_layer_tests(core
    SOURCES
        engine_interface_test.cpp
        event_fan_out_test.cpp
        picture_size_test.cpp
        scoped_listener_test.cpp
        test_main_test.cpp
    LIBRARIES
        sentiment-core
)

sentiment_add_layer_tests(platform
    SOURCES
        child_process_test.cpp
        engine_locks_test.cpp
        filesystem_test.cpp
        hotkey_test.cpp
        hotkey_tracker_test.cpp
        instance_lock_test.cpp
        named_event_test.cpp
        login_item_test.cpp
        audio_devices_test.cpp
        monitors_test.cpp
        process_test.cpp
        processes_test.cpp
        program_log_test.cpp
        program_window_test.cpp
        secure_random_test.cpp
        sound_player_test.cpp
        visible_app_test.cpp
    LIBRARIES
        sentiment-platform
)

add_dependencies(sentiment-platform-tests sentiment-test-program)
target_link_libraries(sentiment-platform-tests PRIVATE advapi32)

# real key presses through the input queue, so they need an interactive desktop and run one at a
# time (a registered combination is global)
sentiment_add_layer_tests(platform
    NAME platform-live
    SOURCES
        hotkey_live_test.cpp
    LIBRARIES
        sentiment-platform
    LABELS live
    PROPERTIES RUN_SERIAL TRUE
)

sentiment_add_layer_tests(ipc
    SOURCES
        discovery_test.cpp
        engine_client_test.cpp
        engine_follower_test.cpp
        event_publisher_test.cpp
        handshake_test.cpp
        ipc_integration_test.cpp
        json_rpc_test.cpp
        listener_test.cpp
        session_test.cpp
        translator_test.cpp
    LIBRARIES
        sentiment-ipc
        sentiment-platform
)

sentiment_add_layer_tests(ctl
    SOURCES
        control_test.cpp
    LIBRARIES
        sentiment-control
)

sentiment_add_layer_tests(app
    SOURCES
        clip_sound_listener_test.cpp
        console_listener_test.cpp
        settings_applier_test.cpp
        size_change_watch_test.cpp
    LIBRARIES
        sentiment-app
)

sentiment_add_layer_tests(overlay
    SOURCES
        badge_image_test.cpp
        border_animation_test.cpp
        overlay_area_test.cpp
        overlay_options_test.cpp
        overlay_state_test.cpp
    LIBRARIES
        sentiment-overlay-lib
        sentiment-ipc
)

# a real window on the screen; the one that looks at what is under the mouse needs an unlocked
# desktop and skips without one
sentiment_add_layer_tests(overlay
    NAME overlay-live
    SOURCES
        border_window_live_test.cpp
        overlay_window_live_test.cpp
        ${PROJECT_SOURCE_DIR}/src/sentiment-engine.manifest
    LIBRARIES
        sentiment-overlay-lib
    LABELS live
    PROPERTIES RUN_SERIAL TRUE
)

sentiment_add_layer_tests(launcher
    SOURCES
        command_line_test.cpp
        engine_activity_test.cpp
        engine_commands_test.cpp
        launcher_controller_test.cpp
        launcher_settings_test.cpp
        program_supervisor_test.cpp
        restart_policy_test.cpp
        tray_icon_test.cpp
        windows_program_test.cpp
    LIBRARIES
        sentiment-launcher-lib
        sentiment-ipc
    # the program and tray tests start processes and windows
    PROPERTIES RUN_SERIAL TRUE
)

add_dependencies(sentiment-launcher-tests sentiment-test-program)
# where the stand-in is built
target_compile_definitions(sentiment-launcher-tests PRIVATE
    SENTIMENT_TEST_PROGRAM="$<TARGET_FILE:sentiment-test-program>")

sentiment_add_layer_tests(config
    SOURCES
        engine_config_test.cpp
    LIBRARIES
        sentiment-config
        sentiment-platform
)

# the parts of the benchmark (benchmarks/) that measure nothing
sentiment_add_layer_tests(benchmark
    SOURCES
        capture_measurement_test.cpp
    LIBRARIES
        sentiment-benchmark
)

# fast obs tests: pure logic that never starts libobs (only its headers), so they run anywhere
sentiment_add_layer_tests(obs
    SOURCES
        app_audio_test.cpp
        audio_choice_test.cpp
        clip_folder_test.cpp
        clip_name_test.cpp
        clip_save_lifecycle_test.cpp
        encoder_load_test.cpp
        encoder_choice_test.cpp
        monitor_choice_test.cpp
        monitor_size_test.cpp
        event_thread_test.cpp
        file_finisher_test.cpp
        output_reaper_test.cpp
        mp4_duration_test.cpp
        fake_replay_output.cpp
        obs_engine_test.cpp
        output_lifecycle_test.cpp
        recording_path_test.cpp
        sound_mixer_test.cpp
        stop_reason_test.cpp
        target_view_test.cpp
    LIBRARIES
        sentiment-obs
        OBS::libobs
)

# media tests: FFmpeg reading and writing real files, which needs its DLLs from the libobs runtime
# but never starts libobs
sentiment_add_layer_tests(obs
    NAME obs-media
    OBS_RUNTIME
    SOURCES
        audio_extractor_test.cpp
        test_media.cpp
    LIBRARIES
        sentiment-obs
        ffmpeg::avformat
        ffmpeg::avcodec
        ffmpeg::avutil
)

sentiment_add_layer_tests(obs
    NAME obs-live
    OBS_RUNTIME
    SOURCES
        capture_encoder_test.cpp
        obs_context_test.cpp
        obs_engine_live_test.cpp
        target_capture_live_test.cpp
        test_media.cpp
        # the engine's manifest: without its DPI awareness screen capture records black frames
        ${PROJECT_SOURCE_DIR}/src/sentiment-engine.manifest
    LIBRARIES
        sentiment-obs
        sentiment-platform
        OBS::libobs
        ffmpeg::avformat
        ffmpeg::avcodec
        ffmpeg::avutil
    LABELS live
    # libobs is one per process and the tests share the GPU and capture devices, so they run
    # one at a time. some start programs one after another, which takes long on a busy PC
    PROPERTIES RUN_SERIAL TRUE TIMEOUT 90
)

add_dependencies(sentiment-obs-live-tests sentiment-test-program)
target_compile_definitions(sentiment-obs-live-tests PRIVATE
    SENTIMENT_TEST_PROGRAM="$<TARGET_FILE:sentiment-test-program>")

# every layer includes only the layers it may depend on; it guards all of them and takes
# milliseconds, so every layer label runs it
add_test(NAME LayerIncludes
    COMMAND ${CMAKE_COMMAND}
        -DSOURCE_DIR=${PROJECT_SOURCE_DIR}/src
        -P ${CMAKE_CURRENT_SOURCE_DIR}/check_layer_includes.cmake
)

set_tests_properties(LayerIncludes PROPERTIES LABELS "core;platform;ipc;ctl;obs;config;app;overlay;launcher")

# the engine's manifest must make it DPI aware, or libobs's screen capture records black frames
add_test(NAME EngineManifest
    COMMAND ${CMAKE_COMMAND}
        -DENGINE_EXE=$<TARGET_FILE:sentiment-engine>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/check_engine_manifest.cmake
)

set_tests_properties(EngineManifest PROPERTIES LABELS "app")

# the programs find each other by being in one folder
add_test(NAME ProgramFolder
    COMMAND ${CMAKE_COMMAND}
        "-DPROGRAMS=$<TARGET_FILE:sentiment-engine>|$<TARGET_FILE:sentiment-ctl>|$<TARGET_FILE:sentiment-overlay>|$<TARGET_FILE:sentiment-launcher>"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/check_program_folder.cmake
)

set_tests_properties(ProgramFolder PROPERTIES LABELS "app")
