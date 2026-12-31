#include "kys_gui_exploration.h"
#include "kys_backend.h"
#include "kys_walk_input.h"
#include "kys_walk_path.h"
#include "kys_gui_input.h"
#include "kys_gui_menus.h"
#include "kys_draw.h"
#include "kys_audio.h"
#include "kys_content.h"
#include "kys_gui_renderer.h"
#include "kys_gui_preferences.h"
#include "kys_gui_utils.h"
#include "kys_queries.h"
#include "kys_text.h"
#include "mods/mod.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <numbers>

namespace kysppc
{

GuiExplorationInput::GuiExplorationInput(Game& game, GuiRenderer& renderer, GuiInput& events, GuiMenus& menu,
    GuiPreferences& settings, GuiAnimationState& clock, AudioPlayer& player, const GuiSessionCallbacks& callbacks) :
    view(game.view()),
    owner(game),
    render(renderer),
    input(events),
    menus(menu),
    preferences(settings),
    animation(clock),
    audio(player),
    session(callbacks),
    path(std::make_unique<WalkPath>())
{
}

GuiExplorationInput::~GuiExplorationInput() = default;

void GuiExplorationInput::reset()
{
    input.steering.cancel();
    animation.ambientFrame = 0;
    animation.sceneIdle = false;
    animation.camera.reset();
}

bool GuiExplorationInput::handleMovement(WalkInput& movement, const UiAction& action)
{
    switch (action.kind)
    {
    case UiActionKind::PointerDown:
        if (preferences.touchWalk)
            input.steering.press(action.x, action.y, SDL_NS_TO_MS(input.event().button.timestamp));
        return true;
    case UiActionKind::PointerMove: input.steering.aim(action.x, action.y); break;
    case UiActionKind::Navigate:
        input.steering.cancel();
        owner.beginAction(FaceAction{ facing::toward(action.dy, action.dx) });
        movement.press(input.touch.moving());
        return true;
    case UiActionKind::StopMoving:
        if (!input.movementHeld()) movement.release();
        return true;
    case UiActionKind::FocusLost:
        input.steering.cancel();
        movement.stop();
        return true;
    case UiActionKind::Cancel:
    case UiActionKind::Interact: input.steering.cancel(); break;
    default: break;
    }
    return false;
}

int GuiExplorationInput::updateSteering(WalkInput& movement)
{
    if (!isExplorationMap(view.state.control.location))
    {
        input.steering.cancel();
        movement.stop();
        return -1;
    }
    const auto& pos = view.state.exploration;
    const bool world = view.state.control.location == GameLocation::World;
    const int height = world ?
        0 :
        view.state.campaign.sceneTiles[pos.currentScene][scene::Elevation][pos.sceneX][pos.sceneY]
            - animation.camera.heightOffset();
    // The character stays at the pivot while the terrain pans underneath.
    auto heading = input.steering.direction(preferences.centerX, preferences.centerY - height, SDL_GetTicks());
    if (!heading)
    {
        if (movement.source() == WalkInput::Source::Steering) movement.stop();
        return -1;
    }
    const int d = *heading;
    const int x = world ? pos.worldX : pos.sceneX, y = world ? pos.worldY : pos.sceneY;
    const int nx = d < 0 ? x : x + facing::offsets[d].x, ny = d < 0 ? y : y + facing::offsets[d].y;
    const bool passable = d >= 0 && (world ? canSteerOnWorld(view, nx, ny) : canWalkInScene(view, x, y, nx, ny));
    if (!passable)
    {
        movement.stop();
        return -1;
    }
    movement.steer();
    return d;
}

UiTask<void> GuiExplorationInput::advanceWalk(WalkInput& movement)
{
    using Source = WalkInput::Source;
    movement.checkStick(input.movementHeld());
    const int heading = updateSteering(movement);
    if (movement.idle()) co_return;

    const bool world = view.state.control.location == GameLocation::World;
    if (world)
    {
        animation.mainMapStill = 0;
        animation.mainMapStillCount = 0;
    }
    const auto source = movement.source();
    if (source == Source::Path && path->empty())
    {
        movement.stop();
        const int direction = path->finishDirection();
        if (direction >= 0)
        {
            // The final approach enters a world door or faces an adjacent NPC.
            if (world)
                co_await stepGuiGame(direction);
            else
            {
                owner.beginAction(FaceAction{ direction });
                render.requestFrame();
                co_await interactGuiGame();
            }
        }
    }
    else if (const auto stride = movement.advance(preferences.walkSlowStart); stride != WalkInput::Stride::Wait)
    {
        const auto& pos = view.state.exploration;
        int direction = world ? pos.worldFacing : pos.sceneFacing;
        if (source == Source::Path)
            direction = world ? path->next(pos.worldX, pos.worldY) : path->next(pos.sceneX, pos.sceneY);
        else if (source == Source::Steering)
            direction = heading;
        if (world && ++animation.mainMapStep >= walk::framesPerFacing) animation.mainMapStep = 1;
        if (direction < 0)
            movement.stop();
        else
        {
            const auto mode = source == Source::Keyboard ? StepMode::Keyboard : StepMode::Path;
            const auto step = co_await stepGuiGame(direction, mode, stride == WalkInput::Stride::Opening);
            if (step.transition || step.event || (source == Source::Path && !step.moved)) movement.stop();
        }
    }
    movement.finishTick();
    render.requestFrame();
}

UiTask<void> GuiExplorationInput::waitForMovement(const WalkInput& movement)
{
    input.setKey(0);
    input.setButton(0);
    const bool world = view.state.control.location == GameLocation::World;
    if (movement.idle())
    {
        constexpr std::chrono::milliseconds idleRefresh{ 40 };
        if (world ? preferences.worldAnimationEnabled > 0 : preferences.sceneAnimationMode > 0) render.requestFrame();
        co_await input.waitWhileIdle(idleRefresh);
    }
    else
        co_await input.waitForInput(std::chrono::milliseconds(world ? preferences.walkSpeed : preferences.walkSpeed2));
}

void GuiExplorationInput::planWalk(int x, int y, bool approach)
{
    const auto& pos = view.state.exploration;
    const bool world = view.state.control.location == GameLocation::World;
    const TPosition start = world ? TPosition{ pos.worldX, pos.worldY } : TPosition{ pos.sceneX, pos.sceneY };
    path->plan(start, { x, y }, world ? world::side : scene::side, approach,
        [&](int fromX, int fromY, int toX, int toY)
        {
            return world ? worldPathTilePassable(view, toX, toY) : canWalkInScene(view, fromX, fromY, toX, toY);
        });
}

UiTask<StepResult> GuiExplorationInput::stepGuiGame(int direction, StepMode mode, bool first)
{
    const auto where = view.state.control.location;
    const auto& pos = view.state.exploration;
    const int x = where == GameLocation::World ? pos.worldX : pos.sceneX;
    const int y = where == GameLocation::World ? pos.worldY : pos.sceneY;
    const int scene = pos.currentScene;
    auto result = owner.stepOne(direction, mode);
    animation.sceneIdle = false;
    if (result.transition || result.event)
    {
        input.steering.cancel();
        animation.camera.reset();
    }
    else if (result.moved && result.outcome.accepted)
    {
        if (where == GameLocation::World)
            animation.camera.step(
                pos.worldX - x, pos.worldY - y, 0, preferences.walkSpeed, first, input.steering.active());
        else if (where == GameLocation::Scene)
        {
            const auto& height = view.state.campaign.sceneTiles[scene][scene::Elevation];
            animation.camera.step(pos.sceneX - x, pos.sceneY - y, height[pos.sceneX][pos.sceneY] - height[x][y],
                preferences.walkSpeed2, first, input.steering.active());
        }
    }
    if (result.outcome.accepted) co_await session.driveGuiGameOperation();
    result.transition
        = result.transition || where != view.state.control.location || scene != view.state.exploration.currentScene;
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
    render.drawMapCursor(input.mouseTile());
}

void GuiExplorationInput::drawStick()
{
    const auto& stick = input.touch;
    // Keep the centre at the original contact, even when the thumb moves
    // outside the ring. Both platforms draw in the same logical coordinates.
    for (int i = 0; i < 32; ++i)
    {
        const double a = i * 2 * std::numbers::pi / 32;
        render.fill({ int(stick.anchor.x + 40 * std::cos(a)) - 2, int(stick.anchor.y + 40 * std::sin(a)) - 2, 4, 4 },
            ui::bronze, 78);
    }
    render.panel({ int(stick.knob.x) - 12, int(stick.knob.y) - 12, 24, 24 }, ui::Panel::Focus);
}

TPosition GuiExplorationInput::sceneTouch(float x, float y) const
{
    auto tile = render.mapTileAt(x, y);
    const auto& pos = view.state.exploration;
    const auto& layers = view.state.campaign.sceneTiles[pos.currentScene];
    const auto& events = view.state.campaign.sceneEvents[pos.currentScene];
    // A finger usually lands above an NPC's feet. Prefer a directly hit
    // event, then the closest visible interactive sprite in the same column.
    if (scene::valid(tile.x, tile.y) && layers[scene::Event][tile.x][tile.y] >= 0) return tile;
    const auto shift = render.cameraShift();
    float best = 1;
    for (int id = 0; id < scene::eventSlots; ++id)
    {
        const auto& object = events[id];
        const int tx = object[scene::EventX], ty = object[scene::EventY];
        if (!scene::valid(tx, ty) || layers[scene::Event][tx][ty] != id || object[scene::EventTalkScript] < 0
            || object[scene::EventPicture] <= 0)
            continue;
        const auto p = render.getPositionOnScreen(tx, ty, pos.sceneX, pos.sceneY);
        const float dx = (x - p.x - shift.x) / 12;
        const float dy = (y - p.y - shift.y + layers[scene::Elevation][tx][ty] + 18) / 20;
        const float score = dx * dx + dy * dy;
        if (score < best)
        {
            best = score;
            tile = { tx, ty };
        }
    }
    return tile;
}

UiTask<void> GuiExplorationInput::walk()
{
    auto touchMode = input.touch.enter(TouchMode::World);
    if (!isMapLocation(view.state.control.location)) { co_return; }

    uint32_t next_time = SDL_GetTicks();

    WalkInput movement;
    render.requestFrame();
    animation.mainMapStill = 0;
    animation.mainMapStillCount = 0;
    auto cursorLayer = render.floorLayer(
        [&]
        {
            if (view.state.control.location == GameLocation::World && movement.idle()
                && preferences.worldAnimationEnabled > 0)
                drawCursor();
            if (input.touch.mode == TouchMode::World && input.touch.stickVisible()) drawStick();
        });

    const UiBindings controls{ .navigation = UiNavigation::Movement,
        .enter = UiActionKind::Interact,
        .space = UiActionKind::Interact,
        .primary = UiActionKind::Point,
        .middle = UiActionKind::Interact,
        .worldZoom = true };

    while (true)
    {
        if (!isMapLocation(view.state.control.location)) { break; }

        uint32_t now = SDL_GetTicks();

        // 每320ms步伐动画
        if ((int)(now - next_time) > 0 && view.state.control.location == GameLocation::World)
        {
            if (movement.idle()) { animation.mainMapStillCount++; }
            else
            {
                animation.mainMapStillCount = 0;
            }
            if (animation.mainMapStillCount >= 10)
            {
                animation.mainMapStill = 1;
                animation.mainMapStep++;
                if (animation.mainMapStep >= walk::framesPerFacing) { animation.mainMapStep = 1; }
            }
            next_time = now + 320;
        }

        // Drain input before rendering; a quick press/release still takes one step.
        while (auto action = co_await input.nextAction(controls, std::chrono::milliseconds(0)))
        {
            if (handleMovement(movement, *action)) continue;
            switch (action->kind)
            {
            case UiActionKind::Zoom: render.zoomWorld(action->dy); break;
            case UiActionKind::Cancel:
                co_await menus.menuEsc();
                movement.stop();
                break;
            case UiActionKind::PointerMove:
                // Hover can face the idle player. It must not redirect the
                // keyboard step queued by an earlier event in the same poll.
                if (movement.idle() && !preferences.phoneMode)
                {
                    const int mx2 = int(action->x), my2 = int(action->y);
                    if (mx2 < preferences.centerX && my2 < preferences.centerY) { owner.beginAction(FaceAction{ 2 }); }
                    if (mx2 > preferences.centerX && my2 < preferences.centerY) { owner.beginAction(FaceAction{ 0 }); }
                    if (mx2 < preferences.centerX && my2 > preferences.centerY) { owner.beginAction(FaceAction{ 3 }); }
                    if (mx2 > preferences.centerX && my2 > preferences.centerY) { owner.beginAction(FaceAction{ 1 }); }
                }
                break;
            case UiActionKind::Point:
                if (preferences.touchWalk)
                {
                    movement.followPath();
                    auto [axp, ayp] = render.mapTileAt(action->x, action->y);
                    if (world::valid(axp, ayp))
                    {
                        if (view.content.buildY[axp][ayp] > 0 && view.state.exploration.entrance[axp][ayp] < 0)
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
                                        if (i1 >= 0 && i2 >= 0 && view.state.exploration.entrance[i1][i2] >= 0
                                            && view.content.buildX[i1][i2] == bx && view.content.buildY[i1][i2] == by)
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
                        planWalk(axp, ayp, view.state.exploration.entrance[axp][ayp] >= 0);
                    }
                    else
                    {
                        movement.stop();
                    }
                }
                break;
            default: break;
            }
        }

        co_await advanceWalk(movement);
        if (view.state.control.location == GameLocation::Scene)
        {
            movement.stop();
            animation.mainMapStep = 0;
            animation.mainMapStill = 0;
            animation.mainMapStillCount = 0;
            co_await walkInScene();
        }
        if (view.state.control.location == GameLocation::World) co_await waitForMovement(movement);
    }
    co_return;
}

// ---- 场景行走 ----

UiTask<int> GuiExplorationInput::walkInScene()
{
    auto touchMode = input.touch.enter(TouchMode::Scene);
    uint32_t next_time = SDL_GetTicks();
    reset();
    WalkInput movement;
    int localStillcount = 0;
    auto cursorLayer = render.floorLayer(
        [&]
        {
            if (view.state.control.location == GameLocation::Scene && movement.idle()
                && preferences.sceneAnimationMode > 0)
                drawCursor();
            if (input.touch.mode == TouchMode::Scene && input.touch.stickVisible()) drawStick();
        });

    // SceneEnteredEvent and save restoration have already presented the
    // entrance. A second caption here would also restart the entrance music.
    render.initialScene();
    render.requestFrame();

    const UiBindings controls{ .navigation = UiNavigation::Movement,
        .enter = UiActionKind::Interact,
        .space = UiActionKind::Interact,
        .primary = UiActionKind::Point,
        .middle = UiActionKind::Interact };

    while (true)
    {
        if (view.state.control.location != GameLocation::Scene) { break; }
        uint32_t now = SDL_GetTicks();
        // 每200ms NPC动画+换色
        if ((int)(now - next_time) > 0)
        {
            if (movement.idle()) { localStillcount++; }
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
        }

        // Drain input before rendering; a quick press/release still takes one step.
        while (auto action = co_await input.nextAction(controls, std::chrono::milliseconds(0)))
        {
            if (handleMovement(movement, *action)) continue;
            switch (action->kind)
            {
            case UiActionKind::Cancel:
                co_await menus.menuEsc();
                movement.stop();
                if (view.state.control.location == GameLocation::World)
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
            case UiActionKind::Interact: co_await interactGuiGame(); break;
            case UiActionKind::Point:
                if (preferences.touchWalk)
                {
                    if (movement.idle())
                    {
                        movement.followPath();
                        auto [axp, ayp] = action->fromTouch() ? sceneTouch(action->x, action->y) :
                                                                render.mapTileAt(action->x, action->y);
                        if (scene::valid(axp, ayp))
                        {
                            const auto& pos = view.state.exploration;
                            const int id = view.state.campaign.sceneTiles[pos.currentScene][scene::Event][axp][ayp];
                            const bool event = unsigned(id) < scene::eventSlots;
                            const bool approach = event
                                && (!canWalkInScene(view, axp, ayp)
                                    || (action->fromTouch()
                                        && view.state.campaign.sceneEvents[pos.currentScene][id][scene::EventTalkScript]
                                            >= 0));
                            if (event && abs(axp - pos.sceneX) + abs(ayp - pos.sceneY) == 1)
                            {
                                const int d = facing::toward(axp - pos.sceneX, ayp - pos.sceneY);
                                owner.beginAction(FaceAction{ d });
                                if ((co_await interactGuiGame()).interacted || approach) movement.stop();
                            }
                            if (!movement.idle()) planWalk(axp, ayp, approach);
                        }
                        else
                        {
                            movement.stop();
                        }
                    }
                    else
                    {
                        movement.stop();
                    }
                    input.setButton(0);
                }
                break;
            default: break;
            }
        }

        if (movement.source() == WalkInput::Source::Keyboard || movement.source() == WalkInput::Source::Steering)
            localStillcount = 0;
        co_await advanceWalk(movement);
        // Return immediately after the exit fade, without another idle tick.
        if (view.state.control.location != GameLocation::Scene) break;
        co_await waitForMovement(movement);
    }

    co_return 0;
}

UiTask<void> GuiExplorationInput::showSceneName(int snum)
{
    if (snum < 0 || snum >= 201) { co_return; }
    std::string name
        = cp950toutf8(view.state.campaign.scenes[snum].Name, sizeof(view.state.campaign.scenes[snum].Name));
    const int width = drawLength(name) * 10 + 24;
    auto nameLayer = render.layer(
        [&]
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

}    // namespace kysppc
