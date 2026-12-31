#pragma once
#include <cstdint>

namespace kysppc
{
// Numeric values also appear in CLI observations, captures and replay logs.
enum class GameLocation
{
    World = 0,
    Scene = 1,
    Battle = 2,
    Title = 3,
    GameOver = 4
};

constexpr bool isExplorationMap(GameLocation location)
{ return location == GameLocation::World || location == GameLocation::Scene; }

constexpr bool isMapLocation(GameLocation location)
{ return isExplorationMap(location) || location == GameLocation::Battle; }

enum class BattleResult
{
    Ongoing = 0,
    Win = 1,
    Loss = 2
};

enum class BattleTeam : int16_t
{
    Party = 0,
    Enemy = 1
};

// The script-visible battle record stores a completed turn as 1, movement as 2.
enum class BattleTurn : int16_t
{
    Ready = 0,
    Complete = 1,
    Moved = 2
};

inline constexpr int sceneExitCount = 3;

enum class SceneAccess : int16_t
{
    Open = 0,
    Locked = 1,
    SpeedGate = 2
};

// AutoMode and the script's floating-number mode retain DOS word values.
enum class BattleStrategy : int16_t
{
    Manual = 0,
    Attack = 1,
    Balanced = 2,
    Rest = 3
};

namespace equipment
{
enum Slot : int16_t
{
    Weapon = 0,
    Armor = 1,
    SlotCount
};
}

namespace ailment
{
// The DOS injury and poison bars split the usual 0..99 scale into thirds.
inline constexpr int mildLimit = 33, moderateLimit = 66, maximum = 99;
}

// Keep these as words for the role and item member-pointer tables.
namespace roleSex
{
inline constexpr int16_t male = 0, female = 1, transformed = 2;
}

namespace mpType
{
inline constexpr int16_t yin = 0, yang = 1, balanced = 2;
}

enum class MagicDamage : int16_t
{
    HitPoints = 0,
    DrainMP = 1
};

// One word in TMagic. CLI observations expose the same area_type codes.
enum class AttackArea : int16_t
{
    Point = 0,
    Line = 1,
    Cross = 2,
    Square = 3
};

constexpr bool isAttackArea(AttackArea area) { return area >= AttackArea::Point && area <= AttackArea::Square; }

enum class BattleNumberKind
{
    Damage = 0,
    Drain = 1,
    Poison = 2,
    Healing = 3,
    Detox = 4
};

// Battle actor indices are only valid until the battle order is rearranged.
struct BattleActorIndex
{
    int value;
};

struct RoleId
{
    int value;
};

// This field is one signed word in the packed item record.
enum class ItemCategory : int16_t
{
    Unknown = -1,
    Story = 0,
    Equipment = 1,
    PracticeBook = 2,
    Consumable = 3,
    HiddenWeapon = 4
};

constexpr bool isItemCategory(ItemCategory type)
{ return type >= ItemCategory::Story && type <= ItemCategory::HiddenWeapon; }

constexpr bool isAssignable(ItemCategory type)
{ return type == ItemCategory::Equipment || type == ItemCategory::PracticeBook; }

constexpr bool isBattleItem(ItemCategory type)
{ return type == ItemCategory::Consumable || type == ItemCategory::HiddenWeapon; }

struct BattlePosition
{
    int x = -1, y = -1;
};
}    // namespace kysppc
