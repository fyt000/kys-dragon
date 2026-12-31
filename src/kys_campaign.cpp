#include "kys_campaign.h"
#include "kys_item_fields.h"
#include "kys_queries.h"
#include "kys_view.h"
#include "kys_rule_execution.h"
#include "kys_rules.h"
#include "kys_text.h"
#include "mods/mod.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
#include <limits>
#include <stdexcept>

namespace kysppc
{

Campaign::Campaign(const GameContent& content, GameplayRandom& random, std::vector<PresentationEvent>& events) :
    random_(random), events_(events), content_(content), state_(std::make_unique<CampaignData>())
{
    state_->maxAddPro = content_.initialMaxAddPro;
    state_->semiRealTime = content_.initialSemiRealTime;
    state_->expRate = content_.initialExpRate;
    state_->ruleConfig = content_.initialRuleConfig;
    state_->inventory.resize(content_.maxItemAmount);
}

void Campaign::restore(CampaignData&& records) { *state_ = std::move(records); }

RuleExecution Campaign::policy() const { return { { *state_, content_ }, random_ }; }

namespace
{
int16_t stackAmount(int current, int change)
{ return static_cast<int16_t>(std::clamp<int64_t>(int64_t(current) + change, 0, std::numeric_limits<int16_t>::max())); }

// Script writes and packed saves can contain holes or duplicate stacks.
// Preserve the first occurrence of each item and keep the vector's size fixed.
void compactInventory(std::vector<TItemList>& inventory)
{
    TItemList* stacks[CampaignData::itemCapacity]{ };
    size_t count = 0;
    for (auto entry : inventory)
    {
        if (entry.Number < 0 || entry.Number >= CampaignData::itemCapacity || entry.Amount <= 0) continue;
        auto& stack = stacks[entry.Number];
        if (!stack)
        {
            stack = &inventory[count++];
            *stack = entry;
        }
        else
            stack->Amount = stackAmount(stack->Amount, entry.Amount);
    }
    std::fill(inventory.begin() + count, inventory.end(), TItemList{ });
}
}

int CampaignData::itemQuantity(int item) const
{
    if (item < 0 || item >= itemCapacity) return 0;
    int total = 0;
    for (const auto& entry : inventory)
        if (entry.Number == item && entry.Amount > 0) total = stackAmount(total, entry.Amount);
    return total;
}

void Campaign::setRoleStat(int role, int16_t TRole::* stat, int value) { state_->roles[role].*stat = value; }

void Campaign::changeRoleStat(int role, int16_t TRole::* stat, int amount) { state_->roles[role].*stat += amount; }

void Campaign::setMagicSlot(int role, int slot, int magic, int level)
{
    state_->roles[role].Magic[slot] = magic;
    state_->roles[role].MagLevel[slot] = level;
}

void Campaign::nameCharacter(std::string_view name, std::string_view home, bool renameHome)
{
    auto& role = state_->roles[0];
    std::memset(role.Name, 0, sizeof(role.Name));
    std::memcpy(role.Name, name.data(), std::min(name.size(), size_t{ 9 }));
    if (renameHome)
    {
        auto& scene = state_->scenes[content_.beginScene];
        std::memset(scene.Name, 0, sizeof(scene.Name));
        std::memcpy(scene.Name, home.data(), std::min(home.size(), size_t{ 9 }));
    }
}

void Campaign::initializeSceneAnimation(int scene)
{
    for (auto& event : state_->sceneEvents[scene])
    {
        const int first = event[scene::EventFirstFrame], last = event[scene::EventLastFrame];
        if (first < last)
            event[scene::EventPicture] = first
                + mapPicture::encode(event[scene::EventFrameOffset]) % (last - first + mapPicture::unitsPerSprite);
    }
}

void Campaign::setSceneEntryCondition(int scene, SceneAccess condition)
{ state_->scenes[scene].EnCondition = condition; }

void Campaign::clearPartySlot(int slot) { state_->teamList[slot] = -1; }

int Campaign::heal(int actor, int recipient)
{ return battleRules(policy()).heal(policy(), state_->roles[actor], state_->roles[recipient]); }

int Campaign::detox(int actor, int recipient)
{ return battleRules(policy()).detox(policy(), state_->roles[actor], state_->roles[recipient]); }

int Campaign::poison(int actor, int recipient)
{ return battleRules(policy()).poison(policy(), state_->roles[actor], state_->roles[recipient]); }

void Campaign::paySkillCost(int role, BattleSkill skill)
{ battleRules(policy()).paySkillCost(policy(), state_->roles[role], skill); }

int Campaign::beginStrike(int role, int slot, int level)
{ return battleRules(policy()).beginStrike(policy(), state_->roles[role], slot, level); }

void Campaign::finishStrike(int role, int slot)
{ battleRules(policy()).finishStrike(policy(), state_->roles[role], slot); }

void Campaign::finishAttack(int role) { battleRules(policy()).finishAttack(state_->roles[role]); }

int Campaign::advanceRoleLevels(int role) { return kysppc::advanceRoleLevels(policy(), state_->roles[role]); }

bool Campaign::rollStartingStats(const std::string& name)
{
    auto stats = mods::active(policy()).createStartingStats(state_->roles[0], name,
        [this](int bound)
        {
            return rulesRandomDraw(policy(), bound);
        });
    return mods::active(policy()).applySpecialStartingStats(state_->roles[0], name) || stats.fixed;
}

bool CampaignData::canEquip(int roleId, int itemId) const
{
    if (roleId < 0 || roleId >= roleCount || itemId < 0 || itemId >= itemCount) return false;
    const auto& role = roles[roleId];
    const auto& item = items[itemId];

    // The original checks this last and lets it override all other restrictions,
    // including a full skill list. Matching zero slots also count.
    bool hasSpace = false;
    for (size_t slot = 0; slot < std::size(role.Magic); ++slot)
    {
        if (role.Magic[slot] == item.Magic && magicLevel(role.MagLevel[slot]) < magicLevels) return true;
        if (role.Magic[slot] <= 0) hasSpace = true;
    }
    if (item.Magic > 0 && !hasSpace) return false;
    if (item.OnlyPracRole >= 0 && item.OnlyPracRole != roleId) return false;
    if (role.MPType < mpType::balanced && item.NeedMPType < mpType::balanced && role.MPType != item.NeedMPType)
        return false;
    for (const auto& field : itemRequirements)
    {
        const int required = item.*field.item;
        const int value = role.*field.role;
        if ((required > 0 && value < required) || (required < 0 && value > -required)) return false;
    }
    return true;
}

void Campaign::removePartyMember(int role)
{
    auto& team = state_->teamList;
    auto end = std::remove(std::begin(team), std::end(team), role);
    std::fill(end, std::end(team), -1);
}

bool CampaignData::isPartyMember(int role) const
{ return role >= 0 && role < roleCount && std::ranges::contains(teamList, role); }

std::vector<TItemList> Campaign::addPartyMember(int role)
{
    std::vector<TItemList> received;
    for (auto& member : state_->teamList)
        if (member < 0)
        {
            member = role;
            auto& record = state_->roles[role];
            for (int slot = 0; slot < personalItemSlots; ++slot)
            {
                if (record.TakingItem[slot] >= 0 && record.TakingItemAmount[slot] <= 0)
                    record.TakingItemAmount[slot] = 1;
                if (record.TakingItem[slot] >= 0 && record.TakingItemAmount[slot] > 0)
                {
                    received.push_back({ record.TakingItem[slot], record.TakingItemAmount[slot] });
                    changeItemQuantity(record.TakingItem[slot], record.TakingItemAmount[slot]);
                    record.TakingItem[slot] = -1;
                    record.TakingItemAmount[slot] = 0;
                }
            }
            break;
        }
    return received;
}

int Campaign::changeItemQuantity(int item, int amount)
{
    if (!amount || item < 0 || item >= CampaignData::itemCapacity) return 0;
    auto& inventory = state_->inventory;
    compactInventory(inventory);
    const auto slot = std::ranges::find_if(inventory,
        [item](const TItemList& entry)
        {
            return entry.Number == item || entry.Number < 0;
        });
    if (slot == inventory.end()) return 0;
    if (slot->Number < 0)
    {
        if (amount <= 0) return 0;
        *slot = { int16_t(item), stackAmount(0, amount) };
        return slot->Amount;
    }
    const int previous = slot->Amount;
    slot->Amount = stackAmount(previous, amount);
    if (slot->Amount > 0) return slot->Amount - previous;
    std::move(slot + 1, inventory.end(), slot);
    inventory.back() = { };

    // Only an actual last-unit removal unlinks equipment. Practice books and
    // existing inconsistencies in a packed save must remain untouched.
    if (state_->items[item].ItemType == ItemCategory::Equipment)
    {
        for (auto& role : state_->roles)
            for (auto& equipped : role.Equip)
                if (equipped == item) equipped = -1;
        state_->items[item].User = -1;
    }
    return -previous;
}

bool Campaign::canPay(int price) const
{
    // The DOS money condition tests a single stack, even in a save with duplicate stacks.
    return std::ranges::any_of(state_->inventory,
        [&](const auto& stack)
        {
            return stack.Number == content_.moneyId && stack.Amount >= price;
        });
}

PurchaseResult Campaign::buyFromShop(int shop, int slot)
{
    if (shop < 0 || shop >= std::ssize(state_->shops) || slot < 0 || slot >= shopSlots)
        throw std::runtime_error("Invalid shop slot");
    auto& stock = state_->shops[shop];
    const int item = stock.Item[slot], price = stock.Price[slot];
    if (stock.Amount[slot] <= 0 || item < 0 || item >= state_->itemCount || price < 0)
        throw std::runtime_error("Invalid shop stock");
    if (!canPay(price)) return PurchaseResult::InsufficientFunds;
    if (!changeItemQuantity(item, 1)) return PurchaseResult::InventoryFull;
    changeItemQuantity(content_.moneyId, -price);
    --stock.Amount[slot];
    return PurchaseResult::Bought;
}

void Campaign::learnMagic(int roleId, int magic)
{
    auto& role = state_->roles[roleId];
    for (int slot = 0; slot < magicSlots; ++slot)
    {
        if (role.Magic[slot] > 0 && role.Magic[slot] != magic) continue;
        const int increment = role.Magic[slot] > 0 ? proficiencyPerLevel : 0;
        role.MagLevel[slot] = std::min(role.MagLevel[slot] + increment, maxProficiency);
        role.Magic[slot] = magic;
        break;
    }
}

void Campaign::changePersonalItemQuantity(int roleId, int item, int amount)
{
    auto& role = state_->roles[roleId];
    auto* slot = std::ranges::find(role.TakingItem, item);
    if (slot == std::end(role.TakingItem) && amount > 0) slot = std::ranges::find(role.TakingItem, -1);
    if (slot != std::end(role.TakingItem))
    {
        auto& quantity = role.TakingItemAmount[slot - role.TakingItem];
        quantity = stackAmount(*slot == item ? quantity : 0, amount);
        *slot = item;
    }
    for (int i = 0; i < personalItemSlots; ++i)
        if (role.TakingItemAmount[i] <= 0)
        {
            role.TakingItem[i] = -1;
            role.TakingItemAmount[i] = 0;
        }
}

void Campaign::assignEquipment(int itemNumber, const ItemRecipientChoice& choice)
{
    const int role = choice.member.role;
    auto& item = state_->items[itemNumber];
    if (choice.requiresTransformation) state_->roles[role].Sexual = roleSex::transformed;

    // Remove both old links before attaching this item to the new owner.
    if (item.User >= 0) assignedItem(state_->roles[item.User], item) = -1;
    auto& current = assignedItem(state_->roles[role], item);
    if (current >= 0) state_->items[current].User = -1;
    current = itemNumber;
    item.User = role;
}

int Campaign::healPartyMember(int actor, int recipient)
{
    const int injury = state_->roles[recipient].Hurt;
    const int amount = heal(actor, recipient);
    events_.emplace_back(PartySkillEffectEvent{
        PartySkill::Medicine, recipient, state_->roles[recipient], amount, injury - state_->roles[recipient].Hurt });
    return amount;
}

int Campaign::detoxPartyMember(int actor, int recipient)
{
    const int amount = detox(actor, recipient);
    events_.emplace_back(PartySkillEffectEvent{ PartySkill::Detox, recipient, state_->roles[recipient], amount, 0 });
    return amount;
}

void Campaign::consumeItem(int roleId, int itemId, ItemSource source, bool acknowledge)
{
    const auto& role = state_->roles[roleId];
    const auto& item = state_->items[itemId];
    const auto before = role;
    applyItem(roleId, itemId, 1);
    events_.emplace_back(RoleProgressEvent{
        RoleProgressKind::Consumed, roleId, role, 1, cp950toutf8(item.Name, sizeof(item.Name)), before, acknowledge });
    if (source == ItemSource::Personal)
        changePersonalItemQuantity(roleId, itemId, -1);
    else
        changeItemQuantity(itemId, -1);
}

void Campaign::recoverAfterBattle(int roleId, bool party)
{
    auto& role = state_->roles[roleId];
    if (party)
    {
        role.CurrentHP = std::min<int>(role.MaxHP, std::max(1, role.CurrentHP + role.MaxHP / 2));
        role.CurrentMP = std::min<int>(role.MaxMP, role.CurrentMP + role.MaxMP / 20);
        role.PhyPower = std::min(content_.maxPhysicalPower, role.PhyPower + content_.maxPhysicalPower / 10);
    }
    else
    {
        role.Hurt = role.Poison = 0;
        role.CurrentHP = role.MaxHP;
        role.CurrentMP = role.MaxMP;
        role.PhyPower = content_.maxPhysicalPower * 9 / 10;
    }
}

void Campaign::awardExperience(int roleId, int amount)
{
    auto& role = state_->roles[roleId];
    constexpr int maximum = std::numeric_limits<uint16_t>::max();
    role.Exp = std::min(role.Exp + amount, maximum);
    // DOS divides each award separately before applying the practice shares.
    role.ExpForBook = std::min(role.ExpForBook + amount / 5 * 4, maximum);
    role.ExpForMakeItem = std::min(role.ExpForMakeItem + amount / 5 * 3, maximum);
}

void Campaign::practiceBook(int roleId, bool allowCrafting)
{
    auto& role = state_->roles[roleId];
    const int itemId = role.PracticeBook;
    if (itemId < 0 || itemId >= state_->itemCount) return;
    const auto& book = state_->items[itemId];
    auto progress = practiceProgress(role, book);
    int times = 0;
    if (book.Magic > 0)
    {
        while (!progress.mastered() && role.ExpForBook >= progress.nextCost() && times < magicLevels)
        {
            role.ExpForBook -= progress.nextCost();
            learnMagic(roleId, book.Magic);
            ++progress.level;
            ++times;
        }
    }
    else
        times = role.ExpForBook / std::max(1, progress.baseCost);

    if (times > 0)
    {
        const auto before = role;
        const int applied = applyItem(roleId, itemId, times);
        events_.emplace_back(RoleProgressEvent{
            RoleProgressKind::Practice, roleId, role, applied, cp950toutf8(book.Name, sizeof(book.Name)), before });
        if (book.Magic <= 0) role.ExpForBook -= progress.baseCost * applied;
    }

    if (!allowCrafting || book.NeedExpForItem <= 0 || role.ExpForMakeItem < book.NeedExpForItem) return;
    // The original draws once even when no recipe or material is available.
    const int recipes = int(std::ranges::count_if(book.GetItem,
        [](int id)
        {
            return id >= 0;
        }));
    const int slot = random_.next() % std::max(1, recipes);
    const int product = book.GetItem[slot];
    const int required = book.NeedMatAmount[slot];
    if (product < 0 || product >= state_->itemCount || required > state_->itemQuantity(book.NeedMaterial)) return;
    const int quantity = 1 + random_.next() % 5;
    changeItemQuantity(product, quantity);
    const auto& item = state_->items[product];
    events_.emplace_back(RoleProgressEvent{
        RoleProgressKind::Crafted, roleId, role, quantity, cp950toutf8(item.Name, sizeof(item.Name)) });
    changeItemQuantity(book.NeedMaterial, -required);
    role.ExpForMakeItem = 0;
}

int Campaign::applyItem(int rnum, int inum, int times)
{
    if (inum < 0 || inum >= state_->itemCount) { return 0; }

    auto& role = state_->roles[rnum];
    const auto& item = state_->items[inum];
    // Current HP/MP use the new maxima. Injury recovery uses the amount
    // requested, even when the healing itself would overshoot maximum HP.
    const int maxHp = std::max(0, std::min(content_.maxHp, role.MaxHP + item.AddMaxHP * times));
    const int maxMp = std::max(0, std::min(content_.maxMp, role.MaxMP + item.AddMaxMP * times));
    const bool statBook = item.ItemType == ItemCategory::PracticeBook && item.Magic <= 0;
    int lessons = 0;
    for (const auto& effect : itemEffects)
    {
        auto& value = role.*effect.role;
        if (effect.kind == ItemEffectKind::DerivedInjury)
        {
            value = std::max(0, value - item.AddCurrentHP * times / content_.lifeHurt);
            continue;
        }
        const int unit = item.*effect.item;
        int delta = effect.kind == ItemEffectKind::Additive ? unit * times : unit;
        if (effect.property && delta)
            delta = std::max(0, std::min(content_.propertyLimit(*effect.property), value + delta)) - value;

        if (effect.kind == ItemEffectKind::MPType)
        {
            if (delta == mpType::balanced) value = mpType::balanced;
            continue;
        }
        if (effect.kind == ItemEffectKind::DoubleAttack)
        {
            if (delta == 1) value = 1;
            continue;
        }

        if (effect.role == &TRole::MaxHP) delta = maxHp - value;
        if (effect.role == &TRole::MaxMP) delta = maxMp - value;
        if (effect.role == &TRole::CurrentHP) delta = std::min(delta, maxHp - value);
        if (effect.role == &TRole::CurrentMP) delta = std::min(delta, maxMp - value);
        if (effect.role == &TRole::Poison) delta = std::max(delta, -value);
        if (effect.role == &TRole::PhyPower) delta = std::min(delta, content_.maxPhysicalPower - value);
        value += delta;

        // Partial gains at a cap still cost one lesson. An effect that is
        // already capped costs none, and a single lesson affects all fields.
        if (statBook && unit) lessons = std::max(lessons, (std::abs(delta) + std::abs(unit) - 1) / std::abs(unit));
    }
    return statBook ? std::min(times, lessons) : times;
}

ActionResult Campaign::usePartySkill(const UsePartySkillAction& action)
{
    if (action.skill < PartySkill::Medicine || action.skill > PartySkill::Detox)
        return rejectAction("Unknown party skill");
    if (action.actor < 0 || action.actor >= state_->roleCount || action.recipient < 0
        || action.recipient >= state_->roleCount || !state_->isPartyMember(action.actor)
        || !state_->isPartyMember(action.recipient))
        return rejectAction("Choose party members as actor and recipient");
    const int amount = action.skill == PartySkill::Medicine ? healPartyMember(action.actor, action.recipient) :
                                                              detoxPartyMember(action.actor, action.recipient);
    return { true, amount > 0 ? ActionStatus::Completed : ActionStatus::NoEffect, { } };
}

namespace
{
ActionResult evaluateSettingValue(RuleView inputs, const ChangeGameSettingAction& action)
{
    int maximum = 1, minimum = 0;
    switch (action.setting)
    {
    case GameSetting::ExperienceRate:
        minimum = minimumExperienceRate;
        maximum = maximumExperienceRate;
        break;
    case GameSetting::ProgressBattle:
    case GameSetting::MaximumGrowth: break;
    case GameSetting::GrowthMode:
        minimum = int(GrowthMode::Original);
        maximum = int(GrowthMode::Maximum);
        if (!hasConfigurableGrowth(inputs)) return rejectAction("This mod does not offer configurable growth");
        break;
    default: return rejectAction("Unknown gameplay setting");
    }
    if (action.value < minimum || action.value > maximum) return rejectAction("Gameplay setting value is out of range");
    return { };
}
}

ActionResult evaluateGameSetting(const ExplorationView& inputs, const ChangeGameSettingAction& action)
{
    // Scheduler and growth choices are campaign settings, changed only between
    // operations. A pending battle/script cannot change rules underneath itself.
    if (inputs.state.control.location == GameLocation::Battle || hasAutomaticWork(inputs.state)
        || needsGameInput(inputs.state))
        return rejectAction("Finish the active inputs operation before changing gameplay settings");
    return evaluateSettingValue(inputs, action);
}

ActionResult Campaign::changeSetting(const ChangeGameSettingAction& action)
{
    const auto validation = evaluateSettingValue(policy(), action);
    if (!validation.accepted) return validation;
    switch (action.setting)
    {
    case GameSetting::ExperienceRate: state_->expRate = action.value; break;
    case GameSetting::ProgressBattle: state_->semiRealTime = action.value; break;
    case GameSetting::MaximumGrowth: state_->maxAddPro = action.value; break;
    case GameSetting::GrowthMode: state_->ruleConfig.growthMode = static_cast<GrowthMode>(action.value); break;
    }
    return { };
}

}    // namespace kysppc
