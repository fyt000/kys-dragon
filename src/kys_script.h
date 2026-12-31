#pragma once

#include "kys_actions.h"
#include "kys_presentation_events.h"
#include "kys_view.h"
#include <span>
#include <utility>

namespace kysppc
{
class Campaign;
class GameplayRandom;
class GameplayInputs;
class Exploration;
class BattleSystem;

struct ScriptBattleRequest
{
    int battle = 0, getexp = 0;
    bool returnToScript = false;
    int winJump = 0, lossJump = 0;
};

struct ScriptReturned
{
    std::optional<int> returnEvent;
    bool checkSceneTransition = false;
};

using ScriptControl = std::variant<std::monostate, ScriptBattleRequest, ScriptReturned>;

struct ScriptAdvanceResult
{
    bool advanced = false;
    ScriptControl control;
};

struct ScriptTransfer
{
    std::optional<GameLocation> location;
    std::optional<ScriptInvocation> invocation;
};

class ScriptMachine
{
public:
    ScriptMachine(ScriptData& data, ExplorationView view, Campaign& campaign, GameplayRandom& random,
        std::vector<PresentationEvent>& events, Exploration& exploration, BattleSystem& battle, GameplayInputs& inputs);
    void reset();

    ScriptTransfer takeTransfer() { return std::exchange(transfer_, { }); }

    void invoke(ScriptInvocation request);
    ScriptAdvanceResult advance();
    void resumeBattle(size_t depth, bool victory, int winJump, int lossJump);
    void setBattleActor(int actor);
    ActionResult validate(const AnswerScriptChoice& reply) const;
    ActionResult answer(const AnswerScriptChoice& reply);
    ActionResult validate(const AnswerScriptNumber& reply) const;
    ActionResult answer(const AnswerScriptNumber& reply);
    ActionResult validate(const AnswerScriptKey& reply) const;
    ActionResult answer(const AnswerScriptKey& reply);
    ActionResult validate(const AnswerScriptText& reply) const;
    ActionResult answer(const AnswerScriptText& reply);
    ActionResult validate(const AnswerScriptAim& reply) const;
    ActionResult answer(const AnswerScriptAim& reply);

private:
    ScriptData& data_;
    ExplorationView view_;
    Campaign& campaign_;
    GameplayRandom& random_;
    std::vector<PresentationEvent>& events_;
    Exploration& exploration_;
    BattleSystem& battle_;
    GameplayInputs& external_;
    ScriptTransfer transfer_;
    ScriptAdvanceResult advanceTournament(ScriptFrame& frame);
    void animatePictures(int end, std::vector<SceneSpriteAnimation> sprites);
    void beginScriptShop();
    ScriptReturned finishScriptFrame();
    void finishInput(int jump = 0);
    void executeExtended(std::span<const int16_t> args, int& next);

    void showDialogue(int talk, int head, DialogueMode mode);
    void showExtendedDialogue(int head, int talk, int name, int style);
    void announceItem(int item, int amount);
    void giveItem(int item, int amount);
    void editEvent(int targetScene, int targetSlot, std::span<const int16_t, scene::EventFieldCount> fields);
    void joinParty(int role);
    void restParty();
    void gameOver();
    void offsetScripts(int scene, int slot, int talk, int item, int step);
    void walkPlayer(int y1, int x1, int y2, int x2);
    void learnMagic(int role, int magic, int mode);
    void addAptitude(int role, int amount);
    void setMagic(int role, int slot, int magic, int experience);
    void addEthics(int amount);
    void replaceTile(int scene, int layer, int from, int to);
    void animatePair(std::span<const int16_t> args);
    void increaseStat(int role, int16_t TRole::* stat, int amount, const char* label);
    void openScenes();
    void addRepute(int amount);
    void animateGate();
};

bool validScriptAimTarget(const ExplorationView& game, const ScriptAimDecision& decision, int x, int y);

}    // namespace kysppc
