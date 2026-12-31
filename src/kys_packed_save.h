#pragma once
#include "kys_campaign_data.h"
#include <array>
#include <filesystem>
#include <memory>

namespace kysppc
{
struct GameContent;
struct GameView;

// Original packed header words, in on-disk order. Runtime RNG and suspended
// operations have no representation in these files.
struct PackedPosition
{
    int16_t inShip, savedSceneIndex, worldY, worldX, sceneY, sceneX, worldFacing;
    // The last word stores scene facing inside a scene, ship facing on the world map.
    int16_t shipX, shipY, shipX1, shipY1, shipFace;

    static constexpr int16_t direction(int value) { return facing::valid(value) ? int16_t(value) : 0; }
};

static_assert(sizeof(PackedPosition) == 24);

struct PackedCampaign
{
    PackedPosition position{ };
    std::unique_ptr<CampaignData> records = std::make_unique<CampaignData>();
};

// Counts are decoded and bounds-checked once, at the ranger.idx boundary.
struct PackedRecordLayout
{
    int roles, items, scenes, magics, shops;
    uintmax_t bytes;
};

// Replacement and rollback use the same R/S/D order as the original files.
namespace packedFile
{
enum Part
{
    Records,    // ranger.grp / rN.grp
    Tiles,      // allsin.grp / sN.grp
    Events,     // alldef.grp / dN.grp
    Count
};
}

using PackedSlotPaths = std::array<std::filesystem::path, packedFile::Count>;

PackedRecordLayout readPackedRecordLayout(const GameContent& content);
PackedCampaign readInitialCampaign(const GameContent& content, const CampaignData& settings);
PackedSlotPaths packedSlotPaths(const std::filesystem::path& directory, int slot);
PackedCampaign readPackedCampaign(
    const GameContent& content, const CampaignData& settings, const std::filesystem::path& directory, int slot);
void writePackedCampaign(const GameView& game, const std::filesystem::path& directory, int slot);
}    // namespace kysppc
