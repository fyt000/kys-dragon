#include "kys_assets.h"

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

namespace kysppc
{

#ifdef __EMSCRIPTEN__
bool usesAssetBundles() { return true; }

bool canReadAhead()
{
    return EM_ASM_INT({ return navigator.connection && navigator.connection.saveData ? 0 : 1; }) != 0;
}

bool assetReady(const std::string& path)
{
    // Avoid entering Asyncify for an optional read. The synchronous
    // fallback will wait for the same file if it is actually needed.
    return EM_ASM_INT({
        try { return FS.lookupPath(UTF8ToString($0)).node.dragonLoaded ? 1 : 0; }
        catch (_) { return 0; }
    },path.c_str()) != 0;
}

ArtworkStatus requestAssetFiles(const std::string& paths, bool speculative)
{
    // clang-format off
    return static_cast<ArtworkStatus>(EM_ASM_INT({
        return Module.prefetchArtwork(UTF8ToString($0), !!$1);
    }, paths.c_str(), int(speculative)));
    // clang-format on
}
#else
bool usesAssetBundles() { return false; }

bool canReadAhead() { return true; }

bool assetReady(const std::string&) { return true; }

ArtworkStatus requestAssetFiles(const std::string&, bool) { return ArtworkStatus::Ready; }
#endif

ArtworkIO artworkIO()
{
    if (!usesAssetBundles()) return { };
    return { .request = requestAssetFiles, .ready = assetReady, .readAhead = canReadAhead };
}

}    // namespace kysppc
