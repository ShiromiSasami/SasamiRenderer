#include "Loader/SplitModelParts.h"

#include <cctype>
#include <cstdio>
#include <system_error>

namespace SasamiEngine::inline Application::Loader
{
    std::vector<std::filesystem::path> ResolveModelSourceFiles(const std::string& path)
    {
        namespace fs = std::filesystem;
        std::error_code ec;
        const fs::path whole(path);
        if (fs::is_regular_file(whole, ec)) {
            return { whole };
        }

        std::vector<fs::path> parts;
        const std::string stem = whole.stem().string();
        const std::string ext = whole.extension().string();
        for (int i = 0; i < 100; ++i) {
            char suffix[16];
            std::snprintf(suffix, sizeof(suffix), ".part%02d", i);
            fs::path part = whole.parent_path() / (stem + suffix + ext);
            if (!fs::is_regular_file(part, ec)) {
                break;
            }
            parts.push_back(std::move(part));
        }
        return parts;
    }

    int ParseModelPartName(const std::string& fileName, std::string& outWholeName)
    {
        const std::filesystem::path name(fileName);
        const std::string stem = name.stem().string(); // "X.part00" for "X.part00.fbx"
        constexpr size_t kSuffixLength = 7;            // ".partNN"
        if (stem.size() <= kSuffixLength) {
            return -1;
        }
        const size_t at = stem.size() - kSuffixLength;
        if (stem.compare(at, 5, ".part") != 0 ||
            !std::isdigit(static_cast<unsigned char>(stem[at + 5])) ||
            !std::isdigit(static_cast<unsigned char>(stem[at + 6]))) {
            return -1;
        }
        outWholeName = stem.substr(0, at) + name.extension().string();
        return (stem[at + 5] - '0') * 10 + (stem[at + 6] - '0');
    }
}
