# SasamiAppFramework.lib: app framework (editor, debug commands, gameplay, UI) with ImGui, ImGuizmo and ufbx.
file(GLOB_RECURSE SASAMI_APPLICATION_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp")

set(SASAMI_IMGUI_DIR "${SASAMI_ROOT}/Libraries/imgui-master")
set(SASAMI_APPLICATION_THIRD_PARTY
    "${SASAMI_IMGUI_DIR}/imgui.cpp"
    "${SASAMI_IMGUI_DIR}/imgui_draw.cpp"
    "${SASAMI_IMGUI_DIR}/imgui_tables.cpp"
    "${SASAMI_IMGUI_DIR}/imgui_widgets.cpp"
    "${SASAMI_IMGUI_DIR}/backends/imgui_impl_win32.cpp"
    "${SASAMI_IMGUI_DIR}/backends/imgui_impl_dx12.cpp"
    "${SASAMI_ROOT}/Libraries/ImGuizmo/ImGuizmo.cpp")
# One ImGui renderer backend per build tree besides DX12: each needs a library (d3d11.lib /
# opengl32.lib / vulkan-1.lib) that only its own SASAMI_RHI links, and the vendored sources have no
# RHI_* guards of their own.
set(SASAMI_IMGUI_OPENGL3 "${SASAMI_IMGUI_DIR}/backends/imgui_impl_opengl3.cpp")
if(SASAMI_RHI STREQUAL "DX11")
    list(APPEND SASAMI_APPLICATION_THIRD_PARTY "${SASAMI_IMGUI_DIR}/backends/imgui_impl_dx11.cpp")
elseif(SASAMI_RHI STREQUAL "VULKAN")
    list(APPEND SASAMI_APPLICATION_THIRD_PARTY "${SASAMI_IMGUI_DIR}/backends/imgui_impl_vulkan.cpp")
elseif(SASAMI_RHI STREQUAL "OPENGL")
    list(APPEND SASAMI_APPLICATION_THIRD_PARTY "${SASAMI_IMGUI_OPENGL3}")
endif()
set(SASAMI_UFBX "${SASAMI_ROOT}/Libraries/ufbx/ufbx.c")

add_library(AppFramework STATIC ${SASAMI_APPLICATION_SOURCES} ${SASAMI_APPLICATION_THIRD_PARTY} "${SASAMI_UFBX}")
set_target_properties(AppFramework PROPERTIES OUTPUT_NAME SasamiAppFramework)
target_link_libraries(AppFramework PUBLIC SasamiRenderer xinput)
target_compile_definitions(AppFramework PRIVATE SASAMI_APPLICATION_INTERNAL)
target_include_directories(AppFramework PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${SASAMI_IMGUI_DIR}")

if(SASAMI_PCH)
    target_precompile_headers(AppFramework PRIVATE "${SASAMI_ROOT}/Source/SasamiPch.h")
    sasami_force_std_first(${SASAMI_APPLICATION_THIRD_PARTY})
else()
    target_compile_options(AppFramework PRIVATE
        "$<$<COMPILE_LANGUAGE:CXX>:/FI${SASAMI_ROOT}/Source/StdFirst.h>")
endif()
# ufbx.c stays plain C without the forced C++ prefix header (that made a C build fail with STL1003).
set_source_files_properties("${SASAMI_UFBX}" PROPERTIES SKIP_PRECOMPILE_HEADERS ON COMPILE_OPTIONS "/W0")
# The vendored GL backend parses the version string with sscanf/strcpy, which /sdl turns into errors.
set_property(SOURCE "${SASAMI_IMGUI_OPENGL3}" APPEND PROPERTY COMPILE_OPTIONS /sdl- /wd4996)
