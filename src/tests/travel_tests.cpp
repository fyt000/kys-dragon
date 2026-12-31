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
constexpr int dx[]{ -1, 0, 0, 1 }, dy[]{ 0, 1, -1, 0 };

void press(Game& game, int direction)
{ complete(game, game.submitAndDrain(StepAction{ direction, StepMode::Keyboard })); }

// Keep regular world terrain, the actual entrance, exit and jump records and
// NPC collisions. Isolate movement from one-time quests and required fights.
void prepare(CampaignData& data)
{
    for (int i = 0; i < data.sceneAmount; ++i)
    {
        data.scenes[i].EnCondition = 0;
        for (auto& event : data.sceneEvents[i]) event[4] = 0;
    }
    // Keep the real reset script on the exit of Black Dragon Marsh.
    data.sceneEvents[21][0][4] = 440;
}

// Search with keyboard collision rules, then actually walk each step. A
// destination can be reachable on paper and still fail to trigger travel.
bool walkTo(Game& game, int x, int y)
{
    if (x < 0 || y < 0 || x >= 64 || y >= 64) return false;
    const auto& pos = game.state().exploration;
    const int start = pos.sceneX * 64 + pos.sceneY, target = x * 64 + y;
    const auto& map = game.state().campaign.scenes[pos.currentScene];
    std::array<int, 4096> incoming;
    incoming.fill(-1);
    incoming[start] = 4;
    std::queue<int> queue;
    queue.push(start);
    while (!queue.empty() && incoming[target] < 0)
    {
        const int here = queue.front();
        queue.pop();
        for (int d = 0; d < 4; ++d)
        {
            const int nx = here / 64 + dx[d], ny = here % 64 + dy[d], next = nx * 64 + ny;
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
        p -= dx[d] * 64 + dy[d];
    }
    for (int d : std::views::reverse(route)) press(game, d);
    return true;
}

void leave(Game& game, int scene)
{
    const auto& map = game.state().campaign.scenes[scene];
    for (int i = 0; i < 3; ++i)
        if (walkTo(game, map.ExitX[i], map.ExitY[i])) break;
    check(game.state().control.location == 0, std::format("scene {} stayed open at exit", scene));
}

void expectScene(const Game& game, int scene)
{
    const auto& pos = game.state().exploration;
    check(game.state().control.location == 1 && pos.currentScene == scene,
        std::format(
            "expected scene {}, got location {}, scene {}", scene, game.state().control.location, pos.currentScene));
}

void gates(Game& game, const Scratch& temp, CampaignData& data)
{
    const auto& pos = game.state().exploration;
    // Prepare Hu Fei's conversation after K15. K16 chooses one of three
    // treasure caves according to silver. Keep its actual unlock and rewards.
    data.scenes[24].EnCondition = 0;
    data.sceneEvents[24][12][0] = 1;
    data.sceneEvents[24][12][2] = 16;
    data.roles[0].Speed = 70;
    for (auto& item : data.inventory)
        if (item.Number == game.view().content.moneyId) item.Amount = 4999;
    temp.loadWorld(game, data);
    check(!checkCanEnter(game.view(), data.sceneAmount) && game.view().derived.entrance[0][0] == -1,
        "unused entrances are absent");
    complete(game, game.submitAndDrain(TeleportAction{ 15, 17 }));
    check(!canSteerOnWorld(game.view(), 0, 17) && !canSteerOnWorld(game.view(), 15, 479),
        "steering pauses at map borders");
    check(!canSteerOnWorld(game.view(), 14, 17), "steering pauses at the locked Snow Mountain gate");
    press(game, 0);
    check(game.state().control.location == 0 && pos.worldX == 15, "Snow Mountain requires speed above 70");
    data.teamList[1] = 2;
    data.roles[2].Speed = 71;
    data.sceneEvents[2][1][4] = 0;    // Skip K41's story battle on arrival.
    temp.loadWorld(game, data);
    check(canSteerOnWorld(game.view(), 14, 17), "steering can enter the unlocked gate");
    press(game, 0);
    expectScene(game, 2);
    leave(game, 2);

    complete(game, game.submitAndDrain(TeleportAction{ 33, 46 }));
    check(canSteerOnWorld(game.view(), 34, 45), "a locked cave on open ground still allows movement");
    press(game, 3);
    press(game, 2);
    check(game.state().control.location == 0 && pos.worldX == 34 && pos.worldY == 45,
        "locked cave must remain ordinary walkable terrain");
    complete(game, game.submitAndDrain(TeleportAction{ 187, 223 }));
    press(game, 2);
    expectScene(game, 24);
    interact(game, 12);
    check(checkCanEnter(game.view(), 85) && !checkCanEnter(game.view(), 84) && !checkCanEnter(game.view(), 5),
        "K16 unlocks only the low-silver cave");
    leave(game, 24);
    complete(game, game.submitAndDrain(TeleportAction{ 33, 46 }));
    press(game, 3);
    check(game.state().control.location == 0 && pos.worldX == 34 && pos.worldY == 46, "side approach");
    press(game, 2);
    expectScene(game, 85);
    leave(game, 85);
    check(pos.worldX == 34 && pos.worldY == 46, "cave exit returns to adjacent ground");
    press(game, 2);
    expectScene(game, 85);
    leave(game, 85);
    complete(game, game.submitAndDrain(TeleportAction{ 34, 43 }));
    press(game, 1);
    expectScene(game, 85);
    leave(game, 85);
    check(pos.worldX == 34 && pos.worldY == 44, "straight approach still enters on arrival");
}

void linkedScenes(Game& game, const Scratch& temp, CampaignData& data)
{
    // Open story barriers as K257, K783, K788, K790, K792, K802 and K353
    // would. Exercise the actual door interactions and both directions on foot.
    data.sceneTiles[11][1][47][29] = 0;
    for (auto [x, y] : { std::pair{ 47, 30 }, { 42, 37 }, { 34, 21 }, { 34, 37 }, { 30, 29 } })
        data.sceneTiles[55][1][x][y] = 0;
    data.sceneTiles[95][0][48][12] = 986;
    data.sceneEvents[95][10][2] = 343;
    temp.loadWorld(game, data);
    const auto& pos = game.state().exploration;
    int links = 0;
    for (int scene = 0; scene < data.sceneAmount; ++scene)
    {
        const auto& from = data.scenes[scene];
        if (from.MainEntranceX1 <= 0 || from.JumpScene < 0) continue;
        ++links;
        const int x = from.MainEntranceX1, y = from.MainEntranceY1;
        int d = 0;
        while (d < 4 && !worldTilePassable(game.view(), x - dx[d], y - dy[d])) ++d;
        check(d < 4, "no approach");
        complete(game, game.submitAndDrain(TeleportAction{ x - dx[d], y - dy[d] }));
        press(game, d);
        expectScene(game, scene);
        if (scene == 11) interact(game, 105);                                // K265
        if (scene == 15 || scene == 86 || scene == 87) interact(game, 1);    // K54
        if (scene == 55) interact(game, 19);                                 // K800
        if (scene == 95) interact(game, 10);                                 // K343
        check(walkTo(game, from.JumpX1, from.JumpY1), "blocked link from " + std::to_string(scene));
        expectScene(game, from.JumpScene);
        const auto& to = data.scenes[from.JumpScene];
        check(pos.sceneX == to.EntranceX && pos.sceneY == to.EntranceY, "linked arrival");
        if (scene == 11)
        {
            // The passage under Bright Peak is one way. K266 enables K267.
            interact(game, 0);
            interact(game, 3);
            leave(game, 13);
            check(game.state().campaign.sceneEvents[11][0][4] == 268, "next Bright Peak arrival must start K268");
        }
        else
        {
            check(walkTo(game, to.JumpX1, to.JumpY1), "blocked return to " + std::to_string(scene));
            expectScene(game, scene);
            check(pos.sceneX == from.JumpX2 && pos.sceneY == from.JumpY2, "linked return");
            leave(game, scene);
        }
        check(pos.worldX == x - dx[d] && pos.worldY == y - dy[d], "linked world return");
    }
    check(links == 9, "all Dragon scene links");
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
        check(road.reached && game.state().control.location == 0, "cannot walk back to the village");
    };
    walkBack();
    std::set<int> visited;
    for (int x = 1; x < 479; ++x)
        for (int y = 1; y < 479; ++y)
        {
            const int scene = game.view().derived.entrance[x][y];
            if (scene < 0) continue;
            ++gates;
            const int before = approaches;
            for (int d = 0; d < 4; ++d)
            {
                const int ax = x - dx[d], ay = y - dy[d];
                if (!worldTilePassable(game.view(), ax, ay)) continue;
                // The world path uses ordinary keyboard steps. Some approach
                // tiles automatically enter the scene on arrival, so walk
                // from one tile further out if we cannot stop beside a door.
                if (!game.navigate(ax, ay).reached)
                {
                    check(game.state().control.location == 0, "path entered an unrelated door");
                    if (!game.navigate(ax - dx[d], ay - dy[d]).reached)
                    {
                        check((scene == 84 && ax == 16 && ay == 25) || (scene == 98 && ax == 174 && ay == 389)
                                || (scene == 102 && ax == 432 && ay == 142) || (scene == 104 && ax != 31),
                            std::format("isolated approach to scene {} at ({},{})", scene, ax, ay));
                        continue;
                    }
                }
                ++approaches;
                press(game, d);
                expectScene(game, scene);
                const auto& map = state.scenes[scene];
                const bool firstVisit = visited.insert(scene).second;
                check(pos.sceneX == map.EntranceX && pos.sceneY == map.EntranceY,
                    "incorrect arrival in scene " + std::to_string(scene));
                if (scene == 104)    // The final island intentionally has no return to the world.
                {
                    check(game.loadSlot(dir, 1).accepted, "reset after island");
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
                        check((scene == 56 && (ex == 26 || ex == 27) && ey == 47)
                                || (scene == 75 && ex == 56 && ey == 29) || (scene == 93 && ex == 36 && ey == 55),
                            std::format("unexpected unreachable exit in scene {} at ({},{})", scene, ex, ey));
                        continue;
                    }
                    if (firstVisit) ++exits;
                    check(game.state().control.location == 0 && pos.worldX == ax && pos.worldY == ay
                            && pos.worldFacing == 3 - d,
                        std::format("incorrect return from scene {} exit ({},{})", scene, ex, ey));
                    press(game, d);
                    expectScene(game, scene);
                }
                leave(game, scene);
                walkBack();
            }
            if (approaches > before)
                ++reachable;
            else
                check(scene == 17 && x == 341 && y == 120, "unexpected inaccessible world door");
        }
    std::cout << visited.size() << " scenes, " << reachable << "/" << gates << " accessible world entrances, "
              << approaches << " walkable approaches, " << exits << " directly reachable exits\n";
    check(visited.size() == 97 && gates == 116 && reachable == 115 && approaches == 136 && exits == 175,
        "Dragon world entrance coverage");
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
        check(worldTilePassable(game.view(), pos.worldX, pos.worldY),
            std::format("scene {} returned to blocked tile ({},{})", scene, pos.worldX, pos.worldY));
        const int facing = pos.worldFacing;
        check(pos.worldX == door.MainEntranceX1 + dx[facing] && pos.worldY == door.MainEntranceY1 + dy[facing],
            "face away from entrance on returning to world");
        const auto route = game.navigate(236, 356);    // Road outside the village
        complete(game, route.outcome);
        check(route.reached, "trapped after leaving scene " + std::to_string(scene));
        ++checked;
    }
    check(checked == 96, "all returning world scenes must be reachable by teleport");
}
}

int main(int argc, char** argv)
try
{
    check(argc == 2, "Usage: kys_travel_tests GAME");
    const char* root = std::getenv("KYS_GAME");
    if (!root || !*root) root = argv[1];
    if (!fs::exists(fs::path(root) / "kysmod.ini")) return 77;
    Scratch temp;
    Game game(root);
    start(game);
    auto data = std::make_unique<CampaignData>(game.state().campaign);
    gates(game, temp, *data);
    prepare(*data);
    temp.loadWorld(game, *data);
    doors(game, temp.dir);
    teleportReturns(game);
    linkedScenes(game, temp, *data);    // K266 installs a mandatory fight on the next visit.
    return 0;
} catch (const std::exception& error)
{
    std::cerr << error.what() << '\n';
    return 1;
}
