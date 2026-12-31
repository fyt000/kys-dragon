#include "dragon_fixture.h"
#include "kys_queries.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <format>
#include <iostream>
#include <queue>
#include <ranges>
#include <set>

using namespace kysppc;
using namespace dragon_test;

namespace
{

void press(Game& game, int direction)
{ complete(game, game.submitAndDrain(StepAction{ direction, StepMode::Keyboard })); }

// Keep regular world terrain, the actual entrance, exit and jump records and
// NPC collisions. Isolate movement from one-time quests and required fights.
void prepare(CampaignData& data)
{
    for (int i = 0; i < data.sceneAmount; ++i)
    {
        data.scenes[i].EnCondition = SceneAccess::Open;
        for (auto& event : data.sceneEvents[i]) event[scene::EventStepScript] = 0;
    }
    // Keep the real reset script on the exit of Black Dragon Marsh.
    data.sceneEvents[21][0][scene::EventStepScript] = 440;
}

// Search with keyboard collision rules, then actually walk each step. A
// destination can be reachable on paper and still fail to trigger travel.
bool walkTo(Game& game, int x, int y)
{
    if (!scene::valid(x, y)) return false;
    const auto& pos = game.state().exploration;
    const int start = scene::index(pos.sceneX, pos.sceneY), target = scene::index(x, y);
    const auto& map = game.state().campaign.scenes[pos.currentScene];
    std::array<int, scene::cells> incoming;
    incoming.fill(-1);
    incoming[start] = facing::count;
    std::queue<int> queue;
    queue.push(start);
    while (!queue.empty() && incoming[target] < 0)
    {
        const int here = queue.front();
        queue.pop();
        for (int d = 0; d < facing::count; ++d)
        {
            const auto [dx, dy] = facing::offsets[d];
            const int nx = here / scene::side + dx, ny = here % scene::side + dy, next = scene::index(nx, ny);
            if (!canWalkInScene(game.view(), nx, ny) || incoming[next] >= 0) continue;
            if (next != target && map.JumpScene >= 0 && nx == map.JumpX1 && ny == map.JumpY1) continue;
            bool exits = false;
            for (int i = 0; i < 3; ++i)
                if (map.ExitX[i] == nx && map.ExitY[i] == ny) exits = true;
            if (exits && next != target) continue;
            incoming[next] = d;
            queue.push(next);
        }
    }
    if (incoming[target] < 0) return false;
    std::vector<int> route;
    for (int p = target; p != start;)
    {
        const int d = incoming[p];
        route.push_back(d);
        p -= facing::offsets[d].x * scene::side + facing::offsets[d].y;
    }
    for (int d : std::views::reverse(route)) press(game, d);
    return true;
}

void leave(Game& game, int scene)
{
    const auto& map = game.state().campaign.scenes[scene];
    for (int i = 0; i < 3; ++i)
        if (walkTo(game, map.ExitX[i], map.ExitY[i])) break;
    UNSCOPED_INFO(std::format("scene {} stayed open at exit", scene));
    REQUIRE(game.state().control.location == GameLocation::World);
}

void expectScene(const Game& game, int scene)
{
    const auto& pos = game.state().exploration;
    UNSCOPED_INFO(std::format(
        "expected scene {}, got location {}, scene {}", scene, int(game.state().control.location), pos.currentScene));
    REQUIRE((game.state().control.location == GameLocation::Scene && pos.currentScene == scene));
}

void gates(Game& game, const Scratch& temp, CampaignData& data)
{
    const auto& pos = game.state().exploration;
    // Prepare Hu Fei's conversation after K15. K16 chooses one of three
    // treasure caves according to silver. Keep its actual unlock and rewards.
    data.scenes[24].EnCondition = SceneAccess::Open;
    data.sceneEvents[24][12][scene::EventBlocking] = 1;
    data.sceneEvents[24][12][scene::EventTalkScript] = 16;
    data.roles[0].Speed = 70;
    for (auto& item : data.inventory)
        if (item.Number == game.view().content.moneyId) item.Amount = 4999;
    loadWorld(temp, game, data);
    UNSCOPED_INFO("unused entrances are absent");
    REQUIRE((!checkCanEnter(game.view(), data.sceneAmount) && game.view().state.exploration.entrance[0][0] == -1));
    complete(game, game.submitAndDrain(TeleportAction{ 15, 17 }));
    UNSCOPED_INFO("steering pauses at map borders");
    REQUIRE((!canSteerOnWorld(game.view(), 0, 17) && !canSteerOnWorld(game.view(), 15, 479)));
    UNSCOPED_INFO("steering pauses at the locked Snow Mountain gate");
    REQUIRE(!canSteerOnWorld(game.view(), 14, 17));
    press(game, 0);
    UNSCOPED_INFO("Snow Mountain requires speed above 70");
    REQUIRE((game.state().control.location == GameLocation::World && pos.worldX == 15));
    data.teamList[1] = 2;
    data.roles[2].Speed = 71;
    data.sceneEvents[2][1][scene::EventStepScript] = 0;    // Skip K41's story battle on arrival.
    loadWorld(temp, game, data);
    UNSCOPED_INFO("steering can enter the unlocked gate");
    REQUIRE(canSteerOnWorld(game.view(), 14, 17));
    press(game, 0);
    expectScene(game, 2);
    leave(game, 2);

    complete(game, game.submitAndDrain(TeleportAction{ 33, 46 }));
    UNSCOPED_INFO("a locked cave on open ground still allows movement");
    REQUIRE(canSteerOnWorld(game.view(), 34, 45));
    press(game, 3);
    press(game, 2);
    UNSCOPED_INFO("locked cave must remain ordinary walkable terrain");
    REQUIRE((game.state().control.location == GameLocation::World && pos.worldX == 34 && pos.worldY == 45));
    complete(game, game.submitAndDrain(TeleportAction{ 187, 223 }));
    press(game, 2);
    expectScene(game, 24);
    interact(game, 12);
    UNSCOPED_INFO("K16 unlocks only the low-silver cave");
    REQUIRE((checkCanEnter(game.view(), 85) && !checkCanEnter(game.view(), 84) && !checkCanEnter(game.view(), 5)));
    leave(game, 24);
    complete(game, game.submitAndDrain(TeleportAction{ 33, 46 }));
    press(game, 3);
    UNSCOPED_INFO("side approach");
    REQUIRE((game.state().control.location == GameLocation::World && pos.worldX == 34 && pos.worldY == 46));
    press(game, 2);
    expectScene(game, 85);
    leave(game, 85);
    UNSCOPED_INFO("cave exit returns to adjacent ground");
    REQUIRE((pos.worldX == 34 && pos.worldY == 46));
    press(game, 2);
    expectScene(game, 85);
    leave(game, 85);
    complete(game, game.submitAndDrain(TeleportAction{ 34, 43 }));
    press(game, 1);
    expectScene(game, 85);
    leave(game, 85);
    UNSCOPED_INFO("straight approach still enters on arrival");
    REQUIRE((pos.worldX == 34 && pos.worldY == 44));
}

void linkedScenes(Game& game, const Scratch& temp, CampaignData& data)
{
    // Open story barriers as K257, K783, K788, K790, K792, K802 and K353
    // would. Exercise the actual door interactions and both directions on foot.
    data.sceneTiles[11][scene::Building][47][29] = 0;
    for (auto [x, y] : { std::pair{ 47, 30 }, { 42, 37 }, { 34, 21 }, { 34, 37 }, { 30, 29 } })
        data.sceneTiles[55][scene::Building][x][y] = 0;
    data.sceneTiles[95][scene::Ground][48][12] = 986;
    data.sceneEvents[95][10][scene::EventTalkScript] = 343;
    loadWorld(temp, game, data);
    const auto& pos = game.state().exploration;
    int links = 0;
    for (int scene = 0; scene < data.sceneAmount; ++scene)
    {
        const auto& from = data.scenes[scene];
        if (from.MainEntranceX1 <= 0 || from.JumpScene < 0) continue;
        ++links;
        const int x = from.MainEntranceX1, y = from.MainEntranceY1;
        int d = 0;
        while (d < facing::count && !worldTilePassable(game.view(), x - facing::offsets[d].x, y - facing::offsets[d].y))
            ++d;
        UNSCOPED_INFO("no approach");
        REQUIRE(d < facing::count);
        complete(game, game.submitAndDrain(TeleportAction{ x - facing::offsets[d].x, y - facing::offsets[d].y }));
        press(game, d);
        expectScene(game, scene);
        if (scene == 11) interact(game, 105);                                // K265
        if (scene == 15 || scene == 86 || scene == 87) interact(game, 1);    // K54
        if (scene == 55) interact(game, 19);                                 // K800
        if (scene == 95) interact(game, 10);                                 // K343
        UNSCOPED_INFO("blocked link from " + std::to_string(scene));
        REQUIRE(walkTo(game, from.JumpX1, from.JumpY1));
        expectScene(game, from.JumpScene);
        const auto& to = data.scenes[from.JumpScene];
        UNSCOPED_INFO("linked arrival");
        REQUIRE((pos.sceneX == to.EntranceX && pos.sceneY == to.EntranceY));
        if (scene == 11)
        {
            // The passage under Bright Peak is one way. K266 enables K267.
            interact(game, 0);
            interact(game, 3);
            leave(game, 13);
            UNSCOPED_INFO("next Bright Peak arrival must start K268");
            REQUIRE(game.state().campaign.sceneEvents[11][0][scene::EventStepScript] == 268);
        }
        else
        {
            UNSCOPED_INFO("blocked return to " + std::to_string(scene));
            REQUIRE(walkTo(game, to.JumpX1, to.JumpY1));
            expectScene(game, scene);
            UNSCOPED_INFO("linked return");
            REQUIRE((pos.sceneX == from.JumpX2 && pos.sceneY == from.JumpY2));
            leave(game, scene);
        }
        UNSCOPED_INFO("linked world return");
        REQUIRE((pos.worldX == x - facing::offsets[d].x && pos.worldY == y - facing::offsets[d].y));
    }
    UNSCOPED_INFO("all Dragon scene links");
    REQUIRE(links == 9);
}

void doors(Game& game, const fs::path& dir)
{
    const auto& pos = game.state().exploration;
    const auto& state = game.state().campaign;
    int gates = 0, approaches = 0, exits = 0, reachable = 0;
    auto walkBack = [&]
    {
        const auto road = game.navigate(235, 358);    // Dragon's initial world coordinates at 小村.
        complete(game, road.outcome);
        UNSCOPED_INFO("cannot walk back to the village");
        REQUIRE((road.reached && game.state().control.location == GameLocation::World));
    };
    walkBack();
    std::set<int> visited;
    for (int x = 1; x < 479; ++x)
        for (int y = 1; y < 479; ++y)
        {
            const int scene = game.view().state.exploration.entrance[x][y];
            if (scene < 0) continue;
            ++gates;
            const int before = approaches;
            for (int d = 0; d < facing::count; ++d)
            {
                const int ax = x - facing::offsets[d].x, ay = y - facing::offsets[d].y;
                if (!worldTilePassable(game.view(), ax, ay)) continue;
                // The world path uses ordinary keyboard steps. Some approach
                // tiles automatically enter the scene on arrival, so walk
                // from one tile further out if we cannot stop beside a door.
                if (!game.navigate(ax, ay).reached)
                {
                    UNSCOPED_INFO("path entered an unrelated door");
                    REQUIRE(game.state().control.location == GameLocation::World);
                    if (!game.navigate(ax - facing::offsets[d].x, ay - facing::offsets[d].y).reached)
                    {
                        UNSCOPED_INFO(std::format("isolated approach to scene {} at ({},{})", scene, ax, ay));
                        REQUIRE(((scene == 84 && ax == 16 && ay == 25) || (scene == 98 && ax == 174 && ay == 389)
                            || (scene == 102 && ax == 432 && ay == 142) || (scene == 104 && ax != 31)));
                        continue;
                    }
                }
                ++approaches;
                press(game, d);
                expectScene(game, scene);
                const auto& map = state.scenes[scene];
                const bool firstVisit = visited.insert(scene).second;
                UNSCOPED_INFO("incorrect arrival in scene " + std::to_string(scene));
                REQUIRE((pos.sceneX == map.EntranceX && pos.sceneY == map.EntranceY));
                if (scene == 104)    // The final island intentionally has no return to the world.
                {
                    UNSCOPED_INFO("reset after island");
                    REQUIRE(game.loadSlot(dir, 1).accepted);
                    walkBack();
                    continue;
                }
                std::set<std::pair<int, int>> tested;
                for (int i = 0; i < 3; ++i)
                {
                    const int ex = map.ExitX[i], ey = map.ExitY[i];
                    if (ex < 0 || ey < 0 || !tested.emplace(ex, ey).second) continue;
                    if (!walkTo(game, ex, ey))
                    {
                        // Three redundant exits sit behind a working exit.
                        // The second Shaoshi exit is in a wall.
                        UNSCOPED_INFO(std::format("unexpected unreachable exit in scene {} at ({},{})", scene, ex, ey));
                        REQUIRE(((scene == 56 && (ex == 26 || ex == 27) && ey == 47)
                            || (scene == 75 && ex == 56 && ey == 29) || (scene == 93 && ex == 36 && ey == 55)));
                        continue;
                    }
                    if (firstVisit) ++exits;
                    UNSCOPED_INFO(std::format("incorrect return from scene {} exit ({},{})", scene, ex, ey));
                    REQUIRE((game.state().control.location == GameLocation::World && pos.worldX == ax
                        && pos.worldY == ay && pos.worldFacing == 3 - d));
                    press(game, d);
                    expectScene(game, scene);
                }
                leave(game, scene);
                walkBack();
            }
            if (approaches > before)
                ++reachable;
            else
            {
                UNSCOPED_INFO("unexpected inaccessible world door");
                REQUIRE((scene == 17 && x == 341 && y == 120));
            }
        }
    std::cout << visited.size() << " scenes, " << reachable << "/" << gates << " accessible world entrances, "
              << approaches << " walkable approaches, " << exits << " directly reachable exits\n";
    UNSCOPED_INFO("Dragon world entrance coverage");
    REQUIRE((visited.size() == 97 && gates == 116 && reachable == 115 && approaches == 136 && exits == 175));
}

void teleportReturns(Game& game)
{
    const auto& pos = game.state().exploration;
    int checked = 0;
    for (int scene = 0; scene < game.state().campaign.sceneAmount; ++scene)
    {
        const auto& door = game.state().campaign.scenes[scene];
        if (door.MainEntranceX1 <= 0 || scene == 104) continue;
        complete(game, game.beginAction(TeleportAction{ .scene = scene }));
        expectScene(game, scene);
        leave(game, scene);
        UNSCOPED_INFO(std::format("scene {} returned to blocked tile ({},{})", scene, pos.worldX, pos.worldY));
        REQUIRE(worldTilePassable(game.view(), pos.worldX, pos.worldY));
        const int facing = pos.worldFacing;
        UNSCOPED_INFO("face away from entrance on returning to world");
        REQUIRE((pos.worldX == door.MainEntranceX1 + facing::offsets[facing].x
            && pos.worldY == door.MainEntranceY1 + facing::offsets[facing].y));
        const auto route = game.navigate(236, 356);    // Road outside the village
        complete(game, route.outcome);
        UNSCOPED_INFO("trapped after leaving scene " + std::to_string(scene));
        REQUIRE(route.reached);
        ++checked;
    }
    UNSCOPED_INFO("all returning world scenes must be reachable by teleport");
    REQUIRE(checked == 96);
}
}

struct TravelFixture
{
    Scratch temp;
    Game game{ requireGame(gameDirectory()) };
    std::unique_ptr<CampaignData> data;

    TravelFixture()
    {
        start(game);
        data = std::make_unique<CampaignData>(game.state().campaign);
    }

    void openWorld()
    {
        prepare(*data);
        loadWorld(temp, game, *data);
    }
};

TEST_CASE_METHOD(TravelFixture, "Gates check party speed and treasure unlocks", "[integration][travel]")
{ gates(game, temp, *data); }

TEST_CASE_METHOD(TravelFixture, "World doors work on foot and after loading a save", "[integration][travel]")
{
    openWorld();
    doors(game, temp.dir);
}

TEST_CASE_METHOD(TravelFixture, "Teleporting preserves the return path", "[integration][travel]")
{
    openWorld();
    teleportReturns(game);
}

TEST_CASE_METHOD(TravelFixture, "Linked scenes can be crossed in both directions", "[integration][travel]")
{
    openWorld();
    linkedScenes(game, temp, *data);
}
