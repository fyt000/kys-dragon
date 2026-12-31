#include "kys_battle.h"
#include "kys_campaign.h"
#include "kys_game.h"
#include "kys_rule_execution.h"
#include "dragon_dos12.h"
#include "rules_internal.h"
#include <algorithm>
#include <bit>
#include <iterator>
#include <stdexcept>

namespace kysppc
{

namespace rules::dragon_dos12
{
namespace
{
constexpr int attackStaminaCost = 3, skillStaminaCost = 2;
constexpr int treatmentMargin = 20;
constexpr int magicPoisonImmunity = 90, weaponPoisonImmunity = 100;

int mpCost(const TMagic& magic, int level) { return magic.NeedMP * (level / 2); }

// Unlike direct poisoning, magic hits and detox leave exactly 100 intact.
int16_t adjustedPoison(int16_t value)
{
    constexpr int overflowThreshold = 100;
    return value > overflowThreshold ? ailment::maximum : std::max<int>(value, 0);
}

int16_t word(int value) { return std::bit_cast<int16_t>(static_cast<uint16_t>(value)); }

int bounded(const RulesRandom& random, int bound) { return usesRandomDraw(bound) ? random(bound) : 0; }

int noise(const RulesRandom& random, int bound)
{
    int plus = bounded(random, bound);
    return plus - bounded(random, bound);
}
}    //namespace

void rollStartingStats(TRole& role, const RulesRandom& random)
{
    role.MPType = bounded(random, 2);
    role.MaxMP = 21 + bounded(random, 20);
    for (int index = int(RoleProperty::Attack); index <= int(RoleProperty::HiddenWeapon); ++index)
        role.Data[firstPropertyWord + index] = 21 + bounded(random, 10);
    role.IncLife = 3 + bounded(random, 5);
    role.MaxHP = word(29 + 3 * role.IncLife * role.Level);
    int aptitudeTier = bounded(random, 10);
    role.Aptitude = aptitudeTier < 2 ? 30 + bounded(random, 35) :
        aptitudeTier < 8             ? 60 + bounded(random, 20) :
                                       75 + bounded(random, 20);
    role.CurrentHP = role.MaxHP;
    role.CurrentMP = role.MaxMP;
}

int effectiveLevel(const TRole& role, const TMagic& magic, int trainedLevel)
{
    int level = std::clamp(trainedLevel, 1, magicLevels);
    while (level > 1 && role.CurrentMP < mpCost(magic, level)) { --level; }
    return level;
}

void payMagicCost(TRole& role, const TMagic& magic, int effectiveLevel)
{ role.CurrentMP = std::max<int>(word(role.CurrentMP - mpCost(magic, effectiveLevel)), 0); }

int levelUp(RuleExecution inputs, TRole& role, const RulesRandom& random)
{
    if (role.Level < 1 || role.Level >= inputs.content.maxLevel) { return 0; }
    int next = role.Level;
    while (next < inputs.content.maxLevel && role.Exp >= inputs.campaign.ruleConfig.xpThresholds.at(next - 1))
    {
        ++next;
    }
    int delta = next - role.Level;
    if (!delta) { return 0; }
    constexpr int aptitudeThresholds[]{ 30, 50, 70, 90 };
    constexpr int baseTier = 2;
    const auto nextTier = std::ranges::upper_bound(aptitudeThresholds, role.Aptitude);
    const int tier = baseTier + int(nextTier - std::begin(aptitudeThresholds));
    const auto mode = getGrowthMode(inputs);
    while (role.Level < next)
    {
        int levels = mode == GrowthMode::Original ? delta : 1;
        role.Level += levels;
        auto draw = [&](int bound)
        {
            return mode == GrowthMode::Maximum ? bound - 1 : bounded(random, bound);
        };
        const int gain = 1 + draw(tier);
        auto statGain = [&](int factor)
        {
            return gain * factor * levels;
        };
        const int mpGain = inputs.campaign.ruleConfig.growth.mp * (9 - gain) * levels;
        role.MaxHP
            = std::min<int>(role.MaxHP + levels * inputs.campaign.ruleConfig.growth.hp * (role.IncLife + draw(3)),
                inputs.content.maxHp);
        role.CurrentHP = role.MaxHP;
        role.Hurt = 0;
        role.Poison = 0;
        role.PhyPower = inputs.content.maxPhysicalPower;
        role.MaxMP = std::min<int>(role.MaxMP + mpGain, inputs.content.maxMp);
        role.CurrentMP = role.MaxMP;
        role.Attack = word(role.Attack + statGain(inputs.campaign.ruleConfig.growth.attack));
        role.Speed = word(role.Speed + statGain(inputs.campaign.ruleConfig.growth.speed));
        role.Defence = word(role.Defence + statGain(inputs.campaign.ruleConfig.growth.defence));
        // Preserve the order of random draws. Only the first three skills are capped.
        constexpr int growthThreshold = 20, skillCap = 100;
        constexpr int16_t TRole::* cappedSkills[]{ &TRole::Medicine, &TRole::UsePoi, &TRole::MedPoi };
        constexpr int16_t TRole::* martial[]{ &TRole::Fist, &TRole::Sword, &TRole::Knife };
        auto grow = [&](int16_t& skill)
        {
            if (skill > growthThreshold) skill = word(skill + draw(3));
        };
        for (auto skill : cappedSkills)
        {
            grow(role.*skill);
            role.*skill = std::min<int>(role.*skill, skillCap);
        }
        for (auto skill : martial) grow(role.*skill);
        role.HidWeapon = word(role.HidWeapon + draw(3));
    }
    return delta;
}

int hpDamage(const TRole& a, const TRole& d, const TMagic& m, int level, const HitContext& c, const RulesRandom& random)
{
    int attack = word((3 * a.Attack + m.Attack[std::clamp(level, 1, magicLevels) - 1]) / 2 + c.attackEquipment
        + c.weaponMatch + c.attackKnowledge);
    int defence = word(d.Defence + c.defenceEquipment + c.defenceKnowledge);
    int damage = word(2 * (attack - 3 * defence) / 3 + noise(random, 20));
    if (damage <= 0) { damage = word(attack / 10 + noise(random, 4)); }
    if (damage < 0) { return 1; }
    damage = word(damage + a.PhyPower / 15);
    damage = word(damage + d.Hurt / 20);
    damage = c.distance <= 10 ? word(damage * (100 - (c.distance - 1) * 3) / 100) : word(damage * 2 / 3);
    return std::max(damage, 1);
}

int applyHpHit(RuleExecution inputs, TRole& a, TRole& d, const TMagic& m, int trained, const HitContext& c,
    int16_t& exp, const RulesRandom& random)
{
    int damage = hpDamage(a, d, m, effectiveLevel(a, m, trained), c, random);
    exp = word(exp + damage / 5);
    d.CurrentHP = word(d.CurrentHP - damage);
    if (d.CurrentHP <= 0)
    {
        d.CurrentHP = 0;
        exp = word(exp + d.Level * 10);
    }
    d.Hurt = std::min<int>(word(d.Hurt + damage / inputs.content.lifeHurt), ailment::maximum);
    int poison = a.AttPoi + trained * m.Poison;
    if (poison > d.DefPoi && d.DefPoi < magicPoisonImmunity)
    {
        d.Poison = adjustedPoison(word(d.Poison + (poison - d.DefPoi) / 15));
    }
    return damage;
}

int applyMpHit(RuleExecution inputs, TRole& a, TRole& d, const TMagic& m, int trained, const RulesRandom& random)
{
    int level = std::clamp(trained, 1, magicLevels) - 1;
    int recoverNoise = noise(random, 3);
    int recovered = a.CurrentMP + m.AddMP[level] + recoverNoise;
    a.MaxMP = std::min<int>(a.MaxMP + bounded(random, m.AddMP[level] / 2), inputs.content.maxMp);
    a.CurrentMP = std::clamp<int>(recovered, 0, a.MaxMP);
    int lostNoise = noise(random, 3), before = d.CurrentMP;
    d.CurrentMP = std::clamp<int>(d.CurrentMP - m.HurtMP[level] - lostNoise, 0, d.MaxMP);
    return before - d.CurrentMP;
}

int usePoison(RuleExecution inputs, const TRole& a, TRole& d)
{
    int amount = std::clamp((a.UsePoi - d.DefPoi) / 4, 0, ailment::maximum);
    amount = std::min(amount, ailment::maximum - d.Poison);
    d.Poison = std::clamp<int>(word(d.Poison + amount), 0, ailment::maximum);
    return amount;
}

int detox(const TRole& a, TRole& d, const RulesRandom& random)
{
    int amount = std::clamp<int>(word(a.MedPoi / 3 + noise(random, 10)), 0, ailment::maximum);
    if (d.Poison > a.MedPoi + treatmentMargin) { amount = 0; }
    amount = std::min<int>(amount, d.Poison);
    d.Poison = adjustedPoison(word(d.Poison - amount));
    return amount;
}

int heal(TRole& a, TRole& d, const RulesRandom& random)
{
    if (a.PhyPower < battle::treatmentStamina) { return 0; }
    int medicine = std::max<int>(a.Medicine, 0);
    int amount = d.Hurt <= 25 ? medicine * 2 :
        d.Hurt <= 50          ? medicine * 3 / 4 :
        d.Hurt <= 75          ? medicine * 2 / 3 :
                                medicine / 2;
    amount += bounded(random, 5);
    if (d.Hurt > a.Medicine + treatmentMargin)
    {
        amount = 0;
        medicine = 0;
    }
    amount = std::min<int>(amount, d.MaxHP - d.CurrentHP);
    d.CurrentHP = std::min<int>(d.CurrentHP + amount, d.MaxHP);
    d.Hurt = std::max<int>(word(d.Hurt - medicine), 0);
    a.PhyPower = word(a.PhyPower - skillStaminaCost);
    return amount;
}

int hiddenWeapon(RuleExecution inputs, const TRole& a, TRole& d, const TItem& item, const RulesRandom& random)
{
    int before = d.CurrentHP,
        divisor = d.Hurt == 0            ? 4 :
        d.Hurt <= ailment::mildLimit     ? 3 :
        d.Hurt <= ailment::moderateLimit ? 2 :
                                           1;
    int change = (word(item.AddCurrentHP / divisor - bounded(random, 5)) - 2 * a.HidWeapon) / 3;
    d.Hurt = std::clamp<int>(word(d.Hurt - change / 4), 0, ailment::maximum);
    d.CurrentHP = std::clamp<int>(d.CurrentHP + change, 0, d.MaxHP);
    if (item.AddPoi > 0)
    {
        int poison = item.AddPoi / 2 - d.DefPoi;
        if (d.DefPoi >= weaponPoisonImmunity) { poison = 0; }
        poison = std::max(poison, 0);
        d.Poison = word(d.Poison + poison / 2);
        d.Poison = std::clamp<int>(d.Poison, 0, ailment::maximum);
    }
    return before - d.CurrentHP;
}

void rest(RuleExecution inputs, TRole& r, int steps, const RulesRandom& random)
{
    r.PhyPower = std::min<int>(
        r.PhyPower + (steps == r.Speed / 10 ? 3 : 2) + bounded(random, 3), inputs.content.maxPhysicalPower);
    if (r.PhyPower >= 30)
    {
        int bound = r.PhyPower / 10 - 2;
        r.CurrentHP = std::min<int>(r.CurrentHP + 3 + bounded(random, bound), r.MaxHP);
        r.CurrentMP = std::min<int>(r.CurrentMP + 3 + bounded(random, bound), r.MaxMP);
    }
}

void roundStatus(RuleExecution inputs, TRole& r, bool dead)
{
    if (dead || r.CurrentHP <= 0 || (r.Hurt <= 0 && (r.Poison <= 0 || r.PhyPower <= 0))) { return; }
    int poison = inputs.content.poisonHurt ? r.Poison / inputs.content.poisonHurt : 0;
    r.CurrentHP = std::max<int>(r.CurrentHP - r.Hurt / 20 - poison, 1);
    if (r.PhyPower < 0) { r.PhyPower = 1; }
}
}    //namespace rules::dragon_dos12

namespace rules
{
static dragon_dos12::HitContext hitContext(const BattleView& inputs, int bnum1, int bnum2, int mnum)
{
    dragon_dos12::HitContext context;
    auto& attacker = inputs.state.campaign.roles[inputs.state.battle.battleRoles[bnum1].rnum];
    auto& defender = inputs.state.campaign.roles[inputs.state.battle.battleRoles[bnum2].rnum];
    context.distance = abs(inputs.state.battle.battleRoles[bnum1].X - inputs.state.battle.battleRoles[bnum2].X)
        + abs(inputs.state.battle.battleRoles[bnum1].Y - inputs.state.battle.battleRoles[bnum2].Y);
    for (int id : attacker.Equip)
    {
        if (id >= 0 && id < inputs.state.campaign.itemCount)
        {
            context.attackEquipment += inputs.state.campaign.items[id].AddAttack;
        }
    }
    for (int id : defender.Equip)
    {
        if (id >= 0 && id < inputs.state.campaign.itemCount)
        {
            context.defenceEquipment += inputs.state.campaign.items[id].AddDefence;
        }
    }
    for (int i = 0; i < inputs.content.maxWeaponMatch; ++i)
    {
        const auto& match = inputs.content.matchList[i];
        if (attacker.Equip[equipment::Weapon] == match.weapon && mnum == match.magic) context.weaponMatch = match.bonus;
    }
    for (int i = 0; i < inputs.state.battle.battleRoleCount; ++i)
    {
        auto& role = inputs.state.campaign.roles[inputs.state.battle.battleRoles[i].rnum];
        if (inputs.state.battle.battleRoles[i].Dead || role.CurrentHP <= 0
            || role.Knowledge <= inputs.content.minKnowledge)
        {
            continue;
        }
        if (inputs.state.battle.battleRoles[i].Team == inputs.state.battle.battleRoles[bnum1].Team)
        {
            context.attackKnowledge += role.Knowledge * 2;
        }
        else
        {
            context.defenceKnowledge += role.Knowledge * 2;
        }
    }
    return context;
}

class DragonProgression final : public ProgressionRules
{
public:
    const char* name() const override { return "dragon_dos12"; }

