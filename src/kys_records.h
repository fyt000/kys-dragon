#pragma once

#include "kys_types.h"
#include <algorithm>
#include <cstdint>
#include <cstddef>

namespace kysppc
{

struct TItemList
{
    int16_t Number = -1;
    int16_t Amount = 0;
};

// Fixed dimensions of the original records. A role's learned slots and a
// technique's proficiency levels are independent, even though both are ten.
inline constexpr int partyCapacity = 6, enemyCapacity = 20, personalItemSlots = 4;
inline constexpr int dosInventorySlots = 200;
inline constexpr int animationGroups = 5, recipeSlots = 5, shopSlots = 5;
inline constexpr int magicSlots = 10, magicLevels = 10, proficiencyPerLevel = 100;
inline constexpr int maxProficiency = magicLevels * proficiencyPerLevel - 1;

constexpr int magicLevel(int proficiency) { return proficiency / proficiencyPerLevel + 1; }

constexpr int magicLevelIndex(int proficiency) { return std::clamp(magicLevel(proficiency), 1, magicLevels) - 1; }

// ---- 游戏核心数据结构 ----
// 这些结构体使用union实现按元素/按数组两种访问方式, 对应Pascal中的variant record

#pragma pack(push, 1)

struct TRole
{
    union
    {
        struct
        {
            int16_t ListNum, HeadNum, IncLife, UnUse;
            char Name[10];    // ansichar
            char Nick[10];
            int16_t Sexual, Level;
            uint16_t Exp;
            int16_t CurrentHP, MaxHP, Hurt, Poison, PhyPower;
            uint16_t ExpForMakeItem;
            int16_t Equip[equipment::SlotCount];
            int16_t AmiFrameNum[animationGroups], AmiDelay[animationGroups], SoundDelay[animationGroups];
            int16_t MPType, CurrentMP, MaxMP;
            int16_t Attack, Speed, Defence, Medicine, UsePoi, MedPoi, DefPoi;
            int16_t Fist, Sword, Knife, Unusual, HidWeapon;
            int16_t Knowledge, Ethics, AttPoi, AttTwice, Repute, Aptitude, PracticeBook;
            uint16_t ExpForBook;
            int16_t Magic[magicSlots], MagLevel[magicSlots];
            int16_t TakingItem[personalItemSlots], TakingItemAmount[personalItemSlots];
        };

        int16_t Data[91];
    };
};

// MaxProList keys use the role's word offsets. The last two properties
// occur in the opposite order in a packed item.
enum class RoleProperty
{
    Attack,
    Speed,
    Defence,
    Medicine,
    UsePoison,
    Detox,
    PoisonResistance,
    Fist,
    Sword,
    Knife,
    Unusual,
    HiddenWeapon,
    Knowledge,
    Ethics,
    AttackPoison,
    DoubleAttack,
    Count
};

inline constexpr int firstPropertyWord = offsetof(TRole, Attack) / sizeof(int16_t);
static_assert(firstPropertyWord == 43);
static_assert(offsetof(TRole, AttTwice) / sizeof(int16_t) == firstPropertyWord + int(RoleProperty::Count) - 1);

struct TItem
{
    union
    {
        struct
        {
            int16_t ListNum;
            char Name[20];
            char Name1[20];
            char Introduction[30];
            int16_t Magic, AmiNum, User, EquipType, ShowIntro;
            ItemCategory ItemType;
            int16_t Unknown5, Unknown6, Unknown7;
            int16_t AddCurrentHP, AddMaxHP, AddPoi, AddPhyPower, ChangeMPType, AddCurrentMP, AddMaxMP;
            int16_t AddAttack, AddSpeed, AddDefence, AddMedicine, AddUsePoi, AddMedPoi, AddDefPoi;
            int16_t AddFist, AddSword, AddKnife, AddUnusual, AddHidWeapon, AddKnowledge, AddEthics, AddAttTwice,
                AddAttPoi;
            int16_t OnlyPracRole, NeedMPType, NeedMP, NeedAttack, NeedSpeed, NeedUsePoi, NeedMedicine, NeedMedPoi;
            int16_t NeedFist, NeedSword, NeedKnife, NeedUnusual, NeedHidWeapon, NeedAptitude;
            int16_t NeedExp, NeedExpForItem, NeedMaterial;
            int16_t GetItem[recipeSlots], NeedMatAmount[recipeSlots];
        };

        int16_t Data[95];
    };
};

struct TScene
{
    union
    {
        struct
        {
            int16_t ListNum;
            char Name[10];
            int16_t ExitMusic, EntranceMusic;
            int16_t JumpScene;
            SceneAccess EnCondition;
            int16_t MainEntranceY1, MainEntranceX1, MainEntranceY2, MainEntranceX2;
            int16_t EntranceY, EntranceX;
            int16_t ExitY[sceneExitCount], ExitX[sceneExitCount];
            int16_t JumpY1, JumpX1, JumpY2, JumpX2;
        };

        int16_t Data[26];
    };
};

struct TMagic
{
    union
    {
        struct
        {
            int16_t ListNum;
            char Name[10];
            int16_t Unknown[5];
            int16_t SoundNum, MagicType, AmiNum;
            MagicDamage HurtType;
            AttackArea AttAreaType;
            int16_t NeedMP, Poison;
            int16_t Attack[magicLevels], MoveDistance[magicLevels], AttDistance[magicLevels], AddMP[magicLevels],
                HurtMP[magicLevels];
        };

        int16_t Data[68];
    };
};

struct TShop
{
    union
    {
        struct
        {
            int16_t Item[shopSlots], Amount[shopSlots], Price[shopSlots];
        };

        int16_t Data[15];
    };
};

struct TBattleRole
{
    union
    {
        struct
        {
            int16_t rnum;
            BattleTeam Team;
            int16_t Y, X, Face, Dead, Step;
            BattleTurn Acted;
            int16_t Pic, ShowNumber, UnUse1, UnUse2, UnUse3, ExpGot, Auto;
            int16_t RealSpeed, RealProgress, BHead;
            BattleStrategy AutoMode;
        };

        int16_t Data[19];
    };
};

struct TWarData
{
    union
    {
        struct
        {
            int16_t Warnum;
            char Name[10];
            int16_t BFieldNum, ExpGot, MusicNum;
            int16_t TeamMate[partyCapacity], AutoTeamMate[partyCapacity], TeamY[partyCapacity], TeamX[partyCapacity];
            int16_t Enemy[enemyCapacity], EnemyY[enemyCapacity], EnemyX[enemyCapacity];
        };

        int16_t Data[0x5D];
    };
};

#pragma pack(pop)

static_assert(sizeof(TRole) == 182 && sizeof(TScene) == 52 && sizeof(TMagic) == 136);
static_assert(offsetof(TScene, EnCondition) == 18 && offsetof(TBattleRole, Team) == 2);
static_assert(offsetof(TMagic, HurtType) == 28 && offsetof(TMagic, AttAreaType) == 30);
static_assert(sizeof(TBattleRole) == 38 && offsetof(TBattleRole, Acted) == 14 && offsetof(TBattleRole, AutoMode) == 36);
static_assert(sizeof(TShop) == 30 && sizeof(TWarData) == 186);
static_assert(sizeof(TItem) == 190 && offsetof(TItem, ItemType) == 82);

}    // namespace kysppc
