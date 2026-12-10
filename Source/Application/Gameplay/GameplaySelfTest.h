#pragma once
#include <string>

namespace SasamiEngine::inline Application::Gameplay
{
    // CPU checks for CharacterMovement, FollowCamera and CameraShake. Same output format as
    // Renderer::Anim::RunAnimSelfTest ("ok ..." / "FAIL ..." lines and an N/M summary).
    std::string RunGameplaySelfTest();
}