    ProgressionDefaults defaults(const GameContent& content) const override
    {
        return { 30, 999, 9999, 100,
            { 50, 150, 300, 500, 750, 1050, 1400, 1800, 2250, 2750, 3850, 5050, 6350, 7750, 9250, 10850, 12550, 14350,
                16750, 18250, 21400, 24700, 28150, 31750, 35500, 39400, 43450, 47650, 52000 } };
    }

    int nextExperience(RuleView inputs, const TRole& role) const override
    { return inputs.campaign.ruleConfig.xpThresholds.at(role.Level - 1); }

    int advance(RuleExecution inputs, TRole& role) const override
    {
        return dragon_dos12::levelUp(inputs, role,
            [&inputs](int bound)
            {
                return rulesRandomDraw(inputs, bound);
            });
    }

    void describe(RuleView inputs, GameRuleDescription& out) const override
    {
        out.cumulativeExperience = true;
        out.batchGrowth = getGrowthMode(inputs) == GrowthMode::Original;
        out.xpThresholds = inputs.campaign.ruleConfig.xpThresholds;
        out.growth = inputs.campaign.ruleConfig.growth;
        out.growthMode = growthModeName(getGrowthMode(inputs));
        out.levelStatCaps
            = "Medicine/use-poison/detox 100; attack/speed/defence/fist/sword/knife/hidden weapon retain original 16-bit growth without a 100 cap. Resistance/unusual do not grow.";
    }
};

class DragonCombat final : public CombatRules
{
public:
    const char* name() const override { return "dragon_dos12"; }

