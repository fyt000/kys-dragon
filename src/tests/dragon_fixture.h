#pragma once
#include "kys_backend.h"
#include "kys_content.h"
#include "kys_packed_save.h"

#include <chrono>
#include <filesystem>
#include <stdexcept>

namespace dragon_test
{
using namespace kysppc;
namespace fs = std::filesystem;

inline void check(bool condition, const std::string& what)
{
    if (!condition) throw std::runtime_error(what);
}

inline void complete(Game& game, const ActionResult& result)
{
    check(result.accepted, result.reason);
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
struct Scratch
{
    fs::path dir = fs::current_path()
        / ("dragon-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));

    Scratch() { check(fs::create_directory(dir), "create test directory"); }

    ~Scratch()
    {
        std::error_code ignored;
        fs::remove_all(dir, ignored);
    }

    void loadWorld(Game& game, const CampaignData& data) const
    {
        const auto view = game.view();
        auto control = view.state.control;
        control.location = 0;
        writePackedCampaign(
            { { control, data, view.state.scripts, view.state.exploration, view.state.battle, view.state.random },
                view.campaign, view.content, view.derived },
            dir, 1);
        complete(game, game.loadSlot(dir, 1));
    }
};

inline void interact(Game& game, int slot)
{
    const auto result = game.interact(slot);
    check(result.interacted,
        "cannot approach or interact with event " + std::to_string(slot) + " " + result.outcome.reason);
    complete(game, result.outcome);
}
}
