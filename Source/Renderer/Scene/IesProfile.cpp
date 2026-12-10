// IES LM-63 (1995 / 2002) parser and resampler for IesProfile. Layout after the keyword lines:
//   TILT=NONE | TILT=INCLUDE (then geometry, pair count, angles, factors)
//   lamps lumens/lamp multiplier #vertical #horizontal photometricType units width length height
//   ballast futureUse watts
//   vertical angles, horizontal angles, then candela for each horizontal angle (#vertical values each)
// Type C horizontal symmetry is read from the last horizontal angle: 0 axial, 90 quadrant, 180 bilateral, 360 full.

#include "Renderer/Scene/IesProfile.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iterator>
#include <sstream>

namespace SasamiEngine::inline Renderer::Scene
{
    namespace
    {
        constexpr double kAngleEpsilon = 1e-3;
        constexpr uint32_t kMaxAngles = 4096u;
        // 181 x 361 (1 degree steps) is the densest layout in common use.
        constexpr double kMaxCandelaValues = 1 << 20;

        // Finds the segment of the ascending angles holding x; false outside [front, back].
        bool Locate(const std::vector<double>& angles, double x, size_t& index, double& t)
        {
            if (x < angles.front() - kAngleEpsilon || x > angles.back() + kAngleEpsilon) {
                return false;
            }
            index = 0;
            t = 0.0;
            if (angles.size() == 1) {
                return true;
            }
            x = std::clamp(x, angles.front(), angles.back());
            const auto it = std::upper_bound(angles.begin(), angles.end(), x);
            index = std::min(static_cast<size_t>(std::max<std::ptrdiff_t>(it - angles.begin() - 1, 0)), angles.size() - 2);
            t = (x - angles[index]) / (angles[index + 1] - angles[index]);
            return true;
        }

        // Maps a horizontal angle in [0, 360) onto the angles the file stores, by its symmetry.
        double FoldHorizontal(double phi, double lastAngle)
        {
            if (lastAngle <= kAngleEpsilon) {
                return 0.0;
            }
            if (std::abs(lastAngle - 90.0) <= kAngleEpsilon) {
                const double p = std::fmod(phi, 180.0);
                return p > 90.0 ? 180.0 - p : p;
            }
            if (std::abs(lastAngle - 180.0) <= kAngleEpsilon) {
                return phi > 180.0 ? 360.0 - phi : phi;
            }
            return phi;
        }
    }

