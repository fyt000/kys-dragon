#pragma once

#include "kys_presentation_events.h"
#include <span>

namespace kysppc
{
struct SceneStateView;
struct GameContent;

struct ActionTimeline
{
    int begin = 0, end = -1, soundAt = -1;
};

ActionTimeline actionTimeline(std::span<const int16_t, animationGroups> frames, int style, int face, int soundDelay);

struct EffectTimeline
{
    int first, count, minimumDelay;
};

EffectTimeline effectTimeline(const GameContent& content, const BattleEffectEvent& effect);

SceneImage captureSceneImage(SceneStateView state);

}    // namespace kysppc
