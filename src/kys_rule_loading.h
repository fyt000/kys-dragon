#pragma once

#include "INIReader.h"

namespace kysppc
{
struct GameContent;

// All selectors, overrides and numeric settings come from the same INI snapshot.
void loadGameRules(GameContent& content, const INIReaderNormal& ini);

namespace mods
{
class Definition;
const Definition& loadDefinition(GameContent& content, const INIReaderNormal& ini);
}
}    // namespace kysppc
