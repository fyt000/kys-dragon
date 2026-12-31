#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>

namespace kysppc
{
struct GameContent;
struct ScriptStateView;

namespace event
{
// DOS word codes also appear in the public script inspector.
enum Opcode : int16_t
{
    Refresh = 0,
    Dialogue = 1,
    GiveItem = 2,
    EditEvent = 3,
    IfUsingItem = 4,
    AskBattle = 5,
    Battle = 6,
    Return = 7,
    SetExitMusic = 8,
    AskJoin = 9,
    Join = 10,
    Confirm = 11,
    Rest = 12,
    FadeIn = 13,
    FadeOut = 14,
    GameOver = 15,
    IfInParty = 16,
    SetTile = 17,
    IfHasItem = 18,
    SetPosition = 19,
    IfPartyFull = 20,
    Leave = 21,
    DrainPartyMP = 22,
    SetPoisonSkill = 23,
    Reserved = 24,
    PanCamera = 25,
    OffsetScripts = 26,
    Animate = 27,
    IfEthics = 28,
    IfAttack = 29,
    Walk = 30,
    IfMoney = 31,
    ChangeInventory = 32,
    LearnMagic = 33,
    AddAptitude = 34,
    SetMagic = 35,
    IfSexOrResult = 36,
    AddEthics = 37,
    ReplaceTile = 38,
    OpenScene = 39,
    Face = 40,
    ChangePersonalItem = 41,
    IfWomanInParty = 42,
    IfCarrying = 43,
    AnimatePair = 44,
    AddSpeed = 45,
    AddMP = 46,
    AddAttack = 47,
    AddHP = 48,
    SetMPType = 49,
    Extended = 50,
    RandomDialogue = 51,
    ShowEthics = 52,
    ShowRepute = 53,
    OpenScenes = 54,
    IfTalkScript = 55,
    AddRepute = 56,
    AnimateGate = 57,
    Tournament = 58,
    ClearParty = 59,
    IfPicture = 60,
    IfBooksPlaced = 61,
    Ending = 62,
    SetSex = 63,
    Shop = 64,
    Nop = 65,
    Music = 66,
    Sound = 67
};

// EditEvent targets the current scene or slot with -2. In its following
// record payload the same word preserves the corresponding field.
constexpr int currentTarget = -2, keepField = -2;
constexpr int editTargetWords = 2;

// Length includes the opcode. Negative words terminate a frame but are
// still individual words when disassembling a whole record.
constexpr int width(int opcode)
{
    constexpr std::array widths
        = { 1, 4, 3, 14, 4, 3, 5, 1, 2, 3, 2, 3, 1, 1, 1, 1, 4, 6, 4, 3, 3, 2, 1, 3, 1, 5, 6, 4, 6, 6, 5, 4, 3, 4, 3, 5,
              4, 2, 5, 2, 2, 4, 3, 4, 7, 3, 3, 3, 3, 3, 8, 1, 1, 1, 1, 5, 2, 1, 1, 1, 6, 3, 7, 3, 1, 1, 2, 2 };
    static_assert(widths.size() == Sound + 1);
    if (opcode < 0) return 1;
    return opcode <= Sound ? widths[opcode] : 0;
}

// Both the interpreter and the script inspector have already validated width.
inline auto editFields(const auto& args)
{
    constexpr int fieldCount = width(EditEvent) - 1 - editTargetWords;
    return std::span{ args }.template subspan<editTargetWords, fieldCount>();
}

// DOS 50 is overloaded. Above the extension range its operands are five
// inventory IDs followed by the same success/failure jumps as other branches.
constexpr int lastExtension = 128, branchWords = 2;
constexpr int requiredItems = width(Extended) - 1 - branchWords;

inline int branchOffset(std::span<const int16_t> operands, bool pass)
{ return operands.last<branchWords>()[pass ? 0 : 1]; }
}

std::string readTalk(const GameContent& content, int talknum);
bool eventShowsPicture(ScriptStateView state, int scene, int slot, int picture);

}    // namespace kysppc
