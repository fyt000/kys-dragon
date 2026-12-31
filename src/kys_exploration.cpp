#include "kys_presentation.h"
#include "kys_exploration.h"
#include "kys_rule_execution.h"
#include "kys_campaign.h"
#include "kys_content.h"
#include "kys_game.h"
#include "kys_character.h"
#include "kys_queries.h"
#include "kys_packed_save.h"
#include "kys_event.h"
#include <queue>
#include <span>
#include <algorithm>
#include <stdexcept>

namespace kysppc
{
namespace
{
std::vector<int> tracePath(std::span<const int> previous, int start, int goal)
{
    std::vector<int> path;
    for (int tile = goal; tile != start; tile = previous[tile]) path.push_back(tile);
    std::reverse(path.begin(), path.end());
    return path;
}

int openDoor(const ExplorationView& game, int x, int y)
{
    if (!world::validEntrance(x, y)) return -1;
    const int scene = game.state.exploration.entrance[x][y];
    return scene >= 0 && checkCanEnter(game, scene) ? scene : -1;
}
}

bool Exploration::beginEvent(int event, scene::EventField trigger)
{
    if (unsigned(event) >= scene::eventSlots) return false;
    const int script = view_.state.campaign.sceneEvents[data_.currentScene][event][trigger];
    if (script < 0 || (trigger == scene::EventStepScript && script == 0)) return false;
    transfer_.script = ScriptInvocation{ script, -1, true };

    transfer_.event = event;
    data_.cameraX = data_.sceneX;
    data_.cameraY = data_.sceneY;
    return true;
}

ActionResult evaluateExplorationAction(const ExplorationView& game)
{
    const auto& state = game.state;
    if (!isExplorationMap(game.state.control.location)) return rejectAction("Action requires a world or scene");
    if (game.state.control.currentEvent >= 0 || hasAutomaticWork(state) || needsGameInput(state))
        return rejectAction("Finish the active event or game operation first");
    if (game.state.control.location == GameLocation::Scene
        && (game.state.exploration.currentScene < 0
            || game.state.exploration.currentScene >= game.state.campaign.sceneAmount))
        return rejectAction("Invalid current scene");
    return { };
}

ActionResult evaluateFacing(const ExplorationView& game, int direction)
{
    if (!facing::valid(direction)) return rejectAction("Direction must be 0..3");
    return evaluateExplorationAction(game);
}

ActionResult evaluateStep(const ExplorationView& game, int direction, StepMode mode)
{
    if (mode != StepMode::Keyboard && mode != StepMode::Path) return rejectAction("Unknown step mode");
    return evaluateFacing(game, direction);
}

ActionResult evaluateInteraction(const ExplorationView& game, int item)
{
    const auto evaluation = evaluateExplorationAction(game);
    if (!evaluation.accepted) return evaluation;
    if (game.state.control.location != GameLocation::Scene) return rejectAction("Interaction requires a scene");
    if (game.state.exploration.sceneFacing < 0 || game.state.exploration.sceneFacing > 3)
        return rejectAction("Invalid facing");
    return item >= 0 ? evaluateItemUse(game, UseItemAction{ item }) : ActionResult{ };
}

void Exploration::rebuildEntrances()
{
    for (auto& column : data_.entrance) std::ranges::fill(column, -1);

    for (int i = 0; i < campaign_.view().sceneAmount; i++)
    {
        const auto& scene = campaign_.view().scenes[i];
        auto add = [&](int x, int y)
        {
            // A missing world entrance is recorded as (0, 0).
            if (world::validEntrance(x, y)) data_.entrance[x][y] = i;
        };
        add(scene.MainEntranceX1, scene.MainEntranceY1);
        add(scene.MainEntranceX2, scene.MainEntranceY2);
    }
}

bool Exploration::checkEntrance()
{
    const int d = data_.worldFacing;
    const int scene = openDoor(view_, data_.worldX + facing::offsets[d].x, data_.worldY + facing::offsets[d].y);
    if (scene < 0) return false;
    const auto& map = view_.state.campaign.scenes[scene];
    events_.emplace_back(ScreenFadeEvent{ .out = true, .travel = true });
    data_.currentScene = scene;
    data_.sceneFacing = d;
    data_.worldFacing = facing::opposite(d);
    data_.sceneStep = 0;
    data_.sceneX = map.EntranceX;
    data_.sceneY = map.EntranceY;
    resetJumpGuard();
    beginEntry();
    return true;
}

bool Exploration::resolveTransition()
{
    if (view_.state.control.location != GameLocation::Scene) return false;
    const auto& scene = view_.state.campaign.scenes[data_.currentScene];
    for (int i = 0; i < 3; ++i)
    {
        if (data_.sceneX == scene.ExitX[i] && data_.sceneY == scene.ExitY[i])
        {
            events_.emplace_back(ScreenFadeEvent{ .out = true, .travel = true });
            transfer_.location = GameLocation::World;
            if (data_.exitSceneMusicNum > 0) events_.emplace_back(MusicEvent{ data_.exitSceneMusicNum });
            return true;
        }
    }
    if (data_.sceneX != data_.sceneJumpGuardX || data_.sceneY != data_.sceneJumpGuardY)
        data_.sceneJumpGuardX = data_.sceneJumpGuardY = -1;
    if (data_.sceneJumpGuardX >= 0 || data_.sceneX != scene.JumpX1 || data_.sceneY != scene.JumpY1
        || scene.JumpScene < 0)
        return false;
    if (scene.JumpScene >= view_.state.campaign.sceneAmount) throw std::runtime_error("Invalid jump scene");
    events_.emplace_back(ScreenFadeEvent{ .out = true, .travel = true });
    bool worldEntrance = scene.MainEntranceX1 != 0;
    data_.currentScene = scene.JumpScene;
    const auto& to = view_.state.campaign.scenes[data_.currentScene];
    data_.sceneX = worldEntrance ? to.EntranceX : to.JumpX2;
    data_.sceneY = worldEntrance ? to.EntranceY : to.JumpY2;
    data_.sceneJumpGuardX = data_.sceneX;
    data_.sceneJumpGuardY = data_.sceneY;
    beginEntry();
    return true;
}

ActionResult Exploration::face(int direction)
{
    const auto evaluation = evaluateFacing(view_, direction);
    if (!evaluation.accepted) return evaluation;
    if (view_.state.control.location == GameLocation::World)
        data_.worldFacing = direction;
    else
        data_.sceneFacing = direction;
    return { };
}

StepResult Exploration::step(int direction, StepMode mode)
{
    const auto validation = evaluateStep(view_, direction, mode);
    if (!validation.accepted) return { false, false, false, validation };
    auto facing = face(direction);
    if (!facing.accepted) return { false, false, false, facing };
    StepResult result;
    if (view_.state.control.location == GameLocation::World)
    {
        // Some doors are on walkable ground. Turning towards one must enter
        // from the adjacent tile, just like approaching it in a straight line.
        result.transition = checkEntrance();
        if (!result.transition)
        {
            const int x = data_.worldX + facing::offsets[direction].x, y = data_.worldY + facing::offsets[direction].y;
            const auto tile = evaluateWorldStep(view_, x, y);
            if (tile.passable)
            {
                data_.worldX = x;
                data_.worldY = y;
                data_.inShip = tile.inShip;
                result.moved = true;
                result.transition = checkEntrance();
            }
        }
        if (result.transition)
            result.outcome.status = ActionStatus::Interrupted;
        else if (!result.moved)
            result.outcome.status = ActionStatus::Blocked;
        return result;
    }
    if (++data_.sceneStep >= walk::framesPerFacing) data_.sceneStep = 1;
    int x = data_.sceneX + facing::offsets[direction].x, y = data_.sceneY + facing::offsets[direction].y;
    result.moved = mode == StepMode::Path ? canWalkInScene(view_, data_.sceneX, data_.sceneY, x, y) :
                                            canWalkInScene(view_, x, y);
    if (result.moved)
    {
        data_.sceneX = x;
        data_.sceneY = y;
    }
    data_.cameraX = data_.sceneX;
    data_.cameraY = data_.sceneY;
    if (view_.state.control.currentEvent < 0)
        data_.sceneRolePic = view_.content.walkPicture(data_.sceneFacing, data_.sceneStep);
    const int event = view_.state.campaign.sceneTiles[data_.currentScene][scene::Event][data_.sceneX][data_.sceneY];
    result.event = beginEvent(event, scene::EventStepScript);
    if (!result.event) result.transition = resolveTransition();
    if (result.event || result.transition)
        result.outcome.status = ActionStatus::Interrupted;
    else if (!result.moved)
        result.outcome.status = ActionStatus::Blocked;
    return result;
}

InteractionReport Exploration::interact(int item)
{
    InteractionReport result;
    result.item = item;
    result.outcome = evaluateInteraction(view_, item);
    if (!result.outcome.accepted) return result;
    if (view_.state.control.currentEvent < 0)
        data_.sceneRolePic = view_.content.walkPicture(data_.sceneFacing, data_.sceneStep);
    if (item >= 0) { transfer_.item = UseItemAction{ item }; }
    else
    {
        const int x = data_.sceneX + facing::offsets[data_.sceneFacing].x,
                  y = data_.sceneY + facing::offsets[data_.sceneFacing].y;
        if (scene::valid(x, y))
            result.interacted = beginEvent(
                view_.state.campaign.sceneTiles[data_.currentScene][scene::Event][x][y], scene::EventTalkScript);
    }
    return result;
}

ActionResult evaluateTeleport(const ExplorationView& game, const TeleportAction& action)
{
    auto validation = evaluateExplorationAction(game);
    if (!validation.accepted) return validation;
    if (game.state.control.location != GameLocation::World) return rejectAction("Teleport starts on the world map");
    if (action.scene < -1 || action.scene >= game.state.campaign.sceneAmount)
        return rejectAction("Invalid teleport scene");
    if (action.scene >= 0)
    {
        const auto& scene = game.state.campaign.scenes[action.scene];
        if (!checkCanEnter(game, action.scene)) return rejectAction("Entry denied by the scene gate");
        if (!scene::valid(scene.EntranceX, scene.EntranceY)) return rejectAction("Invalid scene entrance");
        if (!world::validEntrance(scene.MainEntranceX1, scene.MainEntranceY1))
            return rejectAction("Scene has no world entrance");
    }
    else if (!world::valid(action.x, action.y))
        return rejectAction("Teleport coordinates must be 0..479");
    return { };
}

namespace
{
// Several buildings have walkable but isolated patches behind them. With no
// incoming walk to remember, choose the side connected to the largest area.
int returnSide(const ExplorationView& game, int doorX, int doorY)
{
    auto open = [&](int x, int y)
    {
        return worldTilePassable(game, x, y) && game.state.exploration.entrance[x][y] < 0;
    };
    int sides[facing::count], count = 0;
    for (int d = 0; d < facing::count; ++d)
        if (open(doorX + facing::offsets[d].x, doorY + facing::offsets[d].y)) sides[count++] = d;
    if (count <= 1) return count ? sides[0] : -1;

    std::vector<bool> seen(world::cells);
    std::vector<int> area;
    size_t largest = 0;
    int best = -1;
    for (int i = 0; i < count; ++i)
    {
        const int side = sides[i];
        const int start = (doorX + facing::offsets[side].x) * world::side + doorY + facing::offsets[side].y;
        if (seen[start]) continue;
        area.clear();
        area.push_back(start);
        seen[start] = true;
        for (size_t head = 0; head < area.size(); ++head)
        {
            const int v = area[head];
            for (int d = 0; d < facing::count; ++d)
            {
                const int x = v / world::side + facing::offsets[d].x, y = v % world::side + facing::offsets[d].y,
                          next = x * world::side + y;
                if (!open(x, y) || seen[next]) continue;
                seen[next] = true;
                area.push_back(next);
            }
            // Usually the sides meet just outside the building.
            if (i == 0
                && std::all_of(sides + 1, sides + count,
                    [&](int d)
                    {
                        return seen[(doorX + facing::offsets[d].x) * world::side + doorY + facing::offsets[d].y];
                    }))
                return side;
        }
        if (area.size() > largest)
        {
            largest = area.size();
            best = side;
        }
    }
    return best;
}
}

ActionResult Exploration::teleport(const TeleportAction& action)
{
    const auto validation = evaluateTeleport(view_, action);
    if (!validation.accepted) return validation;
    if (action.scene < 0)
    {
        data_.worldX = action.x;
        data_.worldY = action.y;
        return { };
    }
    const auto& scene = view_.state.campaign.scenes[action.scene];
    for (auto [x, y] : { TPosition{ scene.MainEntranceX1, scene.MainEntranceY1 },
             TPosition{ scene.MainEntranceX2, scene.MainEntranceY2 } })
    {
        if (openDoor(view_, x, y) != action.scene) continue;
        const int side = returnSide(view_, x, y);
        if (side < 0) continue;
        data_.worldX = x + facing::offsets[side].x;
        data_.worldY = y + facing::offsets[side].y;
        data_.inShip = evaluateWorldStep(view_, data_.worldX, data_.worldY).inShip;
        data_.worldFacing = facing::opposite(side);
        checkEntrance();
        return { };
    }
    return rejectAction("Scene has no walkable world approach");
}

void Exploration::beginEntry(bool opening)
{
    setScene(data_.currentScene);
    transfer_.location = GameLocation::Scene;
    transfer_.event = -1;
    data_.cameraX = data_.sceneX;
    data_.cameraY = data_.sceneY;
    // These animation record words are script-visible and belong to simulation.
    campaign_.initializeSceneAnimation(data_.currentScene);
    data_.sceneEntry = SceneEntryContinuation{ };
    events_.emplace_back(SceneRefreshEvent{ });
    if (opening)
    {
        data_.sceneX = view_.content.beginSx;
        data_.sceneY = view_.content.beginSy;
        data_.cameraX = data_.sceneX;
        data_.cameraY = data_.sceneY;
        data_.sceneRolePic = 3445;
        transfer_.event = view_.content.beginEvent;
        transfer_.script = ScriptInvocation{ view_.content.beginEvent };
    }
}

bool Exploration::advanceEntry(bool scriptsActive)
{
    if (!data_.sceneEntry || scriptsActive) return false;
    if (data_.sceneEntry->stage == SceneEntryStage::Opening)
    {
        transfer_.event = -1;
        data_.sceneStep = 0;
        data_.sceneRolePic = view_.content.walkPicture(data_.sceneFacing);
        events_.emplace_back(SceneEnteredEvent{ data_.currentScene });
        data_.sceneEntry->stage = SceneEntryStage::StandingEvent;
    }
    else if (data_.sceneEntry->stage == SceneEntryStage::StandingEvent)
    {
        data_.sceneEntry->stage = SceneEntryStage::Complete;
        const auto& campaign = view_.state.campaign;
        const int event = campaign.sceneTiles[data_.currentScene][scene::Event][data_.sceneX][data_.sceneY];
        const int script = unsigned(event) < scene::eventSlots ?
            campaign.sceneEvents[data_.currentScene][event][scene::EventStepScript] :
            -1;
        if (script > 0)
        {
            transfer_.event = event;
            data_.cameraX = data_.sceneX;
            data_.cameraY = data_.sceneY;
            transfer_.script = ScriptInvocation{ script };
        }
    }
    else
    {
        transfer_.event = -1;
        data_.sceneEntry.reset();
        resolveTransition();
    }
    return true;
}

NavigationResult Exploration::navigateScene(int tx, int ty)
{
    const auto availability = evaluateExplorationAction(view_);
    if (!availability.accepted) return { false, { }, { }, { }, availability };
    if (view_.state.control.location != GameLocation::Scene)
        return { false, { }, { }, { }, rejectAction("Scene navigation requires a scene") };
    if (!scene::valid(tx, ty)) return { false, { }, { }, { }, rejectAction("Coordinates must be 0..63") };
    int previous[scene::cells];
    std::fill(std::begin(previous), std::end(previous), -1);
    const int start = scene::index(data_.sceneX, data_.sceneY), goal = scene::index(tx, ty);
    std::queue<int> q;
    q.push(start);
    previous[start] = start;
    while (!q.empty() && previous[goal] < 0)
    {
        int v = q.front();
        q.pop();
        int x = v / scene::side, y = v % scene::side;
        for (int d = 0; d < facing::count; ++d)
        {
            int nx = x + facing::offsets[d].x, ny = y + facing::offsets[d].y;
            if (!scene::valid(nx, ny)) { continue; }
            const int n = scene::index(nx, ny);
            if (previous[n] < 0 && canWalkInScene(view_, x, y, nx, ny))
            {
                previous[n] = v;
                q.push(n);
            }
        }
    }
    if (previous[goal] < 0)
        return { false, { }, { }, { }, rejectAction("Destination unreachable through native path/height rules") };
    for (int v : tracePath(previous, start, goal))
    {
        int nx = v / scene::side, ny = v % scene::side;
        const int direction = facing::toward(nx - data_.sceneX, ny - data_.sceneY);
        auto step = this->step(direction, StepMode::Path);
        if (!step.moved || step.transition || step.event) return { false, { }, { }, "native scene path", step.outcome };
    }
    return { true, { }, { }, "native scene path" };
}

NavigationResult Exploration::navigateWorld(int tx, int ty, int destinationScene)
{
    const auto availability = evaluateExplorationAction(view_);
    if (!availability.accepted) return { false, { }, { }, { }, availability };
    if (view_.state.control.location != GameLocation::World)
        return { false, { }, { }, { }, rejectAction("World navigation requires the world map") };
    if (!world::valid(tx, ty)) return { false, { }, { }, { }, rejectAction("World coordinates must be 0..479") };
    std::vector<int> previous(world::cells, -1);
    std::queue<int> q;
    int start = world::index(data_.worldX, data_.worldY), goal = -1, entryFace = -1;
    previous[start] = start;
    q.push(start);
    while (!q.empty())
    {
        int v = q.front();
        q.pop();
        int x = v / world::side, y = v % world::side;
        if (destinationScene < 0 && x == tx && y == ty)
        {
            goal = v;
            break;
        }
        if (destinationScene >= 0)
        {
            for (int d = 0; d < facing::count; ++d)
            {
                int ex = x + facing::offsets[d].x, ey = y + facing::offsets[d].y;
                if (world::valid(ex, ey) && data_.entrance[ex][ey] == destinationScene)
                {
                    goal = v;
                    entryFace = d;
                    break;
                }
            }
        }
        if (goal >= 0) { break; }
        for (int d = 0; d < facing::count; ++d)
        {
            int nx = x + facing::offsets[d].x, ny = y + facing::offsets[d].y;
            if (!world::valid(nx, ny)) { continue; }
            int n = world::index(nx, ny);
            // A step can enter a scene either before or after moving.
            if (previous[n] >= 0) continue;
            const int door = openDoor(view_, nx, ny);
            if (door >= 0 && door != destinationScene) continue;
            const int other = openDoor(view_, nx + facing::offsets[d].x, ny + facing::offsets[d].y);
            if (other >= 0 && other != destinationScene) continue;
            if (worldTilePassable(view_, nx, ny))
            {
                previous[n] = v;
                q.push(n);
            }
        }
    }
    if (goal < 0) return { false, { }, { }, { }, rejectAction("No reachable world approach") };
    int steps = 0;
    for (int v : tracePath(previous, start, goal))
    {
        const int d = facing::toward(v / world::side - data_.worldX, v % world::side - data_.worldY);
        ++steps;
        auto step = this->step(d);
        if (step.transition)
        {
            return { destinationScene >= 0 && data_.currentScene == destinationScene, data_.currentScene, steps,
                "native world approach", step.outcome };
        }
        if (!step.moved) return { false, { }, steps, "native world approach", step.outcome };
    }
    ActionResult outcome;
    std::optional<int> enteredScene;
    if (entryFace >= 0)
    {
        auto step = this->step(entryFace);
        outcome = step.outcome;
        if (step.transition) enteredScene = data_.currentScene;
        ++steps;
    }
    return { destinationScene >= 0 ?
            transfer_.location.value_or(view_.state.control.location) == GameLocation::Scene
                && data_.currentScene == destinationScene :
            view_.state.control.location == GameLocation::World && data_.worldX == tx && data_.worldY == ty,
        enteredScene, steps, "native world approach", outcome };
}

InteractionReport Exploration::approachEvent(int slot, int item)
{
    const auto availability = evaluateInteraction(view_, item);
    if (!availability.accepted) return { false, slot, item, "approach event", availability };
    if (view_.state.control.location != GameLocation::Scene)
        return { false, slot, item, "approach event", rejectAction("Interaction requires a scene") };
    if (slot < -1 || slot >= scene::eventSlots)
        return { false, slot, item, "approach event", rejectAction("Invalid event slot") };
    if (item >= 0)
    {
        auto eligibility = evaluateItemUse(view_, UseItemAction{ item });
        if (!eligibility.accepted) return { false, slot, item, "approach event", eligibility };
    }
    if (slot < 0) { return interact(item); }
    // Approach the closest reachable adjacent tile, using the actual event map.
    int best = 10000, bx = -1, by = -1, ex = -1, ey = -1;
    // Distances come from a single BFS; no teleporting through blocked objects.
    scene::Grid dist;
    for (auto& row : dist) std::ranges::fill(row, -1);
    std::queue<TPosition> q;
    q.push({ data_.sceneX, data_.sceneY });
    dist[data_.sceneX][data_.sceneY] = 0;
    while (!q.empty())
    {
        auto p = q.front();
        q.pop();
        for (int d = 0; d < facing::count; ++d)
        {
            int x = p.x + facing::offsets[d].x, y = p.y + facing::offsets[d].y;
            if (!scene::valid(x, y)) { continue; }
            if (dist[x][y] < 0 && canWalkInScene(view_, p.x, p.y, x, y))
            {
                dist[x][y] = dist[p.x][p.y] + 1;
                q.push({ x, y });
            }
        }
    }
    for (int x = 0; x < scene::side; ++x)
    {
        for (int y = 0; y < scene::side; ++y)
        {
            if (view_.state.campaign.sceneTiles[data_.currentScene][scene::Event][x][y] == slot)
            {
                for (int d = 0; d < facing::count; ++d)
                {
                    int ax = x + facing::offsets[d].x, ay = y + facing::offsets[d].y;
                    if (!scene::valid(ax, ay)) { continue; }
                    if (dist[ax][ay] >= 0 && dist[ax][ay] < best)
                    {
                        best = dist[ax][ay];
                        bx = ax;
                        by = ay;
                        ex = x;
                        ey = y;
                    }
                }
            }
        }
    }
    if (bx < 0)
        return { false, slot, item, "approach event",
            rejectAction("No reachable adjacent tile through native path/height rules") };
    auto approach = navigateScene(bx, by);
    if (!approach.reached) { return { false, slot, item, "approach event", approach.outcome }; }
    face(ex < data_.sceneX ? 0 : ey > data_.sceneY ? 1 : ey < data_.sceneY ? 2 : 3);
    auto result = interact(item);
    result.interacted_slot = slot;
    result.mode = "approach event";
    return result;
}

NavigationResult Exploration::navigate(int x, int y)
{ return view_.state.control.location == GameLocation::World ? navigateWorld(x, y) : navigateScene(x, y); }

NavigationResult Exploration::travel(int scene)
{
    if (view_.state.control.location != GameLocation::World)
        return { false, { }, { }, { }, rejectAction("Travel starts on world map") };
    if (scene < 0 || scene >= view_.state.campaign.sceneAmount)
        return { false, { }, { }, { }, rejectAction("Invalid scene ID") };
    if (!checkCanEnter(view_, scene)) return { false, { }, { }, { }, rejectAction("Entry denied by the scene gate") };
    if (view_.state.campaign.scenes[scene].MainEntranceX1 <= 0
        && view_.state.campaign.scenes[scene].MainEntranceX2 <= 0)
        return { false, { }, { }, { }, rejectAction("Scene has no world entrance; use its linked scene transition") };
    return navigateWorld(
        view_.state.campaign.scenes[scene].MainEntranceX1, view_.state.campaign.scenes[scene].MainEntranceY1, scene);
}

StepReport Exploration::steps(int direction, int count)
{
    StepReport result{ 0, count };
    if (count < 1 || count > 100)
    {
        result.outcome = rejectAction("Step count must be 1..100");
        return result;
    }
    for (int index = 0; index < count; ++index)
    {
        auto step = this->step(direction);
        result.outcome = step.outcome;
        result.moved += step.moved;
        if (!step.moved || step.event || step.transition) break;
    }
    return result;
}

Exploration::Exploration(
    ExplorationData& data, ExplorationView view, Campaign& campaign, std::vector<PresentationEvent>& events) :
    data_(data), view_(view), campaign_(campaign), events_(events)
{
}

void Exploration::restore(const PackedPosition& p)
{
    resetEntry();
    resetJumpGuard();
    resetStep();
    transfer_ = { };
    data_.inShip = p.inShip;
    setWorldPosition(p.worldX, p.worldY);
    setScenePosition(p.sceneX, p.sceneY);
    data_.worldFacing = PackedPosition::direction(p.worldFacing);
    data_.shipX = p.shipX;
    data_.shipY = p.shipY;
    data_.shipX1 = p.shipX1;
    data_.shipY1 = p.shipY1;
    data_.sceneFacing = p.savedSceneIndex ? PackedPosition::direction(p.shipFace) : 0;
    data_.shipFace = p.savedSceneIndex ? 0 : PackedPosition::direction(p.shipFace);
    setScene(p.savedSceneIndex - 1);
    setCamera(p.sceneX, p.sceneY);
    data_.sceneRolePic = view_.content.walkPicture(data_.sceneFacing);
    rebuildEntrances();
}

void Exploration::setScenePosition(int x, int y)
{
    data_.sceneX = x;
    data_.sceneY = y;
}

void Exploration::setWorldPosition(int x, int y)
{
    data_.worldX = x;
    data_.worldY = y;
}

void Exploration::setCamera(int x, int y)
{
    data_.cameraX = x;
    data_.cameraY = y;
}

void Exploration::setFacing(int facing) { data_.sceneFacing = facing; }

void Exploration::setPicture(int picture) { data_.sceneRolePic = picture; }

void Exploration::setScene(int scene)
{
    data_.currentScene = scene;
    data_.exitSceneMusicNum
        = scene >= 0 && scene < campaign_.view().sceneAmount ? campaign_.view().scenes[scene].ExitMusic : 0;
}

void Exploration::setExitMusic(int music) { data_.exitSceneMusicNum = music; }

void Exploration::resetStep() { data_.sceneStep = 0; }

void Exploration::resetEntry() { data_.sceneEntry.reset(); }

void Exploration::resetJumpGuard() { data_.sceneJumpGuardX = data_.sceneJumpGuardY = -1; }

void Exploration::prepareScript()
{
    data_.sceneStep = 0;
    data_.sceneRolePic = view_.content.walkPicture(data_.sceneFacing);
}

}    // namespace kysppc
