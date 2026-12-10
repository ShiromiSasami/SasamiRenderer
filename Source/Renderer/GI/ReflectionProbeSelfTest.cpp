// CPU selftest of ReflectionProbeMath (render.probe selftest): cube face bases and cameras, box projection,
// fade weight, and the probe set (slots, capture queue, smallest-first packing). No GPU involved.
#include "Renderer/GI/ReflectionProbeSelfTest.h"

#include "Renderer/GI/ReflectionProbeMath.h"
#include "Renderer/GI/ReflectionProbeSet.h"

#include <cmath>
#include <sstream>
#include <string>

namespace SasamiEngine::inline Renderer
{
    namespace
    {
        constexpr float BASIS_TOLERANCE = 1.0e-6f;
        constexpr float PROJECTION_TOLERANCE = 1.0e-4f;
        constexpr float BOX_TOLERANCE = 1.0e-5f;

        struct CheckState
        {
            int count = 0;
            std::ostringstream error;
            bool failed = false;
        };

        float Dot3(const float a[3], const float b[3])
        {
            return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
        }

        void Cross3(const float a[3], const float b[3], float out[3])
        {
            out[0] = a[1] * b[2] - a[2] * b[1];
            out[1] = a[2] * b[0] - a[0] * b[2];
            out[2] = a[0] * b[1] - a[1] * b[0];
        }

        bool NearlyEqual(float a, float b, float tolerance)
        {
            return std::fabs(a - b) <= tolerance;
        }

        // Counts one check; on failure records the message and returns false.
        bool Expect(CheckState& state, bool ok, const std::string& what)
        {
            ++state.count;
            if (!ok && !state.failed)
            {
                state.failed = true;
                state.error << what;
            }
            return ok;
        }

        bool CheckFaceBases(CheckState& state)
        {
            bool axisSeen[6] = { false, false, false, false, false, false };
            for (uint32_t face = 0; face < 6; ++face)
            {
                float right[3];
                float up[3];
                float forward[3];
                ReflectionProbeMath::CubeFaceBasis(face, right, up, forward);

                std::ostringstream label;
                label << "face " << face << " basis: ";
                const float lengthRight = std::sqrt(Dot3(right, right));
                const float lengthUp = std::sqrt(Dot3(up, up));
                const float lengthForward = std::sqrt(Dot3(forward, forward));
                if (!Expect(state,
                            NearlyEqual(lengthRight, 1.0f, BASIS_TOLERANCE) && NearlyEqual(lengthUp, 1.0f, BASIS_TOLERANCE)
                                && NearlyEqual(lengthForward, 1.0f, BASIS_TOLERANCE),
                            (label.str() + "not unit length")))
                {
                    return false;
                }

                const float dotRU = Dot3(right, up);
                const float dotRF = Dot3(right, forward);
                const float dotUF = Dot3(up, forward);
                if (!Expect(state,
                            NearlyEqual(dotRU, 0.0f, BASIS_TOLERANCE) && NearlyEqual(dotRF, 0.0f, BASIS_TOLERANCE)
                                && NearlyEqual(dotUF, 0.0f, BASIS_TOLERANCE),
                            (label.str() + "not orthogonal")))
                {
                    return false;
                }

                float crossUF[3];
                Cross3(up, forward, crossUF);
                if (!Expect(state,
                            NearlyEqual(crossUF[0], right[0], BASIS_TOLERANCE) && NearlyEqual(crossUF[1], right[1], BASIS_TOLERANCE)
                                && NearlyEqual(crossUF[2], right[2], BASIS_TOLERANCE),
                            (label.str() + "cross(up, forward) != right")))
                {
                    return false;
                }

                int axisIndex = -1;
                for (int axis = 0; axis < 3; ++axis)
                {
                    if (NearlyEqual(std::fabs(forward[axis]), 1.0f, BASIS_TOLERANCE))
                    {
                        axisIndex = axis * 2 + (forward[axis] < 0.0f ? 1 : 0);
                    }
                }
                if (!Expect(state, axisIndex >= 0 && !axisSeen[axisIndex], (label.str() + "forward is not a unique axis direction")))
                {
                    return false;
                }
                axisSeen[axisIndex] = true;
            }
            return Expect(state, true, "");
        }

