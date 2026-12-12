cmake_minimum_required(VERSION 3.20)
project(OrbitBeat LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(BUILD_GAMES OFF CACHE BOOL "" FORCE)
set(SUPPORT_FILEFORMAT_FLAC ON CACHE BOOL "" FORCE)

include(FetchContent)
FetchContent_Declare(
    raylib
    URL https://github.com/raysan5/raylib/archive/refs/tags/5.5.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_Declare(
    nlohmann_json
    URL https://github.com/nlohmann/json/archive/refs/tags/v3.12.0.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(raylib nlohmann_json)
target_compile_definitions(raylib PRIVATE SUPPORT_FILEFORMAT_FLAC)

add_executable(adofai WIN32 src/main.cpp src/AdofaiParser.cpp src/PatternGenerator.cpp src/AudioEngine.cpp src/Renderer.cpp src/Editor.cpp)
set_target_properties(adofai PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/flac")
target_link_libraries(adofai PRIVATE raylib nlohmann_json::nlohmann_json)
target_include_directories(adofai PRIVATE "${raylib_SOURCE_DIR}/src")
target_compile_definitions(adofai PRIVATE _CRT_SECURE_NO_WARNINGS)
if(MSVC)
    target_compile_options(adofai PRIVATE $<$<CONFIG:Release>:/O2>)
else()
    target_compile_options(adofai PRIVATE $<$<CONFIG:Release>:-O3>)
endif()
if(MINGW)
    target_link_options(adofai PRIVATE -static -static-libgcc -static-libstdc++)
endif()

if(WIN32)
    target_link_libraries(adofai PRIVATE winmm gdi32 opengl32 comdlg32)
endif()
