cmake_minimum_required(VERSION 3.20)
project(WaveBridge VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    add_compile_definitions(_UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
    add_compile_options(/W4 /EHsc)
else()
    add_compile_definitions(_UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00)
    add_compile_options(-Wall -Wextra -Wpedantic)
endif()

add_subdirectory(src/AudioEngine)

enable_testing()
add_subdirectory(tests/AudioEngineTests)
