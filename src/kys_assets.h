#pragma once
#include <kys/map_effects/artwork_io.hpp>

namespace kysppc
{
using kys::map_effects::ArtworkIO;
using kys::map_effects::ArtworkStatus;

ArtworkIO artworkIO();
// Scheduling hints only. A normal open remains authoritative and retries
// files even if a speculative bundle request has failed.
bool usesAssetBundles();
bool canReadAhead();
bool assetReady(const std::string& path);
ArtworkStatus requestAssetFiles(const std::string& paths, bool speculative = false);
}