    CombatDefaults defaults(const GameContent& content) const override { return { 100, 80, 10, 1 }; }

    int strikeCount(const TRole& role) const override { return role.AttTwice == 1 ? 2 : 1; }

    int beginStrike(RuleExecution inputs, TRole& role, int slot, int) const override
    { return magicLevel(role.MagLevel[slot]); }

    void finishStrike(RuleExecution inputs, TRole& role, int slot) const override
    { role.MagLevel[slot] = std::min<int>(role.MagLevel[slot] + rulesRandomDraw(inputs, 2) + 1, maxProficiency); }

    void finishAttack(TRole& role) const override
    { role.PhyPower = std::max<int>(role.PhyPower - dragon_dos12::attackStaminaCost, 0); }

    void resolveMagic(BattleSystem& battle, int bnum, int mnum, int level) const override
    {
        int rnum = battle.policyActor(bnum).rnum;
        auto& attacker = battle.campaign_.policyRole(rnum);
        auto& magic = battle.view_.state.campaign.magics[mnum];
        // Snapshot this cast's cost before MP recovery and independently of
        // whether it hits a target. The old DOS cache survives only in saves.
        int costTier = dragon_dos12::effectiveLevel(attacker, magic, level);
        const auto& effect = battle.view_.state.battle.battleField[battle::Effect];
        for (int i = 0; i < battle.view_.state.battle.battleRoleCount; ++i)
        {
            auto& target = battle.policyActor(i);
            target.ShowNumber = -1;
            if (!effect[target.X][target.Y] || battle.policyActor(bnum).Team == target.Team || target.Dead) continue;
            auto& defender = battle.campaign_.policyRole(target.rnum);
            if (magic.HurtType == MagicDamage::HitPoints)
            {
                target.ShowNumber = dragon_dos12::applyHpHit(battle.policy(), attacker, defender, magic, level,
                    hitContext(battle.view_, bnum, i, mnum), battle.policyActor(bnum).ExpGot,
                    [&battle](int bound)
                    {
                        return rulesRandomDraw(battle.policy(), bound);
                    });
            }
            else if (magic.HurtType == MagicDamage::DrainMP)
            {
                target.ShowNumber = dragon_dos12::applyMpHit(battle.policy(), attacker, defender, magic, level,
                    [&battle](int bound)
                    {
                        return rulesRandomDraw(battle.policy(), bound);
                    });
            }
        }
        dragon_dos12::payMagicCost(attacker, magic, costTier);
        battle.policyActor(bnum).ExpGot += 2;
    }

