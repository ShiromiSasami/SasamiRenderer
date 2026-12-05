#pragma once

#include "Application/RenderTypes/Meshes.h"

#include <cstdint>

namespace SasamiEngine::Sample::Cinema
{
    // Sea bed of the cinema shot: the water's rest level is y = 0. Deep water (-6 m) toward -x,
    // rising to a dry beach toward +x; the waterline sits near x = 18 and wiggles with z.
    float CinemaSeaBedHeight(float x, float z);

    // Square grid of the sea bed, `size` metres centred on the origin with `resolution` quads per
    // side. Sand below the waterline is darkened through the vertex colour.
    Mesh BuildCinemaBeachMesh(float size, uint32_t resolution);
}
