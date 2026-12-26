# SPDX-License-Identifier: GPL-2.0-or-later

# measures what capturing costs, see docs/development/performance.md. it is a tool for this
# repository, so it isn't in the release package
add_library(sentiment-benchmark STATIC
    capture_measurement.cpp
)

target_include_directories(sentiment-benchmark PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

target_link_libraries(sentiment-benchmark PUBLIC sentiment-config PRIVATE sentiment-json)

# the engine's manifest makes it DPI aware, which libobs's screen capture needs
add_executable(sentiment-capture-benchmark
    encoder_usage_windows.cpp
    main.cpp
    measure_capture.cpp
    moving_picture_windows.cpp
    ${PROJECT_SOURCE_DIR}/src/sentiment-engine.manifest
)

target_link_libraries(sentiment-capture-benchmark PRIVATE
    sentiment-benchmark sentiment-obs sentiment-platform OBS::libobs d3d11 dxgi pdh powrprof user32)

target_compile_definitions(sentiment-capture-benchmark PRIVATE
    UNICODE WIN32_LEAN_AND_MEAN NOMINMAX $<$<CONFIG:Debug>:SENTIMENT_DEV_BUILD>)

sentiment_use_obs_runtime(sentiment-capture-benchmark)
