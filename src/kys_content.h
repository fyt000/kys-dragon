#pragma once

#include "kys_map_geometry.h"
#include "kys_records.h"
#include "kys_rule_config.h"
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kysppc
{

// Presentation only. The signature covers the entire packed field, including
// padding. Never write display text back into TRole or script memory.
struct RoleNameOverride
{
    int id;
    std::string packed, display;
};

struct RolePortraitOverride
{
    int head;
    std::string packed, variant;
};

// Each match.bin entry is three consecutive DOS words.
struct WeaponMatch
{
    int16_t weapon, magic, bonus;
};

static_assert(sizeof(WeaponMatch) == 6);

// Baseline maps, script bytecode and resolved content configuration.
// Scripts mutate records owned by Campaign.
struct GameContent
{
    std::string appPath, appPathCommon{ };
    std::string saveDirectory;
    std::string resourcePath(const std::string& name) const;
    std::vector<RoleNameOverride> roleNameOverrides;
    std::map<int, RolePortraitOverride> rolePortraitOverrides;
    bool dialoguePortraits = true;
    std::string_view portraitVariant(int id, const TRole& role) const;
    int modVersion = 12;
    int itemBeginPic = 3501;
    int beginEvent = 691;
    int beginScene = 70;
    int beginSx = 20;
    int beginSy = 19;
    int softstarBeginTalk = 2547;
    int softstarNumTalk = 18;
    int maxPhysicalPower = 100;
    int moneyId = 174;
    int compassId = 182;
    int beginLeaveEvent = 950;
    int beginBattleRolePic = 2553;
    int maxLevel = 30;
    int maxWeaponMatch = 7;
    int minKnowledge = 80;
    int maxItemAmount = dosInventorySlots;
    int initialMaxAddPro = 0, initialSemiRealTime = 0;
    double initialExpRate = 1.0;
    rules::Configuration initialRuleConfig;
    int maxHp = 999;
    int maxMp = 999;
    int maxProList[int(RoleProperty::Count)] = { };

    int propertyLimit(RoleProperty property) const { return maxProList[int(property)]; }

    int lifeHurt = 10;
    int poisonHurt = 10;
    int medLife = 4;
    int novelBook = 144;
    int maxHeadNum = 189;
    int beginWalkPic = walk::firstPicture;
    world::Grid earth{ };
    world::Grid surface{ };
    world::Grid building{ };
    world::Grid buildX{ };
    world::Grid buildY{ };
    int16_t leaveList[100] = { };
    int16_t effectList[200] = { };
    int16_t levelUpList[100] = { };
    WeaponMatch matchList[100] = { };
    std::vector<uint8_t> scriptBytes, talkBytes;
    std::vector<int> scriptOffsets, talkOffsets;
    std::vector<TWarData> battles;
    std::vector<int> battleFieldOffsets;
    std::vector<int16_t> battleFields;

    int walkPicture(int direction, int frame = 0) const { return walk::picture(direction, frame, beginWalkPic); }

    std::span<const uint8_t> dialogueRecord(int id) const;
    std::vector<int16_t> scriptWords(int id) const;
    std::span<const int16_t> battleLayout(int id) const;
};

}    // namespace kysppc
