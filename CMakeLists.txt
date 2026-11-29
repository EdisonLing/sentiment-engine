cmake_minimum_required(VERSION 3.28)

project(sentiment-engine
    VERSION 0.1.0
    LANGUAGES CXX
)

add_executable(sentiment-engine
    src/main.cpp
)

target_compile_features(sentiment-engine PRIVATE cxx_std_20)
