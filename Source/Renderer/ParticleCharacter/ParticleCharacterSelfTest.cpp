#include "Renderer/ParticleCharacter/ParticleCharacterSelfTest.h"

#include "Renderer/ParticleCharacter/MolecularBody.h"
#include "Renderer/ParticleCharacter/SampleElimination.h"
#include "Renderer/ParticleCharacter/ShapeMatchingClusters.h"
#include "Renderer/ParticleCharacter/SurfaceSampleSet.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>

namespace SasamiEngine::Render::ParticleCharacter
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
        }

        // 4-6. MolecularBody
        float releaseMaxDist = 0.0f;
        float reformMaxDist = 0.0f;
        float meltMeanY = 0.0f;
        float windMeanVx = 0.0f;
        float windMeanDx = 0.0f;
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
          << " randomNnMin=" << randomNnMin << " evenNnMin=" << evenNnMin << " evenNnMean=" << evenNnMean
          << " rigidRotErr=" << rigidRotErr << " rigidPull=" << rigidPullBefore << "->" << rigidPullAfter;
        return o.str();
    }
}
