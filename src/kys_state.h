#pragma once

#include "kys_continuation.h"
#include "kys_map_geometry.h"
#include "kys_records.h"
#include <cstdint>
#include <optional>

namespace kysppc
{
struct GameControlData
{
    int currentEvent = -1;
    int currentItem = -1;
    GameLocation location = GameLocation::World;
    std::optional<CharacterCreationContinuation> characterCreation;
    bool campaignStarted = false;
};

// Word indices in the DOS opcode 50 scratch buffer, distinct from byte addresses.
namespace scriptWord
{
inline constexpr int capacity = 0x8000;
inline constexpr int result = 0x7000, arguments = 0x7100, aimAccepted = 0x70FF;
inline constexpr int battleActor = 28005, scriptValue = 28100, numberInput = 10032;
}

struct ScriptData
{
    int16_t x50[scriptWord::capacity]{ };
    ScriptContinuation scriptContinuation;
};

struct ExplorationData
{
    int16_t inShip = 0;
    int16_t worldX = 0;
    int16_t worldY = 0;
    int16_t sceneX = 0;
    int16_t sceneY = 0;
    int16_t worldFacing = 0;
    int16_t shipX = 0;
    int16_t shipY = 0;
    int16_t shipX1 = 0;
    int16_t shipY1 = 0;
    int16_t shipFace = 0;
    int exitSceneMusicNum = 0;
    int sceneRolePic = 0;
    int cameraX = 0;
    int cameraY = 0;
    int sceneFacing = 0;
    int sceneStep = 0;
    int currentScene = 0;
    int sceneJumpGuardX = -1;
    int sceneJumpGuardY = -1;
    std::optional<SceneEntryContinuation> sceneEntry;
    world::Grid entrance{ };
};

struct BattleData
{
    scene::Grid battleField[battle::PlaneCount]{ };
    TWarData battleRecord{ };
    int currentBattle = 0;
    TBattleRole battleRoles[200] = { };
    int battleRoleCount = 0;
    int battleCursorX = 0;
    int battleCursorY = 0;
    int battleAimX = 0;
    int battleAimY = 0;
    BattleResult battleResult = BattleResult::Ongoing;
    int battleRound = 0;
    std::optional<BattleControlContinuation> battleControl;
    std::optional<BattleOperationContinuation> battleOperation;
    std::optional<BattleAttackContinuation> battleAttack;
    uint64_t nextBattleDecision = 1;

    int actorAt(int x, int y) const { return battleField[battle::Actors][x][y]; }
};
}    // namespace kysppc
