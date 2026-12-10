#include "Renderer/Graphics/BrightStarCatalog.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace SasamiEngine::inline Renderer::Graphics
{
    namespace
    {
        constexpr double kPi = 3.14159265358979323846;
        constexpr size_t kHeaderBytes = 28;
        constexpr size_t kEntryBytes = 32;

        struct StarRecord
        {
            float ra = 0.0f;
            float dec = 0.0f;
            float brightness = 0.0f;
            float colourClass = 0.0f;
            uint32_t cell = 0;
        };

        template <typename T>
        T ReadAt(const std::vector<uint8_t>& bytes, size_t offset)
        {
            T value{};
            std::memcpy(&value, bytes.data() + offset, sizeof(T));
            return value;
        }

        float ColourClass(char type)
        {
            switch (type) {
            case 'O': case 'W': return 0.0f;
            case 'B': return 1.0f;
            case 'A': return 2.0f;
            case 'F': return 3.0f;
            case 'G': return 4.0f;
            case 'K': return 5.0f;
            case 'M': case 'C': case 'S': case 'N': return 6.0f;
            default: return 2.0f;
            }
        }
    }

    bool BuildBrightStarGrid(const std::vector<uint8_t>& file, std::vector<float>& outPacked,
                             BrightStarCatalogStats& stats, std::string& error)
    {
        stats = {};
        outPacked.clear();
        if (file.size() < kHeaderBytes) {
            error = "file shorter than the header";
            return false;
        }
        const int32_t starN = ReadAt<int32_t>(file, 8);
        const int32_t mprop = ReadAt<int32_t>(file, 16);
        const int32_t nmag = ReadAt<int32_t>(file, 20);
        const int32_t nbent = ReadAt<int32_t>(file, 24);
        if (starN >= 0) {
            error = "not a J2000 catalogue (STARN >= 0)";
            return false;
        }
        if (nbent != int32_t(kEntryBytes) || nmag != 1 || mprop != 1) {
            error = "unexpected entry layout (NBENT/NMAG/MPROP)";
            return false;
        }
        const size_t count = size_t(-int64_t(starN));
        if (file.size() < kHeaderBytes + count * kEntryBytes) {
            error = "file shorter than STARN entries";
            return false;
        }
        stats.entries = uint32_t(count);
        stats.brightestMagnitude = 99.0f;

        std::vector<StarRecord> records;
        records.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            const size_t o = kHeaderBytes + i * kEntryBytes;
            const double ra = ReadAt<double>(file, o + 4);
            const double dec = ReadAt<double>(file, o + 12);
            const char type = static_cast<char>(file[o + 20]);
            const float magnitude = float(ReadAt<int16_t>(file, o + 22)) / 100.0f;
            if ((ra == 0.0 && dec == 0.0) || !std::isfinite(ra) || !std::isfinite(dec)) {
                ++stats.skipped;
                continue;
            }
            StarRecord star;
            const double wrappedRa = ra - 2.0 * kPi * std::floor(ra / (2.0 * kPi));
            star.ra = float(wrappedRa);
            star.dec = float(std::clamp(dec, -0.5 * kPi, 0.5 * kPi));
            star.brightness = kStarBrightnessScale * std::pow(10.0f, -0.3f * magnitude);
            star.colourClass = ColourClass(type);
            const uint32_t x = (std::min)(uint32_t(wrappedRa / (2.0 * kPi) * kStarGridWidth), kStarGridWidth - 1);
            const uint32_t y = (std::min)(uint32_t((star.dec + 0.5 * kPi) / kPi * kStarGridHeight), kStarGridHeight - 1);
            star.cell = y * kStarGridWidth + x;
            stats.brightestMagnitude = (std::min)(stats.brightestMagnitude, magnitude);
            records.push_back(star);
        }
        // By cell, brightest first; stable so equal stars keep catalogue order.
        std::stable_sort(records.begin(), records.end(), [](const StarRecord& a, const StarRecord& b) {
            return a.cell != b.cell ? a.cell < b.cell : a.brightness > b.brightness;
        });

        const uint32_t cells = kStarGridWidth * kStarGridHeight;
        const size_t headerFloats = cells;   // one uint per cell, four per float4 element
        outPacked.assign(headerFloats, 0.0f);
        std::vector<uint32_t> headers(cells, 0);
        uint32_t starIndex = 0;
        for (size_t i = 0; i < records.size();) {
            const uint32_t cell = records[i].cell;
            size_t end = i;
            while (end < records.size() && records[end].cell == cell) {
                ++end;
            }
            const uint32_t inCell = uint32_t(end - i);
            const uint32_t kept = (std::min)(inCell, kStarGridMaxPerCell);
            stats.skipped += inCell - kept;
            stats.maxPerCell = (std::max)(stats.maxPerCell, inCell);
            headers[cell] = (starIndex << 4) | kept;
            for (uint32_t k = 0; k < kept; ++k) {
                const StarRecord& s = records[i + k];
                outPacked.insert(outPacked.end(), { s.ra, s.dec, s.brightness, s.colourClass });
            }
            starIndex += kept;
            i = end;
        }
        std::memcpy(outPacked.data(), headers.data(), headers.size() * sizeof(uint32_t));
        stats.stars = starIndex;
        return true;
    }

    int RunBrightStarCatalogSelfTest(std::string& failed)
    {
        int passed = 0;
        const auto check = [&](bool ok, const char* name) {
            if (ok) {
                ++passed;
            } else {
                failed += failed.empty() ? name : std::string(",") + name;
            }
        };
        // Three stars: two in one cell (the brighter written second), one elsewhere, plus one without position.
        std::vector<uint8_t> file(kHeaderBytes + 4 * kEntryBytes, 0);
        const int32_t header[7] = { 0, 1, -4, 1, 1, 1, int32_t(kEntryBytes) };
        std::memcpy(file.data(), header, sizeof(header));
        const auto put = [&](size_t i, double ra, double dec, char type, int16_t mag100) {
            const size_t o = kHeaderBytes + i * kEntryBytes;
            const float xno = float(i + 1);
            std::memcpy(&file[o], &xno, 4);
            std::memcpy(&file[o + 4], &ra, 8);
            std::memcpy(&file[o + 12], &dec, 8);
            file[o + 20] = static_cast<uint8_t>(type);
            std::memcpy(&file[o + 22], &mag100, 2);
        };
        put(0, 1.0, 0.2, 'K', 300);
        put(1, 1.0001, 0.2001, 'B', 0);
        put(2, 4.0, -1.0, 'M', 500);
        put(3, 0.0, 0.0, 'A', 100);   // no position

        std::vector<float> packed;
        BrightStarCatalogStats stats;
        std::string error;
        const bool ok = BuildBrightStarGrid(file, packed, stats, error);
        check(ok && stats.entries == 4 && stats.stars == 3 && stats.skipped == 1 && stats.maxPerCell == 2, "counts");
        const size_t headerFloats = size_t(kStarGridWidth) * kStarGridHeight;
        check(packed.size() == headerFloats + 3 * 4, "size");

        const auto cellOf = [](double ra, double dec) {
            const uint32_t x = uint32_t(ra / (2.0 * kPi) * kStarGridWidth);
            const uint32_t y = uint32_t((dec + 0.5 * kPi) / kPi * kStarGridHeight);
            return y * kStarGridWidth + x;
        };
        uint32_t h = 0;
        if (packed.size() >= headerFloats) {
            std::memcpy(&h, &packed[cellOf(1.0, 0.2)], 4);
        }
        const uint32_t start = h >> 4;
        const bool headerOk = (h & 15u) == 2u && packed.size() >= headerFloats + (start + 2) * 4;
        check(headerOk, "header");
        if (headerOk) {
            const float* first = &packed[headerFloats + start * 4];
            // Brightest first: the mag-0 B star, brightness = scale, class 1.
            check(std::fabs(first[2] - kStarBrightnessScale) < 1e-5f && first[3] == 1.0f, "order");
            check(std::fabs(first[6] - kStarBrightnessScale * std::pow(10.0f, -0.9f)) < 1e-5f && first[7] == 5.0f,
                  "magnitude");
        }

        // A B1950 file (STARN > 0) is refused.
        std::vector<uint8_t> b1950 = file;
        const int32_t positive = 4;
        std::memcpy(&b1950[8], &positive, 4);
        check(!BuildBrightStarGrid(b1950, packed, stats, error), "j2000Only");
        return passed;
    }
}
