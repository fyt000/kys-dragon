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
    if (world) animation.worldIdle = false;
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
        if (world) animation.mainMapStep = walk::nextFrame(animation.mainMapStep);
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

UiTask<void> GuiExplorationInput::pointToTile(WalkInput& movement, const UiAction& action)
{
    const auto& pos = view.state.exploration;
    if (view.state.control.location == GameLocation::World)
    {
        const auto target = worldWalkTarget(view, render.mapTileAt(action.x, action.y));
        if (!target)
        {
            movement.stop();
            co_return;
        }
        movement.followPath();
        planWalk(target->x, target->y, pos.entrance[target->x][target->y] >= 0);
        co_return;
    }

    // In a scene a second click cancels the current route.
    if (!movement.idle())
    {
        movement.stop();
        co_return;
    }
    const auto [x, y] = action.fromTouch() ? sceneTouch(action.x, action.y) : render.mapTileAt(action.x, action.y);
    if (!scene::valid(x, y)) co_return;
    const auto& campaign = view.state.campaign;
    const int id = campaign.sceneTiles[pos.currentScene][scene::Event][x][y];
    const bool event = unsigned(id) < scene::eventSlots;
    const bool approach = event
        && (!canWalkInScene(view, x, y)
            || (action.fromTouch() && campaign.sceneEvents[pos.currentScene][id][scene::EventTalkScript] >= 0));
    if (event && std::abs(x - pos.sceneX) + std::abs(y - pos.sceneY) == 1)
    {
        owner.beginAction(FaceAction{ facing::toward(x - pos.sceneX, y - pos.sceneY) });
        if ((co_await interactGuiGame()).interacted || approach) co_return;
    }
    movement.followPath();
    planWalk(x, y, approach);
}

UiTask<void> GuiExplorationInput::walk()
{
    // Release the previous map's cursor, touch mode and held movement before
    // opening the next one, including after a teleport or an in-game load.
    while (isExplorationMap(view.state.control.location)) co_await walkMap(view.state.control.location);
}

UiTask<void> GuiExplorationInput::walkMap(GameLocation location)
{
    const bool world = location == GameLocation::World;
    const auto mode = world ? TouchMode::World : TouchMode::Scene;
    auto touchMode = input.touch.enter(mode);
    const uint64_t idleFrameMs = world ? 320 : 200;
    const int framesBeforeIdle = world ? 10 : 20;
    auto nextFrame = SDL_GetTicks();
    int idleFrames = 0;
    WalkInput movement;
    if (world)
    {
        animation.mainMapStep = 0;
        animation.worldIdle = false;
    }
    else
    {
        // The entry event or save restoration already presented the caption and music.
        reset();
        render.initialScene();
    }
    auto cursorLayer = render.floorLayer(
        [&]
        {
            const bool animated = world ? preferences.worldAnimationEnabled > 0 : preferences.sceneAnimationMode > 0;
            if (view.state.control.location == location && movement.idle() && animated) drawCursor();
            if (input.touch.mode == mode && input.touch.stickVisible()) drawStick();
        });
    render.requestFrame();

    const UiBindings controls{ .navigation = UiNavigation::Movement,
        .enter = UiActionKind::Interact,
        .space = UiActionKind::Interact,
        .primary = UiActionKind::Point,
        .middle = UiActionKind::Interact,
        .worldZoom = world };

    while (view.state.control.location == location)
    {
        const auto now = SDL_GetTicks();
        if (now > nextFrame)
        {
            if (movement.idle() && ++idleFrames >= framesBeforeIdle)
            {
                if (world)
                {
                    animation.worldIdle = true;
                    animation.mainMapStep = walk::nextFrame(animation.mainMapStep);
                }
                else
                    animation.sceneIdle = true;
            }
            nextFrame = now + idleFrameMs;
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
                if (!world && view.state.control.location == GameLocation::World)
                {
                    const auto& pos = view.state.exploration;
                    if (pos.currentScene >= 0 && pos.exitSceneMusicNum >= 0)
                    {
                        audio.stopMusic();
                        audio.playMusic(pos.exitSceneMusicNum, -1);
                    }
                }
                break;
            case UiActionKind::PointerMove:
                // A hover must not redirect a keyboard step queued in the same poll.
                if (world && movement.idle() && !preferences.phoneMode)
                {
                    const int dx = int(action->x) - preferences.centerX, dy = int(action->y) - preferences.centerY;
                    if (dx && dy) owner.beginAction(FaceAction{ facing::fromScreen(dx, dy) });
                }
                break;
            case UiActionKind::Interact:
                if (!world) co_await interactGuiGame();
                break;
            case UiActionKind::Point:
                if (preferences.touchWalk) co_await pointToTile(movement, *action);
                break;
            default: break;
            }
            if (view.state.control.location != location) co_return;
        }

        if (!movement.idle()) idleFrames = 0;
        co_await advanceWalk(movement);
        // Return immediately after the exit fade, without another idle tick.
        if (view.state.control.location != location) co_return;
        co_await waitForMovement(movement);
    }
}

UiTask<void> GuiExplorationInput::showSceneName(int snum)
{
    if (snum < 0 || snum >= view.state.campaign.sceneAmount) co_return;
    const auto& scene = view.state.campaign.scenes[snum];
    const auto name = cp950toutf8(scene.Name, sizeof(scene.Name));
    const int width = drawLength(name) * 10 + 24;
    auto nameLayer = render.layer(
        [&]
        {
            render.caption(name, preferences.centerX - width / 2, 40, width);
        });
    render.requestFrame();
    if (scene.EntranceMusic >= 0)
    {
        audio.stopMusic();
        audio.playMusic(scene.EntranceMusic, -1);
    }
    co_await input.tasks().delay(std::chrono::milliseconds(500));
}

}    // namespace kysppc
