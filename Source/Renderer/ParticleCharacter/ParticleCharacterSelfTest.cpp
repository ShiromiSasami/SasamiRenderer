#include "Renderer/ParticleCharacter/ParticleCharacterSelfTest.h"

#include "Renderer/ParticleCharacter/MolecularBody.h"
#include "Renderer/ParticleCharacter/ParticleColliders.h"
#include "Renderer/ParticleCharacter/SampleElimination.h"
#include "Renderer/ParticleCharacter/ShapeMatchingClusters.h"
#include "Renderer/ParticleCharacter/SurfaceSampleSet.h"
#include "Renderer/Voxel/SignedDistanceGrid.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>

namespace SasamiEngine::inline Renderer::ParticleCharacter
{
    namespace
    {
        SkinnedVertex MakeVertex(float x, float y)
        {
            SkinnedVertex v = {};
            v.position[0] = x;
            v.position[1] = y;
            v.position[2] = 0.0f;
            v.normal[2] = 2.0f;
            v.uv[0] = x;
            v.uv[1] = y;
            v.boneWeights[0] = 1.0f;
            return v;
        }

        SkinnedMesh MakeMeshA(bool indexed)
        {
            SkinnedMesh m;
            m.vertices = {
                MakeVertex(0, 0), MakeVertex(1, 0), MakeVertex(0, 1),
                MakeVertex(2, 0), MakeVertex(5, 0), MakeVertex(2, 1),
            };
            if (indexed) {
                m.indices = { 0, 1, 2, 3, 4, 5 };
            }
            return m;
        }

        bool SameSample(const SurfaceSample& a, const SurfaceSample& b)
        {
            return std::memcmp(a.vertex, b.vertex, sizeof(a.vertex)) == 0
                && a.b1 == b.b1 && a.b2 == b.b2 && a.uv[0] == b.uv[0] && a.uv[1] == b.uv[1] && a.mesh == b.mesh;
        }

        bool SameSamples(const std::vector<SurfaceSample>& a, const std::vector<SurfaceSample>& b)
        {
            if (a.size() != b.size()) {
                return false;
            }
            for (size_t i = 0; i < a.size(); ++i) {
                if (!SameSample(a[i], b[i])) {
                    return false;
                }
            }
            return true;
        }

        template <typename T>
        bool SameVector(const std::vector<T>& a, const std::vector<T>& b)
        {
            return a.size() == b.size()
                && (a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(T)) == 0);
        }

        void MeshAPositions(const SkinnedMesh& mesh, uint32_t stride, std::vector<float>& pos, std::vector<float>& nrm)
        {
            const size_t n = mesh.vertices.size();
            pos.assign(n * stride, 0.0f);
            nrm.assign(n * stride, 0.0f);
            for (size_t i = 0; i < n; ++i) {
                for (uint32_t k = 0; k < 3; ++k) {
                    pos[i * stride + k] = mesh.vertices[i].position[k];
                    nrm[i * stride + k] = mesh.vertices[i].normal[k];
                }
            }
        }

        bool HasNaN(const std::vector<float>& v)
        {
            for (float f : v) {
                if (!std::isfinite(f)) {
                    return true;
                }
            }
            return false;
        }

        float MeanY(const std::vector<float>& xyz)
        {
            const size_t n = xyz.size() / 3;
            double sum = 0.0;
            for (size_t i = 0; i < n; ++i) {
                sum += xyz[i * 3 + 1];
            }
            return n ? static_cast<float>(sum / static_cast<double>(n)) : 0.0f;
        }

        float MinY(const std::vector<float>& xyz)
        {
            float m = 1e30f;
            for (size_t i = 1; i < xyz.size(); i += 3) {
                m = (std::min)(m, xyz[i]);
            }
            return m;
        }

        float MaxBond(const std::vector<float>& bonds)
        {
            float m = 0.0f;
            for (float b : bonds) {
                m = (std::max)(m, b);
            }
            return m;
        }

        float MinBond(const std::vector<float>& bonds)
        {
            float m = 1e30f;
            for (float b : bonds) {
                m = (std::min)(m, b);
            }
            return m;
        }

        // Interpolated points of mesh A, lifted by +1 in y.
        struct Targets
        {
            std::vector<float> points;
            std::vector<float> normals;
            uint32_t count = 0;
        };

