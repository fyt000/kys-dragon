#pragma once

#include "kys_types.h"
#include "kys_game.h"
#include "kys_map_geometry.h"
#include <optional>
#include <vector>

namespace kysppc
{
struct CampaignData;
struct RuleView;
struct ExplorationView;
struct BattleData;

// Query-local scratch. Asking for choices never writes a live BField layer.
struct BattleSelection
{
    scene::Grid distance{ };
    scene::Grid initialRange{ };
    scene::Grid adjacent{ };

    static BattleSelection movement(const BattleData& board, int actor);
    static BattleSelection targets(const BattleData& board, int actor, int range);
    static BattleSelection occupied(const BattleData& board);
};

bool battleTerrainPassable(const BattleData& board, int x, int y);
std::vector<int> inventorySlots(const CampaignData& campaign, std::optional<ItemCategory> category = std::nullopt);
std::vector<PartyMemberChoice> partyMembers(RuleView game);
std::vector<BattleAutoMode> battleAutoModeChoices(const BattleData& board);
std::vector<int> learnedMagicSlots(const CampaignData& campaign, int role);

struct WorldStepEvaluation
{
    bool passable;
    int16_t inShip;
};

WorldStepEvaluation evaluateWorldStep(const ExplorationView& game, int x, int y);
bool worldPathTilePassable(const ExplorationView& game, int x, int y);
std::optional<TPosition> worldWalkTarget(const ExplorationView& game, TPosition tile);
bool canSteerOnWorld(const ExplorationView& game, int x, int y);
bool checkCanEnter(const ExplorationView& game, int scene);
bool sceneTilePassable(const ExplorationView& game, int scene, int x, int y);
bool canWalkInScene(const ExplorationView& game, int x, int y);
bool canWalkInScene(const ExplorationView& game, int fromX, int fromY, int x, int y);

struct BattleEffectMask
{
    scene::Grid cells{ };
};

BattleEffectMask buildBattleEffectMask(
    uint32_t seed, BattlePosition origin, BattlePosition aim, AttackArea area, int range, int radius = 0);

}    // namespace kysppc