        bool CheckFaceProjection(CheckState& state)
        {
            constexpr uint32_t FACE_SIZE = 16;
            const float position[3] = { 1.0f, 2.0f, 3.0f };
            const uint32_t texels[6][2] = { { 0, 0 }, { 15, 0 }, { 0, 15 }, { 15, 15 }, { 8, 8 }, { 7, 7 } };

            for (uint32_t face = 0; face < 6; ++face)
            {
                const RenderCameraProxy proxy = ReflectionProbeMath::BuildFaceCameraProxy(face, position, 0.05f, 100.0f);
                const float* m = proxy.viewProjection;
                for (const auto& texel : texels)
                {
                    float dir[3];
                    ReflectionProbeMath::CubemapTexelDirection(face, texel[0], texel[1], FACE_SIZE, dir);
                    const float p[4] = { position[0] + dir[0] * 5.0f, position[1] + dir[1] * 5.0f, position[2] + dir[2] * 5.0f, 1.0f };

                    float clip[4];
                    for (int j = 0; j < 4; ++j)
                    {
                        clip[j] = p[0] * m[j] + p[1] * m[4 + j] + p[2] * m[8 + j] + p[3] * m[12 + j];
                    }

                    std::ostringstream label;
                    label << "face " << face << " texel (" << texel[0] << "," << texel[1] << "): ";
                    if (!Expect(state, clip[3] > 0.0f, label.str() + "w <= 0 w=" + std::to_string(clip[3])))
                    {
                        return false;
                    }

                    const float ndcX = clip[0] / clip[3];
                    const float ndcY = clip[1] / clip[3];
                    const float ndcZ = clip[2] / clip[3];
                    const float wantX = ((static_cast<float>(texel[0]) + 0.5f) / static_cast<float>(FACE_SIZE)) * 2.0f - 1.0f;
                    const float wantY = -(((static_cast<float>(texel[1]) + 0.5f) / static_cast<float>(FACE_SIZE)) * 2.0f - 1.0f);

                    std::ostringstream detail;
                    detail << label.str() << "ndc=(" << ndcX << "," << ndcY << "," << ndcZ << ") want=(" << wantX << "," << wantY << ")";
                    if (!Expect(state,
                                NearlyEqual(ndcX, wantX, PROJECTION_TOLERANCE) && NearlyEqual(ndcY, wantY, PROJECTION_TOLERANCE),
                                detail.str()))
                    {
                        return false;
                    }
                    if (!Expect(state, ndcZ > 0.0f && ndcZ < 1.0f, label.str() + "ndc z outside (0,1) z=" + std::to_string(ndcZ)))
                    {
                        return false;
                    }
                }
            }
            return true;
        }

