#pragma once

#include "Light/DirectionalLight.h"

namespace SasamiEngine::Sample::Cinema
{
    // The one shot of stage 1: a character seated on the beach looking out to sea (-x), filmed from
    // the side. The camera stands on the shore south of the seat and looks north (+z) along the
    // waterline, so the sea fills the left of the frame and the beach the right.
    struct CinemaShot
    {
        float cameraPosition[3] = { 19.0f, 1.3f, -9.0f };
        float cameraYaw = 0.0f;        // radians, 0 = +z
        float cameraPitch = 0.04f;     // radians, + looks down
        float seatPosition[3] = { 20.0f, 0.0f, 0.0f };   // y is filled from the sea bed
        float loopSeconds = 16.0f;
        float fps = 30.0f;
    };

    // Low warm sun over the sea, shining toward the shore (+x): backlight for the seated figure.
    inline DirectionalLight MakeCinemaSunLight()
    {
        DirectionalLight sun{};
        sun.yaw = 1.5708f;      // travels toward +x
        sun.pitch = 0.16f;      // ~9 degrees above the horizon
        sun.intensity = 3.0f;
        sun.color.r = 1.00f;
        sun.color.g = 0.72f;
        sun.color.b = 0.45f;
        return sun;
    }
}
