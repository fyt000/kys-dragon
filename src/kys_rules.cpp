#include "kys_campaign.h"
#include "kys_rule_execution.h"
#include "kys_rules.h"
#include "kys_rule_loading.h"
#include "mods/mod.h"
#include "rules/rules_internal.h"
#include <charconv>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace kysppc
{

namespace
{
constexpr int maxSupportedLevel = 100;
constexpr int maxGrowthFactor = 100;

int integer(const INIReaderNormal& ini, const std::string& key, int fallback, int low,
    int high = std::numeric_limits<int16_t>::max())
{
    auto text = ini.getString("rules", key, std::to_string(fallback));
    int value = 0;
    auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{ } || end != text.data() + text.size() || value < low || value > high)
    {
        throw std::runtime_error(
            "Invalid [rules] " + key + " (expected " + std::to_string(low) + ".." + std::to_string(high) + ")");
    }
    return value;
}

std::vector<uint16_t> parseThresholds(const std::string& custom)
{
    if (custom.back() == ',') throw std::runtime_error("Trailing comma in xp_thresholds");
    std::vector<uint16_t> thresholds;
    std::istringstream stream(custom);
    std::string token;
    while (std::getline(stream, token, ','))
    {
        const auto first = token.find_first_not_of(" \t");
        if (first == std::string::npos) throw std::runtime_error("Empty XP threshold");
        const char* last = token.data() + token.find_last_not_of(" \t") + 1;
        uint16_t value = 0;
        const auto [end, error] = std::from_chars(token.data() + first, last, value);
        if (error != std::errc{ } || end != last || value == 0 || (!thresholds.empty() && value <= thresholds.back()))
            throw std::runtime_error("xp_thresholds must contain strictly increasing integers in 1..65535");
        thresholds.push_back(value);
    }
    return thresholds;
}
}    //namespace

void loadGameRules(GameContent& content, const INIReaderNormal& ini)
{
    const auto& mod = mods::loadDefinition(content, ini);
    auto& config = content.initialRuleConfig;
    config = { };
    if (mod.configurableGrowth())
    {
        const auto mode = ini.getString("rules", "growth_mode", "original");
        if (mode == "maximum") config.growthMode = GrowthMode::Maximum;
        // Retired modes in existing INIs fall back to the original rules.
        else if (mode != "original" && mode != "fixed_random" && mode != "average")
            throw std::runtime_error("Invalid [rules] growth_mode (use original or maximum)");
    }
    auto progression = mod.progression().defaults(content);
    const auto combat = mod.combat().defaults(content);
    content.maxLevel = integer(ini, "max_level", progression.maxLevel, 1, maxSupportedLevel);
    content.maxHp = integer(ini, "max_hp", progression.maxHp, 1);
    content.maxMp = integer(ini, "max_mp", progression.maxMp, 1);
    content.maxPhysicalPower = integer(
        ini, "max_stamina", progression.stamina.value_or(combat.stamina.value_or(content.maxPhysicalPower)), 1);
    content.minKnowledge = integer(ini, "min_knowledge", combat.minKnowledge, 0);
    content.lifeHurt = integer(ini, "life_hurt", combat.lifeHurt, 1);
    content.poisonHurt = integer(ini, "poison_hurt", combat.poisonHurt, 0);
    auto factor = [&](const char* key, int& value)
    {
        value = integer(ini, key, value, 0, maxGrowthFactor);
    };
    factor("hp_growth_factor", config.growth.hp);
    factor("mp_growth_factor", config.growth.mp);
    factor("attack_growth_factor", config.growth.attack);
    factor("speed_growth_factor", config.growth.speed);
    factor("defence_growth_factor", config.growth.defence);

    const auto custom = ini.getString("rules", "xp_thresholds", "");
    config.xpThresholds = custom.empty() ? std::move(progression.xpThresholds) : parseThresholds(custom);
    if (config.xpThresholds.size() < static_cast<size_t>(content.maxLevel - 1))
        throw std::runtime_error(
            "MAX_LEVEL exceeds the profile XP table; supply [rules] xp_thresholds for every next level");
}

const CombatRules& battleRules(RuleView inputs) { return mods::active(inputs).combat(); }

int nextLevelExperience(RuleView inputs, const TRole& role)
{
    return role.Level < 1 || role.Level >= inputs.content.maxLevel ?
        -1 :
        mods::active(inputs).progression().nextExperience(inputs, role);
}

int advanceRoleLevels(RuleExecution inputs, TRole& role)
{ return mods::active(inputs).progression().advance(inputs, role); }

bool hasConfigurableGrowth(RuleView inputs) { return mods::active(inputs).configurableGrowth(); }

GrowthMode getGrowthMode(RuleView inputs) { return inputs.campaign.ruleConfig.growthMode; }

const char* growthModeName(GrowthMode mode)
{
    switch (mode)
    {
    case GrowthMode::Original: return "original";
    case GrowthMode::Maximum: return "maximum";
    }
    throw std::runtime_error("Invalid growth mode");
}

GameRuleDescription describeGameRules(RuleView inputs)
{
    GameRuleDescription out;
    out.profile = mods::active(inputs).ruleProfile();
    out.progression = mods::active(inputs).progression().name();
    out.combat = battleRules(inputs).name();
    mods::active(inputs).progression().describe(inputs, out);
    return out;
}

int rulesRandomDraw(RuleExecution inputs, int bound)
{ return bound <= 1 || bound > 30000 ? 0 : inputs.random.next() % bound; }

}    // namespace kysppc
