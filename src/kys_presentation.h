#pragma once

#include "kys_presentation_events.h"

namespace kysppc
{
struct SceneStateView;
struct GameContent;

struct EffectTimeline
{
    int first, count, minimumDelay;
};

EffectTimeline effectTimeline(const GameContent& content, const BattleEffectEvent& effect);

SceneImage captureSceneImage(SceneStateView state);

}    // namespace kysppc
