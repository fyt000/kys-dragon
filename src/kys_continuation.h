#pragma once

#include <cstdint>
#include <deque>
#include <limits>
#include <optional>
#include <string>
#include <variant>
#include <vector>
#include "kys_records.h"
#include "kys_game.h"
#include "kys_battle_image.h"

namespace kysppc
{
struct ScriptStateView;

enum class TournamentStage
{
    Challenge,
    Result,
    Recover,
    Reward
};

struct TournamentContinuation
{
    TournamentStage stage = TournamentStage::Challenge;
    int round = 0, rewardLine = 0;
};

struct ScriptInvocation
{
    int script = -1;
    std::optional<int> returnEvent;
    bool checkSceneTransition = false;
};

struct ScriptFrame
{
    int script = -1;
    int pc = 0;
    // Extended instructions can patch this frame's private copy.
    std::vector<int16_t> words;
    std::optional<TournamentContinuation> tournament;
    std::optional<int> returnEvent;
    bool checkSceneTransition = false;
};

// DOS key words are shared by script menus and the native keyboard adapter.
enum class ScriptKey : int16_t
{
    Enter = 13,
    Escape = 27,
    Left = 154,
    Right = 156,
    Up = 158,
    Down = 152,
    Yes = 'y',
    No = 'n'
};

enum class ScriptChoiceEffect
{
    Branch,
    StoreIndex,
    StoreKey,
    YesNoFlag,
    Shop
};

struct ScriptChoiceDecision
{
    uint64_t id = 0;
    std::string title;
    std::vector<std::string> options;
    bool cancelAllowed = true;
    ScriptChoiceEffect effect = ScriptChoiceEffect::Branch;
    int destination = 0;
    std::vector<int> values;
};

struct ScriptNumberDecision
{
    uint64_t id = 0;
    int16_t minimum = 0, maximum = std::numeric_limits<int16_t>::max(), initial = 0;
    int destination = 0;
    bool clearResultFlag = false;
};

// Record numbers used by the extended script VM. The name-input opcode
// uses a different wire order, translated when the prompt is created.
enum class ScriptRecord : int16_t
{
    Role = 0,
    Item = 1,
    Scene = 2,
    Magic = 3,
    Shop = 4
};

struct ScriptTextDecision
{
    uint64_t id = 0;
    std::string title, initial;
    ScriptRecord recordKind = ScriptRecord::Role;
    int record = 0, maximumBytes = sizeof(TRole::Name) - 1;
};

struct ScriptAimDecision
{
    uint64_t id = 0;
    int actor = 0, range = 0, destination = 0, originX = 0, originY = 0;
};

using ScriptDecision
    = std::variant<std::monostate, ScriptChoiceDecision, ScriptNumberDecision, ScriptTextDecision, ScriptAimDecision>;

struct ScriptContinuation
{
    std::deque<ScriptFrame> frames;
    ScriptDecision decision;
    uint64_t nextDecision = 1;
};
enum class CharacterCreationStage
{
    Name,
    Roll,
    Stats,
    Finish,
    EnterScene,
    Opening
};

struct CharacterCreationContinuation
{
    CharacterCreationStage stage = CharacterCreationStage::Name;
    uint64_t decision = 1, nextDecision = 2;
    std::string name;
    bool fixedStats = false;
};
enum class SceneEntryStage
{
    Opening,
    StandingEvent,
    Complete
};

struct SceneEntryContinuation
{
    SceneEntryStage stage = SceneEntryStage::Opening;
};
enum class BattleControlStage
{
    Cycle,
    Progress,
    Actor,
    Command,
    AfterAction,
    RoundEnd
};

struct BattleControlContinuation
{
    BattleControlStage stage = BattleControlStage::Cycle;
    int actor = 0;
    TBattleRole turnStart{ };
    uint64_t decision = 0;
    bool interruptAuto = false;
    bool restoreAutoAfterAction = false;
    std::optional<BattleCommand> command;
    std::vector<BattleActorImage> before;
};
enum class BattleAttackStage
{
    Strike,
    Return,
    Finish
};

struct BattleAttackContinuation
{
    int actor = 0, slot = 0, magic = 0, level = 1, strike = 0;
    size_t scriptDepth = 0;
    BattleAttackStage stage = BattleAttackStage::Strike;
};
enum class BattleOperationStage
{
    Initialize,
    Roster,
    Enter,
    Combat,
    Restore,
    Experience,
    Levels,
    Books,
    Finish
};

struct BattleOperationContinuation
{
    BattleOperationStage stage = BattleOperationStage::Initialize;
    int battle = 0, getexp = 0, actor = 0;
    uint64_t decision = 0;
    size_t scriptDepth = 0;
    bool returnToScript = false;
    int winJump = 0, lossJump = 0;
};

struct BattleRosterDecision
{
    uint64_t id;
    std::vector<PartyMemberChoice> entries;
};

struct CharacterNameDecision
{
    uint64_t id;
    std::string initial;
};

struct StartingStatsDecision
{
    uint64_t id;
    bool fixedStats;
};

struct BattleCommandDecision
{
    uint64_t id;
    int actor;
};

using PendingDecision = std::variant<std::monostate, ScriptChoiceDecision, ScriptNumberDecision, ScriptTextDecision,
    ScriptAimDecision, CharacterNameDecision, StartingStatsDecision, BattleRosterDecision, BattleCommandDecision>;
bool hasAutomaticWork(ScriptStateView state);
bool needsGameInput(ScriptStateView state);

}    // namespace kysppc
