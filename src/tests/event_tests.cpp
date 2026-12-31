#include "dragon_fixture.h"
#include "kys_campaign.h"
#include "kys_queries.h"
#include "kys_random.h"

#include <algorithm>
#include <cstdlib>
#include <format>
#include <fstream>
#include <iostream>
#include <map>
#include <set>

using namespace kysppc;
using namespace dragon_test;

namespace
{
struct TestInputs : GameplayInputs
{
    uint32_t seed() override { return 9173; }
};

void answer(Game& game, int index)
{
    const auto decision = game.pendingDecision();
    check(std::holds_alternative<ScriptChoiceDecision>(decision), "expected a dialogue choice");
    complete(game, game.beginAction(AnswerScriptChoice{ std::get<ScriptChoiceDecision>(decision).id, index }));
}

void enter(Game& game, int scene)
{
    complete(game, game.beginAction(TeleportAction{ .scene = scene }));
    check(game.state().exploration.currentScene == scene, "arrive in scene " + std::to_string(scene));
}

void exitScene(Game& game)
{
    const auto& map = game.state().campaign.scenes[game.state().exploration.currentScene];
    complete(game, game.navigate(map.ExitX[0], map.ExitY[0]).outcome);
    check(game.state().control.location == 0, "exit scene " + std::to_string(map.ListNum));
}

void walkIn(Game& game, int scene)
{
    const auto trip = game.travel(scene);
    check(trip.reached && trip.entered_scene == scene, "cannot walk to scene " + std::to_string(scene));
    complete(game, trip.outcome);
    check(game.state().exploration.currentScene == scene, "wrong door entering scene " + std::to_string(scene));
}

void packedFacing(Game& game, const Scratch& temp)
{
    for (bool indoors : { false, true })
    {
        for (int16_t direction = 0; direction < 4; ++direction)
        {
            const auto view = game.view();
            auto control = view.state.control;
            control.location = indoors ? 1 : 0;
            auto map = std::make_unique<ExplorationData>(view.state.exploration);
            map->currentScene = 70;
            map->worldFacing = 3 - direction;
            map->sceneFacing = indoors ? direction : 3 - direction;
            map->shipFace = indoors ? 3 - direction : direction;
            writePackedCampaign(
                { { control, view.state.campaign, view.state.scripts, *map, view.state.battle, view.state.random },
                    view.campaign, view.content, view.derived },
                temp.dir, 1);
            complete(game, game.loadSlot(temp.dir, 1));
            const auto& e = game.state().exploration;
            check(e.worldFacing == 3 - direction && (indoors ? e.sceneFacing : e.shipFace) == direction,
                "packed direction round trip");
            if (indoors)
                check(e.sceneRolePic == game.view().content.beginWalkPic + 7 * direction, "loaded standing sprite");
        }
        for (int16_t invalid : { -1, 4, 32767 })
        {
            std::fstream file(temp.dir / "r1.grp", std::ios::binary | std::ios::in | std::ios::out);
            for (auto offset : { offsetof(PackedPosition, worldFacing), offsetof(PackedPosition, shipFace) })
                file.seekp(offset).write(reinterpret_cast<const char*>(&invalid), sizeof(invalid));
            file.close();
            check(bool(file), "write invalid facing fixture");
            complete(game, game.loadSlot(temp.dir, 1));
            const auto& e = game.state().exploration;
            check(!e.worldFacing && !e.sceneFacing && !e.shipFace, "invalid directions default to zero");
        }
    }
}

void checkPositions(const BattleData& battle)
{
    for (int i = 0; i < battle.battleRoleCount; ++i)
    {
        const auto& a = battle.battleRoles[i];
        if (a.Dead) continue;
        const int occupant = battle.battleField[2][a.X][a.Y];
        if (occupant != i)
            throw std::runtime_error(
                std::format("battle {} round {} role {} at ({},{}) covered by role {}", battle.currentBattle,
                    battle.battleRound, a.rnum, a.X, a.Y, occupant < 0 ? -1 : battle.battleRoles[occupant].rnum));
    }
}

void formations(Game& game, const Scratch& temp, CampaignData& data)
{
    // K200 only starts battle 132 with Tian Boguang already in the party.
    constexpr int party[]{ 0, 29, 38, 82, 84, 90 };
    std::ranges::copy(party, data.teamList);
    temp.loadWorld(game, data);
    const auto& battles = game.view().content.battles;
    std::map<int, int> corrected;
    for (int n = 0; n < int(battles.size()); ++n)
    {
        complete(game, game.loadSlot(temp.dir, 1));
        const auto start = game.beginAction(BeginBattleAction{ n });
        check(start.accepted, std::format("battle {} failed to start: {}", n, start.reason));
        game.advanceAutomatic({ 1 });
        if (auto roster = game.battleRoster())
            check(game.beginAction(AnswerBattleRoster{ roster->id, 63 }).accepted, "select full party");
        const auto& b = game.state().battle;
        std::vector<BattlePosition> requested;
        for (int i = 0; i < b.battleRoleCount; ++i) requested.push_back({ b.battleRoles[i].X, b.battleRoles[i].Y });
        game.advanceAutomatic({ 1 });    // Enter before any actor takes a turn.
        check(b.battleControl && b.battleRoleCount == int(requested.size()), "all actors entered battle");
        checkPositions(b);
        for (int i = 0; i < b.battleRoleCount; ++i)
        {
            const auto& a = b.battleRoles[i];
            check(battleTerrainPassable(game.state(), a.X, a.Y),
                std::format("battle {} role {} stands on terrain {} at ({},{})", n, a.rnum, b.battleField[1][a.X][a.Y],
                    a.X, a.Y));
            if (a.X == requested[i].x && a.Y == requested[i].y) continue;
            const auto [x, y] = requested[i];
            check(std::abs(a.X - x) + std::abs(a.Y - y) == 1, "more than one step away from start");
            check((n == 93 && a.rnum == 288 && a.X == 33 && a.Y == 13)
                    || (n == 157 && a.rnum == 91 && a.X == 16 && a.Y == 17)
                    || (n >= 128 && n <= 131 && b.battleField[1][x][y] == 2308),
                "unexpected starting position change");
            ++corrected[n];
        }
    }
    check(battles.size() == 227
            && corrected == std::map<int, int>{ { 93, 1 }, { 128, 1 }, { 129, 2 }, { 130, 2 }, { 131, 3 }, { 157, 1 } },
        "Dragon battle formation coverage");
    std::cout << battles.size() << " formations checked, two duplicate starts and eight blocked starts separated\n";
}

enum class BattleResult
{
    Win = 1,
    Loss = 2
};

// Replay actual combat. Check occupancy after movement, reordering and deaths,
// including enemy turns between decisions. A zero mask denotes a fixed roster.
void fight(Game& game, int number, int mask, BattleResult expected = BattleResult::Win)
{
    const auto roster = game.battleRoster();
    const auto& b = game.state().battle;
    check(b.battleOperation && b.currentBattle == number && roster.has_value() == (mask != 0),
        "expected battle " + std::to_string(number));
    if (roster)
    {
        const auto result = game.beginAction(AnswerBattleRoster{ roster->id, mask });
        check(result.accepted, result.reason);
    }
    for (int n = 0; n < 100000; ++n)
    {
        const auto tick = game.advanceAutomatic({ 1 });
        if (b.battleControl && b.battleControl->stage != BattleControlStage::Cycle) checkPositions(b);
        if (!b.battleOperation)
        {
            check(b.battleResult == int(expected),
                std::format("battle {} returned {}, expected {}", number, b.battleResult, int(expected)));
            complete(game, { });
            return;
        }
        if (tick.state == WorkState::NeedsInput)
        {
            const auto choice = std::get<BattleCommandDecision>(game.pendingDecision());
            const auto result = game.beginAction(SubmitBattleAction{ choice.id, { BattleAction::AiTurn } });
            check(result.accepted, result.reason);
        }
    }
    throw std::runtime_error("battle did not finish " + std::to_string(number));
}

void strengthen(TRole& role)
{
    role.CurrentHP = role.MaxHP = 999;
    role.CurrentMP = role.MaxMP = 9000;
    role.Attack = role.Speed = role.Defence = 200;
    role.PhyPower = 100;
    role.Magic[0] = 101;
    role.MagLevel[0] = 999;
}

void rescue(Game& game, const Scratch& temp, CampaignData& data)
{
    // K783. In the original W210, two cultists share R236's health.
    data.roles[0].Magic[0] = 18;    // 彈指神通, single target at distance six
    data.roles[236].CurrentHP = data.roles[237].CurrentHP = 1;
    data.teamList[1] = 35;
    data.teamList[2] = 9;
    strengthen(data.roles[35]);
    data.roles[35].Speed = 180;
    strengthen(data.roles[9]);
    data.roles[9].Speed = 160;
    temp.loadWorld(game, data);
    complete(game, game.beginAction(BeginBattleAction{ 210 }));
    const auto roster = game.battleRoster();
    check(roster.has_value(), "rescue battle roster");
    complete(game, game.beginAction(AnswerBattleRoster{ roster->id, 7 }));
    const auto& b = game.state().battle;
    auto command = [&](BattleCommand action)
    {
        auto decision = std::get<BattleCommandDecision>(game.pendingDecision());
        return game.beginAction(SubmitBattleAction{ decision.id, action });
    };
    check(b.battleField[2][29][22] >= 0 && b.battleField[2][34][25] >= 0, "missing cultists");
    complete(game, command({ BattleAction::Attack, 29, 22, 0 }));
    check(b.battleField[2][29][22] == -1, "single-target strike missed");
    check(b.battleField[2][34][25] >= 0, "a single-target strike also killed the distant cultist");
    // Linghu Chong occupies the fallen actor's old tile. Reordering the
    // following actor on Wait must not clear that tile, even for one tick.
    complete(game, command({ BattleAction::Move, 29, 22 }));
    complete(game, command({ BattleAction::Rest }));
    check(b.battleField[2][29][22] >= 0 && b.battleRoles[b.battleField[2][29][22]].rnum == 35,
        "Linghu Chong did not reach the empty square");
    const auto wait = command({ BattleAction::Wait });
    check(wait.accepted, wait.reason);
    checkPositions(b);
    complete(game, wait);
    checkPositions(b);
}

void ready(CampaignData& data)
{
    for (int scene : { 26, 33, 46, 60, 63, 94, 99, 104 }) data.scenes[scene].EnCondition = 0;
    strengthen(data.roles[0]);
    data.roles[0].Ethics = 20;
    // Install the event bindings written by K255, K227, K591 and K385.
    for (int slot = 23; slot <= 27; ++slot) data.sceneEvents[33][slot][4] = 309;
    data.sceneEvents[60][20][0] = 1;
    data.sceneEvents[60][20][2] = 589;
    data.sceneEvents[60][25][5] = 2286;
    data.sceneEvents[94][16][0] = 1;
    data.sceneEvents[94][16][2] = 392;
}

void village(Game& game, const Scratch& temp, CampaignData& data)
{
    // The opening leaves the player in the village. Before any quests,
    // the future spot of Mei Chaofeng must be vacant.
    check(game.state().exploration.currentScene == 70 && !checkCanEnter(game.view(), 0),
        "start at the village before unlocking Hu Fei's house");
    const auto& campaign = game.view().campaign;
    interact(game, 59);
    if (std::holds_alternative<ScriptChoiceDecision>(game.pendingDecision())) answer(game, 1);
    check(!campaign.isPartyMember(1) && campaign.itemQuantity(202) == 0,
        "recruited Hu Fei from an invisible village event before unlocking his home");
    const auto& spot = game.state().campaign.sceneEvents[70][59];
    check(
        spot[0] == 0 && spot[2] == 0 && game.navigate(53, 17).reached, "future companion tile is blocked at the start");

    // K465 sends Mei home if she enters Peach Blossom Island.
    data.scenes[75].EnCondition = 0;
    data.teamList[1] = 78;
    temp.loadWorld(game, data);
    walkIn(game, 75);
    check(!campaign.isPartyMember(78) && spot[2] == 171 && spot[5] == 7106, "Mei did not return home");
    exitScene(game);
    walkIn(game, 70);
    interact(game, 59);
    answer(game, 1);
    check(campaign.isPartyMember(78) && !campaign.isPartyMember(1) && spot[2] == 0, "recruit Mei at her spot");
}

void standingEvents(Game& game, const Scratch& temp, CampaignData& data)
{
    // Keep each map's original arrival event. Enter a second time to catch
    // stuck triggers, and verify that the exit still returns to the same road.
    for (int scene : { 7, 15, 35, 45, 75, 86, 87 }) data.scenes[scene].EnCondition = 0;
    temp.loadWorld(game, data);
    for (auto [scene, battle] :
        { std::pair{ 2, 7 }, { 7, 66 }, { 15, 91 }, { 35, -1 }, { 45, 52 }, { 75, -1 }, { 86, 91 }, { 87, 91 } })
    {
        walkIn(game, scene);
        if (scene == 2) answer(game, 0);
        if (battle >= 0) fight(game, battle, 1);
        const auto& pos = game.state().exploration;
        const int x = pos.worldX, y = pos.worldY;
        if (scene == 45)
        {
            // K846 moves two NPCs as we cross the tile before the exit.
            // A new key press after that event must still reach the world.
            complete(game, game.navigate(42, 25).outcome);
            check(pos.sceneX == 42 && pos.sceneY == 25 && game.state().campaign.sceneEvents[45][2][4] == 0,
                "the Cheng residence threshold did not clear");
        }
        exitScene(game);
        check(pos.worldX == x && pos.worldY == y, "arrival event changed world return");
        walkIn(game, scene);
        check(game.state().control.location == 1 && !needsGameInput(game.state()), "arrival battle repeated");
        exitScene(game);
    }
}

void treasure(Game& game, const Scratch& temp, CampaignData& data, int money, int cave, bool evil)
{
    for (int scene : { 3, 24, 50 }) data.scenes[scene].EnCondition = 0;
    auto add = [&](int id, int quantity)
    {
        auto spot = std::ranges::find_if(data.inventory,
            [id](auto& item)
            {
                return item.Number == id;
            });
        if (spot == data.inventory.end())
            spot = std::ranges::find_if(data.inventory,
                [](auto& item)
                {
                    return item.Number == -1;
                });
        check(spot != data.inventory.end(), "fixture inventory space");
        *spot = { int16_t(id), int16_t(quantity) };
    };
    add(game.view().content.moneyId, money);
    if (evil)
    {
        // Hu Fei came with the sabre. K3 replaces him with Tian Guinong.
        data.teamList[1] = 1;
        add(202, 1);
        temp.loadWorld(game, data);
        walkIn(game, 3);
        interact(game, 17);
        answer(game, 1);
        exitScene(game);
        walkIn(game, 50);
        interact(game, 1);    // K32 recruits Yan Ji.
        exitScene(game);
        walkIn(game, 24);    // K33 runs on arrival.
        fight(game, 0, 1);
    }
    else
    {
        data.sceneEvents[24][12][0] = 1;
        data.sceneEvents[24][12][2] = 16;
        temp.loadWorld(game, data);
        walkIn(game, 24);
        interact(game, 12);
    }
    exitScene(game);
    for (int scene : { 5, 84, 85 }) check(checkCanEnter(game.view(), scene) == (scene == cave), "wrong treasure gate");
    const auto& campaign = game.view().campaign;
    check(campaign.itemQuantity(202) == 1, "missing sabre");
    walkIn(game, cave);
    complete(game, game.navigate(37, 28).outcome);
    fight(game, 5, 1);
    complete(game, game.navigate(17, 33).outcome);
    fight(game, 6, 1);
    complete(game, game.interact(8, 202).outcome);
    check(game.state().campaign.sceneTiles[cave][1][21][21] == 0, "sabre failed to open door");
    interact(game, 9);
    check(campaign.itemQuantity(145) == 1, "cannot collect Snowy Mountain");
    exitScene(game);
}

void song(Game& game)
{
    enter(game, 33);
    complete(game, game.navigate(44, 26).outcome);
    answer(game, 1);
    fight(game, 225, 1);
    exitScene(game);
}

void huo(Game& game, bool retry)
{
    enter(game, 60);
    interact(game, 20);
    answer(game, 0);    // decline the fight
    if (retry)
    {
        answer(game, 0);
        check(game.state().campaign.sceneEvents[60][20][2] == 590, "K589 leaves the second chance");
        interact(game, 20);
        answer(game, 0);
    }
    answer(game, 1);
    exitScene(game);
}

void refuse(Game& game, const Scratch& temp, CampaignData& data)
{
    data.roles[0].Ethics = 30;
    temp.loadWorld(game, data);
    const auto& events = game.state().campaign.sceneEvents;
    walkIn(game, 60);
    interact(game, 20);
    answer(game, 0);
    answer(game, 1);
    check(events[60][20][2] == 590 && events[104][86][2] == 0, "failed ethics test invited Huo");
    exitScene(game);
    walkIn(game, 94);
    interact(game, 16);
    answer(game, 0);
    interact(game, 16);
    answer(game, 0);
    check(events[94][16][2] == 393 && events[104][43][2] == 0, "second refusal invited Shi");
    exitScene(game);
    walkIn(game, 99);
    complete(game, game.navigate(36, 49).outcome);
    fight(game, 190, 1);
    answer(game, 0);
    interact(game, 0);
    answer(game, 0);
    check(events[99][0][2] == 518 && events[104][67][2] == 0, "second refusal invited Zhong");
}

void recruitment(Game& game, const Scratch& temp, CampaignData& data, bool retry, bool full, bool songFirst)
{
    constexpr int party[] = { 0, 1, 2, 4, 9, 16 };
    for (int i = 1; i < 6; ++i) data.teamList[i] = full ? party[i] : -1;
    temp.loadWorld(game, data);
    const auto& c = game.state().campaign;
    if (songFirst) song(game);
    huo(game, retry);
    if (!songFirst) song(game);
    enter(game, 94);
    interact(game, 16);
    if (retry)
    {
        answer(game, 0);
        check(c.sceneEvents[94][16][2] == 393 && c.sceneEvents[104][43][2] == 0, "Stone refusal");
        interact(game, 16);
    }
    answer(game, 1);
    exitScene(game);
    enter(game, 99);
    complete(game, game.navigate(36, 49).outcome);
    fight(game, 190, 1);
    if (retry)
    {
        answer(game, 0);
        check(c.sceneEvents[99][0][2] == 518 && c.sceneEvents[104][67][2] == 0, "Zhong refusal");
        interact(game, 0);
    }
    answer(game, 1);
    exitScene(game);

    struct Member
    {
        int role, home, slot, handler, picture;
    };

    constexpr Member members[]{ { 82, 54, 70, 983, 7040 }, { 84, 34, 86, 985, 7016 }, { 38, 16, 43, 957, 7074 },
        { 90, 53, 67, 991, 7252 } };
    std::string missing;
    for (auto m : members)
    {
        check(full ? c.sceneEvents[70][m.home][2] > 0 : game.view().campaign.isPartyMember(m.role),
            std::format("role {} did not join or go home", m.role));
        const auto& event = c.sceneEvents[104][m.slot];
        if (event[2] != m.handler || event[5] != m.picture || c.sceneTiles[104][3][event[10]][event[9]] != m.slot)
            missing += std::format("role {} missing from island slot {}, found K{} ", m.role, m.slot, event[2]);
    }
    check(missing.empty(), missing);
    enter(game, 104);    // K996 clears the old party.
    for (auto m : members)
    {
        check(!game.view().campaign.isPartyMember(m.role), "old companion still on team");
        interact(game, m.slot);
        answer(game, 0);
        check(c.sceneEvents[104][m.slot][2] == m.handler, "refusal consumed an invitation");
        interact(game, m.slot);
        answer(game, 1);
        check(game.view().campaign.isPartyMember(m.role) && c.sceneEvents[104][m.slot][2] == 0,
            std::format("island selection of {} must consume its own invitation", m.role));
    }
}

void guard(Game& game, const Scratch& temp, CampaignData& data, int script)
{
    data.teamList[1] = 73;
    data.teamList[2] = 91;
    strengthen(data.roles[73]);
    strengthen(data.roles[91]);
    data.roles[27].CurrentHP = 1;    // The regression is in the post-victory scene.
    data.roles[27].Speed = 30;
    for (int slot = 83; slot <= 85; ++slot) data.sceneEvents[26][slot][4] = script;
    temp.loadWorld(game, data);
    enter(game, 26);
    interact(game, 82);    // K897 opens the gate.
    complete(game, game.navigate(28, 28).outcome);
    fight(game, 54, 7);
    interact(game, 11);
    const auto& events = game.state().campaign.sceneEvents;
    check(events[26][0][2] == 895 && events[26][1][2] == 895 && events[26][11][2] == 889,
        std::format(
            "K{} guard ran the sword event, leaders now K{} and K{}", script, events[26][0][2], events[26][1][2]));
    exitScene(game);
}

// Combine mutually exclusive recruitment routes only in this stress fixture.
// Use the slot, dialogue and sprite written by each real script.
void island(Game& game, const Scratch& temp, CampaignData& data)
{
    auto& events = data.sceneEvents[104];
    for (int k = 0; k < int(game.view().content.scriptOffsets.size()); ++k)
    {
        for (int offset = 0;; offset += 100)
        {
            const auto script = inspectScript(game.view(), k, offset, 100);
            for (const auto& op : script.instructions)
            {
                const auto& a = op.args;
                if (op.opcode != 3 || a[0] != 104 || a[1] < 40 || a[1] > 87 || a[4] <= 0) continue;
                auto& e = events[a[1]];
                check(e[2] == 0 || e[2] == a[4], std::format("island slot {} used by K{} and K{}", a[1], e[2], a[4]));
                for (int field = 0; field < 11; ++field)
                    if (a[field + 2] != -2) e[field] = a[field + 2];
            }
            if (offset + 100 >= script.total) break;
        }
    }
    events[91][2] = 1084;    // Qiao Feng's friendly route. Li Yuanzhi already has K1083.
    std::map<int, int> invites;
    std::set<int> roles;
    for (int slot = 40; slot <= 91; ++slot)
    {
        if (slot == 88 || slot == 89) continue;    // services
        const auto& event = events[slot];
        check(event[2] > 0 && data.sceneTiles[104][3][event[10]][event[9]] == slot,
            std::format("missing or overlapping island event {}", slot));
        for (const auto& op : inspectScript(game.view(), event[2]).instructions)
            if (op.opcode == 10)
            {
                const int role = op.args[0];
                check(roles.insert(role).second, "duplicate island role " + std::to_string(role));
                invites[slot] = role;
                strengthen(data.roles[role]);
            }
    }
    check(invites.size() == 50, "all island invitations");
    temp.loadWorld(game, data);
    walkIn(game, 104);
    for (auto [slot, role] : invites)
    {
        interact(game, slot);
        answer(game, 0);
    }
    // Start each group from the same post-K996 save. Even the invitations
    // beyond the twenty places available in the finale must be selectable.
    check(game.saveSlot(temp.dir, 2).accepted, "save the island after declining every invitation");
    for (auto pick = invites.begin(); pick != invites.end();)
    {
        complete(game, game.loadSlot(temp.dir, 2));
        std::set<int> taken;
        for (int i = 1; i <= 5 && pick != invites.end(); ++i, ++pick)
        {
            const auto [slot, role] = *pick;
            interact(game, slot);
            answer(game, 1);
            check(game.state().campaign.teamList[i] == role,
                std::format("island slot {} did not recruit role {}", slot, role));
            taken.insert(slot);
            for (const auto& [other, expected] : invites)
            {
                const int handler = game.state().campaign.sceneEvents[104][other][2];
                check(handler == (taken.contains(other) ? 0 : events[other][2]),
                    std::format("selecting {} changed the invitation for {}", role, expected));
            }
        }
    }
    complete(game, game.loadSlot(temp.dir, 2));
    std::cout << invites.size() << " island companions declined and selected individually\n";
    auto next = invites.begin();
    for (int round = 0; round < 4; ++round)
    {
        const auto& team = game.state().campaign.teamList;
        for (int i = 1; i <= 5; ++i)
        {
            check(team[i] == -1, "previous party must rest");
            interact(game, next->first);
            answer(game, 1);
            check(team[i] == next->second, "wrong island companion joined");
            ++next;
        }
        interact(game, next->first);
        answer(game, 1);
        check(game.state().campaign.sceneEvents[104][next->first][2] != 0, "full party consumed next invitation");
        interact(game, 3);
        answer(game, 1);
        fight(game, 128 + round, 63);
        std::cout << "battle " << 128 + round << " checked " << game.state().battle.battleRoleCount << " actors over "
                  << game.state().battle.battleRound - 1 << " rounds\n";
    }
    check(game.state().control.location == 3, "island finale must reach the ending");
}

void temple(Game& game, const Scratch& temp, CampaignData& data)
{
    data.sceneEvents[63][17][4] = 48;
    temp.loadWorld(game, data);
    enter(game, 63);
    fight(game, 93, 1);
}

void sword(Game& game, const Scratch& temp, CampaignData& data)
{
    data.teamList[1] = 91;
    data.sceneEvents[46][1][2] = 318;
    temp.loadWorld(game, data);
    enter(game, 46);
    interact(game, 1);    // learn about the sword
    interact(game, 0);    // K320 requires Wen, then unlocks K321
    check(game.state().campaign.sceneEvents[46][7][2] == 321, "sword encounter not unlocked");
    complete(game, game.dismiss(91).outcome);
    check(!game.view().campaign.isPartyMember(91), "dismiss Wen before talking to He");
    interact(game, 7);
    fight(game, 157, 1);
}

// On either route, carry the actual head from Cheng Kun to Zhiguang before
// visiting the intended recipient. K584 used to install the abbot's K303 here.
void tiantai(Game& game)
{
    const auto& events = game.state().campaign.sceneEvents;
    const int abbotItem = events[28][12][3];
    const int xieItem = events[11][109][3];
    enter(game, 100);
    interact(game, 3);
    interact(game, 3);
    const auto& campaign = game.view().campaign;
    check(campaign.itemQuantity(160) == 1, "Zhiguang gives Mercy Blade once");
    complete(game, game.interact(3, 219).outcome);
    check(campaign.itemQuantity(219) == 1 && campaign.itemQuantity(155) == 0 && events[100][3][3] == 0
            && events[28][12][3] == abbotItem && events[11][109][3] == xieItem,
        std::format("Zhiguang interfered with the hand-in, head={}, book={}", campaign.itemQuantity(219),
            campaign.itemQuantity(155)));
    exitScene(game);
}

void offerSilver(Game& game, int slot, int handIn)
{
    const auto& campaign = game.view().campaign;
    const int money = game.view().content.moneyId;
    const int silver = campaign.itemQuantity(money);
    const int heads = campaign.itemQuantity(219);
    const auto& event = game.state().campaign.sceneEvents[game.state().exploration.currentScene][slot];
    const auto offer = game.interact(slot, money);
    complete(game, offer.outcome);
    check(offer.interacted && silver > 0 && campaign.itemQuantity(money) == silver
            && campaign.itemQuantity(219) == heads && campaign.itemQuantity(155) == 0 && event[3] == handIn,
        std::format("K{} changed the quest or inventory when offered silver", handIn));
}

void xieXun(Game& game, const Scratch& temp, CampaignData& data)
{
    // K257 opens the entrance. K281 brings Xie Xun to Bright Peak.
    data.scenes[9].EnCondition = data.scenes[11].EnCondition = data.scenes[100].EnCondition = 0;
    data.roles[0].Ethics = 75;
    data.sceneTiles[11][1][47][29] = 0;
    data.teamList[1] = 9;
    data.teamList[2] = 66;
    strengthen(data.roles[9]);
    strengthen(data.roles[66]);
    auto& xie = data.sceneEvents[11][109];
    xie[0] = 1;
    xie[2] = 282;
    xie[5] = xie[6] = xie[7] = 5294;
    temp.loadWorld(game, data);
    const auto& campaign = game.view().campaign;
    const auto& trigger = game.state().campaign.sceneEvents[11][109];
    walkIn(game, 11);
    interact(game, 109);
    check(trigger[3] == 285 && campaign.itemQuantity(219) == 0, "K282 must request the head");
    check(!game.interact(109, 219).outcome.accepted, "Xie Xun accepted an unowned head");
    offerSilver(game, 109, 285);
    exitScene(game);
    walkIn(game, 9);
    complete(game, game.navigate(24, 28).outcome);
    fight(game, 13, 7);
    check(campaign.itemQuantity(219) == 1, "K284 must give the head");
    exitScene(game);
    tiantai(game);
    walkIn(game, 11);
    offerSilver(game, 109, 285);
    complete(game, game.interact(109, 219).outcome);
    check(trigger[2] == 287 && trigger[3] == 0 && campaign.itemQuantity(219) == 0 && campaign.itemQuantity(155) == 1,
        "K285 must exchange exactly one head for the book");
    interact(game, 109);
    check(!game.interact(109, 219).outcome.accepted && campaign.itemQuantity(155) == 1, "the hand-in must be one time");
}

enum class HandIn
{
    BeforeTalk,
    DuringRescue,
    AfterRescue
};

void shaolinHead(Game& game, const Scratch& temp, CampaignData& data, HandIn order)
{
    // Start with K300's invitation and K883's inn encounter. Earn the head
    // and both of the abbot's actions through the live scripts.
    data.sceneEvents[28][36][5] = 2286;
    data.sceneEvents[1][15][4] = 884;
    data.teamList[1] = 38;
    data.teamList[2] = 35;
    strengthen(data.roles[38]);
    strengthen(data.roles[35]);
    auto& hero = data.roles[0];
    hero.Level = 30;
    hero.Attack = 100;
    hero.Ethics = 80;
    // Only the battle outcomes matter here. W80 and W218 reuse monks
    // whose health is restored between encounters.
    for (int battle : { 80, 13, 218, 197, 198, 199, 200, 81 })
        for (int enemy : game.view().content.battles[battle].Enemy)
            if (enemy >= 0) data.roles[enemy].CurrentHP = data.roles[enemy].MaxHP = 1;
    if (order == HandIn::BeforeTalk) hero.CurrentHP = hero.Speed = 1;    // Send the hero alone to lose W80.
    if (order == HandIn::DuringRescue)
    {
        data.teamList[3] = 49;
        data.sceneEvents[28][38][5] = data.sceneEvents[28][37][5] = 2286;
    }
    temp.loadWorld(game, data);
    const auto& campaign = game.view().campaign;
    const auto& events = game.state().campaign.sceneEvents;
    const auto& abbot = events[28][12];
    auto approach = [&]
    {
        complete(game, game.debug({ .scene = 28, .x = 28, .y = 15 }).outcome);
    };
    auto gate = [&]
    {
        complete(game, game.debug({ .scene = 28, .x = 19, .y = 55 }).outcome);
        complete(game, game.navigate(19, 54).outcome);    // K304 re-arms K301.
        complete(game, game.navigate(19, 53).outcome);
    };
    auto inn = [&]
    {
        const int pending = abbot[3];
        complete(game, game.debug({ .scene = 1 }).outcome);
        complete(game, game.navigate(26, 22).outcome);
        check(abbot[2] == 885 && events[1][15][4] == 0, "K884 must enable the rescue");
        check(abbot[3] == pending, "K884 changed the hand-in");
    };
    approach();
    complete(game, game.interact(12, 234).outcome);
    check(abbot[2] == 702 && abbot[3] == 0, "K701 must enable the blade lesson");
    if (order == HandIn::DuringRescue)
    {
        inn();
        gate();
        check(!campaign.isPartyMember(49) && events[28][36][5] == 2286 && abbot[3] == 0,
            "Xuzhu should leave before the other two Shaolin stories");
    }
    const int pendingTalk = abbot[2];
    gate();
    if (order == HandIn::BeforeTalk)
        fight(game, 80, 1, BattleResult::Loss);
    else
        fight(game, 80, 7);
    check(events[9][0][4] == 302 && abbot[3] == 303 && events[28][36][5] == 0,
        "K301 must activate both Cheng Kun and the abbot");
    check(abbot[2] == pendingTalk, "K301 changed the abbot's dialogue");
    approach();
    check(!game.interact(12, 219).outcome.accepted, "abbot accepted an unowned head");
    offerSilver(game, 12, 303);
    auto deliver = [&]
    {
        complete(game, game.debug({ .scene = 9 }).outcome);
        complete(game, game.navigate(24, 28).outcome);
        fight(game, 13, campaign.isPartyMember(35) ? 7 : 3);
        check(events[9][0][4] == 0 && campaign.itemQuantity(219) == 1, "K302 must grant one head");
        check(game.saveSlot(temp.dir, 2).accepted, "save after defeating Cheng Kun");
        complete(game, game.loadSlot(temp.dir, 2));
        exitScene(game);
        tiantai(game);
        if (order == HandIn::DuringRescue)
        {
            gate();
            for (int battle : { 197, 198, 199, 200 }) fight(game, battle, 0);    // Fixed rosters.
            fight(game, 81, 7);
            check(campaign.itemQuantity(147) == 1 && abbot[2] == 885 && abbot[3] == 303,
                "Tianlong finale displaced the rescue or the hand-in");
        }
        approach();
        offerSilver(game, 12, 303);
        const int talk = abbot[2];
        complete(game, game.interact(12, 219).outcome);
        check(abbot[2] == talk && abbot[3] == 0 && campaign.itemQuantity(219) == 0 && campaign.itemQuantity(155) == 1,
            "K303 must exchange the head without changing dialogue");
    };
    if (order == HandIn::BeforeTalk) deliver();
    if (order != HandIn::DuringRescue)
    {
        interact(game, 12);
        check(campaign.itemQuantity(137) == 1 && abbot[2] == 886 && abbot[3] == (order == HandIn::BeforeTalk ? 0 : 303),
            "K702 changed the hand-in");
        inn();
    }
    if (order == HandIn::DuringRescue) deliver();
    approach();
    interact(game, 12);
    fight(game, 218, 7);
    check(events[93][26][4] == 887 && abbot[2] == 886 && abbot[3] == (order == HandIn::AfterRescue ? 303 : 0),
        "K885 changed the hand-in");
    complete(game, game.debug({ .scene = 93, .x = 30, .y = 15 }).outcome);
    complete(game, game.navigate(30, 14).outcome);
    check(campaign.itemQuantity(114) == 1, "K887 must finish the rescue");
    if (order == HandIn::AfterRescue) deliver();
    gate();
    approach();
    interact(game, 12);
    check(abbot[3] == 0 && events[9][0][4] == 0 && !game.interact(12, 219).outcome.accepted
            && campaign.itemQuantity(219) == 0 && campaign.itemQuantity(155) == 1,
        "Shaolin hand-in reopened");
}

void spiders(Game& game, const Scratch& temp, CampaignData& data)
{
    data.scenes[10].EnCondition = data.scenes[97].EnCondition = 0;
    temp.loadWorld(game, data);
    enter(game, 10);
    complete(game, game.navigate(32, 43).outcome);
    fight(game, 61, 1);
    complete(game, game.navigate(27, 28).outcome);
    fight(game, 62, 1);
    complete(game, game.navigate(22, 23).outcome);
    check(game.state().exploration.sceneX == 22 && game.state().exploration.sceneY == 23,
        "approach the southern spider trigger");
    complete(game, game.navigate(22, 19).outcome);
    check(game.state().exploration.sceneX == 22 && game.state().exploration.sceneY == 19
            && game.state().campaign.sceneTiles[10][3][22][19] == 28,
        "approached the wrong spider");
    check(game.view().campaign.itemQuantity(141) == 0,
        "spider trigger granted Golden Crow Blade from Purple Mist Island");
    for (int slot = 27; slot <= 31; ++slot)
        check(game.state().campaign.sceneEvents[10][slot][4] == 222, "inconsistent third spider encounter");
    fight(game, 63, 1);
    for (int slot = 27; slot <= 31; ++slot)
        check(game.state().campaign.sceneEvents[10][slot][4] == 0, "spider trigger cleared after victory");
    exitScene(game);
    enter(game, 97);
    interact(game, 1);
    check(game.view().campaign.itemQuantity(141) == 1, "real Purple Mist Island chest");
}
}

