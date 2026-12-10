# SasamiCommon.lib: the Sasami.Common module. Sasami.Common.ixx is the only interface; the .cpp files
# are its implementation units. No PCH here: a module unit has to start with "module;".
file(GLOB_RECURSE SASAMI_COMMON_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp")

add_library(SasamiCommon STATIC ${SASAMI_COMMON_SOURCES})
target_sources(SasamiCommon PUBLIC
    FILE_SET CXX_MODULES BASE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}" FILES Sasami.Common.ixx)
target_link_libraries(SasamiCommon PUBLIC SasamiBuildSettings)
