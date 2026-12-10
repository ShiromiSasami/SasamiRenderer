#include "Renderer/Simulation/DynamicWindSources.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace SasamiEngine::inline Renderer::Simulation
{
    uint32_t DynamicWindSources::Add(const DynamicWindSource& source)
    {
        if (m_sources.size() >= MAX_SOURCES)
        {
            m_sources.erase(m_sources.begin());
        }
        DynamicWindSource copy = source;
        copy.age = 0.0f;
        copy.radius = (std::max)(copy.radius, 1e-3f);
        copy.id = m_nextId++;
        if (m_nextId == 0)
        {
            m_nextId = 1; // 0 means "no source"
        }
        m_sources.push_back(copy);
        return copy.id;
    }

    bool DynamicWindSources::Remove(uint32_t id)
    {
        for (auto it = m_sources.begin(); it != m_sources.end(); ++it)
        {
            if (it->id == id)
            {
                m_sources.erase(it);
                return true;
            }
        }
        return false;
    }

    DynamicWindSource* DynamicWindSources::Find(uint32_t id)
    {
        for (DynamicWindSource& source : m_sources)
        {
            if (source.id == id)
                return &source;
        }
        return nullptr;
    }

    const DynamicWindSource* DynamicWindSources::Find(uint32_t id) const
    {
        return const_cast<DynamicWindSources*>(this)->Find(id);
    }

    void DynamicWindSources::Clear()
    {
        m_sources.clear();
    }

    void DynamicWindSources::Advance(float dt)
    {
        if (dt <= 0.0f)
        {
            return;
        }
        for (DynamicWindSource& s : m_sources)
        {
            s.age += dt;
        }
        m_sources.erase(std::remove_if(m_sources.begin(), m_sources.end(),
                                       [](const DynamicWindSource& s) { return s.lifetime > 0.0f && s.age >= s.lifetime; }),
                        m_sources.end());
    }

    float DynamicWindSources::Envelope(const DynamicWindSource& source)
    {
        const float fadeIn = (std::clamp)(source.age / FADE_IN_SECONDS, 0.0f, 1.0f);
        if (source.lifetime <= 0.0f)
        {
            return fadeIn;
        }
        const float fadeStart = source.lifetime * (1.0f - FADE_OUT_FRACTION);
        const float fadeOut = source.age <= fadeStart
            ? 1.0f
            : (std::clamp)((source.lifetime - source.age) / (source.lifetime * FADE_OUT_FRACTION), 0.0f, 1.0f);
        return fadeIn * fadeOut;
    }

    float DynamicWindSources::Kernel(float distanceSquared, float radius)
    {
        if (radius <= 0.0f)
        {
            return 0.0f;
        }
        const float q = distanceSquared / (radius * radius);
        return q >= 1.0f ? 0.0f : (1.0f - q) * (1.0f - q);
    }

    void DynamicWindSources::Sample(const float position[3], float outVelocity[3], float& outWeight) const
    {
        outVelocity[0] = outVelocity[1] = outVelocity[2] = 0.0f;
        outWeight = 0.0f;
        for (const DynamicWindSource& s : m_sources)
        {
            const float dx = position[0] - s.position[0];
            const float dy = position[1] - s.position[1];
            const float dz = position[2] - s.position[2];
            const float w = Kernel(dx * dx + dy * dy + dz * dz, s.radius) * Envelope(s);
            outVelocity[0] += w * s.velocity[0];
            outVelocity[1] += w * s.velocity[1];
            outVelocity[2] += w * s.velocity[2];
            outWeight += w;
        }
    }

    uint32_t DynamicWindSources::PackGpu(DynamicWindSourceGpu out[MAX_SOURCES]) const
    {
        const uint32_t count = (std::min)(static_cast<uint32_t>(m_sources.size()), MAX_SOURCES);
        for (uint32_t i = 0; i < count; ++i)
        {
            const DynamicWindSource& s = m_sources[i];
            const float e = Envelope(s);
            out[i].positionRadius[0] = s.position[0];
            out[i].positionRadius[1] = s.position[1];
            out[i].positionRadius[2] = s.position[2];
            out[i].positionRadius[3] = s.radius;
            out[i].velocity[0] = s.velocity[0] * e;
            out[i].velocity[1] = s.velocity[1] * e;
            out[i].velocity[2] = s.velocity[2] * e;
            out[i].velocity[3] = 0.0f;
        }
        return count;
    }

    std::string DynamicWindSources::SelfTest()
    {
        int checks = 0;
        auto closeTo = [](float a, float b) { return std::fabs(a - b) <= 1e-5f; };
#define WIND_CHECK(cond, what)                                                                                         \
    do                                                                                                                 \
    {                                                                                                                  \
        ++checks;                                                                                                      \
        if (!(cond))                                                                                                   \
        {                                                                                                              \
            return std::string("ERR ") + what;                                                                         \
        }                                                                                                              \
    } while (0)

        {
            DynamicWindSources set;
            DynamicWindSource src;
            const uint32_t first = set.Add(src);
            uint32_t prev = first;
            WIND_CHECK(first != 0, "first id is zero");
            for (uint32_t i = 1; i < MAX_SOURCES; ++i)
            {
                const uint32_t id = set.Add(src);
                WIND_CHECK(id != 0 && id != prev && id != first, "ids not distinct");
                prev = id;
            }
            WIND_CHECK(set.Sources().size() == MAX_SOURCES, "size after filling");
            const uint32_t extra = set.Add(src);
            WIND_CHECK(extra != 0 && extra != first, "overflow id");
            WIND_CHECK(set.Sources().size() == MAX_SOURCES, "size after overflow");
            WIND_CHECK(!set.Remove(first), "oldest source not dropped");
            WIND_CHECK(set.Remove(extra), "Remove of existing id failed");
            WIND_CHECK(set.Sources().size() == MAX_SOURCES - 1, "size after Remove");
        }

        const float R = 2.0f;
        WIND_CHECK(closeTo(Kernel(0.0f, R), 1.0f), "Kernel at centre");
        WIND_CHECK(closeTo(Kernel(R * R, R), 0.0f), "Kernel at radius");
        WIND_CHECK(closeTo(Kernel(0.25f * R * R, R), 0.5625f), "Kernel at quarter");

        {
            DynamicWindSource s;
            s.lifetime = 0.0f;
            s.age = 0.0f;
            WIND_CHECK(closeTo(Envelope(s), 0.0f), "Envelope at age 0");
            s.age = FADE_IN_SECONDS;
            WIND_CHECK(closeTo(Envelope(s), 1.0f), "Envelope after fade in");
            s.age = 100.0f;
            WIND_CHECK(closeTo(Envelope(s), 1.0f), "Envelope of permanent source");
            s.lifetime = 2.0f;
            s.age = 1.9f;
            WIND_CHECK(closeTo(Envelope(s), (2.0f - 1.9f) / 0.6f), "Envelope in fade out");
        }

        {
            DynamicWindSources set;
            DynamicWindSource timed;
            timed.lifetime = 1.0f;
            DynamicWindSource permanent;
            permanent.lifetime = 0.0f;
            set.Add(timed);
            set.Add(permanent);
            set.Advance(0.6f);
            WIND_CHECK(set.Sources().size() == 2, "removed too early");
            set.Advance(0.6f);
            WIND_CHECK(set.Sources().size() == 1, "timed source not removed");
            WIND_CHECK(set.Sources()[0].lifetime <= 0.0f, "permanent source removed");
        }

        {
            DynamicWindSources set;
            DynamicWindSource s;
            s.position[0] = 1.0f;
            s.position[1] = 2.0f;
            s.position[2] = 3.0f;
            s.radius = 1.5f;
            s.velocity[0] = 2.0f;
            s.lifetime = 0.0f;
            set.Add(s);
            set.Advance(1.0f);

            float v[3];
            float w = -1.0f;
            set.Sample(s.position, v, w);
            WIND_CHECK(closeTo(v[0], 2.0f) && closeTo(v[1], 0.0f) && closeTo(v[2], 0.0f), "Sample velocity at centre");
            WIND_CHECK(closeTo(w, 1.0f), "Sample weight at centre");

            const float outside[3] = {10.0f, 2.0f, 3.0f};
            set.Sample(outside, v, w);
            WIND_CHECK(closeTo(v[0], 0.0f) && closeTo(v[1], 0.0f) && closeTo(v[2], 0.0f), "Sample velocity outside");
            WIND_CHECK(closeTo(w, 0.0f), "Sample weight outside");

            DynamicWindSourceGpu gpu[MAX_SOURCES];
            const uint32_t count = set.PackGpu(gpu);
            WIND_CHECK(count == 1, "PackGpu count");
            WIND_CHECK(closeTo(gpu[0].velocity[0], 2.0f * Envelope(set.Sources()[0])), "PackGpu velocity");
            WIND_CHECK(closeTo(gpu[0].positionRadius[3], 1.5f), "PackGpu radius");
        }
#undef WIND_CHECK
        return "OK checks=" + std::to_string(checks);
    }
}