        bool CheckBoxProjection(CheckState& state)
        {
            const float boxMin[3] = { -1.0f, -1.0f, -1.0f };
            const float boxMax[3] = { 1.0f, 1.0f, 1.0f };
            const float probe[3] = { 0.0f, 0.0f, 0.0f };

            {
                const float p[3] = { 0.5f, 0.0f, 0.0f };
                const float r[3] = { 1.0f, 0.0f, 0.0f };
                float h[3];
                ReflectionProbeMath::BoxProjectDirection(p, r, boxMin, boxMax, probe, h);
                std::ostringstream detail;
                detail << "box axis hit (" << h[0] << "," << h[1] << "," << h[2] << ") want (1,0,0)";
                if (!Expect(state,
                            NearlyEqual(h[0], 1.0f, BOX_TOLERANCE) && NearlyEqual(h[1], 0.0f, BOX_TOLERANCE)
                                && NearlyEqual(h[2], 0.0f, BOX_TOLERANCE),
                            detail.str()))
                {
                    return false;
                }
            }

            {
                const float p[3] = { 0.0f, 0.0f, 0.0f };
                const float inv = 1.0f / std::sqrt(2.0f);
                const float r[3] = { inv, inv, 0.0f };
                float h[3];
                ReflectionProbeMath::BoxProjectDirection(p, r, boxMin, boxMax, probe, h);
                std::ostringstream detail;
                detail << "box diagonal hit (" << h[0] << "," << h[1] << "," << h[2] << ") want (1,1,0)";
                if (!Expect(state,
                            NearlyEqual(h[0], 1.0f, BOX_TOLERANCE) && NearlyEqual(h[1], 1.0f, BOX_TOLERANCE)
                                && NearlyEqual(h[2], 0.0f, BOX_TOLERANCE),
                            detail.str()))
                {
                    return false;
                }
            }

            const float inside[3] = { 0.3f, -0.2f, 0.4f };
            const float inv3 = 1.0f / std::sqrt(3.0f);
            for (int corner = 0; corner < 8; ++corner)
            {
                const float r[3] = { (corner & 1) ? inv3 : -inv3, (corner & 2) ? inv3 : -inv3, (corner & 4) ? inv3 : -inv3 };
                float h[3];
                ReflectionProbeMath::BoxProjectDirection(inside, r, boxMin, boxMax, probe, h);
                const float maxAbs = std::fmax(std::fabs(h[0]), std::fmax(std::fabs(h[1]), std::fabs(h[2])));
                std::ostringstream detail;
                detail << "box surface direction " << corner << " max|H|=" << maxAbs << " want 1";
                if (!Expect(state, NearlyEqual(maxAbs, 1.0f, BOX_TOLERANCE), detail.str()))
                {
                    return false;
                }
            }
            return true;
        }

        bool CheckFade(CheckState& state)
        {
            const float boxMin[3] = { -1.0f, -1.0f, -1.0f };
            const float boxMax[3] = { 1.0f, 1.0f, 1.0f };

            const float centre[3] = { 0.0f, 0.0f, 0.0f };
            const float centreWeight = ReflectionProbeMath::BoxFadeWeight(centre, boxMin, boxMax, 0.5f);
            if (!Expect(state, NearlyEqual(centreWeight, 1.0f, BOX_TOLERANCE), "fade centre " + std::to_string(centreWeight) + " want 1"))
            {
                return false;
            }

            const float nearFace[3] = { 0.9f, 0.0f, 0.0f };
            const float edgeWeight = ReflectionProbeMath::BoxFadeWeight(nearFace, boxMin, boxMax, 0.5f);
            if (!Expect(state, NearlyEqual(edgeWeight, 0.2f, BOX_TOLERANCE), "fade x=0.9 " + std::to_string(edgeWeight) + " want 0.2"))
            {
                return false;
            }

            const float outside[3] = { 1.5f, 0.0f, 0.0f };
            const float outsideWeight = ReflectionProbeMath::BoxFadeWeight(outside, boxMin, boxMax, 0.5f);
            return Expect(state, outsideWeight == 0.0f, "fade outside " + std::to_string(outsideWeight) + " want 0");
        }

        ReflectionProbeSettings MakeBox(float cx, float half)
        {
            ReflectionProbeSettings s;
            for (int a = 0; a < 3; ++a) {
                s.position[a] = (a == 0) ? cx : 0.0f;
                s.boxMin[a] = s.position[a] - half;
                s.boxMax[a] = s.position[a] + half;
            }
            s.fade = 0.5f;
            s.intensity = half;  // identifies the probe in the packed data
            return s;
        }

