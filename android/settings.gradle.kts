// Android build of SasamiRenderer (.claude/tasks/20260904-todo104.md). Open this folder in Android
// Studio, or run gradlew.bat assembleDebug here. The native code is the repo's root CMakeLists.txt.
pluginManagement {
    repositories {
        google()
        mavenCentral()
        gradlePluginPortal()
    }
}

dependencyResolutionManagement {
    repositoriesMode.set(RepositoriesMode.FAIL_ON_PROJECT_REPOS)
    repositories {
        google()
        mavenCentral()
    }
}

rootProject.name = "SasamiRenderer"
include(":app")
