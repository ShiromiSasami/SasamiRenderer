#pragma once

#include <string>

namespace SasamiEngine::Foundation::Math
{
    // Checks ViewProjection.h: bit-equal to the hand-written matrices it replaced (kept here as references,
    // 2026-10-31), and near -> depth 1, far -> 0, eye -> view origin. Returns the number of passed checks;
    // failed names are appended to `failed`.
    int RunViewProjectionSelfTest(std::string& failed);
}

namespace SasamiEngine { using namespace Foundation; }
