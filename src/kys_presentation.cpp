#include "kys_view.h"
#include "kys_presentation.h"
#include "kys_content.h"
#include <algorithm>
#include <cstring>
#include <numeric>
#include <stdexcept>

namespace kysppc
{

ActionTimeline actionTimeline(std::span<const int16_t, animationGroups> frames, int style, int face, int soundDelay)
{
    if (unsigned(style) >= frames.size() || !facing::valid(face) || frames[style] <= 0) return { };
    const int preceding = std::accumulate(frames.begin(), frames.begin() + style, 0);
    const int first = preceding * facing::count + face * frames[style];
    if (first < 0) return { };
    return { first, first + frames[style] - 1, first + soundDelay - 1 };
}

EffectTimeline effectTimeline(const GameContent& content, const BattleEffectEvent& effect)
{
    const auto& lengths = content.effectList;
    if (effect.effect < 0 || effect.effect >= int(std::size(lengths))) throw std::runtime_error("Invalid effect ID");
    const int first = std::accumulate(lengths, lengths + effect.effect, 0);
    // The original loop draws once even when no effect cell is selected.
    if (effect.cells.empty()) return { first, 1, 0 };
    const auto [low, high] = std::ranges::minmax_element(effect.cells, { }, &BattleEffectCell::delay);
    return { first, std::max(1, lengths[effect.effect] + high->delay - low->delay), low->delay };
}

SceneImage captureSceneImage(SceneStateView state)
{
    SceneImage image;
    image.scene = state.exploration.currentScene;
    image.x = state.exploration.sceneX;
    image.y = state.exploration.sceneY;
    image.cameraX = state.exploration.cameraX;
    image.cameraY = state.exploration.cameraY;
    image.face = state.exploration.sceneFacing;
    image.step = state.exploration.sceneStep;
    image.picture = state.exploration.sceneRolePic;
    image.event = state.control.currentEvent;
    if (image.scene >= 0 && image.scene < state.campaign.sceneAmount)
    {
        std::memcpy(image.tiles, state.campaign.sceneTiles[image.scene], sizeof(image.tiles));
        std::memcpy(image.objects, state.campaign.sceneEvents[image.scene], sizeof(image.objects));
    }
    return image;
}

}    // namespace kysppc
