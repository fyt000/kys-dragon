#pragma once
#include "kys_backend.h"
#include "kys_content.h"
#include "kys_packed_save.h"
#include "kys_view.h"

#include "test_support.h"

namespace dragon_test
{
using namespace kysppc;
namespace fs = std::filesystem;

inline void complete(Game& game, const ActionResult& result)
{
    UNSCOPED_INFO(result.reason);
    REQUIRE(result.accepted);
    while (game.advanceAutomatic().state == WorkState::Automatic) { }
}

inline void start(Game& game)
{
    complete(game, game.submitAndDrain(BeginNewGameAction{ 9173 }));
    const auto name = std::get<CharacterNameDecision>(game.pendingDecision());
    complete(game, game.submitAndDrain(AnswerCharacterName{ name.id, name.initial }));
    const auto stats = std::get<StartingStatsDecision>(game.pendingDecision());
    complete(game, game.submitAndDrain(AnswerStartingStats{ stats.id, true }));
}

// Exercise the normal packed save reader with controlled quest prerequisites.
// Never write to the installed game or use its player slots.
inline void loadWorld(const Scratch& scratch, Game& game, const CampaignData& data)
{
    const auto view = game.view();
    auto control = view.state.control;
    control.location = GameLocation::World;
    writePackedCampaign(
        { { control, data, view.state.scripts, view.state.exploration, view.state.battle, view.state.random },
            view.content },
        scratch.dir, 1);
    complete(game, game.loadSlot(scratch.dir, 1));
}

inline void interact(Game& game, int slot)
{
    const auto result = game.interact(slot);
    UNSCOPED_INFO("cannot approach or interact with event " + std::to_string(slot) + " " + result.outcome.reason);
    REQUIRE(result.interacted);
    complete(game, result.outcome);
}
}
