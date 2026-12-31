#pragma once

#include "kys_campaign_data.h"
#include "kys_rule_view.h"
#include "kys_state.h"

namespace kysppc
{
struct SceneStateView
{
    const GameControlData& control;
    const CampaignData& campaign;
    const ExplorationData& exploration;
};

// Script-visible owners also provide the continuation blockers for exploration.
struct ScriptStateView
{
    const GameControlData& control;
    const CampaignData& campaign;
    const ScriptData& scripts;
    const ExplorationData& exploration;
    const BattleData& battle;

    operator SceneStateView() const { return { control, campaign, exploration }; }
};

struct BattleStateView
{
    const CampaignData& campaign;
    const ExplorationData& exploration;
    const BattleData& battle;
    const uint32_t& random;
};

// Borrow complete const owner data; no field-by-field projection or copied records.
struct GameStateView
{
    const GameControlData& control;
    const CampaignData& campaign;
    const ScriptData& scripts;
    const ExplorationData& exploration;
    const BattleData& battle;
    const uint32_t& random;

    operator SceneStateView() const { return { control, campaign, exploration }; }

    operator ScriptStateView() const { return { control, campaign, scripts, exploration, battle }; }

    operator BattleStateView() const { return { campaign, exploration, battle, random }; }
};

struct BattleView
{
    BattleStateView state;
    const GameContent& content;

    operator RuleView() const { return { state.campaign, content }; }
};

struct ExplorationView
{
    ScriptStateView state;
    const GameContent& content;

    operator RuleView() const { return { state.campaign, content }; }
};

// A borrowed, read-only view of the live owner. Queries do not need mutation
// internals, adapter state or a serialized observation to inspect the game.
struct GameView
{
    GameStateView state;
    const GameContent& content;

    operator RuleView() const { return { state.campaign, content }; }

    operator BattleView() const { return { state, content }; }

    operator ExplorationView() const { return { state, content }; }
};

}    // namespace kysppc
