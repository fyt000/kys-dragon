#include "mod.h"
#include "kys_content.h"
#include "INIReader.h"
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
{
    return terrain == 0 || terrain == 4 || terrain == 5 || terrain == 7;
}

bool Definition::attackRequirementMet(int attack, int minimum, int maximum) const
{
    return attack >= minimum && attack <= maximum;
}

void loadDefinition(GameContent& content, const std::string& iniPath)
{
    INIReaderNormal ini;
    ini.loadFile(iniPath);
    const auto version = ini.getString("system", "MODVersion", "12");
    int id{};
    const auto [end, error] = std::from_chars(version.data(), version.data() + version.size(), id);
    if (error != std::errc{} || end != version.data() + version.size())
        throw std::runtime_error("Invalid [system] MODVersion");
    content.modVersion = find(id).version();
    for (const char* key : {"profile", "progression", "combat"})
        if (ini.hasKey("rules", key) && ini.getString("rules", key) != dragon().ruleProfile())
            throw std::runtime_error(std::string("Dragon uses DOS 1.2 rules only. Remove [rules] ") + key);
}
} // namespace kysppc::mods
