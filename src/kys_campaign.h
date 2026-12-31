#pragma once
#include "kys_campaign_data.h"
#include "kys_game.h"
#include "kys_presentation_events.h"
#include <memory>
#include <string>
#include <string_view>

namespace kysppc
{
class GameplayRandom;
enum class BattleSkill;
struct GameContent;
struct RuleExecution;
class ScriptCampaignAccess;

namespace rules
{
class RemakeCombatRules;
class DragonCombat;
}

enum class ItemSource
{
    Party,
    Personal
};

enum class PurchaseResult
{
    Bought,
    InsufficientFunds,
    InventoryFull
};

class Campaign
{
public:
    Campaign(const GameContent& content, GameplayRandom& random, std::vector<PresentationEvent>& events);
    void restore(CampaignData&& records);
    Campaign(const Campaign&) = delete;
    Campaign& operator=(const Campaign&) = delete;

    const CampaignData& view() const { return *state_; }

    ActionResult changeSetting(const ChangeGameSettingAction& action);
    ActionResult usePartySkill(const UsePartySkillAction& action);
    int healPartyMember(int actor, int recipient);
    int detoxPartyMember(int actor, int recipient);
    int changeItemQuantity(int item, int amount);    // actual change after stack and slot limits
    bool canPay(int price) const;
    PurchaseResult buyFromShop(int shop, int slot);
    void changePersonalItemQuantity(int role, int item, int amount);
    std::vector<TItemList> addPartyMember(int role);
    void removePartyMember(int role);
    void learnMagic(int role, int magic);
    void setMagicSlot(int role, int slot, int magic, int level);
    void assignEquipment(int item, const ItemRecipientChoice& recipient);
    void consumeItem(int role, int item, ItemSource source = ItemSource::Party, bool acknowledge = true);
    void recoverAfterBattle(int role, bool party);
    void awardExperience(int role, int amount);
    void practiceBook(int role, bool allowCrafting);
    void setRoleStat(int role, int16_t TRole::* stat, int value);
    void changeRoleStat(int role, int16_t TRole::* stat, int amount);
    void nameCharacter(std::string_view name, std::string_view home, bool renameHome);
    void initializeSceneAnimation(int scene);
    void setSceneEntryCondition(int scene, SceneAccess condition);
    void clearPartySlot(int slot);

    // The policy receives only the mutable roles involved in this operation.
    int heal(int actor, int recipient);
    int detox(int actor, int recipient);
    int poison(int actor, int recipient);
    void paySkillCost(int role, BattleSkill skill);
    int beginStrike(int role, int slot, int level);
    void finishStrike(int role, int slot);
    void finishAttack(int role);
    int advanceRoleLevels(int role);
    bool rollStartingStats(const std::string& name);

private:
    RuleExecution policy() const;
    int applyItem(int role, int item, int times);
    GameplayRandom& random_;
    std::vector<PresentationEvent>& events_;
    const GameContent& content_;
    std::unique_ptr<CampaignData> state_;

    TRole& policyRole(int role) { return state_->roles[role]; }
    friend class ScriptCampaignAccess;
    friend class rules::RemakeCombatRules;
    friend class rules::DragonCombat;
};
}    // namespace kysppc
