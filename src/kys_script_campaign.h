#pragma once
#include "kys_campaign.h"
#include <iterator>
#include <stdexcept>

namespace kysppc
{
// Privileged packed-record compatibility, used only by numeric script handlers.
// Each accessor names the affected record family. Growth protections remain at
// the historical write sites; this adapter never normalizes existing records.
class ScriptCampaignAccess
{
    Campaign& campaign_;

    // Numeric DOS instructions can address spare packed records. Check physical
    // capacity here, not the smaller number of entries loaded for normal play.
    static auto& record(auto& table, int index)
    {
        if (index < 0 || index >= std::ssize(table)) throw std::runtime_error("Invalid script record index");
        return table[index];
    }

public:
    explicit ScriptCampaignAccess(Campaign& campaign) : campaign_(campaign) { }

    TRole& role(int index) const { return record(campaign_.state_->roles, index); }

    TItem& item(int index) const { return record(campaign_.state_->items, index); }

    TScene& scene(int index) const { return record(campaign_.state_->scenes, index); }

    TMagic& magic(int index) const { return record(campaign_.state_->magics, index); }

    TShop& shop(int index) const { return record(campaign_.state_->shops, index); }

    auto& sceneTiles(int scene) const { return record(campaign_.state_->sceneTiles, scene); }

    auto& sceneEvents(int scene) const { return record(campaign_.state_->sceneEvents, scene); }

    auto& sceneEvent(int scene, int slot) const { return record(sceneEvents(scene), slot); }

    auto& scenePlane(int scene, int plane) const { return record(sceneTiles(scene), plane); }

    int16_t& sceneTile(int scene, int plane, int x, int y) const
    {
        if (!scene::valid(x, y)) throw std::runtime_error("Invalid scene tile");
        return scenePlane(scene, plane)[x][y];
    }

    auto& party() const { return campaign_.state_->teamList; }

    auto& inventory() const { return campaign_.state_->inventory; }
};
}    // namespace kysppc
