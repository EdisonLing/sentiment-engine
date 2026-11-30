cmake_minimum_required(VERSION 3.28)

project(sentiment-engine
    VERSION 0.1.0
    LANGUAGES CXX
)

find_package(boost_beast CONFIG REQUIRED)

add_executable(sentiment-engine
    src/main.cpp
)

target_compile_features(sentiment-engine PRIVATE cxx_std_20)

target_link_libraries(sentiment-engine PRIVATE Boost::beast)

if(WIN32)
    target_compile_definitions(sentiment-engine PRIVATE _WIN32_WINNT=0x0A00)
endif()
