# libsasami.so: the NativeActivity entry point (AndroidMain.cpp) on top of Sasami.Common.
# Configured through the root CMakeLists.txt, which Gradle points at (android/app/build.gradle.kts).
add_library(native_app_glue STATIC
    "${ANDROID_NDK}/sources/android/native_app_glue/android_native_app_glue.c")
target_include_directories(native_app_glue PUBLIC "${ANDROID_NDK}/sources/android/native_app_glue")

add_library(sasami SHARED AndroidMain.cpp)
target_link_libraries(sasami PRIVATE SasamiCommon native_app_glue android)
target_compile_options(sasami PRIVATE "${SASAMI_FORCE_STD_FIRST}")
# The glue calls ANativeActivity_onCreate; keep it exported although nothing in the .so names it.
target_link_options(sasami PRIVATE "-uANativeActivity_onCreate")
