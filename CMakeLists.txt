cmake_minimum_required(VERSION 3.21)
project(CrowdPathfinding VERSION 2.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(CROWDPATH_BUILD_VIEWER "Build the interactive raylib viewer" ON)
option(CROWDPATH_BUILD_TESTS "Build the unit tests" ON)
option(CROWDPATH_BUILD_BENCH "Build the benchmark" ON)

# Put every executable in one folder so the viewer finds its assets next to it.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
foreach(config ${CMAKE_CONFIGURATION_TYPES})
    string(TOUPPER ${config} CONFIG)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_${CONFIG} ${CMAKE_BINARY_DIR}/bin)
endforeach()

# ---- Core library: the algorithm, no graphics or engine dependencies ----
add_library(crowdpath
    core/src/Grid.cpp
    core/src/SectorGraph.cpp
    core/src/FlowField.cpp
    core/src/Navigator.cpp
    core/src/Crowd.cpp
)
target_include_directories(crowdpath PUBLIC core/include PRIVATE core/src)
if(MSVC)
    target_compile_options(crowdpath PRIVATE /W4 /permissive-)
else()
    target_compile_options(crowdpath PRIVATE -Wall -Wextra -Wpedantic)
endif()

# ---- Viewer ----
if(CROWDPATH_BUILD_VIEWER)
    include(FetchContent)
    set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(BUILD_GAMES OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(raylib
        URL https://github.com/raysan5/raylib/archive/refs/tags/6.2.tar.gz
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    FetchContent_MakeAvailable(raylib)

    add_executable(viewer viewer/main.cpp viewer/Map.cpp)
    target_link_libraries(viewer PRIVATE crowdpath raylib)
    if(WIN32 AND NOT MSVC)
        target_link_libraries(viewer PRIVATE winmm)
    endif()
    # Copy the assets next to the viewer on every build (not only when the
    # viewer itself is rebuilt), replacing the old copy so removed maps go too.
    add_custom_target(viewer_assets ALL
        COMMAND ${CMAKE_COMMAND} -E remove_directory $<TARGET_FILE_DIR:viewer>/assets
        COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/assets $<TARGET_FILE_DIR:viewer>/assets
        COMMENT "Copying viewer assets")
    add_dependencies(viewer viewer_assets)
    if(EMSCRIPTEN)
        set_target_properties(viewer PROPERTIES SUFFIX ".html")
        target_link_options(viewer PRIVATE -sUSE_GLFW=3 -sALLOW_MEMORY_GROWTH=1 --preload-file ${CMAKE_SOURCE_DIR}/assets@assets)
    endif()
    set_property(DIRECTORY ${CMAKE_SOURCE_DIR} PROPERTY VS_STARTUP_PROJECT viewer)
endif()

# ---- Tests ----
if(CROWDPATH_BUILD_TESTS)
    enable_testing()
    add_executable(tests tests/tests.cpp)
    target_link_libraries(tests PRIVATE crowdpath)
    add_test(NAME crowdpath_tests COMMAND tests)
endif()

# ---- Benchmark ----
if(CROWDPATH_BUILD_BENCH)
    add_executable(bench bench/bench.cpp)
    target_link_libraries(bench PRIVATE crowdpath)
endif()
