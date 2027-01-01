#include "kys_battle.h"
#include "kys_battle_control.h"
#include "kys_campaign.h"
#include "kys_event.h"
#include "kys_presentation.h"
#include "kys_queries.h"
#include "kys_rule_execution.h"
#include "kys_rules.h"
#include "kys_actions.h"
#include "kys_text.h"
#include "mods/mod.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <queue>
#include <stdexcept>
#include <vector>

namespace kysppc
{

namespace
{
// These are indices in the DOS effect list, independent of floating-number kinds.
enum class SkillEffect
{
    Medicine = 0,
    Poison = 30,
    Detox = 36
};

// AI thresholds are deliberately more conservative than the command minima.
namespace tactics
{
constexpr int criticalResourceDivisor = 5;    // Below one fifth of maximum HP or MP.
constexpr int lowStamina = 20, treatmentSkill = 50;
constexpr int supportStamina = 70, poisonStamina = 60, hiddenWeaponStamina = 30;
constexpr int recoverHpPercent = 70, recoverMpPercent = 60, recoverStaminaPercent = 80, skillPercent = 50;
constexpr int ignoreRestorativesUpTo = 10, targetCeiling = 10'000, scoreNoiseRange = 5;
}

// Guests can share a party start and some war records place enemies on
// scenery. Reserve every valid starting square before finding the nearest
// free ground for each misplaced actor. Keep the ordering deterministic.
void placeFormation(BattleData& battle)
{
    auto& occupied = battle.battleField[battle::Actors];
    for (int i = 0; i < battle.battleRoleCount; ++i)
    {
        const auto& actor = battle.battleRoles[i];
        if (occupied[actor.X][actor.Y] < 0 && battleTerrainPassable(battle, actor.X, actor.Y))
            occupied[actor.X][actor.Y] = i;
    }
    for (int i = 0; i < battle.battleRoleCount; ++i)
    {
        auto& actor = battle.battleRoles[i];
        if (occupied[actor.X][actor.Y] == i) continue;
        bool seen[scene::side][scene::side]{ };
        std::queue<BattlePosition> queue;
        queue.push({ actor.X, actor.Y });
        seen[actor.X][actor.Y] = true;
        while (!queue.empty())
        {
            const auto p = queue.front();
            queue.pop();
            if (occupied[p.x][p.y] < 0 && battleTerrainPassable(battle, p.x, p.y))
            {
                actor.X = p.x;
                actor.Y = p.y;
                occupied[p.x][p.y] = i;
                break;
            }
            for (auto [x, y] : { BattlePosition{ p.x - 1, p.y }, { p.x + 1, p.y }, { p.x, p.y - 1 }, { p.x, p.y + 1 } })
            {
                if (!battleTerrainPassable(battle, x, y) || seen[x][y]) continue;
                seen[x][y] = true;
                queue.push({ x, y });
            }
        }
        if (occupied[actor.X][actor.Y] != i) throw std::runtime_error("No free battle starting tile");
    }
}

// Defeated actors keep their last position for animation. Another fighter
// may now occupy it, so never clear a square while iterating the old roster.
void rebuildOccupancy(BattleData& battle)
{
    for (auto& row : battle.battleField[battle::Actors]) std::ranges::fill(row, -1);
    for (int i = 0; i < battle.battleRoleCount; ++i)
    {
        const auto& actor = battle.battleRoles[i];
        if (!actor.Dead) battle.battleField[battle::Actors][actor.X][actor.Y] = i;
    }
}
}

bool BattleSystem::initialBField()
{
    const auto validation = validateBattleEntry(view_, data_.currentBattle);
    if (!validation.accepted) throw std::runtime_error(validation.reason);
    data_.battleRecord = view_.content.battles[data_.currentBattle];
    const auto terrain = view_.content.battleLayout(data_.battleRecord.BFieldNum);
    std::memcpy(data_.battleField, terrain.data(), terrain.size_bytes());
    for (auto& row : data_.battleField[battle::Actors]) std::ranges::fill(row, -1);
    data_.battleRoleCount = 0;
    bool result = true;

    for (int i = 0; i < partyCapacity; i++)
    {
        int x = data_.battleRecord.TeamX[i], y = data_.battleRecord.TeamY[i];
        if (data_.battleRecord.AutoTeamMate[i] >= 0)
        {
            initialBRole(
                { data_.battleRoleCount }, { data_.battleRecord.AutoTeamMate[i] }, BattleTeam::Party, { x, y });
            data_.battleRoleCount++;
        }
    }
    if (data_.battleRoleCount > 0) { result = false; }

    for (int i = 0; i < enemyCapacity; i++)
    {
        int x = data_.battleRecord.EnemyX[i], y = data_.battleRecord.EnemyY[i];
        if (data_.battleRecord.Enemy[i] >= 0)
        {
            initialBRole({ data_.battleRoleCount }, { data_.battleRecord.Enemy[i] }, BattleTeam::Enemy, { x, y });
            data_.battleRoleCount++;
        }
    }
    return result;
}

void BattleSystem::initialBRole(BattleActorIndex actor, RoleId role, BattleTeam team, BattlePosition position)
{
    const int i = actor.value, rnum = role.value, x = position.x, y = position.y;
    if (i < 0 || i >= std::ssize(data_.battleRoles)) { return; }
    data_.battleRoles[i].rnum = rnum;
    data_.battleRoles[i].Team = team;
    data_.battleRoles[i].Y = y;
    data_.battleRoles[i].X = x;
    data_.battleRoles[i].Face = team == BattleTeam::Party ? facing::NegativeY : facing::PositiveY;
    data_.battleRoles[i].Dead = 0;
    data_.battleRoles[i].Step = 0;
    data_.battleRoles[i].Acted = BattleTurn::Ready;
    data_.battleRoles[i].ExpGot = 0;
    data_.battleRoles[i].Auto = 0;
    data_.battleRoles[i].RealSpeed = 0;
    data_.battleRoles[i].RealProgress = random_.next() % battle::initialProgressRange;
}

void BattleSystem::calMoveAbility()
{
    const auto& campaign = view_.state.campaign;
    const bool progress = campaign.semiRealTime == 1;
    for (int i = 0; i < data_.battleRoleCount; ++i)
    {
        auto& actor = data_.battleRoles[i];
        const auto& role = campaign.roles[actor.rnum];
        int speed = role.Speed;
        for (int item : role.Equip)
            if (item >= 0 && item < campaign.itemCount) speed += campaign.items[item].AddSpeed;
        actor.Step = std::min(speed / battle::speedPerStep, progress ? battle::progressSteps : battle::turnSteps);
        if (!progress) continue;

        const int cap = view_.content.propertyLimit(RoleProperty::Speed);
        actor.RealSpeed = int(speed / (std::log10(double(cap)) - 1)) - role.Hurt / 10 - role.Poison / 30;
        if (actor.RealSpeed > battle::speedSoftCap)
            actor.RealSpeed = battle::speedSoftCap + (actor.RealSpeed - battle::speedSoftCap) / 3;
    }
}

void BattleSystem::reArrangeBRole()
{
    for (int i1 = 0; i1 < data_.battleRoleCount - 1; i1++)
    {
        for (int i2 = i1 + 1; i2 < data_.battleRoleCount; i2++)
        {
            // Keep the baseline tie-break draw order explicit across owner changes.
            constexpr int tieRange = 10;
            const int leftTie = random_.next() % tieRange;
            const int rightTie = random_.next() % tieRange;
            if (view_.state.campaign.roles[data_.battleRoles[i1].rnum].Speed * tieRange + leftTie
                < view_.state.campaign.roles[data_.battleRoles[i2].rnum].Speed * tieRange + rightTie)
            {
                std::swap(data_.battleRoles[i1], data_.battleRoles[i2]);
            }
        }
    }
    rebuildOccupancy(data_);
}

BattleResult BattleSystem::battleStatus() const
{
    bool party = false, enemies = false;
    for (int i = 0; i < data_.battleRoleCount; ++i)
    {
        const auto& actor = data_.battleRoles[i];
        if (actor.Dead) continue;
        if (actor.Team == BattleTeam::Party) party = true;
        if (actor.Team == BattleTeam::Enemy) enemies = true;
        if (party && enemies) return BattleResult::Ongoing;
    }
    return enemies ? BattleResult::Loss : BattleResult::Win;
}

void BattleSystem::moveBattleActor(int bnum)
{
    const auto& distance = data_.battleField[battle::Selection];
    const auto& adjacent = data_.battleField[battle::Adjacent];
    const TPosition start{ data_.battleCursorX, data_.battleCursorY };
    const TPosition aim{ data_.battleAimX, data_.battleAimY };
    const int steps = distance[aim.x][aim.y];
    if (steps <= 0 || steps >= scene::cells) return;

    // Trace the distance field directly into the path used for playback.
    std::vector<TPosition> path(steps + 1);
    path.back() = aim;
    for (int i = steps - 1; i >= 0; --i)
    {
        bool found = false;
        for (auto [dx, dy] : battle::stepOffsets)
        {
            const int x = path[i + 1].x + dx, y = path[i + 1].y + dy;
            if (!scene::valid(x, y) || distance[x][y] != i) continue;
            path[i] = { x, y };
            found = true;
            // Prefer a predecessor that lets us continue past an enemy.
            if (!adjacent[x][y]) break;
        }
        if (!found) return;
    }
    path.front() = start;
    auto& actor = data_.battleRoles[bnum];
    if (actor.Step >= 0 && actor.Step < steps) path.resize(1 + actor.Step);
    BattleMovementEvent movement{ bnum, std::move(path), captureBattleScene() };
    auto& occupied = data_.battleField[battle::Actors];
    for (size_t i = 1; i < movement.path.size(); ++i)
    {
        const auto from = movement.path[i - 1], to = movement.path[i];
        if (occupied[from.x][from.y] == bnum) occupied[from.x][from.y] = -1;
        if (occupied[to.x][to.y] == -1) occupied[to.x][to.y] = bnum;
        actor.Face = movement.faceAt(i);
        --actor.Step;
    }
    actor.X = data_.battleCursorX = movement.path.back().x;
    actor.Y = data_.battleCursorY = movement.path.back().y;
    occupied[actor.X][actor.Y] = bnum;
    actor.Acted = BattleTurn::Moved;
    events_.emplace_back(std::move(movement));
}

void BattleSystem::selectMovement(int actor)
{
    const auto selection = BattleSelection::movement(data_, actor);
    std::memcpy(data_.battleField[battle::Selection], selection.distance, sizeof(selection.distance));
    std::memcpy(data_.battleField[battle::InitialRange], selection.initialRange, sizeof(selection.initialRange));
    std::memcpy(data_.battleField[battle::Adjacent], selection.adjacent, sizeof(selection.adjacent));
}

void BattleSystem::selectTargets(int actor, int range)
{
    const auto selection = BattleSelection::targets(data_, actor, range);
    std::memcpy(data_.battleField[battle::Selection], selection.distance, sizeof(selection.distance));
}

void BattleSystem::beginBattleAttack(size_t scriptDepth, int bnum, int i, int mnum, int level)
{
    if (i < 0 || i >= magicSlots || data_.battleRoles[bnum].Acted != BattleTurn::Complete) { return; }
    if (data_.battleAttack) throw std::runtime_error("A battle attack is already executing");
    data_.battleAttack = BattleAttackContinuation{ bnum, i, mnum, level, 0, scriptDepth, BattleAttackStage::Strike };
}

void BattleSystem::attackAction(int bnum, int mnum, int level)
{
    const auto& magic = view_.state.campaign.magics[mnum];
    emitBattleCaption(magic.Name);
    prepareBattleActionAnimation(bnum, magic.MagicType, mnum);
    emitBattleEffect(bnum, magic.AmiNum);
    battleRules(policy()).resolveMagic(*this, bnum, mnum, level);
    emitBattleNumbers(magic.HurtType == MagicDamage::DrainMP ? BattleNumberKind::Drain : BattleNumberKind::Damage);
}

void BattleSystem::emitBattleCaption(std::span<const char> name)
{ events_.emplace_back(BattleCaptionEvent{ captureBattleScene(), cp950toutf8(name.data(), int(name.size())) }); }

void BattleSystem::setEffectMask(AttackArea area, int range, int radius)
{
    setEffectMask(
        { data_.battleCursorX, data_.battleCursorY }, { data_.battleAimX, data_.battleAimY }, area, range, radius);
}

void BattleSystem::setEffectMask(BattlePosition origin, BattlePosition aim, AttackArea area, int range, int radius)
{
    const auto mask = buildBattleEffectMask(view_.state.random, origin, aim, area, range, radius);
    std::memcpy(data_.battleField[battle::Effect], mask.cells, sizeof(mask.cells));
}

void BattleSystem::emitBattleEffect(int actor, int effect, bool affectsAllies)
{
    data_.battleRoles[actor].Pic = 0;
    if (effect < 0 || effect >= std::size(view_.content.effectList)) return;
    BattleEffectEvent event{ captureBattleScene(), actor, effect, affectsAllies };
    const auto& delays = data_.battleField[battle::Effect];
    for (int x = 0; x < scene::side; ++x)
        for (int y = 0; y < scene::side; ++y)
            if (delays[x][y] > 0) event.cells.push_back({ x, y, delays[x][y] });
    events_.emplace_back(std::move(event));
}

int BattleSystem::estimateAttackDamage(int actor, int target, int magic, int level)
{
    // Preserve the damage roll even when drain subsequently replaces it.
    int damage = battleRules(policy()).hpDamage(*this, actor, target, magic, level);
    const auto& move = view_.state.campaign.magics[magic];
    if (move.HurtType == MagicDamage::DrainMP) return move.HurtMP[level - 1] * 3 / 2;
    if (damage >= view_.state.campaign.roles[data_.battleRoles[target].rnum].CurrentHP) damage = damage * 3 / 2;
    return damage;
}

void BattleSystem::emitBattleNumbers(BattleNumberKind kind)
{
    events_.emplace_back(BattleNumbersEvent{ captureBattleScene(), kind });
    for (int actor = 0; actor < data_.battleRoleCount; ++actor) data_.battleRoles[actor].ShowNumber = -1;
}

void BattleSystem::calPoiHurtLife()
{
    for (int i = 0; i < data_.battleRoleCount; ++i)
    {
        data_.battleRoles[i].ShowNumber = -1;
        battleRules(policy()).roundEnd(*this, i);
    }
}

void BattleSystem::clearDeadRolePic()
{
    // Capture the whole group before marking any of the fallen actors.
    bool changed = false;
    for (int i = 0; i < data_.battleRoleCount; ++i)
    {
        auto& actor = data_.battleRoles[i];
        if (actor.Dead || view_.state.campaign.roles[actor.rnum].CurrentHP > 0) continue;
        if (!changed) events_.emplace_back(BattleDeathsEvent{ captureBattleScene() });
        actor.Dead = 1;
        changed = true;
    }
    if (changed) rebuildOccupancy(data_);
}

void BattleSystem::wait(int actor)
{
    auto* current = data_.battleRoles + actor;
    current->Acted = BattleTurn::Ready;
    std::rotate(current, current + 1, data_.battleRoles + data_.battleRoleCount);
    rebuildOccupancy(data_);
}

void BattleSystem::restoreRoleStatus()
{
    for (int i = 0; i < data_.battleRoleCount; ++i)
    {
        const auto& actor = data_.battleRoles[i];
        campaign_.recoverAfterBattle(actor.rnum, actor.Team == BattleTeam::Party);
    }
}

void BattleSystem::awardBattleExperience(int index)
{
    const auto& actor = data_.battleRoles[index];
    campaign_.awardExperience(actor.rnum, actor.ExpGot);
    if (actor.Team != BattleTeam::Party || actor.Dead) return;
    int survivors = 0;
    for (int i = 0; i < data_.battleRoleCount; ++i)
        if (data_.battleRoles[i].Team == BattleTeam::Party && !data_.battleRoles[i].Dead) ++survivors;
    const auto& campaign = view_.state.campaign;
    const int share = int((data_.battleRecord.ExpGot / survivors) * campaign.expRate);
    campaign_.awardExperience(actor.rnum, share);
    events_.emplace_back(RoleProgressEvent{
        RoleProgressKind::Experience, actor.rnum, campaign.roles[actor.rnum], actor.ExpGot + share });
}

bool BattleSystem::advanceBattleLevel(int actor)
{
    const int role = data_.battleRoles[actor].rnum;
    const int levels = campaign_.advanceRoleLevels(role);
    if (levels > 0 && data_.battleRoles[actor].Team == BattleTeam::Party)
        events_.emplace_back(
            RoleProgressEvent{ RoleProgressKind::Level, role, view_.state.campaign.roles[role], levels });
    return levels > 0;
}

void BattleSystem::prepareBattleActionAnimation(int bnum, int mode, int mnum)
{
    if (mode < 0 || mode >= animationGroups) throw std::runtime_error("Invalid battle animation mode");
    if (bnum < 0 || bnum >= data_.battleRoleCount) throw std::runtime_error("Invalid battle animation actor");
    auto& actor = data_.battleRoles[bnum];
    const auto& campaign = view_.state.campaign;
    if (actor.rnum < 0 || actor.rnum >= campaign.roleCount || mnum >= campaign.magicCount)
        throw std::runtime_error("Invalid battle animation record");
    const auto& role = campaign.roles[actor.rnum];

    // Face the first living enemy in the effect area, even without animation frames.
    int x = data_.battleAimX, y = data_.battleAimY;
    for (int i = 0; i < data_.battleRoleCount; ++i)
    {
        const auto& target = data_.battleRoles[i];
        if (target.Team != actor.Team && !target.Dead && scene::valid(target.X, target.Y)
            && data_.battleField[battle::Effect][target.X][target.Y] > 0)
        {
            x = target.X;
            y = target.Y;
            break;
        }
    }
    const int dx = x - data_.battleCursorX, dy = y - data_.battleCursorY;
    if (dx || dy) actor.Face = facing::toward(dx, dy);

    // The packed actor keeps its DOS picture number. Presentation selects the
    // same skill slot in the mounted collection, whose strips may be longer.
    if (role.AmiFrameNum[mode] <= 0) return;
    actor.Pic = actionTimeline(role.AmiFrameNum, mode, actor.Face, role.SoundDelay[mode]).end;
    events_.emplace_back(BattleActionAnimationEvent{
        captureBattleScene(), bnum, mode, mnum >= 0 ? campaign.magics[mnum].SoundNum : -1 });
}

void BattleSystem::useSkill(int actor, BattleSkill skill, bool targeted)
{
    auto& user = data_.battleRoles[actor];
    const auto& role = view_.state.campaign.roles[user.rnum];
    const bool poison = skill == BattleSkill::Poison;
    const int ability = poison ? role.UsePoi : skill == BattleSkill::Medicine ? role.Medicine : role.MedPoi;
    selectTargets(actor, battle::skillRange(ability));
    const auto& range = data_.battleField[battle::Selection];
    if (!targeted && poison)
    {
        // After moving, the AI retargets poison. The last equal resistance wins.
        constexpr int poisonImmunity = 100;
        int resistance = poisonImmunity - 1;
        bool found = false;
        for (int i = 0; i < data_.battleRoleCount; ++i)
        {
            const auto& candidate = data_.battleRoles[i];
            if (candidate.Dead || candidate.Team == user.Team || range[candidate.X][candidate.Y] < 0) continue;
            const auto& enemy = view_.state.campaign.roles[candidate.rnum];
            if (enemy.DefPoi > resistance || enemy.Poison >= ailment::maximum) continue;
            resistance = enemy.DefPoi;
            found = true;
            setAim(candidate.X, candidate.Y);
        }
        if (!found) return;
    }
    else if (!targeted && range[data_.battleAimX][data_.battleAimY] < 0)
        return;

    const int target = data_.actorAt(data_.battleAimX, data_.battleAimY);
    if (target < 0) return;
    user.Acted = BattleTurn::Complete;
    campaign_.paySkillCost(user.rnum, skill);
    auto& recipient = data_.battleRoles[target];
    if ((recipient.Team != user.Team) != poison) return;

    int amount;
    SkillEffect effect;
    BattleNumberKind numbers;
    switch (skill)
    {
    case BattleSkill::Poison:
        amount = campaign_.poison(user.rnum, recipient.rnum);
        effect = SkillEffect::Poison;
        numbers = BattleNumberKind::Poison;
        break;
    case BattleSkill::Medicine:
        amount = campaign_.heal(user.rnum, recipient.rnum);
        effect = SkillEffect::Medicine;
        numbers = BattleNumberKind::Healing;
        break;
    case BattleSkill::Detox:
        amount = campaign_.detox(user.rnum, recipient.rnum);
        effect = SkillEffect::Detox;
        numbers = BattleNumberKind::Detox;
        break;
    }
    recipient.ShowNumber = amount;
    battleRules(policy()).awardSkillExperience(*this, actor, target, amount);
    setEffectMask(AttackArea::Point, 0);
    prepareBattleActionAnimation(actor, 0);
    emitBattleEffect(actor, int(effect), !poison);
    emitBattleNumbers(numbers);
}

namespace
{
void forEachBattleItem(const CampaignData& campaign, const TBattleRole& actor, auto visit)
{
    auto consider = [&](int id, int quantity)
    {
        if (id >= 0 && id < campaign.itemCount) visit(id, quantity, campaign.items[id]);
    };
    if (actor.Team == BattleTeam::Party)
    {
        for (const auto& entry : campaign.inventory) consider(entry.Number, entry.Amount);
    }
    else
    {
        const auto& role = campaign.roles[actor.rnum];
        for (int slot = 0; slot < personalItemSlots; ++slot)
            consider(role.TakingItem[slot], role.TakingItemAmount[slot]);
    }
}
}

void BattleSystem::useHiddenWeapon(int actor, int item, bool targeted)
{
    auto& user = data_.battleRoles[actor];
    const auto& campaign = view_.state.campaign;
    const auto& role = campaign.roles[user.rnum];
    selectTargets(actor, battle::hiddenWeaponRange(role.HidWeapon));
    if (item >= 0 && campaign.items[item].Unknown7 > 0)
    {
        transfer_.script = ScriptInvocation{ campaign.items[item].Unknown7 };
        return;
    }
    if (!targeted && data_.battleField[battle::Selection][data_.battleAimX][data_.battleAimY] < 0) return;
    const int target = data_.actorAt(data_.battleAimX, data_.battleAimY);
    if (target < 0 || data_.battleRoles[target].Team == user.Team) return;

    if (user.Team != BattleTeam::Party || user.Auto != 0)
    {
        item = -1;
        int best = 0;
        forEachBattleItem(campaign, user,
            [&](int id, int quantity, const TItem& weapon)
            {
                if (quantity > 0 && weapon.ItemType == ItemCategory::HiddenWeapon && weapon.AddCurrentHP < best)
                {
                    item = id;
                    best = weapon.AddCurrentHP;
                }
            });
    }
    if (item < 0) return;
    user.Acted = BattleTurn::Complete;
    if (user.Team == BattleTeam::Party)
        campaign_.changeItemQuantity(item, -1);
    else
        campaign_.changePersonalItemQuantity(user.rnum, item, -1);
    const auto& weapon = campaign.items[item];
    data_.battleRoles[target].ShowNumber = battleRules(policy()).hiddenWeapon(*this, actor, target, weapon);
    setEffectMask(AttackArea::Point, 0);
    emitBattleCaption(view_.state.campaign.items[item].Name);
    prepareBattleActionAnimation(actor, mods::active(policy()).hiddenWeaponAnimation(user.rnum, role, item));
    emitBattleEffect(actor, weapon.AmiNum);
    emitBattleNumbers(BattleNumberKind::Damage);
}

void BattleSystem::rest(int bnum)
{
    data_.battleRoles[bnum].Acted = BattleTurn::Complete;
    battleRules(policy()).rest(*this, bnum);
}

// ---- AI ----

void BattleSystem::autoBattle(int actor)
{
    auto& user = data_.battleRoles[actor];
    const auto& campaign = view_.state.campaign;
    const auto& role = campaign.roles[user.rnum];
    const bool balanced = user.Team != BattleTeam::Party || user.AutoMode == BattleStrategy::Balanced;
    const bool attacks = balanced || user.AutoMode == BattleStrategy::Attack;
    events_.emplace_back(BattleActorReadyEvent{ captureBattleScene(), actor });

    // Keep the chance rolls behind their original conditions and in DOS order.
    const auto canAct = [&]
    {
        return user.Acted != BattleTurn::Complete;
    };
    const auto chance = [&](int percent)
    {
        return random_.next() % 100 < percent;
    };
    if (balanced)
    {
        if (canAct() && role.CurrentHP < role.MaxHP / tactics::criticalResourceDivisor
            && chance(tactics::recoverHpPercent))
        {
            if (role.Medicine >= tactics::treatmentSkill && role.PhyPower >= battle::treatmentStamina
                && chance(tactics::skillPercent))
                useSkill(actor, BattleSkill::Medicine);
            else
                autoUseItem(actor, &TItem::AddCurrentHP);
        }
        if (canAct() && role.CurrentMP < role.MaxMP / tactics::criticalResourceDivisor
            && chance(tactics::recoverMpPercent))
            autoUseItem(actor, &TItem::AddCurrentMP);
        if (canAct() && role.PhyPower < tactics::lowStamina && chance(tactics::recoverStaminaPercent))
            autoUseItem(actor, &TItem::AddPhyPower);

        if (canAct() && role.Medicine > tactics::treatmentSkill && role.PhyPower >= tactics::supportStamina
            && chance(tactics::skillPercent) && approachTarget(actor, AutoTarget::InjuredAlly, 0))
            useSkill(actor, BattleSkill::Medicine);
        if (canAct() && role.MedPoi > tactics::treatmentSkill && role.PhyPower >= tactics::supportStamina
            && chance(tactics::skillPercent) && approachTarget(actor, AutoTarget::PoisonedAlly, 0))
            useSkill(actor, BattleSkill::Detox);
        if (canAct() && role.UsePoi > role.Attack && role.PhyPower >= tactics::poisonStamina
            && chance(tactics::skillPercent)
            && approachTarget(actor, AutoTarget::LeastResistantEnemy, battle::skillRange(role.UsePoi)))
            useSkill(actor, BattleSkill::Poison);
    }

    if (attacks && canAct() && role.HidWeapon > 0 && role.PhyPower >= tactics::hiddenWeaponStamina
        && (role.HidWeapon > role.Attack
            || std::ranges::none_of(role.Magic,
                [](int id)
                {
                    return id > 0;
                }))
        && approachTarget(actor, AutoTarget::WeakestEnemy, 1))
        useHiddenWeapon(actor, -1);

    if (attacks && canAct() && role.PhyPower >= battle::attackStamina)
    {
        selectMovement(actor);
        AttackSearchResult best;
        int bestSlot = -1, bestLevel = 0;
        for (int slot = 0; slot < magicSlots; ++slot)
        {
            const int magic = role.Magic[slot];
            if (magic <= 0 || magic >= campaign.magicCount) continue;
            int level = magicLevel(role.MagLevel[slot]);
            const int cost = campaign.magics[magic].NeedMP;
            if (cost > 0 && role.CurrentMP < cost * ((level + 1) / 2)) level = (role.CurrentMP / cost) * 2;
            level = std::clamp(level, 1, magicLevels);
            const auto choice = tryMoveAttack({ { actor }, magic, level });
            if (choice.damage > best.damage)
            {
                best = choice;
                bestSlot = slot;
                bestLevel = level;
            }
        }
        if (best.damage > 0)
        {
            setAim(best.move.x, best.move.y);
            moveBattleActor(actor);
            setAim(best.target.x, best.target.y);
            const auto& magic = campaign.magics[role.Magic[bestSlot]];
            setEffectMask(magic.AttAreaType, magic.MoveDistance[bestLevel - 1], magic.AttDistance[bestLevel - 1]);
            user.Acted = BattleTurn::Complete;
            beginBattleAttack(scripts_.frames.size(), actor, bestSlot, role.Magic[bestSlot], bestLevel);
        }
    }
    if (canAct())
    {
        if (attacks) approachTarget(actor, AutoTarget::NearestEnemy, 1);
        rest(actor);
    }
}

void BattleSystem::autoUseItem(int actor, int16_t TItem::* field)
{
    auto& user = data_.battleRoles[actor];
    int item = -1;
    int best = tactics::ignoreRestorativesUpTo;
    forEachBattleItem(view_.state.campaign, user,
        [&](int id, int quantity, const TItem& candidate)
        {
            // The original AI checks only the effect on a personal item.
            if (user.Team == BattleTeam::Party && (quantity <= 0 || candidate.ItemType != ItemCategory::Consumable))
                return;
            if (candidate.*field > best)
            {
                best = candidate.*field;
                item = id;
            }
        });
    if (item < 0) return;
    campaign_.consumeItem(
        user.rnum, item, user.Team == BattleTeam::Party ? ItemSource::Party : ItemSource::Personal, false);
    user.Acted = BattleTurn::Complete;
}

AttackSearchResult BattleSystem::tryMoveAttack(const AttackSearch& search)
{
    const int bnum = search.actor.value, mnum = search.magicId, level = search.level;
    AttackSearchResult result;
    int step = data_.battleRoles[bnum].Step;

    int aimHurt[scene::side][scene::side];
    memset(aimHurt, 0xFF, sizeof(aimHurt));

    const auto& magic = view_.state.campaign.magics[mnum];
    const auto areaType = magic.AttAreaType;
    const int distance = magic.MoveDistance[level - 1], radius = magic.AttDistance[level - 1];
    const auto myteam = data_.battleRoles[bnum].Team;
    int aimRange = 0;
    switch (areaType)
    {
    case AttackArea::Point:
    case AttackArea::Square: aimRange = distance; break;
    case AttackArea::Line: aimRange = 1; break;
    case AttackArea::Cross: break;
    }

    const auto& selection = data_.battleField[battle::Selection];
    const auto& effect = data_.battleField[battle::Effect];
    for (int curX = 0; curX < scene::side; curX++)
    {
        for (int curY = 0; curY < scene::side; curY++)
        {
            if (selection[curX][curY] >= 0 && selection[curX][curY] <= step)
            {
                for (int i1 = std::max(curX - aimRange, 0); i1 <= std::min(curX + aimRange, scene::last); i1++)
                {
                    int offsetX = abs(i1 - curX);
                    for (int i2 = std::max(curY - aimRange + offsetX, 0);
                        i2 <= std::min(curY + aimRange - offsetX, scene::last); i2++)
                    {
                        if (areaType != AttackArea::Square)
                        {
                            setEffectMask({ curX, curY }, { i1, i2 }, areaType, distance, radius);
                        }

                        int temphurt = 0;
                        if ((areaType == AttackArea::Point || areaType == AttackArea::Square) && aimHurt[i1][i2] >= 0)
                        {
                            if (aimHurt[i1][i2] > 0)
                            {
                                temphurt = aimHurt[i1][i2] + random_.next() % tactics::scoreNoiseRange
                                    - random_.next() % tactics::scoreNoiseRange;
                            }
                        }
                        else
                        {
                            for (int i = 0; i < data_.battleRoleCount; i++)
                            {
                                const auto& target = data_.battleRoles[i];
                                if (target.Team == myteam || target.Dead) continue;
                                const bool hit = areaType == AttackArea::Square ?
                                    abs(i1 - target.X) <= radius && abs(i2 - target.Y) <= radius :
                                    effect[target.X][target.Y] > 0;
                                if (hit) temphurt += estimateAttackDamage(bnum, i, mnum, level);
                            }
                            aimHurt[i1][i2] = temphurt;
                        }

                        if (temphurt > result.damage)
                        {
                            result.damage = temphurt;
                            result.move.x = curX;
                            result.move.y = curY;
                            result.target.x = i1;
                            result.target.y = i2;
                        }
                    }
                }
            }
        }
    }
    return result;
}

bool BattleSystem::approachTarget(int actor, AutoTarget goal, int distance)
{
    const auto& user = data_.battleRoles[actor];
    selectMovement(actor);
    const bool ally = goal == AutoTarget::InjuredAlly || goal == AutoTarget::PoisonedAlly;
    const auto range = [&](int x, int y)
    {
        return std::abs(data_.battleCursorX - x) + std::abs(data_.battleCursorY - y);
    };

    BattlePosition target, nearest;
    int nearestDistance = std::numeric_limits<int>::max();
    int best = goal == AutoTarget::PoisonedAlly ? 0 : tactics::targetCeiling;
    for (int i = 0; i < data_.battleRoleCount; ++i)
    {
        const auto& candidate = data_.battleRoles[i];
        if (candidate.Dead || (user.Team == candidate.Team) != ally) continue;
        const int separation = range(candidate.X, candidate.Y);
        if (separation < nearestDistance)
        {
            nearestDistance = separation;
            nearest = { candidate.X, candidate.Y };
        }
        if (separation > distance + user.Step) continue;
        const auto& role = view_.state.campaign.roles[candidate.rnum];
        switch (goal)
        {
        case AutoTarget::InjuredAlly:
            if (role.CurrentHP >= role.MaxHP * 2 / 3) continue;
            [[fallthrough]];
        case AutoTarget::WeakestEnemy:
            if (role.CurrentHP >= best) continue;
            best = role.CurrentHP;
            break;
        case AutoTarget::PoisonedAlly:
            if (role.Poison <= ailment::mildLimit || role.Poison <= best) continue;
            best = role.Poison;
            break;
        case AutoTarget::LeastResistantEnemy:
            if (role.DefPoi >= best) continue;
            best = role.DefPoi;
            break;
        case AutoTarget::NearestEnemy: continue;
        }
        target = { candidate.X, candidate.Y };
    }
    if (!ally && target.x < 0) target = nearest;
    if (target.x < 0) return false;

    // Strict improvement preserves the first X/Y tile when distances tie.
    const int minimum = std::min(distance, range(target.x, target.y) + user.Step);
    BattlePosition move{ data_.battleCursorX, data_.battleCursorY };
    int closest = std::numeric_limits<int>::max();
    for (int x = 0; x < scene::side; ++x)
        for (int y = 0; y < scene::side; ++y)
        {
            if (data_.battleField[battle::Selection][x][y] < 0) continue;
            const int remaining = std::abs(x - target.x) + std::abs(y - target.y);
            if (remaining >= minimum && remaining < closest)
            {
                closest = remaining;
                move = { x, y };
            }
        }
    setAim(move.x, move.y);
    moveBattleActor(actor);
    if (goal != AutoTarget::NearestEnemy) setAim(target.x, target.y);
    return true;
}

ActionResult BattleSystem::executeBattleCommand(int actor, const BattleCommand& c)
{
    auto info = evaluateBattleAction(view_, actor, c);
    if (!info.available) return rejectAction(info.reason);
    if (c.action == BattleAction::Status || c.action == BattleAction::None)
        return { true, c.action == BattleAction::None ? ActionStatus::Canceled : ActionStatus::Completed, { } };
    auto& b = data_.battleRoles[actor];
    int role = b.rnum;
    data_.battleCursorX = b.X;
    data_.battleCursorY = b.Y;
    data_.battleAimX = c.x >= 0 ? c.x : b.X;
    data_.battleAimY = c.y >= 0 ? c.y : b.Y;
    switch (c.action)
    {
    case BattleAction::Move:
        selectMovement(actor);
        moveBattleActor(actor);
        break;
    case BattleAction::Attack:
    {
        setEffectMask(info.area, info.range, info.radius);
        b.Acted = BattleTurn::Complete;
        const auto slot = c.magicSlot;
        beginBattleAttack(scripts_.frames.size(), actor, slot, view_.state.campaign.roles[role].Magic[slot],
            magicLevel(view_.state.campaign.roles[role].MagLevel[slot]));
        break;
    }
    case BattleAction::Poison: useSkill(actor, BattleSkill::Poison, true); break;
    case BattleAction::Detox: useSkill(actor, BattleSkill::Detox, true); break;
    case BattleAction::Medicine: useSkill(actor, BattleSkill::Medicine, true); break;
    case BattleAction::Item:
    {
        const auto item = c.item;
        transfer_.item = item;
        if (view_.state.campaign.items[item].ItemType == ItemCategory::Consumable)
        {
            campaign_.consumeItem(role, item);
            b.Acted = BattleTurn::Complete;
        }
        else
            useHiddenWeapon(actor, item, true);
        break;
    }
    case BattleAction::Wait: wait(actor); break;
    case BattleAction::Rest: rest(actor); break;
    case BattleAction::Status: break;
    case BattleAction::Special:
        transfer_.script = ScriptInvocation{ mods::active(policy()).battleSpecialEvent() };
        break;
    case BattleAction::AiTurn:
        b.Auto = 1;
        autoBattle(actor);
        if (data_.battleControl)
            data_.battleControl->restoreAutoAfterAction = true;
        else
            b.Auto = 0;
        b.Acted = BattleTurn::Complete;
        break;
    case BattleAction::Auto:
    case BattleAction::AiBattle:
    {
        for (const auto& choice : c.autoModes) data_.battleRoles[choice.actor].AutoMode = choice.mode;
        for (int i = 0; i < data_.battleRoleCount; ++i)
        {
            auto& member = data_.battleRoles[i];
            if (member.Team == BattleTeam::Party && !member.Dead)
                member.Auto = c.action == BattleAction::AiBattle ? 1 : std::clamp(int(member.AutoMode), -1, 1);
        }
        break;
    }
    case BattleAction::Cancel: break;    // Turn-start movement restoration belongs to the controller.
    case BattleAction::None: break;
    }
    return { true,
        c.action == BattleAction::Cancel || c.action == BattleAction::None ? ActionStatus::Canceled :
                                                                             ActionStatus::Completed,
        { } };
}

BattleSystem::BattleSystem(BattleData& data, BattleView view, const ScriptContinuation& scripts, Campaign& campaign,
    GameplayRandom& random, std::vector<PresentationEvent>& events) :
    data_(data), view_(view), scripts_(scripts), campaign_(campaign), random_(random), events_(events)
{
}

RuleExecution BattleSystem::policy() const { return { view_, random_ }; }

bool BattleSystem::blocksScript(size_t depth) const
{
    return (data_.battleOperation && depth <= data_.battleOperation->scriptDepth)
        || (data_.battleAttack && depth <= data_.battleAttack->scriptDepth);
}

void BattleSystem::reset()
{
    data_ = { };
    transfer_ = { };
}

void BattleSystem::setAim(int x, int y)
{
    data_.battleAimX = x;
    data_.battleAimY = y;
}

void BattleSystem::beginBattleOperation(int battle, int getexp, bool returnToScript, int winJump, int lossJump)
{
    if (data_.battleOperation || data_.battleControl) throw std::runtime_error("A battle is already active");
    const auto validation = validateBattleEntry(view_, battle);
    if (!validation.accepted) throw std::runtime_error(validation.reason);
    BattleOperationContinuation operation;
    operation.battle = battle;
    operation.getexp = getexp;
    operation.scriptDepth = scripts_.frames.size();
    operation.returnToScript = returnToScript;
    operation.winJump = winJump;
    operation.lossJump = lossJump;
    data_.battleOperation = operation;
}

ActionResult BattleSystem::submitBattleRoster(const AnswerBattleRoster& answer)
{
    const auto validation = validateBattleRoster(view_, answer);
    if (!validation.accepted) return validation;
    for (int slot = 0; slot < partyCapacity; ++slot)
        if (answer.mask & (1 << slot))
            initialBRole({ data_.battleRoleCount++ }, { view_.state.campaign.teamList[slot] }, BattleTeam::Party,
                { data_.battleRecord.TeamX[slot], data_.battleRecord.TeamY[slot] });
    for (int slot = 0; slot < partyCapacity; ++slot)
        if (data_.battleRecord.TeamMate[slot] > 0
            && !view_.state.campaign.isPartyMember(data_.battleRecord.TeamMate[slot]))
            initialBRole({ data_.battleRoleCount++ }, { data_.battleRecord.TeamMate[slot] }, BattleTeam::Party,
                { data_.battleRecord.TeamX[slot], data_.battleRecord.TeamY[slot] + 1 });
    data_.battleOperation->stage = BattleOperationStage::Enter;
    return { };
}

bool BattleSystem::advanceBattleOperation()
{
    if (!data_.battleOperation) return false;
    auto& operation = *data_.battleOperation;
    switch (operation.stage)
    {
    case BattleOperationStage::Initialize:
        data_.currentBattle = operation.battle;
        data_.battleResult = BattleResult::Ongoing;
        data_.battleRound = 1;
        if (initialBField())
        {
            operation.decision = data_.nextBattleDecision++;
            operation.stage = BattleOperationStage::Roster;
        }
        else
            operation.stage = BattleOperationStage::Enter;
        return true;
    case BattleOperationStage::Roster: return false;
    case BattleOperationStage::Enter:
        placeFormation(data_);
        transfer_.location = GameLocation::Battle;
        for (int actor = 0; actor < data_.battleRoleCount; ++actor)
        {
            data_.battleRoles[actor].AutoMode = BattleStrategy::Attack;
            data_.battleRoles[actor].BHead = actor;
        }
        events_.emplace_back(
            BattleStartedEvent{ data_.currentBattle, data_.battleRecord.MusicNum, captureBattleScene() });
        beginBattleControl();
        operation.stage = BattleOperationStage::Combat;
        return true;
    case BattleOperationStage::Combat:
        if (data_.battleControl) return advanceBattleControl();
        operation.stage = BattleOperationStage::Restore;
        return true;
    case BattleOperationStage::Restore:
        restoreRoleStatus();
        operation.actor = 0;
        operation.stage = data_.battleResult == BattleResult::Win
                || (data_.battleResult == BattleResult::Loss && operation.getexp != 0) ?
            BattleOperationStage::Experience :
            BattleOperationStage::Finish;
        return true;
    case BattleOperationStage::Experience:
        if (operation.actor < data_.battleRoleCount)
            awardBattleExperience(operation.actor++);
        else
        {
            operation.actor = 0;
            operation.stage = BattleOperationStage::Levels;
        }
        return true;
    case BattleOperationStage::Levels:
        if (operation.actor >= data_.battleRoleCount)
        {
            operation.actor = 0;
            operation.stage = BattleOperationStage::Books;
        }
        else if (!advanceBattleLevel(operation.actor))
            ++operation.actor;
        return true;
    case BattleOperationStage::Books:
        if (operation.actor < data_.battleRoleCount)
        {
            const auto& actor = data_.battleRoles[operation.actor++];
            campaign_.practiceBook(actor.rnum, actor.Team == BattleTeam::Party);
        }
        else
            operation.stage = BattleOperationStage::Finish;
        return true;
    case BattleOperationStage::Finish:
        if (operation.returnToScript)
        {
            transfer_.returned = BattleScriptReturn{ operation.scriptDepth, data_.battleResult == BattleResult::Win,
                operation.winJump, operation.lossJump };
        }
        events_.emplace_back(BattleFinishedEvent{ data_.battleResult,
            view_.state.exploration.currentScene >= 0 ?
                view_.state.campaign.scenes[view_.state.exploration.currentScene].EntranceMusic :
                -1 });
        transfer_.location = GameLocation::Scene;
        data_.battleOperation.reset();
        return true;
    }
    return false;
}

BattleSceneImage BattleSystem::captureBattleScene()
{
    const auto& state = view_.state;
    BattleSceneImage image;
    image.cameraX = state.battle.battleCursorX;
    image.cameraY = state.battle.battleCursorY;
    image.aimX = state.battle.battleAimX;
    image.aimY = state.battle.battleAimY;
    image.actors = captureBattleImages(state);
    image.progress = state.campaign.semiRealTime == 1;
    image.map = state.battle.battleRecord.BFieldNum;
    const auto original = view_.content.battleLayout(image.map);
    if (original.empty() || std::memcmp(original.data(), state.battle.battleField, original.size_bytes()) != 0)
    {
        auto terrain = std::make_unique<BattleMapImage>();
        std::memcpy(terrain->tiles, state.battle.battleField, sizeof(terrain->tiles));
        image.terrain = std::move(terrain);
    }
    return image;
}

void BattleSystem::beginBattleControl()
{
    if (data_.battleRoleCount <= 0) throw std::runtime_error("Battle has no participants");
    data_.battleCursorX = data_.battleRoles[0].X;
    data_.battleCursorY = data_.battleRoles[0].Y;
    data_.battleControl = BattleControlContinuation{ };
}

ActionResult BattleSystem::interruptBattleAuto()
{
    if (!data_.battleControl) return rejectAction("No active battle controller");
    data_.battleControl->interruptAuto = true;
    return { };
}

ActionResult BattleSystem::submitBattleCommand(const SubmitBattleAction& action)
{
    auto validation = validateBattleCommand(view_, action);
    if (!validation.accepted) return validation;
    auto& control = *data_.battleControl;
    auto& actor = data_.battleRoles[control.actor];
    control.command = action.command;
    control.before = captureBattleImages(view_.state);
    ActionResult result;
    if (action.command.action == BattleAction::Cancel)
    {
        if (control.turnStart.rnum == actor.rnum)
        {
            data_.battleField[battle::Actors][actor.X][actor.Y] = -1;
            actor = control.turnStart;
            data_.battleField[battle::Actors][actor.X][actor.Y] = control.actor;
        }
        result.status = ActionStatus::Canceled;
    }
    else
        result = executeBattleCommand(control.actor, action.command);
    if (result.accepted) control.stage = BattleControlStage::AfterAction;
    return result;
}

bool BattleSystem::advanceBattleControl()
{
    if (!data_.battleControl) return false;
    auto& control = *data_.battleControl;
    switch (control.stage)
    {
    case BattleControlStage::Cycle:
        calMoveAbility();
        if (view_.state.campaign.semiRealTime == 0) reArrangeBRole();
        clearDeadRolePic();
        for (int actor = 0; actor < data_.battleRoleCount; ++actor)
        {
            data_.battleRoles[actor].Acted = BattleTurn::Ready;
            data_.battleRoles[actor].ShowNumber = 0;
        }
        std::memset(data_.battleField[battle::Effect], 0, sizeof(data_.battleField[battle::Effect]));
        control.actor = 0;
        control.stage
            = view_.state.campaign.semiRealTime == 1 ? BattleControlStage::Progress : BattleControlStage::Actor;
        return true;
    case BattleControlStage::Progress:
        // One original progress scan is a bounded unit; work budgets do not
        // change the scheduler's clock or skip slower participants.
        for (int actor = 0; actor < data_.battleRoleCount; ++actor)
        {
            data_.battleRoles[actor].RealProgress += data_.battleRoles[actor].RealSpeed;
            if (data_.battleRoles[actor].RealProgress >= battle::turnProgress)
            {
                data_.battleRoles[actor].RealProgress -= battle::turnProgress;
                control.actor = actor;
                control.stage = BattleControlStage::Actor;
                break;
            }
        }
        if (control.stage == BattleControlStage::Progress)
            events_.emplace_back(BattleProgressEvent{ captureBattleScene() });
        return true;
    case BattleControlStage::Actor:
    {
        if (control.actor >= data_.battleRoleCount || data_.battleResult != BattleResult::Ongoing)
        {
            control.stage = BattleControlStage::RoundEnd;
            return true;
        }
        transfer_.actor = control.actor;
        auto& actor = data_.battleRoles[control.actor];
        if (control.interruptAuto)
        {
            actor.Auto = 0;
            control.interruptAuto = false;
        }
        if (actor.Dead)
        {
            actor.Acted = BattleTurn::Complete;
            control.stage = BattleControlStage::AfterAction;
            return true;
        }
        data_.battleCursorX = actor.X;
        data_.battleCursorY = actor.Y;
        if (actor.Team == BattleTeam::Party && actor.Auto == 0)
        {
            if (actor.Acted == BattleTurn::Ready) control.turnStart = actor;
            control.decision = data_.nextBattleDecision++;
            control.stage = BattleControlStage::Command;
        }
        else
        {
            control.command = BattleCommand{ BattleAction::AiTurn };
            control.before = captureBattleImages(view_.state);
            autoBattle(control.actor);
            actor.Acted = BattleTurn::Complete;
            control.stage = BattleControlStage::AfterAction;
        }
        return true;
    }
    case BattleControlStage::Command: return false;
    case BattleControlStage::AfterAction:
        if (control.restoreAutoAfterAction)
        {
            data_.battleRoles[control.actor].Auto = 0;
            control.restoreAutoAfterAction = false;
        }
        if (control.command)
        {
            const auto command = *control.command;
            events_.emplace_back(BattleCommandResolvedEvent{ control.actor, command,
                command.item >= 0 && command.item < view_.state.campaign.itemCount
                    && view_.state.campaign.items[command.item].ItemType == ItemCategory::Consumable,
                std::move(control.before), captureBattleImages(view_.state) });
            control.command.reset();
        }
        clearDeadRolePic();
        data_.battleResult = battleStatus();
        if (data_.battleRoles[control.actor].Acted == BattleTurn::Complete)
        {
            ++control.actor;
            control.stage
                = view_.state.campaign.semiRealTime == 1 ? BattleControlStage::RoundEnd : BattleControlStage::Actor;
        }
        else
            control.stage = BattleControlStage::Actor;
        return true;
    case BattleControlStage::RoundEnd:
        ++data_.battleRound;
        calPoiHurtLife();
        if (data_.battleResult == BattleResult::Ongoing)
            control.stage = BattleControlStage::Cycle;
        else
            data_.battleControl.reset();
        return true;
    }
    return false;
}

bool BattleSystem::advanceBattleAttack()
{
    if (!data_.battleAttack || scripts_.frames.size() > data_.battleAttack->scriptDepth) return false;
    auto& attack = *data_.battleAttack;
    auto& role = view_.state.campaign.roles[data_.battleRoles[attack.actor].rnum];
    const auto& rules = battleRules(policy());
    switch (attack.stage)
    {
    case BattleAttackStage::Strike:
        if (attack.strike >= rules.strikeCount(role))
        {
            attack.stage = BattleAttackStage::Finish;
            return true;
        }
        {
            const int tier = campaign_.beginStrike(data_.battleRoles[attack.actor].rnum, attack.slot, attack.level);
            if (view_.state.campaign.magics[attack.magic].Unknown[4] > 0)
                transfer_.script = ScriptInvocation{ view_.state.campaign.magics[attack.magic].Unknown[4] };
            else
                attackAction(attack.actor, attack.magic, tier);
            attack.stage = BattleAttackStage::Return;
        }
        return true;
    case BattleAttackStage::Return:
        campaign_.finishStrike(data_.battleRoles[attack.actor].rnum, attack.slot);
        ++attack.strike;
        attack.stage = BattleAttackStage::Strike;
        return true;
    case BattleAttackStage::Finish:
        campaign_.finishAttack(data_.battleRoles[attack.actor].rnum);
        data_.battleAttack.reset();
        return true;
    }
    return false;
}

}    // namespace kysppc
