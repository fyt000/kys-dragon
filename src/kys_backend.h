#pragma once

#include "kys_actions.h"
#include "kys_continuation.h"
#include <filesystem>
#include <memory>

namespace kysppc
{
struct GameContent;
struct GameStateView;
struct GameView;
struct StateObservation;
struct PackedCampaign;
struct ExplorationTransfer;
struct BattleTransfer;
struct ScriptTransfer;
struct ScriptInvocation;
class GameplayInputs;

// Each instance owns its live campaign. Public state access is read-only.
class Game
{
public:
    Game();
    explicit Game(std::unique_ptr<const GameContent> content, GameplayInputs* inputs = nullptr);
    explicit Game(const std::filesystem::path& contentDirectory, const std::filesystem::path& commonDirectory = { },
        GameplayInputs* inputs = nullptr, const std::filesystem::path& saveDirectory = { });
    ~Game();
    Game(const Game&) = delete;
    Game& operator=(const Game&) = delete;
    const GameStateView& state() const;
    GameView view() const;
    StateObservation observe() const;
    LegalActions legalActions() const;
    PendingDecision pendingDecision() const;
    ItemUseChoices itemChoices(int item) const;
    PartySkillChoices partySkillChoices(PartySkill skill) const;
    std::optional<BattleRosterDecision> battleRoster() const;
    ActionResult validateAction(const GameAction& action) const;
    ActionResult beginAction(const GameAction& action);
    AdvanceResult advanceAutomatic(WorkBudget budget = { });
    ActionResult submitAndDrain(const GameAction& action);
    ActionResult saveAvailability() const;
    ActionResult saveSlot(const std::filesystem::path& directory, int slot) const;
    ActionResult loadSlot(const std::filesystem::path& directory, int slot);
    NavigationResult navigate(int x, int y);
    NavigationResult travel(int scene);
    StepResult stepOne(int direction, StepMode mode = StepMode::Keyboard);
    StepReport step(int direction, int count = 1);
    InteractionReport interact(int slot = -1, int item = -1);
    DismissResult dismiss(int role);
    DebugResult debug(const DebugCommand& command);

private:
    ActionResult useItem(const UseItemAction& action);
    bool advanceOperation();
    void invokeScript(ScriptInvocation request);
    void applyScript(const ScriptTransfer& transfer);
    void applyBattle(const BattleTransfer& transfer);
    void beginBattle(int battle, int getexp, bool returnToScript = false, int winJump = 0, int lossJump = 0);
    ActionResult answerBattle(const SubmitBattleAction& action);
    ActionResult answerBattle(const AnswerBattleRoster& action);
    void applyExploration(const ExplorationTransfer& transfer);
    bool resolveTransition();
    void beginSceneEntry(bool opening = false);
    ActionResult teleport(const TeleportAction& action);
    InteractionReport finishInteraction(InteractionReport result, const ExplorationTransfer& transfer);
    InteractionReport interactOne(int item);
    void beginCreation(std::optional<uint32_t> seed);
    ActionResult answerCreation(const AnswerCharacterName& answer);
    ActionResult answerCreation(const AnswerStartingStats& answer);
    bool advanceCreation();
    struct Impl;
    std::unique_ptr<Impl> runtime_;
    void loadInitialCampaign();
    void restorePackedCampaign(PackedCampaign loaded, bool started);
};

}    // namespace kysppc
