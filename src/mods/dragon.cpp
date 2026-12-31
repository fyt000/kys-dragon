#include "kys_campaign.h"
#include "kys_content.h"
#include "mod.h"
#include "rules/dragon_dos12.h"
#include "rules/growth_state.h"
#include "rules/rules_internal.h"
#include <algorithm>
#include <charconv>
#include <random>
#include <stdexcept>

namespace kysppc
{

namespace mods
{
namespace
{
class DragonMod final : public Definition
{
public:
    int version() const override { return 12; }

    const char* name() const override { return "苍龙逐日"; }

    const char* ruleProfile() const override { return "dragon_dos12"; }

    const rules::ProgressionRules& progression() const override { return rules::dragonDos12Progression(); }

    const CombatRules& combat() const override { return rules::dragonDos12Combat(); }

    bool configurableGrowth() const override { return true; }

    const char* titleMenuImage() const override { return "resource/title-menu.webp"; }

    bool renameHomeScene() const override { return false; }

    bool clearPreviousEventTile(int targetScene, int currentScene) const override
    { return targetScene == currentScene; }

    PresentationDefaults presentationDefaults() const override
    { return { "蒼龍逐日 · KYS Dragon", 170, 278, { }, 200 }; }

    int hiddenWeaponAnimation(int roleId, const TRole& role, int itemId) const override
    {
        // The island ninjas throw 黑血神針. Their only strip shows the
        // throws, but R puts it under 拳掌 and leaves the utility slot empty.
        // Reuse its pictures without moving the offsets for 九陰白骨爪.
        constexpr int16_t ninjaFrames[] = { 0, 10, 0, 0, 0 };
        if (roleId >= 497 && roleId <= 515 && role.HeadNum == 93 && itemId == 35 && role.Magic[0] == 11
            && std::ranges::equal(role.AmiFrameNum, ninjaFrames))
            return 1;
        return 0;
    }

    std::string defaultPlayerName(const std::string& dataName) const override
    { return dataName == "資" ? "小虾米" : dataName; }

    StartingStatsResult createStartingStats(TRole& role, const std::string&, const RulesRandom& random) const override
    {
        rules::dragon_dos12::rollStartingStats(role, random);
        return { };
    }

    bool applySpecialStartingStats(TRole& role, const std::string& name) const override
    {
        if (name != "小小豬" && name != "見賢思齊") return false;
        const bool alternate = name == "見賢思齊";
        role.CurrentHP = role.MaxHP = 50;
        role.CurrentMP = role.MaxMP = 50;
        role.MPType = 2;
        role.IncLife = 10;
        role.Attack = role.Defence = alternate ? 60 : 30;
        role.Speed = 30;
        role.Medicine = role.UsePoi = role.MedPoi = 30;
        role.Fist = role.Sword = role.Knife = role.Unusual = role.HidWeapon = 30;
        role.Aptitude = alternate ? 45 : 100;
        return true;
    }

    void finishCharacterCreation(
        Campaign& campaign, const GameContent& content, const std::string& name, uint32_t seed) const override
    {
        // Growth has its own seed and does not consume battle randomness.
        campaign.startGrowthCampaign(seed);
    }
};
}    //namespace

const Definition& dragon()
{
    static DragonMod mod;
    return mod;
}

std::vector<RoleNameOverride> dragonRoleNameOverrides()
{
    // DOS 1.2 contains two literal '?' bytes in place of one missing glyph.
    // The author has not confirmed these reconstructions. See docs/dragon-r-names.md.
    // Key by R array index. ListNum (290) and portraits are shared.
    using namespace std::string_literals;
    static_assert(sizeof(TRole) == 182 && offsetof(TRole, Name) == 8 && sizeof(TRole::Name) == 10);
    return {
        { 502, "\xA5\x5B\xC3\xC3\xAC\x71??\0\0"s, "加藤段蔵" },
        { 506, "\xCF\x43\xB4\xD3\xB2\x4D??\0\0"s, "柘植清広" },
        { 515, "??\xAC\xC3\0\0\0\0\0\0"s, "円珍" },
        { 519, "??\xA5\xBB\xC0\x73\xB0\xA8\0\0"s, "坂本龍馬" },
    };
}

void setDragonPortraitDefaults(GameContent& content)
{
    // A range is valid only when every role has the same packed signature.
    // Include the padding and damaged glyphs, independent of display names.
    struct Guard
    {
        int first, last, head;
        std::string_view hex, variant;
    };

    static constexpr Guard guards[] = {
#include "dragon_portraits.inc"
    };
    content.rolePortraitOverrides.clear();
    for (const auto& [first, last, head, hex, variant] : guards)
    {
        std::string bytes(sizeof(TRole::Name), '\0');
        if (first < 0 || first > last || hex.size() != bytes.size() * 2)
            throw std::logic_error("Invalid Dragon portrait guard");
        for (size_t i = 0; i < bytes.size(); ++i)
        {
            unsigned char value{ };
            const char* pair = hex.data() + 2 * i;
            const auto [end, error] = std::from_chars(pair, pair + 2, value, 16);
            if (error != std::errc{ } || end != pair + 2) throw std::logic_error("Invalid Dragon portrait signature");
            bytes[i] = static_cast<char>(value);
        }
        for (int id = first; id <= last; ++id)
            if (!content.rolePortraitOverrides.try_emplace(id, head, bytes, std::string(variant)).second)
                throw std::logic_error("Duplicate Dragon portrait guard");
    }
}
}    //namespace mods

}    // namespace kysppc
