# CMake build (migration from the MSBuild projects in progress: .claude/tasks/20260802-todo203.md).
# Configure and build through Source/NativeTools/Compile/Build/build-cmake.ps1, which loads the
# VS 18 environment for Ninja; presets are in CMakePresets.json (output: Build/cmake/<preset>/).
cmake_minimum_required(VERSION 3.30)
project(SasamiRenderer LANGUAGES C CXX)

# Android (NDK clang, arm64-v8a / x86_64) is configured by Gradle from android/ (.claude/tasks/20260904-todo104.md).
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8 OR NOT (MSVC OR ANDROID))
    message(FATAL_ERROR "Only x64 MSVC and 64-bit Android builds are set up so far.")
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(SASAMI_ROOT "${CMAKE_CURRENT_SOURCE_DIR}")
include(cmake/SasamiBuild.cmake)

add_subdirectory(Source/Common)

# Android builds only Sasami.Common and the NativeActivity glue so far; the renderer and the
# application follow once their Win32 / D3D12 dependencies are split (todo104 stages 2-5).
if(ANDROID)
    add_subdirectory(android/app/src/main/cpp)
    return()
endif()

add_subdirectory(Source/Renderer)
add_subdirectory(Source/Application)

sasami_add_app(PBRApp)
