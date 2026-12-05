#include "OceanShadingVertices.h"

#include <algorithm>
#include "Application/RenderTypes/Ocean.h"

namespace SasamiEngine::Sample::Cinema
{
    void PackOceanShadingVertices(const Mesh& mesh, const std::vector<float>& foam, Application::Ocean::SeaBedFunction seaBed,
                                  float restLevel, std::vector<Vertex>& out)
    {
        out.assign(mesh.vertices.begin(), mesh.vertices.end());
        const size_t foamCount = foam.size();
        for (size_t i = 0; i < out.size(); ++i)
        {
            Vertex& v = out[i];
            const float bed = seaBed ? seaBed(v.position[0], v.position[2]) : -100.0f;
            v.color[0] = i < foamCount ? std::clamp(foam[i], 0.0f, 1.0f) : 0.0f;
            // Dry vertices sit under the bed (OceanSurfaceMesh); they read as depth 0.
            v.color[1] = (std::max)(v.position[1] - bed, 0.0f);
            v.color[2] = v.position[1] - restLevel;
            v.color[3] = 1.0f;
        }
    }
}
