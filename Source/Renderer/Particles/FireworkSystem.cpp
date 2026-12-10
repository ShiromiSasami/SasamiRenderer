#include "Renderer/Particles/FireworkSystem.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace SasamiEngine::inline Renderer
{
    namespace
    {
        constexpr uint32_t kKMeansIterations = 4;
        constexpr uint32_t kMaxLightsPerShell = 8;
        // Stars are clustered by where they are heading, pos + vel * kLookAhead s: at the burst every star sits on
        // the same point, and clustering by position alone would put them all into one cluster for the first frames.
        constexpr float kLookAhead = 0.3f;
        // Input bounds (debug pipe values reach these unchecked beyond finiteness).
        constexpr float kMinAutoInterval = 0.05f;   // s; with dt <= 0.1 at most 2 launches per Update
        constexpr float kMaxHeight = 1000.0f;       // m
        constexpr float kMaxGravity = 100.0f;       // m/s^2

        // Deterministic [0, 1) from an integer (PCG hash), so a launch number always gives the same shell.
        float Hash01(uint32_t v)
        {
            uint32_t state = v * 747796405u + 2891336453u;
            uint32_t word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
            word = (word >> 22u) ^ word;
            return float(word >> 8) / float(1u << 24);
        }

        void HueToRgb(float hue, float out[3])
        {
            // Saturated hue mixed with 25 % white: pure primaries read as flat on an HDR sprite.
            const float h = (hue - std::floor(hue)) * 6.0f;
            const float x = 1.0f - std::fabs(std::fmod(h, 2.0f) - 1.0f);
            float r = 0, g = 0, b = 0;
            if (h < 1)      { r = 1; g = x; }
            else if (h < 2) { r = x; g = 1; }
            else if (h < 3) { g = 1; b = x; }
            else if (h < 4) { g = x; b = 1; }
            else if (h < 5) { r = x; b = 1; }
            else            { r = 1; b = x; }
            out[0] = 0.75f * r + 0.25f;
            out[1] = 0.75f * g + 0.25f;
            out[2] = 0.75f * b + 0.25f;
        }

        float DistanceSq(const float a[3], const float b[3])
        {
            const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
            return dx * dx + dy * dy + dz * dz;
        }
    }

    void FireworkSystem::Launch(const float origin[3], float height, const float color[3])
    {
        Shell shell;
        for (int c = 0; c < 3; ++c) {
            shell.color[c] = (std::max)(color[c], 0.0f);
            shell.rocket.pos[c] = origin[c];
            shell.rocket.vel[c] = 0.0f;
        }
        // Ballistic rise without drag: v0 = sqrt(2 g h) reaches the apex h after v0 / g seconds.
        // Clamped so v0 and burstAt stay finite for any finite input (a shell that never bursts is never removed).
        const float g = std::clamp(m_settings.gravity, 0.1f, kMaxGravity);
        const float v0 = std::sqrt(2.0f * g * std::clamp(height, 0.0f, kMaxHeight));
        shell.rocket.vel[1] = v0;
        shell.gravity = g;
        shell.burstAt = v0 / g;
        shell.seed = ++m_launchCount;
        m_shells.push_back(std::move(shell));
    }

    void FireworkSystem::SetAuto(float interval, const float centre[3], float halfExtent, float height)
    {
        // 0 = off; anything else is at least kMinAutoInterval so the launch loop in Update stays bounded.
        m_autoInterval = interval > 0.0f ? (std::max)(interval, kMinAutoInterval) : 0.0f;
        for (int c = 0; c < 3; ++c) {
            m_autoCentre[c] = centre[c];
        }
        m_autoHalfExtent = (std::max)(halfExtent, 0.0f);
        m_autoHeight = (std::max)(height, 0.0f);
        m_autoTimer = 0.0f;
    }

    void FireworkSystem::Clear()
    {
        m_shells.clear();
        m_autoInterval = 0.0f;
    }

    float FireworkSystem::StarBrightness(const Star& star) const
    {
        const float life = (std::max)(m_settings.starLife, 1e-3f);
        const float fade = (std::max)(1.0f - star.age / life, 0.0f);
        return fade * fade;
    }

    uint32_t FireworkSystem::LiveStarCount() const
    {
        uint32_t count = 0;
        for (const Shell& shell : m_shells) {
            count += shell.burst ? static_cast<uint32_t>(shell.stars.size()) : 1u;
        }
        return count;
    }

    void FireworkSystem::Burst(Shell& shell)
    {
        shell.burst = true;
        const uint32_t room = m_settings.maxStars > LiveStarCount() ? m_settings.maxStars - LiveStarCount() : 0u;
        const uint32_t n = (std::min)(m_settings.starCount, room);
        shell.stars.resize(n);
        // Fibonacci sphere: even coverage without clumps; a per-shell phase and tilt keep shells from matching.
        const float golden = std::numbers::pi_v<float> * (3.0f - std::sqrt(5.0f));
        const float phase = Hash01(shell.seed * 3u + 0u) * 2.0f * std::numbers::pi_v<float>;
        const float tilt = (Hash01(shell.seed * 3u + 1u) - 0.5f) * 0.6f;
        const float ct = std::cos(tilt), st = std::sin(tilt);
        for (uint32_t i = 0; i < n; ++i) {
            const float y = 1.0f - 2.0f * (float(i) + 0.5f) / float(n);
            const float r = std::sqrt((std::max)(1.0f - y * y, 0.0f));
            const float a = phase + golden * float(i);
            const float dir[3] = { r * std::cos(a), y * ct - r * std::sin(a) * st, y * st + r * std::sin(a) * ct };
            const float speed = m_settings.starSpeed * (0.9f + 0.2f * Hash01(shell.seed * 7919u + i));
            Star& star = shell.stars[i];
            for (int c = 0; c < 3; ++c) {
                star.pos[c] = shell.rocket.pos[c];
                star.vel[c] = shell.rocket.vel[c] + dir[c] * speed;
            }
            star.age = 0.0f;
        }
        shell.centres.clear();
    }

    void FireworkSystem::Update(float dt)
    {
        dt = std::clamp(dt, 0.0f, 0.1f);
        if (m_autoInterval > 0.0f) {
            m_autoTimer += dt;
            while (m_autoTimer >= m_autoInterval) {
                m_autoTimer -= m_autoInterval;
                const uint32_t k = m_launchCount + 1u;
                const float origin[3] = {
                    m_autoCentre[0] + (Hash01(k * 5u + 0u) * 2.0f - 1.0f) * m_autoHalfExtent,
                    m_autoCentre[1],
                    m_autoCentre[2] + (Hash01(k * 5u + 1u) * 2.0f - 1.0f) * m_autoHalfExtent,
                };
                float color[3];
                HueToRgb(Hash01(k * 5u + 2u), color);
                Launch(origin, m_autoHeight * (0.8f + 0.4f * Hash01(k * 5u + 3u)), color);
            }
        }

        const float g = m_settings.gravity;
        const float damp = std::exp(-(std::max)(m_settings.drag, 0.0f) * dt);
        for (Shell& shell : m_shells) {
            shell.time += dt;
            if (!shell.burst) {
                // Exact ballistic step to the burst time, so the apex does not depend on the frame rate.
                const float step = (std::min)(dt, (std::max)(shell.burstAt - (shell.time - dt), 0.0f));
                shell.rocket.pos[0] += shell.rocket.vel[0] * step;
                // The gravity fixed at launch, so burstAt stays the apex even if the setting changes mid-flight.
                shell.rocket.pos[1] += shell.rocket.vel[1] * step - 0.5f * shell.gravity * step * step;
                shell.rocket.pos[2] += shell.rocket.vel[2] * step;
                shell.rocket.vel[1] -= shell.gravity * step;
                if (shell.time >= shell.burstAt) {
                    Burst(shell);
                }
            } else {
                for (Star& star : shell.stars) {
                    star.vel[0] *= damp;
                    star.vel[1] = star.vel[1] * damp - g * dt;
                    star.vel[2] *= damp;
                    for (int c = 0; c < 3; ++c) {
                        star.pos[c] += star.vel[c] * dt;
                    }
                    star.age += dt;
                }
                const float life = m_settings.starLife;
                shell.stars.erase(std::remove_if(shell.stars.begin(), shell.stars.end(),
                                                 [life](const Star& s) { return s.age >= life; }),
                                  shell.stars.end());
            }
        }
        m_shells.erase(std::remove_if(m_shells.begin(), m_shells.end(),
                                      [](const Shell& s) { return s.burst && s.stars.empty(); }),
                       m_shells.end());
        for (Shell& shell : m_shells) {
            Aggregate(shell);
        }
    }

    void FireworkSystem::Aggregate(Shell& shell) const
    {
        shell.lights.clear();
        const float perStar = m_settings.shellIntensity / float((std::max)(m_settings.starCount, 1u));
        if (!shell.burst) {
            RenderPointLight light;
            for (int c = 0; c < 3; ++c) {
                light.pos[c] = shell.rocket.pos[c];
                light.color[c] = shell.color[c];
            }
            light.intensity = kShellBrightness * perStar;
            light.range = m_settings.lightRange;
            shell.lights.push_back(light);
            return;
        }

        const size_t n = shell.stars.size();
        const uint32_t k = static_cast<uint32_t>((std::min<size_t>)(
            std::clamp(m_settings.lightsPerShell, 1u, kMaxLightsPerShell), n));
        if (k == 0) {
            return;
        }
        // Clustering runs on the heading points; the centres (kept for the warm start) live in that space too.
        std::vector<float> heading(n * 3);
        for (size_t i = 0; i < n; ++i) {
            const Star& star = shell.stars[i];
            for (int c = 0; c < 3; ++c) {
                heading[i * 3 + c] = star.pos[c] + star.vel[c] * kLookAhead;
            }
        }
        const auto nearest = [&](size_t i) {
            uint32_t best = 0;
            float bestD = DistanceSq(&heading[i * 3], &shell.centres[0]);
            for (uint32_t j = 1; j < k; ++j) {
                const float d = DistanceSq(&heading[i * 3], &shell.centres[size_t(j) * 3]);
                if (d < bestD) {
                    bestD = d;
                    best = j;
                }
            }
            return best;
        };
        if (shell.centres.size() != size_t(k) * 3) {
            shell.centres.resize(size_t(k) * 3);
            for (uint32_t j = 0; j < k; ++j) {
                std::copy_n(&heading[(size_t(j) * n / k) * 3], 3, &shell.centres[size_t(j) * 3]);
            }
        }

        std::vector<float> sum(size_t(k) * 4, 0.0f);   // weighted x, y, z, weight
        for (uint32_t iter = 0; iter < kKMeansIterations; ++iter) {
            std::fill(sum.begin(), sum.end(), 0.0f);
            for (size_t i = 0; i < n; ++i) {
                const uint32_t best = nearest(i);
                // A small floor keeps fully faded stars from leaving a cluster without a centroid.
                const float w = StarBrightness(shell.stars[i]) + 1e-6f;
                for (int c = 0; c < 3; ++c) {
                    sum[size_t(best) * 4 + c] += heading[i * 3 + c] * w;
                }
                sum[size_t(best) * 4 + 3] += w;
            }
            for (uint32_t j = 0; j < k; ++j) {
                const float w = sum[size_t(j) * 4 + 3];
                if (w > 0.0f) {
                    for (int c = 0; c < 3; ++c) {
                        shell.centres[size_t(j) * 3 + c] = sum[size_t(j) * 4 + c] / w;
                    }
                }
            }
        }

        // Final assignment against the last centres. Each light sits at its members' brightness-weighted
        // position (where the stars are now, not where they head); range grows by their spread around it.
        std::vector<uint32_t> owner(n);
        std::vector<float> acc(size_t(k) * 4, 0.0f);   // weighted x, y, z, brightness
        for (size_t i = 0; i < n; ++i) {
            owner[i] = nearest(i);
            const Star& star = shell.stars[i];
            const float b = StarBrightness(star);
            for (int c = 0; c < 3; ++c) {
                acc[size_t(owner[i]) * 4 + c] += star.pos[c] * b;
            }
            acc[size_t(owner[i]) * 4 + 3] += b;
        }
        std::vector<float> spread(k, 0.0f);
        for (size_t i = 0; i < n; ++i) {
            const float b = acc[size_t(owner[i]) * 4 + 3];
            if (b > 0.0f) {
                const float centroid[3] = { acc[size_t(owner[i]) * 4] / b, acc[size_t(owner[i]) * 4 + 1] / b,
                                            acc[size_t(owner[i]) * 4 + 2] / b };
                spread[owner[i]] += StarBrightness(shell.stars[i]) * DistanceSq(shell.stars[i].pos, centroid);
            }
        }
        for (uint32_t j = 0; j < k; ++j) {
            const float b = acc[size_t(j) * 4 + 3];
            if (b <= 0.0f) {
                continue;
            }
            RenderPointLight light;
            for (int c = 0; c < 3; ++c) {
                light.pos[c] = acc[size_t(j) * 4 + c] / b;
                light.color[c] = shell.color[c];
            }
            light.intensity = b * perStar;
            light.range = m_settings.lightRange + std::sqrt(spread[j] / b);
            shell.lights.push_back(light);
        }
    }

    void FireworkSystem::AppendLights(std::vector<RenderPointLight>& out) const
    {
        for (const Shell& shell : m_shells) {
            out.insert(out.end(), shell.lights.begin(), shell.lights.end());
        }
    }

    uint32_t FireworkSystem::BuildSpriteVertices(std::vector<Vertex>& vertices, uint32_t capacity) const
    {
        vertices.resize(size_t(capacity) * 4);
        uint32_t written = 0;
        const auto emit = [&](const Star& star, const float color[3], float brightness) {
            if (written >= capacity) {
                return;
            }
            // FireworkSprite_VS: position = centre, normal = velocity (streak), color.rgb = HDR emission,
            // color.a = radius, uv = (brightness, 0).
            Vertex* v = &vertices[size_t(written) * 4];
            for (int i = 0; i < 4; ++i) {
                for (int c = 0; c < 3; ++c) {
                    v[i].position[c] = star.pos[c];
                    v[i].normal[c] = star.vel[c];
                    v[i].color[c] = color[c] * brightness * m_settings.spriteGain;
                }
                v[i].color[3] = m_settings.spriteSize;
                v[i].uv[0] = brightness;
                v[i].uv[1] = 0.0f;
            }
            ++written;
        };
        for (const Shell& shell : m_shells) {
            if (!shell.burst) {
                emit(shell.rocket, shell.color, 0.5f);
                continue;
            }
            for (const Star& star : shell.stars) {
                emit(star, shell.color, StarBrightness(star));
            }
        }
        return written;
    }

    FireworkSystem::Stats FireworkSystem::GetStats() const
    {
        Stats stats;
        const float perStar = m_settings.shellIntensity / float((std::max)(m_settings.starCount, 1u));
        stats.shells = static_cast<uint32_t>(m_shells.size());
        stats.stars = LiveStarCount();
        for (const Shell& shell : m_shells) {
            stats.lights += static_cast<uint32_t>(shell.lights.size());
            for (const RenderPointLight& light : shell.lights) {
                stats.lightIntensity += light.intensity;
            }
            if (!shell.burst) {
                stats.starBrightness += kShellBrightness * perStar;
                continue;
            }
            for (const Star& star : shell.stars) {
                stats.starBrightness += StarBrightness(star) * perStar;
            }
        }
        return stats;
    }

    bool FireworkSystem::SelfTest(std::string& report)
    {
        bool allOk = true;
        const auto check = [&](const char* name, bool ok, const std::string& detail) {
            report += std::string(report.empty() ? "" : " ") + name + "=" + (ok ? "OK" : "NG");
            if (!ok) {
                report += "(" + detail + ")";
            }
            allOk = allOk && ok;
        };
        const float origin[3] = { 0.0f, 0.0f, 0.0f };
        const float color[3] = { 1.0f, 0.5f, 0.2f };
        const float frame = 1.0f / 60.0f;

        // One shell, stepped to just after its burst and then to half its stars' life.
        const auto run = [&](float secondsAfterBurst, FireworkSystem& fw) {
            fw.Launch(origin, 20.0f, color);
            const float burstAt = fw.m_shells.front().burstAt;
            for (float t = 0.0f; t < burstAt + secondsAfterBurst; t += frame) {
                fw.Update(frame);
            }
        };

        FireworkSystem fresh;
        run(2.0f * frame, fresh);
        const Stats s0 = fresh.GetStats();
        const Settings& set = fresh.m_settings;
        check("burstLights", s0.lights == set.lightsPerShell, std::to_string(s0.lights));
        check("burstEnergy", s0.lightIntensity > 0.9f * set.shellIntensity && s0.lightIntensity <= set.shellIntensity * 1.0001f,
              std::to_string(s0.lightIntensity));
        const float apex = fresh.m_shells.empty() ? 0.0f : fresh.m_shells.front().stars.front().pos[1];
        check("apex", std::fabs(apex - 20.0f) < 0.5f, std::to_string(apex));

        FireworkSystem mid;
        run(0.5f * set.starLife, mid);
        const Stats s1 = mid.GetStats();
        const float relErr = std::fabs(s1.lightIntensity - s1.starBrightness) / (std::max)(s1.starBrightness, 1e-6f);
        check("energyConserved", relErr < 1e-4f, std::to_string(s1.lightIntensity) + " vs " + std::to_string(s1.starBrightness));
        check("faded", s1.lightIntensity < 0.5f * s0.lightIntensity, std::to_string(s1.lightIntensity));
        // Light centroids stay inside the cloud: no farther from the burst point than a star can travel.
        float farthest = 0.0f;
        std::vector<RenderPointLight> lights;
        mid.AppendLights(lights);
        const float burstPoint[3] = { 0.0f, 20.0f, 0.0f };
        for (const RenderPointLight& light : lights) {
            farthest = (std::max)(farthest, std::sqrt(DistanceSq(light.pos, burstPoint)));
        }
        const float reach = set.starSpeed * 1.1f / set.drag + set.gravity / set.drag * set.starLife;
        check("lightsInCloud", !lights.empty() && farthest <= reach, std::to_string(farthest));
        // Distinct clusters: k-means seeds must not collapse into one point.
        float minGap = 1e30f;
        for (size_t a = 0; a < lights.size(); ++a) {
            for (size_t b = a + 1; b < lights.size(); ++b) {
                minGap = (std::min)(minGap, std::sqrt(DistanceSq(lights[a].pos, lights[b].pos)));
            }
        }
        check("clustersDistinct", lights.size() >= 2 && minGap > 0.5f, std::to_string(minGap));

        FireworkSystem again;
        run(0.5f * set.starLife, again);
        std::vector<RenderPointLight> lights2;
        again.AppendLights(lights2);
        bool same = lights.size() == lights2.size();
        for (size_t i = 0; same && i < lights.size(); ++i) {
            same = lights[i].pos[0] == lights2[i].pos[0] && lights[i].pos[1] == lights2[i].pos[1] &&
                   lights[i].pos[2] == lights2[i].pos[2] && lights[i].intensity == lights2[i].intensity;
        }
        check("deterministic", same, "");

        FireworkSystem done;
        run(set.starLife + 0.1f, done);
        const Stats s2 = done.GetStats();
        check("expired", s2.shells == 0 && s2.lights == 0, std::to_string(s2.shells));

        FireworkSystem capped;
        capped.m_settings.maxStars = 100;
        run(2.0f * frame, capped);
        check("maxStars", capped.GetStats().stars == 100, std::to_string(capped.GetStats().stars));
        return allOk;
    }
}
