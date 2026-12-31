#pragma once
#include "kys_game.h"
#include "kys_ui.h"
#include "kys_view.h"
#include <memory>

namespace kysppc
{
class AudioPlayer;
class Game;
class GuiInput;
class WalkInput;
class WalkPath;
class GuiMenus;
class GuiRenderer;
struct GuiAnimationState;
struct GuiPreferences;
struct GuiSessionCallbacks;
struct UiAction;

class GuiExplorationInput
{
public:
    GuiExplorationInput(Game& game, GuiRenderer& renderer, GuiInput& events, GuiMenus& menu, GuiPreferences& settings,
        GuiAnimationState& clock, AudioPlayer& player, const GuiSessionCallbacks& callbacks);
    ~GuiExplorationInput();

    void reset();

    UiTask<void> walk();
    UiTask<void> showSceneName(int snum);

private:
    UiTask<void> walkMap(GameLocation location);
    UiTask<void> pointToTile(WalkInput& movement, const UiAction& action);
    bool handleMovement(WalkInput& walk, const UiAction& action);
    int updateSteering(WalkInput& walk);
    UiTask<void> advanceWalk(WalkInput& walk);
    UiTask<void> waitForMovement(const WalkInput& walk);
    void drawCursor();
    void drawStick();
    TPosition sceneTouch(float x, float y) const;
    UiTask<StepResult> stepGuiGame(int direction, StepMode mode = StepMode::Keyboard, bool first = false);
    UiTask<InteractionReport> interactGuiGame();
    void planWalk(int x, int y, bool approach);
    GameView view;
    Game& owner;
    GuiRenderer& render;
    GuiInput& input;
    GuiMenus& menus;
    GuiPreferences& preferences;
    GuiAnimationState& animation;
    AudioPlayer& audio;
    const GuiSessionCallbacks& session;
    std::unique_ptr<WalkPath> path;
};
}
