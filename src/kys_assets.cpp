#include "kys_assets.h"

#include <SDL3_image/SDL_image.h>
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
    return EM_ASM_INT(
               {
                   try
                   {
                       return FS.lookupPath(UTF8ToString($0)).node.dragonLoaded ? 1 : 0;
                   } catch (_) { return 0; }
               },
               path.c_str())
        != 0;
}

ArtworkStatus requestAssetFiles(const std::string& paths, bool speculative)
{
    return static_cast<ArtworkStatus>(
        EM_ASM_INT({ return Module.prefetchArtwork(UTF8ToString($0), !!$1); }, paths.c_str(), int(speculative)));
}
#else
bool usesAssetBundles() { return false; }

bool canReadAhead() { return true; }

bool assetReady(const std::string&) { return true; }

ArtworkStatus requestAssetFiles(const std::string&, bool) { return ArtworkStatus::Ready; }
#endif

SDL_Surface* loadSurfaceFromFile(const std::string& filename) { return IMG_Load(filename.c_str()); }

SDL_Surface* loadSurfaceFromMem(const char* p, int len)
{
    SDL_IOStream* io = SDL_IOFromMem((void*)p, len);
    if (!io) { return nullptr; }
    return IMG_Load_IO(io, true);
}

}    // namespace kysppc
