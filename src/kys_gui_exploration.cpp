#include "kys_gui_exploration.h"
#include "kys_draw.h"
#include "kys_frontend.h"
#include "kys_gui_resources.h"
#include "kys_gui_utils.h"
#include "kys_queries.h"
#include "mods/mod.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace kysppc
{

// Step immediately, then let the longer opening pan play while still
// polling for input on every tick. Once moving, step on every tick.
static bool stepDue(int& tick)
{
    constexpr int repeat = 1 + TravelCamera::firstStepTicks;
    if (tick < repeat) ++tick;
    return tick == 1 || tick == repeat;
}

bool GuiExplorationInput::handleSteering(const UiAction& action)
{
    switch (action.kind)
    {
    case UiActionKind::PointerDown:
        if (preferences.touchWalk)
            input.steering.press(action.x, action.y, SDL_NS_TO_MS(input.event().button.timestamp));
        return true;
    case UiActionKind::PointerMove:
        input.steering.aim(action.x, action.y);
        break;
    case UiActionKind::Navigate:
    case UiActionKind::FocusLost:
    case UiActionKind::Cancel:
    case UiActionKind::Interact:
        input.steering.cancel();
        break;
    default: break;
    }
    return false;
}

int GuiExplorationInput::updateSteering(Walking& walking, int& tick)
{
    if (view.state.control.location != 0 && view.state.control.location != 1)
    {
        input.steering.cancel();
        walking = Walking::Idle;
        return -1;
    }
    const auto& pos = view.state.exploration;
    const bool world = view.state.control.location == 0;
    const int height = world ? 0 : view.state.campaign.sceneTiles[pos.currentScene][4][pos.sceneX][pos.sceneY]
        - animation.camera.heightOffset();
    // The character stays at the pivot while the terrain pans underneath.
    auto heading = input.steering.direction(preferences.centerX, preferences.centerY - height, SDL_GetTicks());
    if (!heading)
    {
        if (walking == Walking::Steering) walking = Walking::Idle;
        return -1;
    }
    const int d = *heading;
    const int x = world ? pos.worldX : pos.sceneX, y = world ? pos.worldY : pos.sceneY;
    const int nx = d < 0 ? x : x + WalkPath::dx[d], ny = d < 0 ? y : y + WalkPath::dy[d];
    const bool passable = d >= 0 && (world ? canSteerOnWorld(view, nx, ny) : canWalkInScene(view, x, y, nx, ny));
    if (!passable)
    {
        walking = Walking::Idle;
        tick = 0;
        return -1;
    }
    walking = Walking::Steering;
    return d;
}

void GuiExplorationInput::planWalk(int x, int y, bool approach)
{
    const auto& pos = view.state.exploration;
    const bool world = view.state.control.location == 0;
    const TPosition start = world ? TPosition{pos.worldX, pos.worldY} : TPosition{pos.sceneX, pos.sceneY};
    path->plan(start, {x, y}, world ? 480 : 64, approach,
        [&](int fromX, int fromY, int toX, int toY) {
            return world ? worldPathTilePassable(view, toX, toY) : canWalkInScene(view, fromX, fromY, toX, toY);
        });
}

UiTask<StepResult> GuiExplorationInput::stepGuiGame(int direction, StepMode mode, bool first)
{
    const int x = view.state.control.location == 0 ? view.state.exploration.worldX : view.state.exploration.sceneX;
    const int y = view.state.control.location == 0 ? view.state.exploration.worldY : view.state.exploration.sceneY;
    const int scene = view.state.exploration.currentScene, where = view.state.control.location;
    const auto outcome = owner.beginAction(StepAction{direction, mode});
    StepResult result{view.state.control.location == 0 ? (x != view.state.exploration.worldX || y != view.state.exploration.worldY) : (x != view.state.exploration.sceneX || y != view.state.exploration.sceneY),
        hasAutomaticWork(view.state) || needsGameInput(view.state), where != view.state.control.location || scene != view.state.exploration.currentScene, outcome};
    animation.sceneIdle = false;
    if (result.transition || result.event)
    {
        input.steering.cancel();
        animation.camera.reset();
    }
    else if (result.moved && result.outcome.accepted)
    {
        const auto& pos = view.state.exploration;
        if (where == 0)
            animation.camera.step(pos.worldX-x, pos.worldY-y, 0, preferences.walkSpeed, first, input.steering.active());
        else if (where == 1)
        {
            const auto& height = view.state.campaign.sceneTiles[scene][4];
            animation.camera.step(pos.sceneX-x, pos.sceneY-y, height[pos.sceneX][pos.sceneY]-height[x][y],
                                  preferences.walkSpeed2, first, input.steering.active());
        }
    }
    if (result.outcome.accepted) co_await session.driveGuiGameOperation();
    result.transition = result.transition || where != view.state.control.location || scene != view.state.exploration.currentScene;
    co_await session.playGuiGameEvents();
    co_return result;
}
UiTask<InteractionReport> GuiExplorationInput::interactGuiGame()
{
    input.steering.cancel();
    animation.camera.reset();
    auto result = owner.interact();
    if (result.outcome.accepted) co_await session.driveGuiGameOperation();
    co_await session.playGuiGameEvents();
    co_return result;
}
// ---- 等待按键 ----

void GuiExplorationInput::drawCursor()
{
    if (render.mapTransitionActive() || hasAutomaticWork(view.state) || needsGameInput(view.state)) return;
    const bool world = view.state.control.location == 0;
    const int x = world ? view.state.exploration.worldX : view.state.exploration.sceneX;
    const int y = world ? view.state.exploration.worldY : view.state.exploration.sceneY;
    int tileX, tileY;
    const auto scene = view.state.exploration.currentScene;
    const int height = world ? 0 : view.state.campaign.sceneTiles[scene][4][x][y];
    input.getMousePosition(tileX, tileY, x, y, height);
    if (!world && (tileX < 0 || tileX >= 64 || tileY < 0 || tileY >= 64)) return;
    const auto position = render.getPositionOnScreen(tileX, tileY, x, y);
    if (world) return render.drawWorldSprite(1,position,50);
    const int tileHeight = view.state.campaign.sceneTiles[scene][4][tileX][tileY];
    const auto pan = render.cameraShift();
    render.drawMPic(1, position.x + pan.x, position.y + pan.y - tileHeight, 0, 50, 0, 0);
}

UiTask<void> GuiExplorationInput::walk()
{
    if (view.state.control.location >= 3)
    {
        co_return;
    }

    uint32_t next_time = SDL_GetTicks();

    Walking walking = Walking::Idle;
    int speed = 0;
    render.requestFrame();
    animation.mainMapStill = 0;
    animation.mainMapStillCount = 0;
    auto cursorLayer = render.layer([&] {
        if (view.state.control.location == 0 && walking == Walking::Idle && preferences.worldAnimationEnabled > 0)
            drawCursor();
    });

    const UiBindings controls{.navigation = UiNavigation::Movement,
        .enter = UiActionKind::Interact, .space = UiActionKind::Interact,
        .primary = UiActionKind::Point, .middle = UiActionKind::Interact, .worldZoom = true};

    while (true)
    {
        if (view.state.control.location >= 3)
        {
            break;
        }

        uint32_t now = SDL_GetTicks();

        // 每320ms步伐动画
        if ((int)(now - next_time) > 0 && view.state.control.location == 0)
        {
            if (walking == Walking::Idle)
            {
                animation.mainMapStillCount++;
            }
            else
            {
                animation.mainMapStillCount = 0;
            }
            if (animation.mainMapStillCount >= 10)
            {
                animation.mainMapStill = 1;
                animation.mainMapStep++;
                if (animation.mainMapStep > 6)
                {
                    animation.mainMapStep = 1;
                }
            }
            next_time = now + 320;
        }

        // Drain input before rendering; a quick press/release still takes one step.
        bool releaseAfterStep = false;
        while (auto action = co_await input.nextAction(controls, std::chrono::milliseconds(0)))
        {
            if (handleSteering(*action)) continue;
            switch (action->kind)
            {
            case UiActionKind::Zoom:
                render.zoomWorld(action->dy);
                break;
            case UiActionKind::Navigate:
                owner.beginAction(FaceAction{action->dx < 0 ? 2 : action->dx > 0 ? 1 : action->dy < 0 ? 0 : 3});
                if (walking != Walking::Keyboard) speed = 0;
                walking = Walking::Keyboard;
                releaseAfterStep = false;
                break;
            case UiActionKind::StopMoving:
                if (walking == Walking::Keyboard && !input.movementHeld())
                {
                    if (speed == 0) releaseAfterStep = true;
                    else { walking = Walking::Idle; speed = 0; }
                }
                break;
            case UiActionKind::FocusLost:
                walking = Walking::Idle;
                speed = 0;
                break;
            case UiActionKind::Cancel:
                co_await menus.menuEsc();
                walking = Walking::Idle;
                speed = 0;
                break;
            case UiActionKind::PointerMove:
                // Hover can face the idle player. It must not redirect the
                // keyboard step queued by an earlier event in the same poll.
                if (walking == Walking::Idle && preferences.showVirtualKey == 0)
                {
                    const int mx2 = int(action->x), my2 = int(action->y);
                    if (mx2 < preferences.centerX && my2 < preferences.centerY)
                    {
                        owner.beginAction(FaceAction{2});
                    }
                    if (mx2 > preferences.centerX && my2 < preferences.centerY)
                    {
                        owner.beginAction(FaceAction{0});
                    }
                    if (mx2 < preferences.centerX && my2 > preferences.centerY)
                    {
                        owner.beginAction(FaceAction{3});
                    }
                    if (mx2 > preferences.centerX && my2 > preferences.centerY)
                    {
                        owner.beginAction(FaceAction{1});
                    }
                }
                break;
            case UiActionKind::Point:
                if (preferences.touchWalk)
                {
                    walking = Walking::Path;
                    int axp, ayp;
                    input.getMapPositionFromPoint(axp, ayp, action->x, action->y, view.state.exploration.worldX, view.state.exploration.worldY);
                    if (ayp >= 0 && ayp <= 479 && axp >= 0 && axp <= 479)
                    {
                        if (view.content.buildY[axp][ayp] > 0 && view.derived.entrance[axp][ayp] < 0)
                        {
                            int bx = view.content.buildX[axp][ayp];
                            int by = view.content.buildY[axp][ayp];
                            axp = bx;
                            ayp = by;
                            auto setBuildingEntrance = [&]()
                            {
                                for (int i1 = bx - 3; i1 <= bx; i1++)
                                {
                                    for (int i2 = by - 3; i2 <= by; i2++)
                                    {
                                        if (i1 >= 0 && i2 >= 0 && view.derived.entrance[i1][i2] >= 0 && view.content.buildX[i1][i2] == bx && view.content.buildY[i1][i2] == by)
                                        {
                                            axp = i1;
                                            ayp = i2;
                                            return;
                                        }
                                    }
                                }
                            };
                            setBuildingEntrance();
                        }
                        planWalk(axp, ayp, view.derived.entrance[axp][ayp] >= 0);
                    }
                    else
                    {
                        walking = Walking::Idle;
                    }
                }
                break;
            default: break;
            }
        }

        const int heading = updateSteering(walking, speed);
        if (walking != Walking::Idle)
        {
            animation.mainMapStill = 0;
            animation.mainMapStillCount = 0;
            switch (walking)
            {
            case Walking::Idle: break;
            case Walking::Steering:
            case Walking::Keyboard:
            {
                if (stepDue(speed))
                {
                    animation.mainMapStep++;
                    if (animation.mainMapStep >= 7)
                    {
                        animation.mainMapStep = 1;
                    }
                    if (walking == Walking::Steering)
                        co_await stepGuiGame(heading, StepMode::Path, speed == 1);
                    else
                        co_await stepGuiGame(view.state.exploration.worldFacing, StepMode::Keyboard, speed == 1);
                }
                break;
            }
            case Walking::Path:
            {
                if (path->empty())
                {
                    walking = Walking::Idle;
                    if (path->finishDirection() >= 0)
                        co_await stepGuiGame(path->finishDirection());
                }
                else if (stepDue(speed))
                {
                    const auto& pos = view.state.exploration;
                    const int d = path->next(pos.worldX, pos.worldY);
                    if (++animation.mainMapStep >= 7) animation.mainMapStep = 1;
                    if (d < 0 || !(co_await stepGuiGame(d, StepMode::Path, speed == 1)).moved)
                        walking = Walking::Idle;
                }
                break;
            }
            }
            render.requestFrame();
            if (view.state.control.location == 1)
            {
                walking = Walking::Idle;
                animation.mainMapStep = 0;
                animation.mainMapStill = 0;
                animation.mainMapStillCount = 0;
                speed = 0;
                if (preferences.worldAnimationEnabled == 0)
                {
                    render.requestFrame();
                }
            }
        }

        // 进入场景后行走
        if (view.state.control.location == 1)
        {
            co_await walkInScene();
        }

        if (releaseAfterStep && walking == Walking::Keyboard)
        {
            walking = Walking::Idle;
            speed = 0;
        }

        input.setKey(0);
        input.setButton(0);

        if (walking == Walking::Idle)
        {
            speed = 0;
            if (preferences.worldAnimationEnabled > 0)
            {
                render.requestFrame();
            }
            co_await input.waitWhileIdle(std::chrono::milliseconds(40));
        }
        else
        {
            co_await input.waitForInput(std::chrono::milliseconds(preferences.walkSpeed));
        }
    }
    co_return;
}

// ---- 场景行走 ----

UiTask<int> GuiExplorationInput::walkInScene()
{
    uint32_t next_time = SDL_GetTicks();
    reset();
    Walking walking = Walking::Idle;
    int amiCount = 0;
    int speed = 0;
    int localStillcount = 0;
    auto cursorLayer = render.layer([&] {
        if (view.state.control.location == 1 && walking == Walking::Idle && preferences.sceneAnimationMode > 0)
            drawCursor();
    });

    // SceneEnteredEvent and save restoration have already presented the
    // entrance. A second caption here would also restart the entrance music.
    render.initialScene();
    render.requestFrame();

    const UiBindings controls{.navigation = UiNavigation::Movement,
        .enter = UiActionKind::Interact, .space = UiActionKind::Interact,
        .primary = UiActionKind::Point, .middle = UiActionKind::Interact};

    while (true)
    {
        if (view.state.control.location != 1)
        {
            break;
        }
        uint32_t now = SDL_GetTicks();
        // 每200ms NPC动画+换色
        if ((int)(now - next_time) > 0)
        {
            if (walking == Walking::Idle)
            {
                localStillcount++;
            }
            else
            {
                localStillcount = 0;
            }
            if (localStillcount >= 20)
            {
                animation.sceneIdle = true;
                localStillcount = 0;
            }
            next_time = now + 200;
            amiCount++;
        }

        // Drain input before rendering; a quick press/release still takes one step.
        bool releaseAfterStep = false;
        while (auto action = co_await input.nextAction(controls, std::chrono::milliseconds(0)))
        {
            if (handleSteering(*action)) continue;
            switch (action->kind)
            {
            case UiActionKind::Navigate:
                owner.beginAction(FaceAction{action->dx < 0 ? 2 : action->dx > 0 ? 1 : action->dy < 0 ? 0 : 3});
                if (walking != Walking::Keyboard) speed = 0;
                walking = Walking::Keyboard;
                releaseAfterStep = false;
                break;
            case UiActionKind::StopMoving:
                if (walking == Walking::Keyboard && !input.movementHeld())
                {
                    if (speed == 0) releaseAfterStep = true;
                    else { walking = Walking::Idle; speed = 0; }
                }
                break;
            case UiActionKind::FocusLost:
                walking = Walking::Idle;
                speed = 0;
                break;
            case UiActionKind::Cancel:
                co_await menus.menuEsc();
                walking = Walking::Idle;
                speed = 0;
                if (view.state.control.location == 0)
                {
                    if (view.state.exploration.currentScene >= 0 && view.state.exploration.exitSceneMusicNum >= 0)
                    {
                        audio.stopMusic();
                        audio.playMusic(view.state.exploration.exitSceneMusicNum, -1);
                    }
                    render.requestFrame();
                    co_return 0;
                }
                break;
            case UiActionKind::Interact:
                co_await interactGuiGame();
                break;
            case UiActionKind::Point:
                if (preferences.touchWalk)
                {
                    if (walking == Walking::Idle)
                    {
                        walking = Walking::Path;
                        int axp, ayp;
                        input.getMapPositionFromPoint(axp, ayp, action->x, action->y, view.state.exploration.sceneX, view.state.exploration.sceneY, view.state.campaign.sceneTiles[view.state.exploration.currentScene][4][view.state.exploration.sceneX][view.state.exploration.sceneY]);
                        if (ayp >= 0 && ayp <= 63 && axp >= 0 && axp <= 63)
                        {
                            const auto& pos = view.state.exploration;
                            const bool event = view.state.campaign.sceneTiles[pos.currentScene][3][axp][ayp] >= 0;
                            const bool approach = event && !canWalkInScene(view, axp, ayp);
                            if (event && abs(axp - pos.sceneX) + abs(ayp - pos.sceneY) == 1)
                            {
                                const int d = axp < pos.sceneX ? 0 : axp > pos.sceneX ? 3 : ayp < pos.sceneY ? 2 : 1;
                                owner.beginAction(FaceAction{d});
                                if ((co_await interactGuiGame()).interacted || approach) walking = Walking::Idle;
                            }
                            if (walking != Walking::Idle)
                                planWalk(axp, ayp, approach);
                        }
                        else
                        {
                            walking = Walking::Idle;
                        }
                    }
                    else
                    {
                        walking = Walking::Idle;
                        speed = 0;
                    }
                    input.setButton(0);
                }
                break;
            default: break;
            }
        }

        const int heading = updateSteering(walking, speed);
        if (walking != Walking::Idle)
        {
            switch (walking)
            {
            case Walking::Idle: break;
            case Walking::Steering:
            case Walking::Keyboard:
            {
                localStillcount = 0;
                if (stepDue(speed))
                {
                    const bool steer = walking == Walking::Steering;
                    auto step = co_await stepGuiGame(steer ? heading : view.state.exploration.sceneFacing,
                        steer ? StepMode::Path : StepMode::Keyboard, speed == 1);
                    if (step.event || step.transition) { walking = Walking::Idle; speed = 0; }
                }
                break;
            }
            case Walking::Path:
            {
                if (!path->empty())
                {
                    if (!stepDue(speed)) break;
                    const auto& pos = view.state.exploration;
                    const int d = path->next(pos.sceneX, pos.sceneY);
                    if (d < 0) walking = Walking::Idle;
                    else
                    {
                        auto step = co_await stepGuiGame(d, StepMode::Path, speed == 1);
                        if (!step.moved || step.event || step.transition) { walking = Walking::Idle; speed = 0; }
                    }
                }
                else
                {
                    walking = Walking::Idle;
                    if (path->finishDirection() >= 0)
                    {
                        owner.beginAction(FaceAction{path->finishDirection()});
                        render.requestFrame();
                        co_await interactGuiGame();
                    }
                }
                break;
            }
            }
            render.requestFrame();
        }

        if (releaseAfterStep && walking == Walking::Keyboard)
        {
            walking = Walking::Idle;
            speed = 0;
        }

        input.setKey(0);
        input.setButton(0);

        // Hand control back as soon as the exit fade is done. Waiting for
        // the next idle scene tick delays the world input loop as well.
        if (view.state.control.location != 1) break;
        if (walking == Walking::Idle)
        {
            speed = 0;
            if (preferences.sceneAnimationMode > 0)
            {
                render.requestFrame();
            }
            co_await input.waitWhileIdle(std::chrono::milliseconds(40));
        }
        else
        {
            co_await input.waitForInput(std::chrono::milliseconds(preferences.walkSpeed2));
        }
    }

    co_return 0;
}

UiTask<void> GuiExplorationInput::showSceneName(int snum)
{
    if (snum < 0 || snum >= 201)
    {
        co_return;
    }
    std::string name = cp950toutf8(view.state.campaign.scenes[snum].Name, sizeof(view.state.campaign.scenes[snum].Name));
    const int width = drawLength(name) * 10 + 24;
    auto nameLayer = render.layer([&]
        {
            render.caption(name, preferences.centerX - width / 2, 40, width);
        });
    render.requestFrame();
    if (view.state.campaign.scenes[snum].EntranceMusic >= 0)
    {
        audio.stopMusic();
        audio.playMusic(view.state.campaign.scenes[snum].EntranceMusic, -1);
    }
    co_await input.tasks().delay(std::chrono::milliseconds(500));
}

} // namespace kysppc
