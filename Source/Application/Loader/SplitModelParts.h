#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace SasamiEngine::inline Application::Loader
{
    // A model file too large for the repository is stored as numbered parts next to where the
    // whole file would be: Models/X.fbx becomes Models/X.part00.fbx, X.part01.fbx, ... (written by
    // Source/NativeTools/Assets/split_fbx.py). Callers keep using the whole-file path.
    //
    // Returns { path } when that file exists, otherwise the consecutive parts from part00 in
    // order, otherwise an empty list.
    std::vector<std::filesystem::path> ResolveModelSourceFiles(const std::string& path);

    // Part number of a file named <stem>.partNN<ext>, or -1 when the name is not a part.
    // outWholeName receives <stem><ext>.
    int ParseModelPartName(const std::string& fileName, std::string& outWholeName);
}
