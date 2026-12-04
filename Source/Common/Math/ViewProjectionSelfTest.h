#pragma once
#ifndef SASAMI_COMMON_MODULE_INTERFACE
#error This header belongs to the Sasami.Common module; write "import Sasami.Common;" instead.
#endif

#include <string>

namespace SasamiEngine::Common::Math
{
    // Checks ViewProjection.h: bit-equal to the hand-written matrices it replaced (kept here as references,
    // 2026-10-31), and near -> depth 1, far -> 0, eye -> view origin. Returns the number of passed checks;
    // failed names are appended to `failed`.
    int RunViewProjectionSelfTest(std::string& failed);
}

namespace SasamiEngine { using namespace Common; }
