#pragma once

#include <string>

namespace SasamiEngine::Renderer
{
    // CPU checks of ReflectionProbeMath (no GPU): face cameras project texel-centre directions onto their
    // own pixel centres, the basis is left-handed and covers the six cube faces, box projection hits the box
    // and degenerates to the plain reflection for a probe at the hit's infinite distance, fade weights.
    // Returns "OK checks=N" or "ERR <first failure>".
    std::string RunReflectionProbeSelfTest();
}

namespace SasamiEngine { using namespace Renderer; }
