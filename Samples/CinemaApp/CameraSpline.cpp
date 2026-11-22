#include "CameraSpline.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace SasamiEngine::Sample::Cinema
{
    namespace
    {
        constexpr float kPi = 3.14159265358979f;
        constexpr float kTwoPi = 2.0f * kPi;
        constexpr int kDims = 5;   // x y z yaw pitch

        struct Vec5
        {
            float v[kDims];
        };

        Vec5 Lerp(const Vec5& a, const Vec5& b, float wa, float wb)
        {
            Vec5 out;
            for (int i = 0; i < kDims; ++i)
            {
                out.v[i] = a.v[i] * wa + b.v[i] * wb;
            }
            return out;
        }

        float Distance3(const Vec5& a, const Vec5& b)
        {
            const float dx = a.v[0] - b.v[0];
            const float dy = a.v[1] - b.v[1];
            const float dz = a.v[2] - b.v[2];
            return std::sqrt(dx * dx + dy * dy + dz * dz);
        }

        // Centripetal knot step; the floor keeps coincident positions (pure turns) from dividing by zero.
        float KnotStep(const Vec5& a, const Vec5& b)
        {
            return (std::max)(std::sqrt(Distance3(a, b)), 1e-3f);
        }

        // Barry-Goldman pyramid between p1 and p2, local t in [0, 1].
        Vec5 CatmullRom(const Vec5& p0, const Vec5& p1, const Vec5& p2, const Vec5& p3, float t)
        {
            const float t0 = 0.0f;
            const float t1 = t0 + KnotStep(p0, p1);
            const float t2 = t1 + KnotStep(p1, p2);
            const float t3 = t2 + KnotStep(p2, p3);
            const float s = t1 + (t2 - t1) * t;
            const Vec5 a1 = Lerp(p0, p1, (t1 - s) / (t1 - t0), (s - t0) / (t1 - t0));
            const Vec5 a2 = Lerp(p1, p2, (t2 - s) / (t2 - t1), (s - t1) / (t2 - t1));
            const Vec5 a3 = Lerp(p2, p3, (t3 - s) / (t3 - t2), (s - t2) / (t3 - t2));
            const Vec5 b1 = Lerp(a1, a2, (t2 - s) / (t2 - t0), (s - t0) / (t2 - t0));
            const Vec5 b2 = Lerp(a2, a3, (t3 - s) / (t3 - t1), (s - t1) / (t3 - t1));
            return Lerp(b1, b2, (t2 - s) / (t2 - t1), (s - t1) / (t2 - t1));
        }

        // Cubic Hermite on [0, 1] with h(0)=0, h(1)=1, h'(0)=v0, h'(1)=v1.
        float EaseHermite(float u, float v0, float v1)
        {
            const float a = v0 + v1 - 2.0f;
            const float b = 3.0f - 2.0f * v0 - v1;
            return ((a * u + b) * u + v0) * u;
        }

        float WrapPi(float a)
        {
            a = std::fmod(a + kPi, kTwoPi);
            if (a < 0.0f)
            {
                a += kTwoPi;
            }
            return a - kPi;
        }
    }

    void CameraSpline::SetKeys(std::vector<CameraKey> keys)
    {
        m_keys = std::move(keys);
        Rebuild();
    }

    bool CameraSpline::Remove(size_t index)
    {
        if (index >= m_keys.size())
        {
            return false;
        }
        m_keys.erase(m_keys.begin() + static_cast<std::ptrdiff_t>(index));
        Rebuild();
        return true;
    }

    bool CameraSpline::SetKey(size_t index, const CameraKey& key)
    {
        if (index >= m_keys.size())
        {
            return false;
        }
        m_keys[index] = key;
        Rebuild();
        return true;
    }

    void CameraSpline::Rebuild()
    {
        const size_t n = m_keys.size();
        m_yawUnwrapped.assign(n, 0.0f);
        m_yawWrap = 0.0f;
        m_arc.clear();
        m_length = 0.0f;
        m_keyTime.clear();
        m_ignoredTimes = 0;
        if (n == 0)
        {
            return;
        }
        m_yawUnwrapped[0] = m_keys[0].yaw;
        for (size_t i = 1; i < n; ++i)
        {
            m_yawUnwrapped[i] = m_yawUnwrapped[i - 1] + WrapPi(m_keys[i].yaw - m_yawUnwrapped[i - 1]);
        }
        // Closing the loop: the key after the last is key 0 again, reached by the short way round.
        const float next = m_yawUnwrapped[n - 1] + WrapPi(m_keys[0].yaw - m_yawUnwrapped[n - 1]);
        m_yawWrap = next - m_yawUnwrapped[0];
        if (n < 2)
        {
            return;
        }

        m_arc.resize(n * kSamplesPerSegment + 1);
        m_arc[0] = 0.0f;
        CameraKey previous = EvaluateSegment(0, 0.0f);
        for (size_t s = 0; s < n; ++s)
        {
            for (uint32_t k = 1; k <= kSamplesPerSegment; ++k)
            {
                const CameraKey current = EvaluateSegment(s, float(k) / float(kSamplesPerSegment));
                const float dx = current.position[0] - previous.position[0];
                const float dy = current.position[1] - previous.position[1];
                const float dz = current.position[2] - previous.position[2];
                const size_t index = s * kSamplesPerSegment + k;
                m_arc[index] = m_arc[index - 1] + std::sqrt(dx * dx + dy * dy + dz * dz);
                previous = current;
            }
        }
        m_length = m_arc.back();
        ResolveKeyTimes();
    }

    void CameraSpline::ResolveKeyTimes()
    {
        const size_t n = m_keys.size();
        // Arc position of each key (segment starts); the closing entry is the full length. A path with no
        // length (pure turns) shares the lap equally between segments instead.
        std::vector<float> arc(n + 1);
        for (size_t i = 0; i <= n; ++i)
        {
            arc[i] = m_length > 1e-6f ? m_arc[i * kSamplesPerSegment] : float(i);
        }
        // Timed anchors: key 0 at 0, the closing key at 1, and every explicit time that increases in (0, 1).
        std::vector<int> anchor(n + 1, 0);
        m_keyTime.assign(n + 1, -1.0f);
        m_keyTime[0] = 0.0f;
        m_keyTime[n] = 1.0f;
        anchor[0] = anchor[n] = 1;
        float last = 0.0f;
        for (size_t i = 1; i < n; ++i)
        {
            const float t = m_keys[i].time;
            if (t < 0.0f)
            {
                continue;
            }
            if (t > last && t < 1.0f)
            {
                m_keyTime[i] = t;
                anchor[i] = 1;
                last = t;
            }
            else
            {
                ++m_ignoredTimes;
            }
        }
        // Auto keys: the time between two anchors goes by arc length.
        size_t a = 0;
        for (size_t b = 1; b <= n; ++b)
        {
            if (!anchor[b])
            {
                continue;
            }
            const float span = arc[b] - arc[a];
            for (size_t i = a + 1; i < b; ++i)
            {
                const float f = span > 0.0f ? (arc[i] - arc[a]) / span : float(i - a) / float(b - a);
                m_keyTime[i] = m_keyTime[a] + f * (m_keyTime[b] - m_keyTime[a]);
            }
            a = b;
        }
    }

    CameraKey CameraSpline::EvaluateAtArc(float target) const
    {
        const size_t n = m_keys.size();
        const auto it = std::upper_bound(m_arc.begin(), m_arc.end(), target);
        const size_t hi = (std::min)(static_cast<size_t>(it - m_arc.begin()), m_arc.size() - 1);
        const size_t lo = hi > 0 ? hi - 1 : 0;
        const float span = m_arc[hi] - m_arc[lo];
        const float f = span > 0.0f ? (target - m_arc[lo]) / span : 0.0f;
        const float sample = float(lo) + f;
        const size_t segment = (std::min)(static_cast<size_t>(sample / float(kSamplesPerSegment)), n - 1);
        const float t = sample / float(kSamplesPerSegment) - float(segment);
        return EvaluateSegment(segment, t);
    }

    CameraKey CameraSpline::EvaluateSegment(size_t segment, float t) const
    {
        const size_t n = m_keys.size();
        CameraKey out;
        if (n == 0)
        {
            return out;
        }
        // Key j of the endless loop (j may be negative or >= n): yaw continues across the wrap.
        const auto keyAt = [&](std::ptrdiff_t j) {
            const std::ptrdiff_t count = static_cast<std::ptrdiff_t>(n);
            std::ptrdiff_t cycles = j / count;
            std::ptrdiff_t k = j % count;
            if (k < 0)
            {
                k += count;
                --cycles;
            }
            const CameraKey& key = m_keys[static_cast<size_t>(k)];
            Vec5 v{ { key.position[0], key.position[1], key.position[2],
                      m_yawUnwrapped[static_cast<size_t>(k)] + float(cycles) * m_yawWrap, key.pitch } };
            return v;
        };
        const std::ptrdiff_t i = static_cast<std::ptrdiff_t>(segment);
        const Vec5 r = CatmullRom(keyAt(i - 1), keyAt(i), keyAt(i + 1), keyAt(i + 2), std::clamp(t, 0.0f, 1.0f));
        out.position[0] = r.v[0];
        out.position[1] = r.v[1];
        out.position[2] = r.v[2];
        out.yaw = WrapPi(r.v[3]);
        out.pitch = r.v[4];
        return out;
    }

    bool CameraSpline::Evaluate(float u, CameraKey& out) const
    {
        const size_t n = m_keys.size();
        if (n == 0)
        {
            return false;
        }
        if (n == 1)
        {
            out = m_keys[0];
            return true;
        }
        u -= std::floor(u);
        // Segment whose key-time interval holds u (m_keyTime is increasing, m_keyTime[n] = 1).
        const auto it = std::upper_bound(m_keyTime.begin(), m_keyTime.end(), u);
        const size_t segment = std::clamp<size_t>(static_cast<size_t>(it - m_keyTime.begin()), 1, n) - 1;
        const float t0 = m_keyTime[segment];
        const float t1 = m_keyTime[segment + 1];
        const float local = t1 > t0 ? std::clamp((u - t0) / (t1 - t0), 0.0f, 1.0f) : 0.0f;
        const float v0 = 1.0f - std::clamp(m_keys[segment].ease, 0.0f, 1.0f);
        const float v1 = 1.0f - std::clamp(m_keys[(segment + 1) % n].ease, 0.0f, 1.0f);
        const float h = (v0 == 1.0f && v1 == 1.0f) ? local : EaseHermite(local, v0, v1);
        if (m_length <= 1e-6f)
        {
            // Every key at one position (only turns): no arc length to follow, so go by segment parameter.
            out = EvaluateSegment(segment, h);
            return true;
        }
        const float a0 = m_arc[segment * kSamplesPerSegment];
        const float a1 = m_arc[(segment + 1) * kSamplesPerSegment];
        out = EvaluateAtArc(a0 + h * (a1 - a0));
        return true;
    }

    bool CameraSpline::Save(const std::string& path) const
    {
        std::ofstream file(path, std::ios::trunc);
        if (!file)
        {
            return false;
        }
        file << "# CinemaApp camera path: x y z yaw pitch (radians) time (lap fraction, -1 = auto) ease\n";
        char line[192];
        for (const CameraKey& key : m_keys)
        {
            std::snprintf(line, sizeof(line), "%.6f %.6f %.6f %.6f %.6f %.6f %.6f\n", key.position[0], key.position[1],
                          key.position[2], key.yaw, key.pitch, key.time, key.ease);
            file << line;
        }
        return static_cast<bool>(file);
    }

    bool CameraSpline::Load(const std::string& path)
    {
        std::ifstream file(path);
        if (!file)
        {
            return false;
        }
        std::vector<CameraKey> keys;
        std::string line;
        while (std::getline(file, line))
        {
            const size_t hash = line.find('#');
            if (hash != std::string::npos)
            {
                line.resize(hash);
            }
            std::istringstream in(line);
            CameraKey key;
            if (in >> key.position[0] >> key.position[1] >> key.position[2] >> key.yaw >> key.pitch)
            {
                float time = -1.0f;
                float ease = 0.0f;
                if (in >> time >> ease)
                {
                    key.time = time;
                    key.ease = ease;
                }
                keys.push_back(key);
            }
        }
        SetKeys(std::move(keys));
        return true;
    }

    int CameraSpline::SelfTest(std::string& failed)
    {
        int passed = 0;
        const auto check = [&](bool ok, const char* name) {
            if (ok)
            {
                ++passed;
            }
            else
            {
                failed += failed.empty() ? name : std::string(",") + name;
            }
        };

        // Twelve slightly uneven keys on a circle of radius 10 (30 deg +- 6 deg apart), yaw tangent to it.
        // Catmull-Rom is not exact on a circle: measured 0.108 m (1.1%) inward bulge, length within 0.5%.
        CameraSpline spline;
        const float angles[] = { 0.0f, 0.55f, 1.02f, 1.60f, 2.05f, 2.66f, 3.12f, 3.70f, 4.15f, 4.75f, 5.20f, 5.78f };
        std::vector<CameraKey> keys;
        for (float a : angles)
        {
            CameraKey k;
            k.position[0] = 10.0f * std::cos(a);
            k.position[1] = 2.0f;
            k.position[2] = 10.0f * std::sin(a);
            k.yaw = WrapPi(-a);
            k.pitch = 0.1f;
            keys.push_back(k);
        }
        spline.SetKeys(keys);

        // 1. Interpolating: segment starts are the keys.
        float keyErr = 0.0f;
        for (size_t i = 0; i < keys.size(); ++i)
        {
            const CameraKey p = spline.EvaluateSegment(i, 0.0f);
            for (int c = 0; c < 3; ++c)
            {
                keyErr = (std::max)(keyErr, std::fabs(p.position[c] - keys[i].position[c]));
            }
            keyErr = (std::max)(keyErr, std::fabs(WrapPi(p.yaw - keys[i].yaw)));
        }
        check(keyErr < 1e-4f, "keys");

        // 2. Close to the circle and 3. length close to 2 pi r.
        float radiusErr = 0.0f;
        for (int i = 0; i < 400; ++i)
        {
            CameraKey p;
            spline.Evaluate(float(i) / 400.0f, p);
            radiusErr = (std::max)(radiusErr, std::fabs(std::hypot(p.position[0], p.position[2]) - 10.0f));
        }
        char measured[64];
        std::snprintf(measured, sizeof(measured), "circle(%.4f)", radiusErr);
        check(radiusErr < 0.15f, measured);
        std::snprintf(measured, sizeof(measured), "length(%.3f)", spline.Length());
        check(std::fabs(spline.Length() - kTwoPi * 10.0f) < 0.005f * kTwoPi * 10.0f, measured);

        // 4. Constant speed: equal steps in u give equal chord lengths (within 2%).
        float minStep = 1e30f;
        float maxStep = 0.0f;
        CameraKey prev;
        spline.Evaluate(0.0f, prev);
        for (int i = 1; i <= 200; ++i)
        {
            CameraKey p;
            spline.Evaluate(float(i) / 200.0f, p);
            const float d = std::sqrt((p.position[0] - prev.position[0]) * (p.position[0] - prev.position[0]) +
                                      (p.position[1] - prev.position[1]) * (p.position[1] - prev.position[1]) +
                                      (p.position[2] - prev.position[2]) * (p.position[2] - prev.position[2]));
            minStep = (std::min)(minStep, d);
            maxStep = (std::max)(maxStep, d);
            prev = p;
        }
        check(maxStep < 1.02f * minStep, "speed");

        // 5. Closed: u = 0 and u -> 1 meet.
        CameraKey head;
        CameraKey tail;
        spline.Evaluate(0.0f, head);
        spline.Evaluate(0.99999f, tail);
        check(std::fabs(head.position[0] - tail.position[0]) < 1e-2f && std::fabs(head.position[2] - tail.position[2]) < 1e-2f,
              "closed");

        // 6. Yaw unwrap: keys at +3.0 and -3.0 rad turn through pi (0.28 rad), not through 0 (6 rad).
        CameraSpline turn;
        std::vector<CameraKey> turnKeys(2);
        turnKeys[0].yaw = 3.0f;
        turnKeys[1].position[2] = 5.0f;
        turnKeys[1].yaw = -3.0f;
        turn.SetKeys(turnKeys);
        float maxYawStep = 0.0f;
        CameraKey last = turn.EvaluateSegment(0, 0.0f);
        for (int i = 1; i <= 50; ++i)
        {
            const CameraKey p = turn.EvaluateSegment(0, float(i) / 50.0f);
            maxYawStep = (std::max)(maxYawStep, std::fabs(WrapPi(p.yaw - last.yaw)));
            last = p;
        }
        const CameraKey mid = turn.EvaluateSegment(0, 0.5f);
        check(maxYawStep < 0.05f && std::fabs(std::fabs(mid.yaw) - kPi) < 0.2f, "yawUnwrap");

        // 7. Pure rotation keys (one position) still evaluate.
        CameraSpline still;
        std::vector<CameraKey> stillKeys(3);
        stillKeys[1].yaw = 1.0f;
        stillKeys[2].yaw = 2.0f;
        still.SetKeys(stillKeys);
        CameraKey s;
        check(still.Evaluate(0.5f, s) && std::isfinite(s.yaw), "rotationOnly");

        // 9. Explicit time: key 3 passed at lap fraction 0.5 (auto would be ~0.13 on this circle) and key 6
        // (auto) then lies between 0.5 and 1 by arc length.
        CameraSpline timed;
        std::vector<CameraKey> timedKeys = keys;
        timedKeys[3].time = 0.5f;
        timed.SetKeys(timedKeys);
        CameraKey atHalf;
        timed.Evaluate(0.5f, atHalf);
        float timeErr = 0.0f;
        for (int c = 0; c < 3; ++c)
        {
            timeErr = (std::max)(timeErr, std::fabs(atHalf.position[c] - keys[3].position[c]));
        }
        check(timeErr < 1e-3f && timed.KeyTime(6) > 0.5f && timed.KeyTime(6) < 1.0f && timed.IgnoredTimes() == 0,
              "keyTime");

        // 10. Ease 1 on key 3: the camera nearly stops there (a step of 1e-3 lap around the key moves far less
        // than the same step mid-segment) and is still at the key at its time.
        timedKeys[3].ease = 1.0f;
        timed.SetKeys(timedKeys);
        const auto stepLength = [&](float u) {
            CameraKey p;
            CameraKey q;
            timed.Evaluate(u - 5e-4f, p);
            timed.Evaluate(u + 5e-4f, q);
            return std::hypot(std::hypot(q.position[0] - p.position[0], q.position[1] - p.position[1]),
                              q.position[2] - p.position[2]);
        };
        CameraKey atKey;
        timed.Evaluate(0.5f, atKey);
        const float nearKey = stepLength(0.5f);
        const float midSegment = stepLength(0.5f * (timed.KeyTime(3) + timed.KeyTime(4)));
        std::snprintf(measured, sizeof(measured), "ease(%.5f/%.5f)", nearKey, midSegment);
        check(nearKey < 0.01f * midSegment && std::fabs(atKey.position[0] - keys[3].position[0]) < 1e-3f, measured);

        // 11. Times that do not increase are ignored (auto instead), and the lap stays monotone in time.
        std::vector<CameraKey> badKeys = keys;
        badKeys[2].time = 0.6f;
        badKeys[4].time = 0.3f;
        CameraSpline bad;
        bad.SetKeys(badKeys);
        bool increasing = true;
        for (size_t i = 0; i < badKeys.size(); ++i)
        {
            increasing = increasing && bad.KeyTime(i + 1) > bad.KeyTime(i);
        }
        check(bad.IgnoredTimes() == 1 && increasing && std::fabs(bad.KeyTime(2) - 0.6f) < 1e-6f, "badTimes");

        // 8. Save / load round trip (12 below checks time / ease).
        const std::string path = (std::filesystem::temp_directory_path() / "CameraSpline_selftest.tmp").string();
        CameraSpline loaded;
        const bool io = spline.Save(path) && loaded.Load(path) && loaded.Keys().size() == keys.size();
        float ioErr = 0.0f;
        if (io)
        {
            for (size_t i = 0; i < keys.size(); ++i)
            {
                ioErr = (std::max)(ioErr, std::fabs(loaded.Keys()[i].position[0] - keys[i].position[0]));
                ioErr = (std::max)(ioErr, std::fabs(loaded.Keys()[i].yaw - keys[i].yaw));
            }
        }
        std::remove(path.c_str());
        check(io && ioErr < 1e-5f, "saveLoad");

        // 12. Time and ease survive the file.
        CameraSpline timedLoaded;
        const bool timedIo = timed.Save(path) && timedLoaded.Load(path) && timedLoaded.Keys().size() == keys.size();
        std::remove(path.c_str());
        check(timedIo && std::fabs(timedLoaded.Keys()[3].time - 0.5f) < 1e-6f && timedLoaded.Keys()[3].ease == 1.0f &&
                  timedLoaded.Keys()[5].time < 0.0f,
              "saveLoadTiming");
        return passed;
    }
}