        bool CheckProbeSet(CheckState& state)
        {
            ReflectionProbeSet set;
            const int bigBox = set.Add(MakeBox(0.0f, 8.0f));
            const int smallBox = set.Add(MakeBox(1.0f, 2.0f));
            const int mid = set.Add(MakeBox(-1.0f, 4.0f));
            if (!Expect(state, bigBox == 0 && smallBox == 1 && mid == 2, "add indices") ||
                !Expect(state, set.PendingCount() == 3, "three captures queued")) {
                return false;
            }
            ReflectionProbeGpuData data;
            set.Pack(true, 6, data);
            if (!Expect(state, data.header[0] == 0.0f, "nothing captured -> count 0") ||
                !Expect(state, data.header[1] == 5.0f, "max mip 5")) {
                return false;
            }
            // Queue order = add order; capture all three.
            uint32_t slot = 99;
            ReflectionProbeSettings popped;
            for (uint32_t want = 0; want < 3; ++want) {
                if (!Expect(state, set.PopNextCapture(slot, popped) && slot == want, "pop slot " + std::to_string(want))) {
                    return false;
                }
                set.MarkCaptured(slot);
            }
            if (!Expect(state, !set.PopNextCapture(slot, popped), "queue empty")) {
                return false;
            }
            set.Pack(true, 6, data);
            if (!Expect(state, data.header[0] == 3.0f, "three live probes") ||
                !Expect(state, data.probes[0].position[3] == 2.0f && data.probes[0].boxMin[3] == 1.0f,
                        "smallest first (slot 1)") ||
                !Expect(state, data.probes[1].position[3] == 4.0f && data.probes[1].boxMin[3] == 2.0f, "then mid") ||
                !Expect(state, data.probes[2].position[3] == 8.0f && data.probes[2].boxMin[3] == 0.0f, "then big") ||
                !Expect(state, data.probes[0].boxMax[3] == 0.5f, "fade in boxMax.w")) {
                return false;
            }
            set.Pack(false, 6, data);
            if (!Expect(state, data.header[0] == 0.0f, "global off -> count 0")) {
                return false;
            }
            // Remove the small one: its slot is reused by the next add, others keep theirs.
            if (!Expect(state, set.Remove(1) && set.Count() == 2, "remove")) {
                return false;
            }
            const int again = set.Add(MakeBox(3.0f, 1.0f));
            if (!Expect(state, again == 2 && set.Entries()[2].slot == 1 && !set.Entries()[2].captured, "slot reuse")) {
                return false;
            }
            set.Pack(true, 6, data);
            if (!Expect(state, data.header[0] == 2.0f, "uncaptured probe not packed")) {
                return false;
            }
            // Disabled probes are skipped; a recapture request is queued once only.
            ReflectionProbeSettings off = set.Entries()[0].settings;
            off.enabled = false;
            set.Update(0, off, true);
            set.QueueCapture(0);
            if (!Expect(state, set.PendingCount() == 2, "queue dedupe (new probe + one recapture)")) {
                return false;
            }
            set.Pack(true, 6, data);
            if (!Expect(state, data.header[0] == 1.0f && data.probes[0].position[3] == 4.0f, "disabled skipped")) {
                return false;
            }
            // Removing a queued probe drops its request; the face-size invalidation requeues everything.
            set.Remove(2);
            if (!Expect(state, set.PendingCount() == 1, "removed probe leaves the queue")) {
                return false;
            }
            set.InvalidateAll();
            set.Pack(true, 6, data);
            if (!Expect(state, set.PendingCount() == 2 && data.header[0] == 0.0f, "invalidate all")) {
                return false;
            }
            for (int i = 0; i < 8; ++i) {
                set.Add(MakeBox(0.0f, 1.0f + static_cast<float>(i)));
            }
            return Expect(state, set.Count() == ReflectionProbeSet::MAX_PROBES && set.Add(MakeBox(0.0f, 1.0f)) == -1,
                          "capacity " + std::to_string(set.Count()));
        }
    }

    std::string RunReflectionProbeSelfTest()
    {
        CheckState state;
        const bool ok = CheckFaceBases(state) && CheckFaceProjection(state) && CheckBoxProjection(state) && CheckFade(state)
                        && CheckProbeSet(state);

        std::ostringstream result;
        if (!ok)
        {
            result << "ERR " << state.error.str();
            return result.str();
        }
        result << "OK checks=" << state.count;
        return result.str();
    }
}