    int hpDamage(BattleSystem& battle, int attacker, int defender, int magic, int trained) const override
    {
        auto& role = battle.campaign_.policyRole(battle.policyActor(attacker).rnum);
        return dragon_dos12::hpDamage(role, battle.campaign_.policyRole(battle.policyActor(defender).rnum),
            battle.view_.state.campaign.magics[magic],
            dragon_dos12::effectiveLevel(role, battle.view_.state.campaign.magics[magic], trained),
            hitContext(battle.view_, attacker, defender, magic),
            [&battle](int bound)
            {
                return rulesRandomDraw(battle.policy(), bound);
            });
    }

    void roundEnd(BattleSystem& battle, int actor) const override
    {
        dragon_dos12::roundStatus(battle.policy(), battle.campaign_.policyRole(battle.policyActor(actor).rnum),
            battle.policyActor(actor).Dead != 0);
    }

    void paySkillCost(RuleExecution inputs, TRole& role, BattleSkill skill) const override
    {
        // Healing owns its eligibility check and cost, including out of battle.
        if (skill != BattleSkill::Medicine) { role.PhyPower -= dragon_dos12::skillStaminaCost; }
    }

    void awardSkillExperience(BattleSystem& battle, int actor, int, int) const override
    { battle.policyActor(actor).ExpGot++; }

