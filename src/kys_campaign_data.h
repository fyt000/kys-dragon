#pragma once
#include "kys_map_geometry.h"
#include "kys_records.h"
#include "kys_rule_config.h"
#include <iterator>
#include <vector>

namespace kysppc
{
struct CampaignData
{
    int16_t teamList[partyCapacity] = { };
    std::vector<TItemList> inventory{ };
    TRole roles[2032]{ };
    static constexpr int itemCapacity = 725;
    TItem items[itemCapacity]{ };
    TScene scenes[201]{ };
    TMagic magics[999]{ };
    TShop shops[11]{ };
    int sceneAmount = 0;
    int roleCount = int(std::size(roles));
    int itemCount = int(std::size(items));
    int magicCount = int(std::size(magics));
    static constexpr int mapCapacity = 401;
    scene::Tiles sceneTiles[mapCapacity]{ };
    scene::EventTable sceneEvents[mapCapacity]{ };
    int semiRealTime = 0;
    int maxAddPro = 0;
    double expRate = 1.0;
    rules::Configuration ruleConfig;

    int itemQuantity(int item) const;
    bool isPartyMember(int role) const;
    bool canEquip(int role, int item) const;
};
}    // namespace kysppc