    bool ParseIesProfile(const std::string& text, IesProfile& out, std::string& error)
    {
        std::istringstream lines(text);
        std::string line;
        std::string tilt;
        while (std::getline(lines, line)) {
            const size_t start = line.find_first_not_of(" \t");
            if (start != std::string::npos && line.compare(start, 5, "TILT=") == 0) {
                tilt = line.substr(start + 5);
                tilt.erase(tilt.find_last_not_of(" \t\r") + 1);
                break;
            }
        }
        if (tilt.empty()) {
            error = "no TILT= line (not an IES LM-63 file)";
            return false;
        }

        std::string rest((std::istreambuf_iterator<char>(lines)), std::istreambuf_iterator<char>());
        std::replace(rest.begin(), rest.end(), ',', ' ');
        std::istringstream tokens(rest);
        bool badNumber = false;
        const auto next = [&]() -> double {
            std::string token;
            if (!(tokens >> token)) {
                badNumber = true;
                return 0.0;
            }
            char* end = nullptr;
            const double value = std::strtod(token.c_str(), &end);
            if (end == token.c_str() || *end != '\0' || !std::isfinite(value)) {
                badNumber = true;
            }
            return value;
        };

        if (tilt == "INCLUDE") {
            next(); // lamp-to-luminaire geometry
            const double pairs = next();
            if (badNumber || pairs < 0.0 || pairs > kMaxAngles) {
                error = "bad TILT=INCLUDE data";
                return false;
            }
            for (int i = 0; i < 2 * static_cast<int>(pairs); ++i) {
                next();
            }
        } else if (tilt != "NONE") {
            error = "TILT=" + tilt + " is not supported (NONE or INCLUDE)";
            return false;
        }

        next();                                 // number of lamps
        next();                                 // lumens per lamp
        const double multiplier = next();
        const double verticalCount = next();
        const double horizontalCount = next();
        const double photometricType = next();
        for (int i = 0; i < 7; ++i) {
            next(); // units, width, length, height, ballast factor, future use, input watts
        }
        if (badNumber) {
            error = "truncated or non-numeric header";
            return false;
        }
        if (photometricType != 1.0) {
            error = "photometric type " + std::to_string(photometricType) + " is not supported (type C = 1)";
            return false;
        }
        if (verticalCount < 2.0 || verticalCount > kMaxAngles || horizontalCount < 1.0 || horizontalCount > kMaxAngles
            || verticalCount != std::floor(verticalCount) || horizontalCount != std::floor(horizontalCount)
            || verticalCount * horizontalCount > kMaxCandelaValues) {
            error = "bad angle counts";
            return false;
        }

        std::vector<double> vertical(static_cast<size_t>(verticalCount));
        std::vector<double> horizontal(static_cast<size_t>(horizontalCount));
        for (double& a : vertical) {
            a = next();
        }
        for (double& a : horizontal) {
            a = next();
        }
        std::vector<double> candela(vertical.size() * horizontal.size());
        for (size_t i = 0; i < candela.size() && !badNumber; ++i) {
            candela[i] = next() * multiplier;
        }
        if (badNumber) {
            error = "truncated or non-numeric angle / candela data";
            return false;
        }
        if (!std::is_sorted(vertical.begin(), vertical.end()) || !std::is_sorted(horizontal.begin(), horizontal.end())
            || std::adjacent_find(vertical.begin(), vertical.end()) != vertical.end()
            || std::adjacent_find(horizontal.begin(), horizontal.end()) != horizontal.end()) {
            error = "angles must be strictly ascending";
            return false;
        }
        const bool verticalOk = (std::abs(vertical.front()) <= kAngleEpsilon || std::abs(vertical.front() - 90.0) <= kAngleEpsilon)
                             && vertical.back() <= 180.0 + kAngleEpsilon;
        const double lastH = horizontal.back();
        const bool horizontalOk = std::abs(horizontal.front()) <= kAngleEpsilon
                               && (lastH <= kAngleEpsilon || std::abs(lastH - 90.0) <= kAngleEpsilon
                                   || std::abs(lastH - 180.0) <= kAngleEpsilon || std::abs(lastH - 360.0) <= kAngleEpsilon);
        if (!verticalOk || !horizontalOk) {
            error = "unsupported angle range (vertical 0 or 90 .. <= 180, horizontal 0 .. 0 / 90 / 180 / 360)";
            return false;
        }
        const double peak = *std::max_element(candela.begin(), candela.end());
        if (*std::min_element(candela.begin(), candela.end()) < 0.0 || !(peak > 0.0) || !std::isfinite(peak)) {
            error = "candela values must be >= 0 and finite with a positive peak";
            return false;
        }

        out.values.assign(IesProfile::kValueCount, 0.0f);
        const size_t nv = vertical.size();
        for (uint32_t h = 0; h < IesProfile::kHorizontalSamples; ++h) {
            const double phi = FoldHorizontal(360.0 * h / IesProfile::kHorizontalSamples, lastH);
            size_t hi = 0;
            double ht = 0.0;
            Locate(horizontal, phi, hi, ht);
            const size_t hj = horizontal.size() == 1 ? 0 : hi + 1;
            for (uint32_t v = 0; v < IesProfile::kVerticalSamples; ++v) {
                const double theta = 180.0 * v / (IesProfile::kVerticalSamples - 1);
                size_t vi = 0;
                double vt = 0.0;
                if (!Locate(vertical, theta, vi, vt)) {
                    continue; // outside the measured vertical range: no light
                }
                const auto at = [&](size_t hIndex, size_t vIndex) { return candela[hIndex * nv + vIndex]; };
                const double a = at(hi, vi) + (at(hi, vi + 1) - at(hi, vi)) * vt;
                const double b = at(hj, vi) + (at(hj, vi + 1) - at(hj, vi)) * vt;
                out.values[h * IesProfile::kVerticalSamples + v] = static_cast<float>((a + (b - a) * ht) / peak);
            }
        }
        if (*std::max_element(out.values.begin(), out.values.end()) <= 0.0f) {
            // e.g. a beam that only lights between two vertical samples (they are 180 / 63 = 2.86 degrees apart).
            error = "no light at the resampled angles (beam narrower than the 2.86 degree vertical step)";
            return false;
        }
        out.peakCandela = static_cast<float>(peak);
        out.verticalAngles = static_cast<uint32_t>(vertical.size());
        out.horizontalAngles = static_cast<uint32_t>(horizontal.size());
        return true;
    }
}
