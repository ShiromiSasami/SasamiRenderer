# CMake build (migration from the MSBuild projects in progress: .claude/tasks/20260802-todo203.md).
# Configure and build through Source/NativeTools/Compile/Build/build-cmake.ps1, which loads the
# VS 18 environment for Ninja; presets are in CMakePresets.json (output: Build/cmake/<preset>/).
cmake_minimum_required(VERSION 3.30)
project(SasamiRenderer LANGUAGES C CXX)

if(NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "Only x64 MSVC builds are set up so far.")
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(SASAMI_ROOT "${CMAKE_CURRENT_SOURCE_DIR}")
include(cmake/SasamiBuild.cmake)

add_subdirectory(Source/Common)
add_subdirectory(Source/Renderer)
add_subdirectory(Source/Application)

sasami_add_app(PBRApp)
