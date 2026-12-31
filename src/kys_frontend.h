#pragma once

namespace kysppc
{
class AudioPlayer;
class GuiRenderer;
struct GuiPreferences;
struct GameView;

void initializePresentation(const GameView& view, GuiPreferences& preferences, GuiRenderer& render, AudioPlayer& audio);
int visualRandom();

}    // namespace kysppc
