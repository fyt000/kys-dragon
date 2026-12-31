#pragma once

#include "kys_records.h"
#include <optional>

namespace kysppc
{
// Packed EquipType values other than the armor slot use the weapon slot.
inline auto& assignedItem(auto& role, const TItem& item)
{
    if (item.ItemType == ItemCategory::PracticeBook) return role.PracticeBook;
    return role.Equip[item.EquipType == equipment::Armor ? equipment::Armor : equipment::Weapon];
}

struct PracticeProgress
{
    int level;
    int baseCost;

    bool mastered() const { return level >= magicLevels; }

    // Learning a new technique costs the same as advancing from level one.
    int nextCost() const { return level > 0 ? level * baseCost : baseCost; }
};

inline PracticeProgress practiceProgress(const TRole& role, const TItem& book)
{
    int level = 0;
    if (book.Magic > 0)
        for (int slot = 0; slot < magicSlots; ++slot)
            if (role.Magic[slot] == book.Magic)
            {
                level = magicLevel(role.MagLevel[slot]);
                break;
            }
    return { level, book.NeedExp * (7 - role.Aptitude / 15) };
}

// In panel order. A negative requirement sets an upper bound.
struct ItemRequirement
{
    int16_t TRole::* role;
    int16_t TItem::* item;
    const char* label;
};

inline constexpr ItemRequirement itemRequirements[] = {
    { &TRole::MaxMP, &TItem::NeedMP, "內力" },
    { &TRole::Attack, &TItem::NeedAttack, "攻擊" },
    { &TRole::Speed, &TItem::NeedSpeed, "輕功" },
    { &TRole::UsePoi, &TItem::NeedUsePoi, "用毒" },
    { &TRole::Medicine, &TItem::NeedMedicine, "醫療" },
    { &TRole::MedPoi, &TItem::NeedMedPoi, "解毒" },
    { &TRole::Fist, &TItem::NeedFist, "拳掌" },
    { &TRole::Sword, &TItem::NeedSword, "御劍" },
    { &TRole::Knife, &TItem::NeedKnife, "耍刀" },
    { &TRole::Unusual, &TItem::NeedUnusual, "特殊" },
    { &TRole::HidWeapon, &TItem::NeedHidWeapon, "暗器" },
    { &TRole::Aptitude, &TItem::NeedAptitude, "資質" },
};

// Item effects are presented in packed item order. Their role field and
// optional property cap stay paired even if the display order changes.
enum class ItemEffectKind
{
    Additive,
    MPType,
    DoubleAttack,
    DerivedInjury
};

struct ItemEffectDescriptor
{
    int16_t TRole::* role;
    int16_t TItem::* item;    // nullptr for injury, which is derived from healing
    const char* name;
    const char* label;
    ItemEffectKind kind = ItemEffectKind::Additive;
    std::optional<RoleProperty> property;
};

inline constexpr ItemEffectDescriptor itemEffects[] = {
    { &TRole::CurrentHP, &TItem::AddCurrentHP, "hp", "生命" },
    { &TRole::MaxHP, &TItem::AddMaxHP, "max_hp", "生命最大值" },
    { &TRole::Poison, &TItem::AddPoi, "poison", "中毒" },
    { &TRole::PhyPower, &TItem::AddPhyPower, "stamina", "體力" },
    { &TRole::MPType, &TItem::ChangeMPType, "mp_type", "內力門路", ItemEffectKind::MPType },
    { &TRole::CurrentMP, &TItem::AddCurrentMP, "mp", "內力" },
    { &TRole::MaxMP, &TItem::AddMaxMP, "max_mp", "內力最大值" },
    { &TRole::Attack, &TItem::AddAttack, "attack", "攻擊", ItemEffectKind::Additive, RoleProperty::Attack },
    { &TRole::Speed, &TItem::AddSpeed, "speed", "輕功", ItemEffectKind::Additive, RoleProperty::Speed },
    { &TRole::Defence, &TItem::AddDefence, "defence", "防禦", ItemEffectKind::Additive, RoleProperty::Defence },
    { &TRole::Medicine, &TItem::AddMedicine, "medicine", "醫療", ItemEffectKind::Additive, RoleProperty::Medicine },
    { &TRole::UsePoi, &TItem::AddUsePoi, "use_poison", "用毒", ItemEffectKind::Additive, RoleProperty::UsePoison },
    { &TRole::MedPoi, &TItem::AddMedPoi, "detox", "解毒", ItemEffectKind::Additive, RoleProperty::Detox },
    { &TRole::DefPoi, &TItem::AddDefPoi, "poison_resistance", "抗毒", ItemEffectKind::Additive,
        RoleProperty::PoisonResistance },
    { &TRole::Fist, &TItem::AddFist, "fist", "拳掌", ItemEffectKind::Additive, RoleProperty::Fist },
    { &TRole::Sword, &TItem::AddSword, "sword", "御劍", ItemEffectKind::Additive, RoleProperty::Sword },
    { &TRole::Knife, &TItem::AddKnife, "knife", "耍刀", ItemEffectKind::Additive, RoleProperty::Knife },
    { &TRole::Unusual, &TItem::AddUnusual, "unusual", "特殊", ItemEffectKind::Additive, RoleProperty::Unusual },
    { &TRole::HidWeapon, &TItem::AddHidWeapon, "hidden_weapon", "暗器", ItemEffectKind::Additive,
        RoleProperty::HiddenWeapon },
    { &TRole::Knowledge, &TItem::AddKnowledge, "knowledge", "武學", ItemEffectKind::Additive, RoleProperty::Knowledge },
    { &TRole::Ethics, &TItem::AddEthics, "ethics", "品德", ItemEffectKind::Additive, RoleProperty::Ethics },
    { &TRole::AttTwice, &TItem::AddAttTwice, "attack_twice", "左右互搏", ItemEffectKind::DoubleAttack,
        RoleProperty::DoubleAttack },
    { &TRole::AttPoi, &TItem::AddAttPoi, "attack_poison", "帶毒", ItemEffectKind::Additive,
        RoleProperty::AttackPoison },
    { &TRole::Hurt, nullptr, "injury", "受傷", ItemEffectKind::DerivedInjury },
};
}    // namespace kysppc
