#pragma once
#include "kys_rule_view.h"
#include <string>
#include <vector>

namespace kysppc
{
struct DialogueEvent;

namespace mods
{
std::string dragonSpeakerPortrait(RuleView view, const DialogueEvent& cue);
std::vector<DialogueEvent> dragonPortraitCues();
}
}
