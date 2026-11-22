#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace SasamiEngine::Sample::Cinema
{
    struct CameraKey
    {
        float position[3] = { 0.0f, 0.0f, 0.0f };
        float yaw = 0.0f;     // radians, 0 = +z (Camera convention)
        float pitch = 0.0f;   // radians, + looks down
        // Stage E2-2c timing. time: when the camera passes this key, as a fraction of the lap in (0, 1); < 0 =
        // auto (the lap time between the neighbouring timed keys is shared out by arc length). Key 0 is always
        // passed at 0. ease in [0, 1]: 0 = no slow-down, 1 = the camera stops for an instant at the key.
        float time = -1.0f;
        float ease = 0.0f;
    };

    // Stage E2-1: a closed camera path through the keys, travelled at constant speed.
    // Position: centripetal Catmull-Rom (alpha 0.5, Barry-Goldman pyramid; Yuksel, Schaefer & Keyser 2011:
    // no cusps or self-intersections inside a segment, unlike the uniform variant). Orientation: the same
    // curve over (yaw, pitch) with each key's yaw unwrapped to within pi of the previous one, so the camera
    // never spins the long way round; the parameter is shared with the position.
    // Constant speed: an arc-length table of kSamplesPerSegment chords per segment, inverted by binary search
    // and linear interpolation (the usual reparameterisation, e.g. Eberly, "Moving Along a Curve with Specified
    // Speed"). With fewer than 2 keys Evaluate returns the single key (or nothing).
    class CameraSpline
    {
    public:
        static constexpr uint32_t kSamplesPerSegment = 64;

        void SetKeys(std::vector<CameraKey> keys);
        const std::vector<CameraKey>& Keys() const { return m_keys; }
        void Add(const CameraKey& key) { m_keys.push_back(key); Rebuild(); }
        bool Remove(size_t index);
        // Replaces one key (stage E2-2b gizmo edits). False when index is out of range.
        bool SetKey(size_t index, const CameraKey& key);
        void Clear() { m_keys.clear(); Rebuild(); }

        float Length() const { return m_length; }
        // u in [0, 1) of the lap time (wraps). With every key auto and ease 0 this is uniform in arc length.
        // False when there are no keys.
        bool Evaluate(float u, CameraKey& out) const;
        // Parameter-space evaluation (segment index + local t in [0, 1]), no arc-length mapping.
        CameraKey EvaluateSegment(size_t segment, float t) const;
        // Resolved lap fraction at which key i is passed (auto keys included). 0 for an unknown key.
        float KeyTime(size_t index) const { return index < m_keyTime.size() ? m_keyTime[index] : 0.0f; }
        // Number of explicit key times that were ignored because they were not increasing in (0, 1).
        uint32_t IgnoredTimes() const { return m_ignoredTimes; }

        // Text file: one key per line "x y z yaw pitch [time ease]"; '#' starts a comment. Files without the
        // last two columns load as auto / no ease.
        bool Save(const std::string& path) const;
        bool Load(const std::string& path);

        // CPU checks (keys interpolated, constant speed, yaw unwrap, save/load round trip). Returns the number
        // of passed checks; failed lists the failures.
        static int SelfTest(std::string& failed);

    private:
        void Rebuild();
        void ResolveKeyTimes();
        // Arc length -> segment + local t through the table.
        CameraKey EvaluateAtArc(float arc) const;

        std::vector<CameraKey> m_keys;
        std::vector<float> m_yawUnwrapped;   // per key; the closing segment adds m_yawWrap
        float m_yawWrap = 0.0f;              // multiple of 2 pi accumulated around the loop
        std::vector<float> m_arc;            // cumulative length at each table sample, size segments * N + 1
        float m_length = 0.0f;
        std::vector<float> m_keyTime;        // per key + one closing entry (= 1)
        uint32_t m_ignoredTimes = 0;
    };
}
