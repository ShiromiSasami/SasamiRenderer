// NativeActivity entry point. Stage 1 of the Android build (.claude/tasks/20260904-todo104.md): it only
// proves that Sasami.Common runs on the device. It logs to logcat (tag "Sasami"), runs the
// ViewProjection selftest once and then pumps the activity's events until it is destroyed.
#include <android_native_app_glue.h>

#include <string>

import Sasami.Common;

using namespace SasamiEngine;

void android_main(android_app* app)
{
    DebugLog("[Android] android_main start");

    std::string failed;
    const int passed = Math::RunViewProjectionSelfTest(failed);
    DebugLog(("[Android] viewprojection.selftest passed=" + std::to_string(passed)
              + (failed.empty() ? std::string(" failed=none") : " failed=" + failed)).c_str());

    while (!app->destroyRequested) {
        int events = 0;
        android_poll_source* source = nullptr;
        if (ALooper_pollOnce(-1, nullptr, &events, reinterpret_cast<void**>(&source)) >= 0 && source) {
            source->process(app, source);
        }
    }

    DebugLog("[Android] android_main exit");
}