    int poison(RuleExecution inputs, TRole& a, TRole& d) const override
    { return dragon_dos12::usePoison(inputs, a, d); }

    int heal(RuleExecution inputs, TRole& a, TRole& d) const override
    {
        return dragon_dos12::heal(a, d,
            [&inputs](int bound)
            {
                return rulesRandomDraw(inputs, bound);
            });
    }

    int detox(RuleExecution inputs, TRole& a, TRole& d) const override
    {
        return dragon_dos12::detox(a, d,
            [&inputs](int bound)
            {
                return rulesRandomDraw(inputs, bound);
            });
    }

    int hiddenWeapon(BattleSystem& battle, int actor, int target, const TItem& item) const override
    {
        return dragon_dos12::hiddenWeapon(battle.policy(), battle.campaign_.policyRole(battle.policyActor(actor).rnum),
            battle.campaign_.policyRole(battle.policyActor(target).rnum), item,
            [&battle](int bound)
            {
                return rulesRandomDraw(battle.policy(), bound);
            });
    }

    void rest(BattleSystem& battle, int actor) const override
    {
        dragon_dos12::rest(battle.policy(), battle.campaign_.policyRole(battle.policyActor(actor).rnum),
            battle.policyActor(actor).Step,
            [&battle](int bound)
            {
                return rulesRandomDraw(battle.policy(), bound);
            });
    }

    MagicRuleInfo inspectMagic(const TRole* role, const TMagic& magic, int trained) const override
    {
        const int costTier = role ? dragon_dos12::effectiveLevel(*role, magic, trained) : trained;
        return { .effectiveLevel = magic.HurtType == MagicDamage::HitPoints ? costTier : trained,
            .mpCost = dragon_dos12::mpCost(magic, costTier),
            .staminaPerAction = dragon_dos12::attackStaminaCost,
            .reportsEffectiveLevel = true };
    }
};

const ProgressionRules& dragonDos12Progression()
{
    static DragonProgression rules;
    return rules;
}

const CombatRules& dragonDos12Combat()
{
    static DragonCombat rules;
    return rules;
}
}    //namespace rules

}    // namespace kysppc
