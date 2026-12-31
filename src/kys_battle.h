#pragma once
#include "kys_presentation_events.h"
#include "kys_view.h"
#include <span>
#include <utility>

namespace kysppc
{
struct SubmitBattleAction;
struct AnswerBattleRoster;
struct RuleExecution;
enum class BattleSkill;
class Campaign;
class GameplayRandom;

class ScriptBattleAccess;

namespace rules
{
class RemakeCombatRules;
class DragonCombat;
}

struct AttackSearch
{
    BattleActorIndex actor;
    int magicId;
    int level;
};

struct AttackSearchResult
{
    BattlePosition move, target;
    int damage = -1;
};

struct BattleScriptReturn
{
    size_t depth;
    bool victory;
    int winJump, lossJump;
};

struct BattleTransfer
{
    std::optional<GameLocation> location;
    std::optional<int> item, actor;
    std::optional<ScriptInvocation> script;
    std::optional<BattleScriptReturn> returned;
};

class BattleSystem
{
public:
    BattleSystem(BattleData& data, BattleView view, const ScriptContinuation& scripts, Campaign& campaign,
        GameplayRandom& random, std::vector<PresentationEvent>& events);

    BattleTransfer takeTransfer() { return std::exchange(transfer_, { }); }

    bool blocksScript(size_t scriptDepth) const;

    void reset();
    void setAim(int x, int y);
    void setEffectMask(AttackArea area, int range, int radius = 0);
    void emitBattleEffect(int actor, int effect, bool affectsAllies = false);
    void emitBattleNumbers(BattleNumberKind kind);
    void prepareBattleActionAnimation(int bnum, int mode, int mnum = -1);
    bool advanceBattleControl();
    bool advanceBattleAttack();
    ActionResult submitBattleCommand(const SubmitBattleAction& action);
    ActionResult interruptBattleAuto();
    BattleSceneImage captureBattleScene();
    void beginBattleOperation(int battle, int getexp, bool returnToScript = false, int winJump = 0, int lossJump = 0);
    bool advanceBattleOperation();
    ActionResult submitBattleRoster(const AnswerBattleRoster& answer);

private:
    BattleData& data_;
    BattleView view_;
    const ScriptContinuation& scripts_;
    Campaign& campaign_;
    GameplayRandom& random_;
    std::vector<PresentationEvent>& events_;
    BattleTransfer transfer_;

    RuleExecution policy() const;

    TBattleRole& policyActor(int index) { return data_.battleRoles[index]; }

    bool initialBField();
    void initialBRole(BattleActorIndex actor, RoleId role, BattleTeam team, BattlePosition position);
    void calMoveAbility();
    void reArrangeBRole();
    BattleResult battleStatus() const;
    void moveBattleActor(int bnum);
    void selectMovement(int actor);
    void selectTargets(int actor, int range);
    void beginBattleAttack(size_t scriptDepth, int bnum, int i, int mnum, int level);
    void attackAction(int bnum, int mnum, int level);
    void emitBattleCaption(std::span<const char> name);
    void setEffectMask(BattlePosition origin, BattlePosition aim, AttackArea area, int range, int radius);
    int estimateAttackDamage(int actor, int target, int magic, int level);
    void calPoiHurtLife();
    void clearDeadRolePic();
    void wait(int bnum);
    void restoreRoleStatus();
    void awardBattleExperience(int actor);
    bool advanceBattleLevel(int actor);
    void useSkill(int actor, BattleSkill skill, bool targeted = false);
    void useHiddenWeapon(int bnum, int inum, bool targeted = false);
    void rest(int bnum);
    void autoBattle(int bnum);
    void autoUseItem(int bnum, int16_t TItem::* field);
    AttackSearchResult tryMoveAttack(const AttackSearch& search);
    enum class AutoTarget
    {
        InjuredAlly,
        PoisonedAlly,
        LeastResistantEnemy,
        WeakestEnemy,
        NearestEnemy
    };

    bool approachTarget(int actor, AutoTarget goal, int distance);
    void beginBattleControl();
    ActionResult executeBattleCommand(int actor, const BattleCommand& command);
    friend class ScriptBattleAccess;
    friend class rules::RemakeCombatRules;
    friend class rules::DragonCombat;
};

}    // namespace kysppc
