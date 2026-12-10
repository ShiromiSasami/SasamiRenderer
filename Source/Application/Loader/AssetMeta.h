#pragma once

#include <string>

namespace SasamiEngine::inline Application::Loader
{
    // `<asset>.meta` beside an asset: an ini file with a stable GUID ([asset] guid) and the import
    // settings the asset was first loaded with ([model] format / uniform_scale). Scenes store the GUID
    // next to the path, so an asset moved together with its .meta is still found. The .meta files are
    // meant to be committed with the asset (like Unity's), since the GUID must be the same on every clone.
    //
    // Asset paths are the ones LoadModel takes: relative to Assets/ (ApplicationResourcePaths) or absolute.
    // Thread-safe: the GUID index is guarded by a mutex.
    namespace AssetMeta
    {
        // The GUID of the .meta beside assetPath, writing one (a new GUID plus these import settings)
        // when there is none. An existing .meta is never rewritten. Empty when the file cannot be
        // read or written (logged).
        std::string EnsureModelMeta(const std::string& assetPath, const char* format, float uniformScale);

        // The path of the asset whose .meta has this GUID, or empty. storedPath (the path saved next to the
        // GUID) is returned as is while its .meta still holds the GUID and its asset is there, so a copy
        // elsewhere never wins and assets outside Assets/ need no scan. Otherwise the Assets/-relative path
        // ('/' separators) from an index built by scanning Assets/ for .meta files, on first use and again
        // whenever a GUID is missing or its .meta has gone, so an asset moved while the app runs is found too.
        std::string FindPathByGuid(const std::string& guid, const std::string& storedPath = {});
    }
}

namespace SasamiEngine::inline Application { using namespace Loader; }
