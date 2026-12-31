#include "mod.h"
#include "kys_content.h"
#include "INIReader.h"
#include "PotConv.h"
#include <algorithm>
#include <charconv>
#include <stdexcept>

namespace kysppc::mods
{
const Definition& active(RuleView) { return dragon(); }

const Definition& find(int version)
{
    if (version != dragon().version()) throw std::runtime_error("KYS Dragon requires MODVersion=12");
    return dragon();
}

bool Definition::worldPathTilePassable(int terrain, bool) const
{ return terrain == 0 || terrain == 4 || terrain == 5 || terrain == 7; }

bool Definition::attackRequirementMet(int attack, int minimum, int maximum) const
{ return attack >= minimum && attack <= maximum; }

void loadDefinition(GameContent& content, const std::string& iniPath)
{
    INIReaderNormal ini;
    ini.loadFile(iniPath);
    const auto version = ini.getString("system", "MODVersion", "12");
    int id{ };
    const auto [end, error] = std::from_chars(version.data(), version.data() + version.size(), id);
    if (error != std::errc{ } || end != version.data() + version.size())
        throw std::runtime_error("Invalid [system] MODVersion");
    content.modVersion = find(id).version();
    content.roleNameOverrides.clear();
    for (auto& entry : dragonRoleNameOverrides())
    {
        const auto key = "R" + std::to_string(entry.id);
        entry.display = ini.getString("dragon_role_names", key, entry.display);
        if (entry.display == "original") continue;
        if (entry.display.empty()
            || std::ranges::any_of(entry.display,
                [](unsigned char c)
                {
                    return c < 32 || c == 127;
                })
            || PotConv::conv(entry.display, "utf-8", "utf-8") != entry.display)
            throw std::runtime_error("Invalid [dragon_role_names] " + key + " (use a UTF-8 name or original)");
        content.roleNameOverrides.push_back(std::move(entry));
    }
    setDragonPortraitDefaults(content);
    const auto dialogue = ini.getString("dragon_role_portraits", "dialogue", "auto");
    if (dialogue != "auto" && dialogue != "original")
        throw std::runtime_error("Invalid [dragon_role_portraits] dialogue (use auto or original)");
    content.dialoguePortraits = dialogue == "auto";
    for (auto& [role, entry] : content.rolePortraitOverrides)
    {
        const auto key = "R" + std::to_string(role);
        auto& variant = entry.variant;
        variant = ini.getString("dragon_role_portraits", key, variant);
        if (variant.empty() || variant.size() > 48
            || variant.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-") != std::string::npos)
            throw std::runtime_error("Invalid [dragon_role_portraits] " + key + " (use a portrait key or original)");
        if (variant == "original") variant.clear();
    }
    for (const char* key : { "profile", "progression", "combat" })
        if (ini.hasKey("rules", key) && ini.getString("rules", key) != dragon().ruleProfile())
            throw std::runtime_error(std::string("Dragon uses DOS 1.2 rules only. Remove [rules] ") + key);
}
}    // namespace kysppc::mods
