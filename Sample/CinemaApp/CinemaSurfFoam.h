#pragma once

#include "SurfFoamMesh.h"
#include "SurfFoamParticles.h"
#include "SurfFoamSprites.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
#include "Application/RenderTypes/Ocean.h"

namespace SasamiEngine::inline Application
{
    class StaticModel;
    namespace Runtime { class ApplicationCore; }
}

namespace SasamiEngine::Sample::Cinema
{
    // Stage 4b: the whitewater grains thrown off the rocks and the shore break (SurfFoamParticles), drawn as
    // Akinci 2013-style sprites (4b-2, FoamSpriteRenderPass) or as the 4b-1 octahedra mesh. Holds the
    // `cinema.surf` command. CinemaApp owns the waves and the loop time and steps this with them.
    class CinemaSurfFoam
    {
    public:
        void Init(Application::Runtime::ApplicationCore& app, const Application::Ocean::OceanSurfaceSettings& ocean,
                  Application::Ocean::SeaBedFunction seaBed, std::vector<CinemaRock> rocks);
        // Advances the grains to `time` (seconds within the loop); does nothing while the surf is off.
        void Step(const Application::Ocean::GerstnerWaveSet& waves, float time, float dt, float loopSeconds, float fps);
        void Clear() { m_particles.Clear(); }
        // Writes the grains into the sprite buffer or the octahedra mesh.
        void WriteVertices(Application::Runtime::ApplicationCore& app);
        std::string Command(Application::Runtime::ApplicationCore& app, const std::vector<std::string>& args,
                            const Application::Ocean::GerstnerWaveSet& waves, float fps);
        // The model is gone with ClearObjects.
        void Forget() { m_model = nullptr; }

    private:
        Application::StaticModel* m_model = nullptr;
        SurfFoamParticles m_particles;
        SurfFoamMesh m_mesh;
        size_t m_meshIndex = SIZE_MAX;
        bool m_enabled = true;
        float m_pushMs = 0.0f;
        // Stage 4b-2: grains drawn as sprites; false = the 4b-1 octahedra.
        SurfFoamSprites m_sprites;
        bool m_useSprites = true;
        bool m_spritesReady = false;
    };
}
