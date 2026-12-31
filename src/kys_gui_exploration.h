#pragma once
#include "kys_backend.h"
#include "kys_walk_path.h"
#include "kys_gui_menus.h"

namespace kysppc
{
class GuiExplorationInput
{
public:
    GuiExplorationInput(Game& game, GuiRenderer& renderer, GuiInput& events, GuiMenus& menu, GuiPreferences& settings,
        GuiAnimationState& clock, AudioPlayer& player, const GuiSessionCallbacks& callbacks) :
        view(game.view()),
        owner(game),
        render(renderer),
        input(events),
        menus(menu),
        preferences(settings),
        animation(clock),
        audio(player),
        session(callbacks)
    {
    }

    void reset()
    {
        input.steering.cancel();
        animation.ambientFrame = 0;
        animation.sceneIdle = false;
        animation.camera.reset();
    }

    UiTask<void> walk();
    UiTask<int> walkInScene();
    UiTask<void> showSceneName(int snum);

private:
    enum class Walking
    {
        Idle,
        Keyboard,
        Path,
        Steering
    };
    bool stepDue(int& tick) const;
    bool handleSteering(const UiAction& action);
    int updateSteering(Walking& walking, int& tick);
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
    std::unique_ptr<WalkPath> path = std::make_unique<WalkPath>();
};
}
