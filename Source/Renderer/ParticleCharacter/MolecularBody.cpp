#include "Renderer/ParticleCharacter/MolecularBody.h"

#include "Common/Jobs/ParallelFor.h"
#include "Renderer/Animation/SpringDamper.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace SasamiEngine::Renderer::ParticleCharacter
{
    namespace
    {
        constexpr uint32_t STEP_CHUNK_SIZE = 4096;
        constexpr float NO_PENDING_GOAL_CHANGE = 1e9f;

        // PCG output hash (Jarzynski & Olano 2020, "Hash Functions for GPU Rendering"), mapped to [0, 1).
        float HashToUnitFloat(uint32_t seed, uint32_t index)
        {
            uint32_t state = (seed * 0x9E3779B9u) ^ index;
            state = state * 747796405u + 2891336453u;
            const uint32_t word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
            const uint32_t h = (word >> 22u) ^ word;
            return static_cast<float>(h >> 8) * (1.0f / 16777216.0f);
        }
    }

    void MolecularBody::Reset(const float* targets, uint32_t count, uint32_t seed)
    {
        m_count = count;
        m_position.assign(targets, targets + size_t(count) * 3);
        m_velocity.assign(size_t(count) * 3, 0.0f);
        m_bond.assign(count, 1.0f);
        m_released.assign(count, 0);
        m_delayHash.resize(count);
        for (uint32_t i = 0; i < count; ++i)
        {
            m_delayHash[i] = HashToUnitFloat(seed, i);
        }
        m_bondGoal = 1.0f;
        m_sinceGoalChange = NO_PENDING_GOAL_CHANGE;
        m_floorHits = 0;
        m_hitClock.clear();
        m_hitDelay.clear();
        m_hitRegrow.clear();
        m_hitKick.clear();
        m_hitKicked.clear();
    }

    void MolecularBody::SetBondGoal(float goal)
    {
        m_bondGoal = (std::min)((std::max)(goal, 0.0f), 1.0f);
        m_sinceGoalChange = 0.0f;
        std::fill(m_released.begin(), m_released.end(), uint8_t(0));
        std::fill(m_hitClock.begin(), m_hitClock.end(), -1.0f);
    }

    uint32_t MolecularBody::Hit(const float at[3], float radius, float impulse, float regrow, float spread,
                                const float* normals)
    {
        if (!(radius > 0.0f) || m_count == 0)
        {
            return 0;
        }
        EnsureHitState();
        const float r2 = radius * radius;
        uint32_t hit = 0;
        for (uint32_t i = 0; i < m_count; ++i)
        {
            const float dx = m_position[i * 3 + 0] - at[0];
            const float dy = m_position[i * 3 + 1] - at[1];
            const float dz = m_position[i * 3 + 2] - at[2];
            const float d2 = dx * dx + dy * dy + dz * dz;
            if (!(d2 <= r2))
            {
                continue;
            }
            const float d = std::sqrt(d2);
            const float rel = d / radius;
            float dir[3] = { 0.0f, 1.0f, 0.0f };
            if (d > 1e-6f)
            {
                dir[0] = dx / d;
                dir[1] = dy / d;
                dir[2] = dz / d;
            }
            else if (normals != nullptr)
            {
                dir[0] = normals[i * 3 + 0];
                dir[1] = normals[i * 3 + 1];
                dir[2] = normals[i * 3 + 2];
            }
            const float speed = impulse * (1.0f - 0.5f * rel);
            for (uint32_t a = 0; a < 3; ++a)
            {
                m_hitKick[i * 3 + a] = dir[a] * speed;
            }
            m_hitClock[i] = 0.0f;
            m_hitDelay[i] = (std::max)(spread, 0.0f) * rel;
            m_hitRegrow[i] = (std::max)(regrow, 0.0f);
            m_hitKicked[i] = 0;
            ++hit;
        }
        if (hit > 0)
        {
            ++m_hitSerial;
        }
        return hit;
    }

    void MolecularBody::EnsureHitState()
    {
        if (m_hitClock.size() != m_count)
        {
            m_hitClock.assign(m_count, -1.0f);
            m_hitDelay.assign(m_count, 0.0f);
            m_hitRegrow.assign(m_count, 0.0f);
            m_hitKick.assign(size_t(m_count) * 3, 0.0f);
            m_hitKicked.assign(m_count, 0);
        }
    }

    ParticleCollisionStats MolecularBody::Collide(const IParticleCollider& collider,
                                                  const ParticleCollisionSettings& settings)
    {
        ParticleCollisionStats stats;
        if (m_count == 0)
        {
            return stats;
        }
        const bool mayRelease = settings.release && m_bondGoal >= 0.5f;
        for (uint32_t i = 0; i < m_count; ++i)
        {
            float* x = &m_position[size_t(i) * 3];
            ParticleColliderSample c;
            if (!collider.Sample(x, settings.contact, c) || !(c.distance <= settings.contact))
            {
                continue;
            }
            ++stats.touched;

            const bool pendingHit = !m_hitClock.empty() && m_hitClock[i] >= 0.0f;
            if (mayRelease && !pendingHit && m_bond[i] >= settings.minBond)
            {
                EnsureHitState();
                for (uint32_t a = 0; a < 3; ++a)
                {
                    m_hitKick[i * 3 + a] = c.normal[a] * settings.impulse + c.velocity[a];
                }
                m_hitClock[i] = 0.0f;
                m_hitDelay[i] = 0.0f;
                m_hitRegrow[i] = (std::max)(settings.regrow, 0.0f);
                m_hitKicked[i] = 0;
                ++stats.released;
            }

            if (m_bond[i] < 1.0f && c.distance < settings.contact)
            {
                float* v = &m_velocity[size_t(i) * 3];
                const float push = settings.contact - c.distance;
                float vn = 0.0f;
                for (uint32_t a = 0; a < 3; ++a)
                {
                    x[a] += c.normal[a] * push;
                    vn += (v[a] - c.velocity[a]) * c.normal[a];
                }
                if (vn < 0.0f)
                {
                    const float change = -vn * (1.0f + settings.restitution);
                    for (uint32_t a = 0; a < 3; ++a)
                    {
                        v[a] += c.normal[a] * change;
                    }
                }
                ++stats.pushed;
            }
        }
        if (stats.released > 0)
        {
            ++m_hitSerial;
        }
        return stats;
    }

    ParticleRayHit PickParticleOnRay(const float* positions, uint32_t count, const float origin[3], const float dir[3],
                                     float radius, float radiusPerDistance, const float* bonds, float minBond)
    {
        ParticleRayHit best;
        for (uint32_t i = 0; i < count; ++i)
        {
            if (bonds != nullptr && bonds[i] < minBond)
            {
                continue;
            }
            const float ox = positions[i * 3 + 0] - origin[0];
            const float oy = positions[i * 3 + 1] - origin[1];
            const float oz = positions[i * 3 + 2] - origin[2];
            const float s = ox * dir[0] + oy * dir[1] + oz * dir[2];
            if (!(s > 0.0f))
            {
                continue;
            }
            const float r = radius + radiusPerDistance * s;
            const float perp2 = (std::max)(ox * ox + oy * oy + oz * oz - s * s, 0.0f);
            if (!(perp2 <= r * r))
            {
                continue;
            }
            const float t = s - std::sqrt(r * r - perp2);
            if (!best.hit || t < best.t)
            {
                best.hit = true;
                best.index = i;
                best.t = t;
            }
        }
        return best;
    }

    uint32_t MolecularBody::HitParticles() const
    {
        uint32_t n = 0;
        for (float c : m_hitClock)
        {
            n += c >= 0.0f ? 1u : 0u;
        }
        return n;
    }

    void MolecularBody::Step(const float* targets, const float* normals, float dt,
                             const MolecularBodySettings& settings, bool parallel, const float* wind)
    {
        if (dt <= 0.0f || m_count == 0)
        {
            return;
        }

        const uint32_t numChunks = parallel ? (m_count + STEP_CHUNK_SIZE - 1) / STEP_CHUNK_SIZE : 1;
        std::vector<uint32_t> hits(numChunks, 0);
        if (parallel)
        {
            Common::JobSystem::ParallelFor(numChunks, [&](uint32_t c)
            {
                const uint32_t begin = c * STEP_CHUNK_SIZE;
                const uint32_t end = (std::min)(begin + STEP_CHUNK_SIZE, m_count);
                StepRange(begin, end, targets, normals, wind, dt, settings, &hits[c]);
            });
        }
        else
        {
            StepRange(0, m_count, targets, normals, wind, dt, settings, &hits[0]);
        }

        for (uint32_t h : hits)
        {
            m_floorHits += h;
        }
        m_sinceGoalChange += dt;
    }

    void MolecularBody::StepRange(uint32_t begin, uint32_t end, const float* targets, const float* normals,
                                  const float* wind, float dt, const MolecularBodySettings& settings,
                                  uint32_t* floorHits)
    {
        using Anim::Vec3;
        for (uint32_t i = begin; i < end; ++i)
        {
            Vec3 x{ m_position[i * 3 + 0], m_position[i * 3 + 1], m_position[i * 3 + 2] };
            Vec3 v{ m_velocity[i * 3 + 0], m_velocity[i * 3 + 1], m_velocity[i * 3 + 2] };
            const Vec3 t{ targets[i * 3 + 0], targets[i * 3 + 1], targets[i * 3 + 2] };
            const Vec3 n = normals != nullptr ? Vec3{ normals[i * 3 + 0], normals[i * 3 + 1], normals[i * 3 + 2] }
                                              : Vec3{ 0.0f, 1.0f, 0.0f };

            float delay = m_delayHash[i] * settings.bondDelaySpread
                        + settings.bondDelayPerHeight * (t.y - settings.centre[1]);
            delay = (std::max)(delay, 0.0f);
            bool active = m_sinceGoalChange >= delay;
            float goal = m_bondGoal;

            // Local hit (stage 5a): goal 0 from the hit until regrow seconds after letting go; afterwards the
            // particle moves straight back toward the body's goal (no second delay).
            // A hit breaks the bond at once (the kick is not eaten by the spring as a slow release would).
            bool hitNow = false;
            bool hitBreak = false;
            if (!m_hitClock.empty() && m_hitClock[i] >= 0.0f)
            {
                const float clock = m_hitClock[i];
                if (m_hitRegrow[i] > 0.0f && clock >= m_hitDelay[i] + m_hitRegrow[i])
                {
                    m_hitClock[i] = -1.0f;
                    active = true;
                }
                else
                {
                    hitNow = true;
                    goal = 0.0f;
                    active = clock >= m_hitDelay[i];
                    if (active && m_hitKicked[i] == 0)
                    {
                        m_hitKicked[i] = 1;
                        hitBreak = true;
                        v += Vec3{ m_hitKick[i * 3 + 0], m_hitKick[i * 3 + 1], m_hitKick[i * 3 + 2] };
                    }
                    m_hitClock[i] = clock + dt;
                }
            }

            float b = hitBreak ? 0.0f : m_bond[i];
            if (active)
            {
                const float maxChange = settings.bondRate * dt;
                const float diff = goal - b;
                b = std::fabs(diff) <= maxChange ? goal : (diff > 0.0f ? b + maxChange : b - maxChange);
            }

            if (!hitNow && m_bondGoal < 0.5f && m_released[i] == 0 && active)
            {
                m_released[i] = 1;
                if (settings.force == MolecularForce::Scatter)
                {
                    v += n * settings.scatterSpeed;
                }
            }

            const float free = 1.0f - b;
            if (free > 0.0f)
            {
                Vec3 a{ 0.0f, -settings.gravity, 0.0f };
                if (settings.force == MolecularForce::Swirl)
                {
                    const float rx = x.x - settings.centre[0];
                    const float rz = x.z - settings.centre[2];
                    const float len = std::sqrt(rx * rx + rz * rz);
                    Vec3 tangent{ 0.0f, 0.0f, 0.0f };
                    if (len > 1e-6f)
                    {
                        tangent = Vec3{ -rz / len, 0.0f, rx / len };
                    }
                    const float speed = (std::min)(settings.swirlRate * len, 6.0f);
                    const Vec3 desired = tangent * speed + Vec3{ 0.0f, settings.swirlRise, 0.0f };
                    a = (desired - v) * 4.0f;
                }
                else if (settings.force == MolecularForce::Wind)
                {
                    // Inertial particle relaxing to the air with drag time 1 / windResponse (the same model as
                    // Voxel::WindDrivenParticles, integrated explicitly here like the other forces).
                    const Vec3 air = wind != nullptr ? Vec3{ wind[i * 3 + 0], wind[i * 3 + 1], wind[i * 3 + 2] }
                                                     : Vec3{ 0.0f, 0.0f, 0.0f };
                    a = (air - v) * settings.windResponse
                      + Vec3{ 0.0f, -settings.gravity * settings.windGravityScale, 0.0f };
                }
                const float dtFree = dt * free;
                v += a * dtFree;
                v = v * std::exp(-settings.drag * dt * free);
                x += v * dtFree;
            }

            if (b > 1e-4f)
            {
                Anim::SimpleSpringDamper(x, v, t, settings.halflife / b, dt);
            }

            if (x.y < settings.floorY)
            {
                x.y = settings.floorY;
                if (v.y < 0.0f)
                {
                    v.y = -v.y * settings.restitution;
                }
                ++(*floorHits);
            }

            m_bond[i] = b;
            m_position[i * 3 + 0] = x.x;
            m_position[i * 3 + 1] = x.y;
            m_position[i * 3 + 2] = x.z;
            m_velocity[i * 3 + 0] = v.x;
            m_velocity[i * 3 + 1] = v.y;
            m_velocity[i * 3 + 2] = v.z;
        }
    }

    float MolecularBody::MaxTargetDistance(const float* targets) const
    {
        float maxDist = 0.0f;
        for (uint32_t i = 0; i < m_count; ++i)
        {
            const float dx = m_position[i * 3 + 0] - targets[i * 3 + 0];
            const float dy = m_position[i * 3 + 1] - targets[i * 3 + 1];
            const float dz = m_position[i * 3 + 2] - targets[i * 3 + 2];
            maxDist = (std::max)(maxDist, std::sqrt(dx * dx + dy * dy + dz * dz));
        }
        return maxDist;
    }

    void MolecularBody::PullTowardGoals(const float* goals, float stiffness, float dt)
    {
        if (!(dt > 0.0f) || goals == nullptr)
        {
            return;
        }
        const float invDt = 1.0f / dt;
        for (uint32_t i = 0; i < m_count; ++i)
        {
            const float share = stiffness * (1.0f - m_bond[i]);
            if (!(share > 0.0f))
            {
                continue;
            }
            for (uint32_t a = 0; a < 3; ++a)
            {
                const float d = (goals[i * 3 + a] - m_position[i * 3 + a]) * share;
                m_position[i * 3 + a] += d;
                m_velocity[i * 3 + a] += d * invDt;
            }
        }
    }
}
