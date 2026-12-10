#include "Renderer/Particles/GaussianSplatCloud.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace SasamiEngine::inline Renderer
{
    namespace
    {
        // Real spherical harmonics constants of the 3DGS reference renderer (degree 0..3).
        constexpr float SH_C0 = 0.28209479177387814f;
        constexpr float SH_C1 = 0.4886025119029199f;
        constexpr float SH_C2[5] = { 1.0925484305920792f, -1.0925484305920792f, 0.31539156525252005f,
                                     -1.0925484305920792f, 0.5462742152960396f };
        constexpr float SH_C3[7] = { -0.5900435899266435f, 2.890611442640554f, -0.4570457994644658f,
                                     0.3731763325901154f, -0.4570457994644658f, 1.445305721320277f,
                                     -0.5900435899266435f };
        constexpr uint32_t MAX_SH_DEGREE = 3;
        constexpr size_t READ_BATCH = 65536;    // vertices per file read

        struct PlyProperty
        {
            std::string name;
            uint32_t offset = 0;
        };

        float Sigmoid(float x) { return 1.0f / (1.0f + std::exp(-x)); }

        // Float bits -> uint whose unsigned order is the float order.
        uint32_t SortableFloatBits(float f)
        {
            uint32_t u;
            std::memcpy(&u, &f, sizeof(u));
            return (u & 0x80000000u) ? ~u : (u | 0x80000000u);
        }

        // sigma = R diag(s)^2 R^T for the normalised quaternion q = (w, x, y, z); out = xx xy xz yy yz zz.
        void CovarianceFromScaleRotation(const float scale[3], const float q[4], float out[6])
        {
            const float w = q[0], x = q[1], y = q[2], z = q[3];
            const float r[3][3] = {
                { 1.0f - 2.0f * (y * y + z * z), 2.0f * (x * y - w * z), 2.0f * (x * z + w * y) },
                { 2.0f * (x * y + w * z), 1.0f - 2.0f * (x * x + z * z), 2.0f * (y * z - w * x) },
                { 2.0f * (x * z - w * y), 2.0f * (y * z + w * x), 1.0f - 2.0f * (x * x + y * y) },
            };
            float m[3][3];
            for (int i = 0; i < 3; ++i) {
                for (int j = 0; j < 3; ++j) {
                    m[i][j] = r[i][j] * scale[j];
                }
            }
            const int pairs[6][2] = { { 0, 0 }, { 0, 1 }, { 0, 2 }, { 1, 1 }, { 1, 2 }, { 2, 2 } };
            for (int k = 0; k < 6; ++k) {
                const int i = pairs[k][0], j = pairs[k][1];
                out[k] = m[i][0] * m[j][0] + m[i][1] * m[j][1] + m[i][2] * m[j][2];
            }
        }
    }

    bool LoadGaussianSplatPly(const std::string& path, uint32_t maxShDegree, GaussianSplatData& out, std::string& error)
    {
        out = GaussianSplatData{};
        std::ifstream file(path, std::ios::binary);
        if (!file) {
            error = "cannot open " + path;
            return false;
        }

        // --- Header ---
        std::string line;
        if (!std::getline(file, line) || line.rfind("ply", 0) != 0) {
            error = "not a ply file";
            return false;
        }
        uint64_t vertexCount = 0;
        bool inVertex = false;
        bool sawVertex = false;
        bool binaryLe = false;
        uint32_t stride = 0;
        std::vector<PlyProperty> properties;
        while (std::getline(file, line)) {
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            std::istringstream words(line);
            std::string keyword;
            words >> keyword;
            if (keyword == "end_header") {
                break;
            }
            if (keyword == "format") {
                std::string format;
                words >> format;
                binaryLe = format == "binary_little_endian";
            } else if (keyword == "element") {
                std::string name;
                words >> name;
                if (name == "vertex") {
                    if (sawVertex) {
                        error = "two vertex elements";
                        return false;
                    }
                    if (!(words >> vertexCount)) {
                        error = "bad vertex element line";
                        return false;
                    }
                    inVertex = sawVertex = true;
                } else {
                    if (!sawVertex) {
                        error = "element '" + name + "' before vertex is not supported";
                        return false;
                    }
                    inVertex = false;   // later elements are not read
                }
            } else if (keyword == "property" && inVertex) {
                std::string type, name;
                words >> type >> name;
                if (type != "float" && type != "float32") {
                    error = "vertex property '" + name + "' has type '" + type + "' (only float is supported)";
                    return false;
                }
                properties.push_back({ name, stride });
                stride += 4;
            }
        }
        if (!file) {
            error = "header has no end_header";
            return false;
        }
        if (!binaryLe) {
            error = "only format binary_little_endian is supported";
            return false;
        }
        if (vertexCount == 0 || vertexCount > UINT32_MAX) {
            error = "vertex count " + std::to_string(vertexCount) + " is out of range";
            return false;
        }

        const auto find = [&properties](const std::string& name) -> int64_t {
            for (const PlyProperty& p : properties) {
                if (p.name == name) {
                    return p.offset / 4;
                }
            }
            return -1;
        };
        const char* const requiredNames[] = { "x", "y", "z", "f_dc_0", "f_dc_1", "f_dc_2", "opacity",
                                              "scale_0", "scale_1", "scale_2", "rot_0", "rot_1", "rot_2", "rot_3" };
        int64_t required[14];
        for (int i = 0; i < 14; ++i) {
            required[i] = find(requiredNames[i]);
            if (required[i] < 0) {
                error = std::string("missing vertex property '") + requiredNames[i] + "'";
                return false;
            }
        }
        uint32_t restCount = 0;
        while (find("f_rest_" + std::to_string(restCount)) >= 0) {
            ++restCount;
        }
        uint32_t fileDegree = 0;
        while (fileDegree < MAX_SH_DEGREE && (fileDegree + 2) * (fileDegree + 2) * 3 - 3 <= restCount) {
            ++fileDegree;
        }
        if ((fileDegree + 1) * (fileDegree + 1) * 3 - 3 != restCount) {
            error = std::to_string(restCount) + " f_rest properties (expected 0, 9, 24 or 45)";
            return false;
        }
        std::vector<int64_t> rest(restCount);
        for (uint32_t i = 0; i < restCount; ++i) {
            rest[i] = find("f_rest_" + std::to_string(i));
        }

        // Check the body is really there before allocating for a header that may claim billions of vertices.
        const std::streamoff bodyStart = file.tellg();
        file.seekg(0, std::ios::end);
        const std::streamoff bodyBytes = file.tellg() - bodyStart;
        file.seekg(bodyStart);
        if (bodyStart < 0 || !file || uint64_t(bodyBytes) < vertexCount * stride) {
            error = "file is shorter than " + std::to_string(vertexCount) + " vertices of " + std::to_string(stride) + " bytes";
            return false;
        }

        const uint32_t count = static_cast<uint32_t>(vertexCount);
        out.count = count;
        out.fileShDegree = fileDegree;
        out.shDegree = (std::min)(fileDegree, (std::min)(maxShDegree, MAX_SH_DEGREE));
        const uint32_t coefficients = out.ShCoefficients();
        const uint32_t fileRestPerChannel = (fileDegree + 1) * (fileDegree + 1) - 1;
        try {
            out.positions.resize(size_t(count) * 3);
            out.opacities.resize(count);
            out.covariances.resize(size_t(count) * 6);
            out.sh.resize(size_t(count) * coefficients * 3);
        } catch (const std::bad_alloc&) {
            out = GaussianSplatData{};
            error = "out of memory for " + std::to_string(count) + " splats";
            return false;
        }

        // --- Body ---
        const uint32_t floatsPerVertex = stride / 4;
        std::vector<float> batch;
        for (uint32_t first = 0; first < count; first += static_cast<uint32_t>(READ_BATCH)) {
            const uint32_t n = static_cast<uint32_t>((std::min)(READ_BATCH, size_t(count - first)));
            batch.resize(size_t(n) * floatsPerVertex);
            if (!file.read(reinterpret_cast<char*>(batch.data()), std::streamsize(batch.size() * sizeof(float)))) {
                out = GaussianSplatData{};
                error = "file ends at vertex " + std::to_string(first) + " of " + std::to_string(count);
                return false;
            }
            for (uint32_t k = 0; k < n; ++k) {
                const float* v = batch.data() + size_t(k) * floatsPerVertex;
                const uint32_t i = first + k;
                // y flip: right-handed y-down data -> left-handed +y up engine frame.
                float* p = &out.positions[size_t(i) * 3];
                p[0] = v[required[0]];
                p[1] = -v[required[1]];
                p[2] = v[required[2]];
                out.opacities[i] = Sigmoid(v[required[6]]);
                const float scale[3] = { std::exp(v[required[7]]), std::exp(v[required[8]]), std::exp(v[required[9]]) };
                float q[4] = { v[required[10]], v[required[11]], v[required[12]], v[required[13]] };
                const float length = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
                if (length > 0.0f && std::isfinite(length)) {
                    for (float& c : q) {
                        c /= length;
                    }
                } else {
                    q[0] = 1.0f;
                    q[1] = q[2] = q[3] = 0.0f;
                }
                float* cov = &out.covariances[size_t(i) * 6];
                CovarianceFromScaleRotation(scale, q, cov);
                // F sigma F with F = diag(1, -1, 1) negates the xy and yz terms.
                cov[1] = -cov[1];
                cov[4] = -cov[4];
                // f_rest is channel-major (all R, then G, then B); store coefficient-major RGB.
                float* sh = &out.sh[size_t(i) * coefficients * 3];
                sh[0] = v[required[3]];
                sh[1] = v[required[4]];
                sh[2] = v[required[5]];
                for (uint32_t c = 1; c < coefficients; ++c) {
                    for (uint32_t ch = 0; ch < 3; ++ch) {
                        sh[c * 3 + ch] = v[rest[ch * fileRestPerChannel + (c - 1)]];
                    }
                }
                for (int a = 0; a < 3; ++a) {
                    if (i == 0 || p[a] < out.boundsMin[a]) out.boundsMin[a] = p[a];
                    if (i == 0 || p[a] > out.boundsMax[a]) out.boundsMax[a] = p[a];
                }
            }
        }
        return true;
    }

    void EvaluateGaussianSplatSh(const float* c, uint32_t shDegree, const float viewDir[3], float outRgb[3])
    {
        // The coefficients are in the data frame: undo the load's y flip on the direction.
        const float x = viewDir[0], y = -viewDir[1], z = viewDir[2];
        for (int ch = 0; ch < 3; ++ch) {
            const auto s = [c, ch](int k) { return c[k * 3 + ch]; };
            float result = SH_C0 * s(0);
            if (shDegree > 0) {
                result += -SH_C1 * y * s(1) + SH_C1 * z * s(2) - SH_C1 * x * s(3);
            }
            if (shDegree > 1) {
                const float xx = x * x, yy = y * y, zz = z * z, xy = x * y, yz = y * z, xz = x * z;
                result += SH_C2[0] * xy * s(4) + SH_C2[1] * yz * s(5) + SH_C2[2] * (2.0f * zz - xx - yy) * s(6)
                        + SH_C2[3] * xz * s(7) + SH_C2[4] * (xx - yy) * s(8);
                if (shDegree > 2) {
                    result += SH_C3[0] * y * (3.0f * xx - yy) * s(9) + SH_C3[1] * xy * z * s(10)
                            + SH_C3[2] * y * (4.0f * zz - xx - yy) * s(11)
                            + SH_C3[3] * z * (2.0f * zz - 3.0f * xx - 3.0f * yy) * s(12)
                            + SH_C3[4] * x * (4.0f * zz - xx - yy) * s(13) + SH_C3[5] * z * (xx - yy) * s(14)
                            + SH_C3[6] * x * (xx - 3.0f * yy) * s(15);
                }
            }
            outRgb[ch] = (std::max)(result + 0.5f, 0.0f);
        }
    }

    void SortGaussianSplatsBackToFront(const float* positions, uint32_t count, const float viewProj[16],
                                       std::vector<uint32_t>& order, std::vector<uint32_t>& scratch)
    {
        // keys in scratch[0, n), the second key buffer in scratch[n, 2n), the second index buffer in [2n, 3n).
        order.resize(count);
        scratch.resize(size_t(count) * 3);
        uint32_t* keys = scratch.data();
        uint32_t* keysAlt = keys + count;
        uint32_t* indices = order.data();
        uint32_t* indicesAlt = keysAlt + count;
        for (uint32_t i = 0; i < count; ++i) {
            const float* p = positions + size_t(i) * 3;
            const float w = p[0] * viewProj[3] + p[1] * viewProj[7] + p[2] * viewProj[11] + viewProj[15];
            keys[i] = ~SortableFloatBits(w);    // ascending key = descending depth
            indices[i] = i;
        }
        for (uint32_t shift = 0; shift < 32; shift += 8) {
            uint32_t offsets[256] = {};
            for (uint32_t i = 0; i < count; ++i) {
                ++offsets[(keys[i] >> shift) & 0xFFu];
            }
            uint32_t sum = 0;
            for (uint32_t& o : offsets) {
                const uint32_t c = o;
                o = sum;
                sum += c;
            }
            for (uint32_t i = 0; i < count; ++i) {
                const uint32_t slot = offsets[(keys[i] >> shift) & 0xFFu]++;
                keysAlt[slot] = keys[i];
                indicesAlt[slot] = indices[i];
            }
            std::swap(keys, keysAlt);
            std::swap(indices, indicesAlt);
        }
        // Four passes: the result is back in the buffers it started in, i.e. `order`.
    }

    std::string RunGaussianSplatSelfTest()
    {
        std::ostringstream failure;
        int checks = 0;
        const auto near_ = [](float a, float b) { return std::fabs(a - b) <= 1e-4f * (1.0f + std::fabs(b)); };
        const auto expect = [&](bool ok, const std::string& what) {
            ++checks;
            if (!ok && failure.tellp() == 0) {
                failure << what;
            }
        };

        // Two splats with degree-1 SH (9 f_rest), written in the INRIA property order.
        const std::filesystem::path dir = std::filesystem::temp_directory_path();
        // Per-process names so two apps running the selftest at once do not clobber each other.
        const std::string tag = std::to_string(GetCurrentProcessId());
        const std::filesystem::path plyPath = dir / ("sasami_gaussian_splat_selftest_" + tag + ".ply");
        const std::filesystem::path asciiPath = dir / ("sasami_gaussian_splat_selftest_ascii_" + tag + ".ply");
        {
            std::ofstream f(plyPath, std::ios::binary);
            f << "ply\nformat binary_little_endian 1.0\nelement vertex 2\n"
                 "property float x\nproperty float y\nproperty float z\n"
                 "property float nx\nproperty float ny\nproperty float nz\n"
                 "property float f_dc_0\nproperty float f_dc_1\nproperty float f_dc_2\n";
            for (int i = 0; i < 9; ++i) {
                f << "property float f_rest_" << i << "\n";
            }
            f << "property float opacity\nproperty float scale_0\nproperty float scale_1\nproperty float scale_2\n"
                 "property float rot_0\nproperty float rot_1\nproperty float rot_2\nproperty float rot_3\nend_header\n";
            const float half = 0.3826834324f;   // sin(22.5 deg)
            const float halfCos = 0.9238795325f;
            // f_rest: R of coefficients 1..3, then G, then B.
            const float v0[26] = { 1, 2, 3, 0, 0, 0, 0.5f, 0, -0.5f, 0.1f, 0.2f, 0.3f, 0.4f, 0.5f, 0.6f, 0.7f, 0.8f, 0.9f,
                                   0, std::log(2.0f), 0, std::log(0.5f), 2, 0, 0, 0 };
            const float v1[26] = { -1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                                   2, std::log(2.0f), 0, std::log(0.5f), halfCos, 0, 0, half };
            f.write(reinterpret_cast<const char*>(v0), sizeof(v0));
            f.write(reinterpret_cast<const char*>(v1), sizeof(v1));
        }
        {
            std::ofstream f(asciiPath, std::ios::binary);
            f << "ply\nformat ascii 1.0\nelement vertex 1\nproperty float x\nend_header\n0\n";
        }

        GaussianSplatData data;
        std::string error;
        const bool loaded = LoadGaussianSplatPly(plyPath.string(), 3, data, error);
        expect(loaded, "load failed: " + error);
        if (loaded) {
            expect(data.count == 2 && data.shDegree == 1 && data.fileShDegree == 1, "count / degree");
            expect(near_(data.positions[0], 1) && near_(data.positions[1], -2) && near_(data.positions[2], 3), "position y flip");
            expect(near_(data.opacities[0], 0.5f) && near_(data.opacities[1], 1.0f / (1.0f + std::exp(-2.0f))), "opacity sigmoid");
            // Splat 0: identity rotation (rot 2,0,0,0 normalised), scales exp -> 2, 1, 0.5.
            const float* c0 = &data.covariances[0];
            expect(near_(c0[0], 4) && near_(c0[3], 1) && near_(c0[5], 0.25f) && near_(c0[1], 0) && near_(c0[2], 0) && near_(c0[4], 0),
                   "covariance of an axis-aligned splat");
            // Splat 1: 45 deg about z: xx = yy = 2.5, xy = 1.5 in the data frame, -1.5 after the flip.
            const float* c1 = &data.covariances[6];
            expect(near_(c1[0], 2.5f) && near_(c1[3], 2.5f) && near_(c1[1], -1.5f) && near_(c1[5], 0.25f) && near_(c1[2], 0) && near_(c1[4], 0),
                   "covariance of a rotated splat (quaternion + flip)");
            const float* sh = &data.sh[0];
            expect(near_(sh[0], 0.5f) && near_(sh[2], -0.5f) && near_(sh[3], 0.1f) && near_(sh[4], 0.4f) && near_(sh[5], 0.7f) &&
                   near_(sh[11], 0.9f), "SH reorder to coefficient-major");
            // Degree 1, only c1 = (0.1, 0.4, 0.7): viewing along engine +y is data -y, so R = 0.5 + C0*0.5 + C1*0.1.
            float rgb[3];
            const float up[3] = { 0, 1, 0 };
            EvaluateGaussianSplatSh(sh, 1, up, rgb);
            expect(near_(rgb[0], 0.5f + SH_C0 * 0.5f + SH_C1 * 0.1f) && near_(rgb[1], 0.5f + SH_C1 * 0.4f) &&
                   near_(rgb[2], (std::max)(0.0f, 0.5f - SH_C0 * 0.5f + SH_C1 * 0.7f)), "SH evaluation degree 1");
            // Degree 3 with only c9 = -1: C3[0] * y (3x^2 - y^2) at data direction (0, -1, 0) = C3[0], times -1.
            float sh3[48] = {};
            sh3[9 * 3] = -1.0f;
            EvaluateGaussianSplatSh(sh3, 3, up, rgb);
            expect(near_(rgb[0], 0.5f - SH_C3[0]) && near_(rgb[1], 0.5f), "SH evaluation degree 3");
            expect(near_(data.boundsMin[0], -1) && near_(data.boundsMax[1], 0) && near_(data.boundsMin[1], -2), "bounds");
        }
        GaussianSplatData cut;
        expect(LoadGaussianSplatPly(plyPath.string(), 0, cut, error) && cut.shDegree == 0 && cut.sh.size() == 6 &&
               near_(cut.sh[0], 0.5f) && near_(cut.sh[2], -0.5f) && near_(cut.sh[3], 0), "maxShDegree 0 keeps only DC");
        GaussianSplatData rejected;
        expect(!LoadGaussianSplatPly(asciiPath.string(), 3, rejected, error) && rejected.count == 0, "ascii ply rejected");
        {
            // Reuses the ascii file: a header claiming a billion vertices with no body must fail before allocating.
            std::ofstream f(asciiPath, std::ios::binary | std::ios::trunc);
            f << "ply\nformat binary_little_endian 1.0\nelement vertex 1000000000\n";
            for (const char* name : { "x", "y", "z", "f_dc_0", "f_dc_1", "f_dc_2", "opacity", "scale_0", "scale_1",
                                      "scale_2", "rot_0", "rot_1", "rot_2", "rot_3" }) {
                f << "property float " << name << "\n";
            }
            f << "end_header\n";
        }
        expect(!LoadGaussianSplatPly(asciiPath.string(), 3, rejected, error) && rejected.count == 0 &&
               error.rfind("file is shorter", 0) == 0, "truncated body rejected before allocating");

        // Sort: w = z (viewProj[11] = 1, [15] = 0), z = 1, 5, -2, 3 -> back to front 1, 3, 0, 2.
        const float positions[12] = { 0, 0, 1, 0, 0, 5, 0, 0, -2, 0, 0, 3 };
        float viewProj[16] = {};
        viewProj[0] = viewProj[5] = viewProj[10] = 1.0f;
        viewProj[11] = 1.0f;
        std::vector<uint32_t> order, scratch;
        SortGaussianSplatsBackToFront(positions, 4, viewProj, order, scratch);
        expect(order == std::vector<uint32_t>{ 1, 3, 0, 2 }, "sort back to front");

        std::error_code ec;
        std::filesystem::remove(plyPath, ec);
        std::filesystem::remove(asciiPath, ec);
        if (failure.tellp() != 0) {
            return "ERR " + failure.str();
        }
        return "OK checks=" + std::to_string(checks);
    }
}
