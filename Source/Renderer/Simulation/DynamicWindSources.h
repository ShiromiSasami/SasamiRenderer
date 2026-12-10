#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace SasamiEngine::inline Renderer::Simulation
{
    // One wind source added at run time (FluidApp "Tap to blow", fluid.wind add). Inside its sphere
    // it pushes air at `velocity` (m/s), weighted by (1 - r^2/R^2)^2 so it fades to 0 at the radius
    // without a visible edge. CPU only; consumers sample it (WindFlow/particles) or take the packed
    // GPU form (smoke, water current).
    struct DynamicWindSource
    {
        float position[3] = {0.0f, 0.0f, 0.0f};
        float radius = 1.5f;
        float velocity[3] = {0.0f, 0.0f, 0.0f};
        float lifetime = 2.0f;   // seconds; <= 0 = stays until removed
        float age = 0.0f;
        uint32_t id = 0;
    };

    // GPU form: 32 bytes, velocity already scaled by Envelope(). Shader side mirrors it as
    // { float4 positionRadius; float4 velocity; } (velocity.w unused).
    struct DynamicWindSourceGpu
    {
        float positionRadius[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        float velocity[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    };
    static_assert(sizeof(DynamicWindSourceGpu) == 32u);

    // The list of dynamic wind sources, owned by Renderer (GetDynamicWind()). Advance() is called
    // once per frame before the simulations step.
    class DynamicWindSources
    {
    public:
        static constexpr uint32_t MAX_SOURCES = 8;
        static constexpr float FADE_IN_SECONDS = 0.15f;
        static constexpr float FADE_OUT_FRACTION = 0.3f; // last 30% of the lifetime fades out

        // Adds a copy (age reset, new id) and returns its id. When full, the oldest source is dropped.
        uint32_t Add(const DynamicWindSource& source);
        bool Remove(uint32_t id);
        void Clear();
        // Ages every source by dt and drops those past their lifetime.
        void Advance(float dt);

        const std::vector<DynamicWindSource>& Sources() const { return m_sources; }
        // The source with this id, or null once it was removed or expired. Callers may edit its
        // position / radius / velocity / lifetime in place (the editor does).
        DynamicWindSource* Find(uint32_t id);
        const DynamicWindSource* Find(uint32_t id) const;
        bool Empty() const { return m_sources.empty(); }

        // 0..1 strength of a source over its life: linear fade in over FADE_IN_SECONDS, linear fade
        // out over the last FADE_OUT_FRACTION of a finite lifetime, 1 otherwise.
        static float Envelope(const DynamicWindSource& source);
        // (1 - q)^2 with q = r^2 / R^2, 0 outside the sphere.
        static float Kernel(float distanceSquared, float radius);

        // Sum over sources of Kernel * Envelope * velocity at `position`. outWeight gets the sum of
        // Kernel * Envelope (0 = no source reaches the point). Both outputs are always written.
        void Sample(const float position[3], float outVelocity[3], float& outWeight) const;

        // Writes up to MAX_SOURCES entries in list order and returns how many were written.
        uint32_t PackGpu(DynamicWindSourceGpu out[MAX_SOURCES]) const;

        // CPU checks of Add/Remove/Advance/Envelope/Kernel/Sample/PackGpu. Returns "OK checks=N" or
        // "ERR <what>".
        static std::string SelfTest();

    private:
        std::vector<DynamicWindSource> m_sources;
        uint32_t m_nextId = 1;
    };
}