int main(int argc, char** argv)
try
{
    check(argc == 2, "Usage: kys_event_tests GAME");
    Scratch temp;
    TestInputs inputs;
    Game game(argv[1], { }, &inputs);
    start(game);
    auto initial = std::make_unique<CampaignData>(game.state().campaign);
    ready(*initial);
    int failures = 0;
    auto run = [&](const std::string& name, auto test)
    {
        auto data = std::make_unique<CampaignData>(*initial);
        try
        {
            test(*data);
        } catch (const std::exception& error)
        {
            std::cerr << name << " in scene " << game.state().exploration.currentScene << " - " << error.what() << '\n';
            ++failures;
        }
    };
    run("packed facing",
        [&](auto&)
        {
            packedFacing(game, temp);
        });
    run("village",
        [&](auto& data)
        {
            village(game, temp, data);
        });
    run("arrival scripts",
        [&](auto& data)
        {
            standingEvents(game, temp, data);
        });
    run("declined invitations",
        [&](auto& data)
        {
            refuse(game, temp, data);
        });
    for (bool evil : { false, true })
        for (auto [money, cave] : { std::pair{ 4999, 85 }, { 5000, 84 }, { 10000, 5 } })
            run(std::format("treasure evil={} silver={}", evil, money),
                [&](auto& data)
                {
                    treasure(game, temp, data, money, cave, evil);
                });
    for (bool retry : { false, true })
        for (bool full : { false, true })
            for (bool first : { false, true })
                run(std::format("island retry={} full={} SongFirst={}", retry, full, first),
                    [&](auto& data)
                    {
                        recruitment(game, temp, data, retry, full, first);
                    });
    for (int script : { 890, 911 })
        run(std::format("guard K{}", script),
            [&](auto& data)
            {
                guard(game, temp, data, script);
            });
    run("island fights",
        [&](auto& data)
        {
            island(game, temp, data);
        });
    run("battle formations",
        [&](auto& data)
        {
            formations(game, temp, data);
        });
    run("rescue",
        [&](auto& data)
        {
            rescue(game, temp, data);
        });
    run("temple",
        [&](auto& data)
        {
            temple(game, temp, data);
        });
    run("sword",
        [&](auto& data)
        {
            sword(game, temp, data);
        });
    run("Xie Xun",
        [&](auto& data)
        {
            xieXun(game, temp, data);
        });
    run("Shaolin before talk",
        [&](auto& data)
        {
            shaolinHead(game, temp, data, HandIn::BeforeTalk);
        });
    run("Shaolin during rescue",
        [&](auto& data)
        {
            shaolinHead(game, temp, data, HandIn::DuringRescue);
        });
    run("Shaolin after rescue",
        [&](auto& data)
        {
            shaolinHead(game, temp, data, HandIn::AfterRescue);
        });
    run("spiders",
        [&](auto& data)
        {
            spiders(game, temp, data);
        });
    return failures ? 1 : 0;
} catch (const std::exception& error)
{
    std::cerr << error.what() << '\n';
    return 1;
}
