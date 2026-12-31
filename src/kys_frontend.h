#pragma once

namespace kysppc
{
class GuiRenderer;
struct GuiPreferences;
struct GameView;

void initializePresentation(const GameView& view, GuiPreferences& preferences, GuiRenderer& render);
int visualRandom();

}    // namespace kysppc