        bool MakeTargets(const SkinnedMesh& mesh, uint32_t count, uint32_t seed, Targets& out)
        {
            SurfaceSampleSet set;
            std::string err;
            if (!SampleSkinnedSurface({ mesh }, count, seed, set, err)) {
                return false;
            }
            std::vector<float> pos, nrm;
            MeshAPositions(mesh, 3, pos, nrm);
            out.count = count;
            out.points.assign(static_cast<size_t>(count) * 3, 0.0f);
            InterpolateSamples(set, pos.data(), nrm.data(), 3, out.points.data(), nullptr);
            for (uint32_t i = 0; i < count; ++i) {
                out.points[i * 3 + 1] += 1.0f;
            }
            out.normals.assign(static_cast<size_t>(count) * 3, 0.0f);
            for (uint32_t i = 0; i < count; ++i) {
                out.normals[i * 3 + 2] = 1.0f;
            }
            return true;
        }
    }

    std::string RunParticleCharacterSelfTest()
    {
        uint32_t checks = 0;
        std::string error;
        auto check = [&](bool ok, const char* what) {
            ++checks;
            if (!ok && error.empty()) {
                error = std::string("ERR ") + what;
            }
            return ok;
        };

        const SkinnedMesh meshA = MakeMeshA(true);
        float tri1Fraction = 0.0f;

        // 1. Sampling
        {
            SurfaceSampleSet a, b, c;
            std::string err;
            const bool okA = SampleSkinnedSurface({ meshA }, 20000, 7, a, err);
            if (!check(okA, "sample.ok")) {
                return error + " " + err;
            }
            check(a.samples.size() == 20000, "sample.count");
            check(a.vertexCount == 6, "sample.vertexCount");
            check(a.triangleCount == 2, "sample.triangleCount");
            check(std::fabs(a.totalArea - 2.0) < 1e-9, "sample.totalArea");

            bool baryOk = true;
            size_t inTri1 = 0;
            for (const SurfaceSample& s : a.samples) {
                if (!(s.b1 >= 0.0f && s.b2 >= 0.0f && s.b1 + s.b2 <= 1.0f + 1e-6f)) {
                    baryOk = false;
                }
                if (s.vertex[0] >= 3 && s.vertex[0] <= 5) {
                    ++inTri1;
                }
            }
            check(baryOk, "sample.barycentric");
            tri1Fraction = static_cast<float>(inTri1) / static_cast<float>(a.samples.size());
            check(std::fabs(tri1Fraction - 0.75f) <= 0.02f, "sample.areaWeight");

            SampleSkinnedSurface({ meshA }, 20000, 7, b, err);
            check(SameSamples(a.samples, b.samples), "sample.deterministic");
            SampleSkinnedSurface({ meshA }, 20000, 8, c, err);
            check(!SameSamples(a.samples, c.samples), "sample.seedDiffers");
        }

        // 2. Interpolation
        {
            SurfaceSampleSet set;
            std::string err;
            SampleSkinnedSurface({ meshA }, 5000, 11, set, err);
            std::vector<float> pos3, nrm3, pos4, nrm4;
            MeshAPositions(meshA, 3, pos3, nrm3);
            MeshAPositions(meshA, 4, pos4, nrm4);
            const size_t n = set.samples.size();
            std::vector<float> out3(n * 3), outN3(n * 3), out4(n * 3), outN4(n * 3);
            InterpolateSamples(set, pos3.data(), nrm3.data(), 3, out3.data(), outN3.data());
            InterpolateSamples(set, pos4.data(), nrm4.data(), 4, out4.data(), outN4.data());

            bool planeOk = true;
            bool boxOk = true;
            bool normalOk = true;
            const float eps = 1e-5f;
            for (size_t i = 0; i < n; ++i) {
                const SurfaceSample& s = set.samples[i];
                const float x = out3[i * 3 + 0];
                const float y = out3[i * 3 + 1];
                const float z = out3[i * 3 + 2];
                if (z != 0.0f) {
                    planeOk = false;
                }
                float lo[2] = { 1e30f, 1e30f };
                float hi[2] = { -1e30f, -1e30f };
                for (int k = 0; k < 3; ++k) {
                    const SkinnedVertex& v = meshA.vertices[s.vertex[k]];
                    for (int d = 0; d < 2; ++d) {
                        lo[d] = (std::min)(lo[d], v.position[d]);
                        hi[d] = (std::max)(hi[d], v.position[d]);
                    }
                }
                if (x < lo[0] - eps || x > hi[0] + eps || y < lo[1] - eps || y > hi[1] + eps) {
                    boxOk = false;
                }
                if (std::fabs(outN3[i * 3 + 0]) > 1e-6f || std::fabs(outN3[i * 3 + 1]) > 1e-6f
                    || std::fabs(outN3[i * 3 + 2] - 1.0f) > 1e-6f) {
                    normalOk = false;
                }
            }
            check(planeOk, "interp.plane");
            check(boxOk, "interp.boundingBox");
            check(normalOk, "interp.normal");
            check(SameVector(out3, out4) && SameVector(outN3, outN4), "interp.stride4Identical");
        }

        // 3. Non-indexed and failure cases
        {
            const SkinnedMesh flat = MakeMeshA(false);
            SurfaceSampleSet set;
            std::string err;
            const bool ok = SampleSkinnedSurface({ flat }, 100, 3, set, err);
            check(ok, "flat.ok");
            check(set.triangleCount == 2, "flat.triangleCount");
            check(std::fabs(set.totalArea - 2.0) < 1e-9, "flat.totalArea");

            SurfaceSampleSet zero;
            std::string zeroErr;
            check(!SampleSkinnedSurface({ meshA }, 0, 3, zero, zeroErr) && !zeroErr.empty(), "fail.zeroCount");

            SkinnedMesh degenerate;
            degenerate.vertices = { MakeVertex(0, 0), MakeVertex(1, 1), MakeVertex(2, 2) };
            degenerate.indices = { 0, 1, 2 };
            SurfaceSampleSet deg;
            std::string degErr;
            check(!SampleSkinnedSurface({ degenerate }, 10, 3, deg, degErr) && !degErr.empty(), "fail.zeroArea");
        }

        // 3b. Sample elimination (stage 4): 5x candidates thinned to 2000 must keep exactly 2000, be
        // deterministic, and space the points far more evenly than 2000 plain random samples.
        float randomNnMin = 0.0f;
        float evenNnMin = 0.0f;
        float evenNnMean = 0.0f;
        {
            std::vector<float> bind;
            for (const SkinnedVertex& v : meshA.vertices) {
                bind.insert(bind.end(), v.position, v.position + 3);
            }
            SurfaceSampleSet random, candidates, even, evenAgain;
            std::string err;
            SampleSkinnedSurface({ meshA }, 2000, 21, random, err);
            SampleSkinnedSurface({ meshA }, 10000, 21, candidates, err);
            SampleEliminationStats st;
            const bool ok = EliminateSamples(candidates, bind.data(), 2000, even, st, err);
            EliminateSamples(candidates, bind.data(), 2000, evenAgain, st, err);
            const float rMax = st.radiusMax;
            float randomMean = 0.0f;
            NearestNeighbourStats(random, bind.data(), 4.0f * rMax, randomMean, randomNnMin);
            NearestNeighbourStats(even, bind.data(), 4.0f * rMax, evenNnMean, evenNnMin);
            check(ok && even.samples.size() == 2000, "elim.count");
            check(SameSamples(even.samples, evenAgain.samples), "elim.deterministic");
            check(evenNnMin > 4.0f * randomNnMin, "elim.minSpacing");
            check(evenNnMean > randomMean, "elim.meanSpacing");
            // Nearest-neighbour distance is 2 r; Yuksel 2015 reports r ~0.75-0.8 r_max at factor 5 (2D),
            // i.e. ~1.5 r_max. Require r_max (r >= 0.5 r_max), leaving room for the triangle borders.
            check(evenNnMin > rMax, "elim.vsRmax");
            SurfaceSampleSet bad;
            check(!EliminateSamples(candidates, bind.data(), 10000, bad, st, err), "elim.failTarget");
        }

        // 3c. Shape matching (stage 4b): a rigidly moved block gives goals equal to the positions
        // (rotation recovered), and a perturbed one is pulled back toward the rigid shape.
        float rigidRotErr = 0.0f;
        float rigidPullBefore = 0.0f;
        float rigidPullAfter = 0.0f;
        {
            std::vector<float> rest;
            for (int z = 0; z < 4; ++z) {
                for (int y = 0; y < 4; ++y) {
                    for (int x = 0; x < 4; ++x) {
                        rest.insert(rest.end(), { 0.1f * x, 0.1f * y, 0.02f * z });   // flat-ish block
                    }
                }
            }
            const uint32_t n = static_cast<uint32_t>(rest.size() / 3);
            ShapeMatchingClusters sm;
            sm.Capture(rest.data(), n, 10.0f);
            check(sm.ClusterCount() == 1 && sm.ClusteredParticles() == n, "sm.capture");

            // Rotate 50 deg about (1, 2, 3)/|.| and translate.
            const float ax[3] = { 0.26726f, 0.53452f, 0.80178f };
            const float half = 0.5f * 50.0f * 3.14159265f / 180.0f;
            const float q[4] = { ax[0] * std::sin(half), ax[1] * std::sin(half), ax[2] * std::sin(half), std::cos(half) };
            float r[9];
            QuaternionToMatrix(q, r);
            std::vector<float> moved(rest.size());
            for (uint32_t i = 0; i < n; ++i) {
                for (int a = 0; a < 3; ++a) {
                    moved[i * 3 + a] = r[a * 3] * rest[i * 3] + r[a * 3 + 1] * rest[i * 3 + 1] + r[a * 3 + 2] * rest[i * 3 + 2]
                                     + (a == 1 ? 2.0f : 0.5f);
                }
            }
            std::vector<float> goals(rest.size());
            for (int k = 0; k < 5; ++k) {   // warm start converges over a few calls, like frames
                rigidRotErr = sm.Solve(moved.data(), goals.data());
            }
            check(rigidRotErr < 1e-4f, "sm.rigidRecovered");

            // Squash every particle's y by half: pulling with stiffness 1 lands on the fitted rigid goals.
            std::vector<float> squashed = moved;
            for (uint32_t i = 0; i < n; ++i) {
                squashed[i * 3 + 1] = 2.0f + 0.5f * (squashed[i * 3 + 1] - 2.0f);
            }
            rigidPullBefore = sm.Solve(squashed.data(), goals.data());
            MolecularBody body;
            body.Reset(squashed.data(), n, 1);
            body.SetBondGoal(0.0f);
            MolecularBodySettings s;
            s.bondRate = 1e6f;   // fully free after one step
            s.bondDelaySpread = 0.0f;
            s.gravity = 0.0f;
            s.scatterSpeed = 0.0f;
            s.floorY = -100.0f;
            body.Step(squashed.data(), nullptr, 1.0f / 60.0f, s, false);
            std::vector<float> p = body.Positions();
            sm.Solve(p.data(), goals.data());
            body.PullTowardGoals(goals.data(), 1.0f, 1.0f / 60.0f);
            p = body.Positions();
            rigidPullAfter = sm.Solve(p.data(), goals.data());
            check(rigidPullBefore > 0.01f && rigidPullAfter < 1e-4f, "sm.pullToRigid");

            ShapeMatchingClusters sparse;
            sparse.Capture(rest.data(), n, 0.05f);   // one particle per cell: nothing clustered
            check(sparse.ClusterCount() == 0, "sm.minClusterSize");

            // Stage 5d: a mask clusters only the included particles (here the x >= 2 half of the block).
            std::vector<uint8_t> mask(n, 0);
            uint32_t included = 0;
            for (uint32_t i = 0; i < n; ++i) {
                mask[i] = (i % 4) >= 2 ? 1u : 0u;
                included += mask[i];
            }
            ShapeMatchingClusters masked;
            masked.Capture(rest.data(), n, 10.0f, mask.data());
            bool membersInMask = masked.ClusterCount() == 1 && masked.ClusteredParticles() == included;
            for (uint32_t m : masked.Members()) {
                membersInMask = membersInMask && mask[m] != 0;
            }
            std::vector<float> maskedGoals(rest.size());
            masked.Solve(moved.data(), maskedGoals.data());
            for (uint32_t i = 0; i < n && membersInMask; ++i) {   // excluded particles keep their position as goal
                if (mask[i] == 0) {
                    for (int a = 0; a < 3; ++a) {
                        membersInMask = membersInMask && maskedGoals[i * 3 + a] == moved[i * 3 + a];
                    }
                }
            }
            check(membersInMask, "sm.mask");
        }

        // 4-6. MolecularBody
        float releaseMaxDist = 0.0f;
        float reformMaxDist = 0.0f;
        float meltMeanY = 0.0f;
        float windMeanVx = 0.0f;
        float windMeanDx = 0.0f;
        uint32_t hitCount = 0;
        float hitInsideMax = 0.0f;   // relative to the model extent
        {
            Targets t;
            if (!check(MakeTargets(meshA, 2000, 5, t), "body.targets")) {
                return error;
            }
            const float dt = 1.0f / 60.0f;
            const uint32_t n = t.count;

            // 4. Hold
            {
                MolecularBody body;
                body.Reset(t.points.data(), n, 3);
                MolecularBodySettings s;
                for (int i = 0; i < 120; ++i) {
                    body.Step(t.points.data(), t.normals.data(), dt, s, false);
                }
                check(body.MaxTargetDistance(t.points.data()) < 1e-6f, "hold.maxDist");
            }

            // 5. Release and re-form
            {
                MolecularBody body;
                body.Reset(t.points.data(), n, 3);
                MolecularBodySettings s;
                s.force = MolecularForce::Scatter;
                body.SetBondGoal(0.0f);
                bool floorOk = true;
                for (int i = 0; i < 90; ++i) {
                    body.Step(t.points.data(), t.normals.data(), dt, s, false);
                    if (MinY(body.Positions()) < s.floorY) {
                        floorOk = false;
                    }
                }
                releaseMaxDist = body.MaxTargetDistance(t.points.data());
                check(releaseMaxDist > 0.1f, "release.flewAway");
                check(MaxBond(body.Bonds()) < 0.01f, "release.bonds");

                body.SetBondGoal(1.0f);
                for (int i = 0; i < 240; ++i) {
                    body.Step(t.points.data(), t.normals.data(), dt, s, false);
                    if (MinY(body.Positions()) < s.floorY) {
                        floorOk = false;
                    }
                }
                check(floorOk, "release.floor");
                check(MinBond(body.Bonds()) == 1.0f, "reform.bonds");
                reformMaxDist = body.MaxTargetDistance(t.points.data());
                check(reformMaxDist < 1e-3f, "reform.maxDist");
            }

            // 6. Swirl and Melt
            {
                MolecularBody body;
                body.Reset(t.points.data(), n, 3);
                MolecularBodySettings s;
                s.force = MolecularForce::Swirl;
                body.SetBondGoal(0.0f);
                for (int i = 0; i < 60; ++i) {
                    body.Step(t.points.data(), t.normals.data(), dt, s, false);
                }
                check(!HasNaN(body.Positions()) && !HasNaN(body.Velocities()), "swirl.finite");
            }
            {
                MolecularBody body;
                body.Reset(t.points.data(), n, 3);
                MolecularBodySettings s;
                s.force = MolecularForce::Melt;
                body.SetBondGoal(0.0f);
                for (int i = 0; i < 180; ++i) {
                    body.Step(t.points.data(), t.normals.data(), dt, s, false);
                }
                meltMeanY = MeanY(body.Positions());
                const float targetMeanY = MeanY(t.points);
                check(!HasNaN(body.Positions()), "melt.finite");
                check(meltMeanY < 0.5f * targetMeanY, "melt.meanY");
                check(MinY(body.Positions()) >= s.floorY, "melt.floor");
            }
            {
                // Wind (stage 3b): uniform +x air at 5 units/s. Steady free velocity is
                // windResponse * 5 / (windResponse + drag) = 4.03 with the defaults.
                MolecularBody body;
                body.Reset(t.points.data(), n, 3);
                MolecularBodySettings s;
                s.force = MolecularForce::Wind;
                std::vector<float> air(static_cast<size_t>(n) * 3, 0.0f);
                for (uint32_t i = 0; i < n; ++i) {
                    air[static_cast<size_t>(i) * 3] = 5.0f;
                }
                body.SetBondGoal(0.0f);
                for (int i = 0; i < 180; ++i) {
                    body.Step(t.points.data(), t.normals.data(), dt, s, false, air.data());
                }
                double vx = 0.0, dx = 0.0;
                for (uint32_t i = 0; i < n; ++i) {
                    vx += body.Velocities()[static_cast<size_t>(i) * 3];
                    dx += body.Positions()[static_cast<size_t>(i) * 3] - t.points[static_cast<size_t>(i) * 3];
                }
                windMeanVx = static_cast<float>(vx / n);
                windMeanDx = static_cast<float>(dx / n);
                check(!HasNaN(body.Positions()) && !HasNaN(body.Velocities()), "wind.finite");
                check(windMeanVx > 3.0f && windMeanVx < 4.1f, "wind.meanVx");
                check(windMeanDx > 3.0f, "wind.meanDx");
            }
            {
                // Local hit (stage 5a): only particles within the radius let go, the rest stay on their targets,
                // and every hit particle is back after regrow.
                MolecularBody body;
                body.Reset(t.points.data(), n, 3);
                MolecularBodySettings s;
                s.force = MolecularForce::Scatter;
                float lo[3], hi[3];
                for (int a = 0; a < 3; ++a) {
                    lo[a] = hi[a] = t.points[a];
                }
                for (uint32_t i = 0; i < n; ++i) {
                    for (int a = 0; a < 3; ++a) {
                        lo[a] = (std::min)(lo[a], t.points[static_cast<size_t>(i) * 3 + a]);
                        hi[a] = (std::max)(hi[a], t.points[static_cast<size_t>(i) * 3 + a]);
                    }
                }
                const float extent = (std::max)({ hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2] });
                const float at[3] = { t.points[0], t.points[1], t.points[2] };
                const float radius = 0.2f * extent;
                hitCount = body.Hit(at, radius, 2.0f * extent, 1.0f, 0.1f, t.normals.data());
                check(hitCount > 0 && hitCount < n, "hit.count");
                for (int i = 0; i < 30; ++i) {
                    body.Step(t.points.data(), t.normals.data(), dt, s, false);
                }
                float outsideMax = 0.0f;
                float insideMax = 0.0f;
                for (uint32_t i = 0; i < n; ++i) {
                    const size_t k = static_cast<size_t>(i) * 3;
                    const float ox = t.points[k] - at[0], oy = t.points[k + 1] - at[1], oz = t.points[k + 2] - at[2];
                    const float dx = body.Positions()[k] - t.points[k];
                    const float dy = body.Positions()[k + 1] - t.points[k + 1];
                    const float dz = body.Positions()[k + 2] - t.points[k + 2];
                    const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
                    if (ox * ox + oy * oy + oz * oz > radius * radius) {
                        outsideMax = (std::max)(outsideMax, d);
                    } else {
                        insideMax = (std::max)(insideMax, d);
                    }
                }
                hitInsideMax = insideMax / extent;
                check(outsideMax < 1e-6f, "hit.outsideHeld");
                check(insideMax > 0.05f * extent, "hit.insideFlew");
                check(body.HitParticles() == hitCount, "hit.pending");
                for (int i = 0; i < 240; ++i) {
                    body.Step(t.points.data(), t.normals.data(), dt, s, false);
                }
                check(body.HitParticles() == 0, "hit.regrown");
                check(MinBond(body.Bonds()) == 1.0f, "hit.bonds");
                check(body.MaxTargetDistance(t.points.data()) < 1e-3f, "hit.reformDist");
                check(!HasNaN(body.Positions()), "hit.finite");
            }
        }

        // Ray pick (stage 5b): the nearest sphere along the ray wins, loose particles can be skipped, and
        // the tolerance grows with distance.
        {
            const float pts[] = {
                0.0f, 0.0f, 5.0f,    // 0: on the ray, far
                0.05f, 0.0f, 2.0f,   // 1: 0.05 off the ray, near
                0.0f, 0.0f, -1.0f,   // 2: behind the origin
                0.0f, 0.5f, 3.0f,    // 3: well off the ray
            };
            const float o[3] = { 0.0f, 0.0f, 0.0f };
            const float d[3] = { 0.0f, 0.0f, 1.0f };
            const ParticleRayHit near = PickParticleOnRay(pts, 4, o, d, 0.1f, 0.0f);
            check(near.hit && near.index == 1, "pick.nearest");
            check(std::fabs(near.t - (2.0f - std::sqrt(0.01f - 0.0025f))) < 1e-5f, "pick.entryT");
            const ParticleRayHit thin = PickParticleOnRay(pts, 4, o, d, 0.01f, 0.0f);
            check(thin.hit && thin.index == 0, "pick.thinRadius");
            const float bonds[] = { 1.0f, 0.2f, 1.0f, 1.0f };
            const ParticleRayHit bonded = PickParticleOnRay(pts, 4, o, d, 0.1f, 0.0f, bonds, 0.5f);
            check(bonded.hit && bonded.index == 0, "pick.skipLoose");
            // r = 0.6 at s = 3 reaches particle 3 (0.5 off the ray), which a fixed 0.1 misses.
            const ParticleRayHit wide = PickParticleOnRay(pts, 4, o, d, 0.0f, 0.2f, bonds, 0.5f);
            check(wide.hit && wide.index == 3, "pick.perDistance");
            const float side[3] = { 1.0f, 0.0f, 0.0f };
            check(!PickParticleOnRay(pts, 4, o, side, 0.1f, 0.0f).hit, "pick.miss");
        }

        // Colliders (stage 5c).
        {
            // A line of 11 bonded particles, x = 0 .. 1 step 0.1 at y = 1.
            std::vector<float> line(33, 0.0f);
            for (uint32_t i = 0; i < 11; ++i) {
                line[i * 3 + 0] = 0.1f * static_cast<float>(i);
                line[i * 3 + 1] = 1.0f;
            }
            MolecularBodySettings s;
            const float dt = 1.0f / 60.0f;

            // A sphere of radius 0.15 dropped through the line at x = 0.5 within one 0.1 s step: the swept
            // capsule touches x = 0.4, 0.5, 0.6 even though neither end does.
            MolecularBody body;
            body.Reset(line.data(), 11, 1);
            const float from[3] = { 0.5f, 2.0f, 0.0f };
            const float to[3] = { 0.5f, 0.0f, 0.0f };
            const ParticleCollisionStats swept = body.Collide(SweptSphereCollider(from, to, 0.15f, 0.1f),
                                                              ParticleCollisionSettings{});
            check(swept.touched == 3 && swept.released == 3 && body.HitParticles() == 3, "collide.sweptRelease");
            check(swept.pushed == 0, "collide.bondedNotPushed");
            body.Step(line.data(), nullptr, dt, s, false);
            check(body.Bonds()[5] == 0.0f && body.Bonds()[4] == 0.0f && body.Bonds()[3] == 1.0f, "collide.bondsBroken");
            // On the axis the normal is the motion: kick = -1 (impulse) + -20 (sphere velocity).
            check(body.Velocities()[5 * 3 + 1] < -15.0f && body.Velocities()[4 * 3 + 0] < -0.5f, "collide.kick");

            // release=0 leaves a formed body alone.
            MolecularBody calm;
            calm.Reset(line.data(), 11, 1);
            ParticleCollisionSettings noRelease;
            noRelease.release = false;
            const float c[3] = { 0.5f, 1.0f, 0.0f };
            const ParticleCollisionStats still = calm.Collide(SweptSphereCollider(c, c, 0.15f, dt), noRelease);
            check(still.touched == 3 && still.released == 0 && still.pushed == 0 && SameVector(calm.Positions(), line),
                  "collide.noRelease");

            // A loose particle inside a moving sphere is pushed to its surface and takes its velocity
            // (inward relative speed reflected with restitution 0.2).
            const float one[3] = { 0.0f, 1.0f, 0.0f };
            MolecularBody loose;
            loose.Reset(one, 1, 1);
            MolecularBodySettings quiet;
            quiet.bondDelaySpread = 0.0f;
            quiet.gravity = 0.0f;
            quiet.scatterSpeed = 0.0f;
            loose.SetBondGoal(0.0f);
            for (int i = 0; i < 40; ++i) {
                loose.Step(one, nullptr, dt, quiet, false);
            }
            const float a0[3] = { 0.0f, 1.25f, 0.0f };
            const float a1[3] = { 0.0f, 1.05f, 0.0f };
            const ParticleCollisionStats pushed = loose.Collide(SweptSphereCollider(a0, a1, 0.1f, 0.1f),
                                                                ParticleCollisionSettings{});
            check(loose.Bonds()[0] == 0.0f && pushed.pushed == 1 && pushed.released == 0, "collide.pushed");
            check(std::fabs(loose.Positions()[1] - 0.95f) < 1e-5f, "collide.pushDistance");
            check(std::fabs(loose.Velocities()[1] + 2.4f) < 1e-4f, "collide.pushVelocity");

            // Voxel SDF: solid below y = 2 m (voxel 0.5 m, grid origin x = 10).
            Voxel::SignedDistanceGrid field;
            field.Reset(8, 8, 8);
            for (uint32_t z = 0; z < 8; ++z) {
                for (uint32_t y = 0; y < 8; ++y) {
                    for (uint32_t x = 0; x < 8; ++x) {
                        field.Set(x, y, z, static_cast<float>(y) + 0.5f - 4.0f);
                    }
                }
            }
            Voxel::VoxelGridDesc desc;
            desc.origin[0] = 10.0f;
            desc.voxelSize = 0.5f;
            desc.dimX = desc.dimY = desc.dimZ = 8;
            const VoxelSdfCollider wall(field, desc);
            ParticleColliderSample above, inside, outside;
            const float pAbove[3] = { 12.0f, 2.5f, 2.0f };
            const float pInside[3] = { 12.0f, 1.5f, 2.0f };
            const float pOutside[3] = { 9.0f, 1.0f, 1.0f };
            check(wall.Sample(pAbove, 1.0f, above) && std::fabs(above.distance - 0.5f) < 1e-5f &&
                  std::fabs(above.normal[1] - 1.0f) < 1e-5f, "collide.sdfAbove");
            check(wall.Sample(pInside, 1.0f, inside) && std::fabs(inside.distance + 0.5f) < 1e-5f, "collide.sdfInside");
            check(!wall.Sample(pOutside, 1.0f, outside), "collide.sdfOutsideGrid");
        }

        // 7. Serial vs parallel
        {
            Targets t;
            if (!check(MakeTargets(meshA, 10000, 9, t), "par.targets")) {
                return error;
            }
            const float dt = 1.0f / 60.0f;
            MolecularBody serial, parallel;
            serial.Reset(t.points.data(), t.count, 3);
            parallel.Reset(t.points.data(), t.count, 3);
            MolecularBodySettings s;
            s.force = MolecularForce::Scatter;
            auto run = [&](MolecularBody& body, bool par) {
                const float at[3] = { t.points[0], t.points[1], t.points[2] };
                body.Hit(at, 0.5f, 3.0f, 0.2f, 0.1f, t.normals.data());
                for (int i = 0; i < 30; ++i) {
                    body.Step(t.points.data(), t.normals.data(), dt, s, par);
                }
                body.SetBondGoal(0.0f);
                for (int i = 0; i < 60; ++i) {
                    body.Step(t.points.data(), t.normals.data(), dt, s, par);
                }
                body.SetBondGoal(1.0f);
                for (int i = 0; i < 60; ++i) {
                    body.Step(t.points.data(), t.normals.data(), dt, s, par);
                }
            };
            run(serial, false);
            run(parallel, true);
            check(SameVector(serial.Positions(), parallel.Positions()), "par.positions");
            check(SameVector(serial.Velocities(), parallel.Velocities()), "par.velocities");
            check(SameVector(serial.Bonds(), parallel.Bonds()), "par.bonds");
            check(serial.FloorHits() == parallel.FloorHits(), "par.floorHits");
        }

        if (!error.empty()) {
            return error;
        }
        std::ostringstream o;
        o << "OK checks=" << checks << " tri1Fraction=" << tri1Fraction << " releaseMaxDist=" << releaseMaxDist
          << " reformMaxDist=" << reformMaxDist << " meltMeanY=" << meltMeanY
          << " windMeanVx=" << windMeanVx << " windMeanDx=" << windMeanDx
          << " hitCount=" << hitCount << " hitInsideMax=" << hitInsideMax
          << " randomNnMin=" << randomNnMin << " evenNnMin=" << evenNnMin << " evenNnMean=" << evenNnMean
          << " rigidRotErr=" << rigidRotErr << " rigidPull=" << rigidPullBefore << "->" << rigidPullAfter;
        return o.str();
    }
}
