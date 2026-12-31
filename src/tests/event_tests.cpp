#include "dragon_fixture.h"
#include "kys_event.h"
#include "kys_observation.h"
#include "kys_queries.h"
#include "kys_random.h"
#include <catch2/generators/catch_generators.hpp>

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
constexpr int fullPartyMask = (1 << partyCapacity) - 1;

struct TestInputs : GameplayInputs
{
    uint32_t seed() override { return 9173; }
};

void answer(Game& game, int index)
{
    const auto decision = game.pendingDecision();
    UNSCOPED_INFO("expected a dialogue choice");
    REQUIRE(std::holds_alternative<ScriptChoiceDecision>(decision));
    complete(game, game.beginAction(AnswerScriptChoice{ std::get<ScriptChoiceDecision>(decision).id, index }));
}

void enter(Game& game, int scene)
{
    complete(game, game.beginAction(TeleportAction{ .scene = scene }));
    UNSCOPED_INFO("arrive in scene " + std::to_string(scene));
    REQUIRE(game.state().exploration.currentScene == scene);
}

void exitScene(Game& game)
{
    const auto& map = game.state().campaign.scenes[game.state().exploration.currentScene];
    complete(game, game.navigate(map.ExitX[0], map.ExitY[0]).outcome);
    UNSCOPED_INFO("exit scene " + std::to_string(map.ListNum));
    REQUIRE(game.state().control.location == GameLocation::World);
}

void walkIn(Game& game, int scene)
{
    const auto trip = game.travel(scene);
    UNSCOPED_INFO("cannot walk to scene " + std::to_string(scene));
    REQUIRE((trip.reached && trip.entered_scene == scene));
    complete(game, trip.outcome);
    UNSCOPED_INFO("wrong door entering scene " + std::to_string(scene));
    REQUIRE(game.state().exploration.currentScene == scene);
}

void checkPositions(const BattleData& battle)
{
    for (int i = 0; i < battle.battleRoleCount; ++i)
    {
        const auto& a = battle.battleRoles[i];
        if (a.Dead) continue;
        const int occupant = battle.actorAt(a.X, a.Y);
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
    loadWorld(temp, game, data);
    const auto& battles = game.view().content.battles;
    std::map<int, int> corrected;
    for (int n = 0; n < int(battles.size()); ++n)
    {
        complete(game, game.loadSlot(temp.dir, 1));
        const auto start = game.beginAction(BeginBattleAction{ n });
        UNSCOPED_INFO(std::format("battle {} failed to start: {}", n, start.reason));
        REQUIRE(start.accepted);
        game.advanceAutomatic({ 1 });
        if (auto roster = game.battleRoster())
        {
            UNSCOPED_INFO("select full party");
            REQUIRE(game.beginAction(AnswerBattleRoster{ roster->id, fullPartyMask }).accepted);
        }
        const auto& b = game.state().battle;
        std::vector<BattlePosition> requested;
        for (int i = 0; i < b.battleRoleCount; ++i) requested.push_back({ b.battleRoles[i].X, b.battleRoles[i].Y });
        game.advanceAutomatic({ 1 });    // Enter before any actor takes a turn.
        UNSCOPED_INFO("all actors entered battle");
        REQUIRE((b.battleControl && b.battleRoleCount == int(requested.size())));
        checkPositions(b);
        for (int i = 0; i < b.battleRoleCount; ++i)
        {
            const auto& a = b.battleRoles[i];
            UNSCOPED_INFO(std::format("battle {} role {} stands on terrain {} at ({},{})", n, a.rnum,
                b.battleField[scene::Building][a.X][a.Y], a.X, a.Y));
            REQUIRE(battleTerrainPassable(game.state().battle, a.X, a.Y));
            if (a.X == requested[i].x && a.Y == requested[i].y) continue;
            const auto [x, y] = requested[i];
            UNSCOPED_INFO("more than one step away from start");
            REQUIRE(std::abs(a.X - x) + std::abs(a.Y - y) == 1);
            UNSCOPED_INFO("unexpected starting position change");
            REQUIRE(((n == 93 && a.rnum == 288 && a.X == 33 && a.Y == 13)
                || (n == 157 && a.rnum == 91 && a.X == 16 && a.Y == 17)
                || (n >= 128 && n <= 131 && b.battleField[scene::Building][x][y] == 2308)));
            ++corrected[n];
        }
    }
    UNSCOPED_INFO("Dragon battle formation coverage");
    REQUIRE((battles.size() == 227
        && corrected == std::map<int, int>{ { 93, 1 }, { 128, 1 }, { 129, 2 }, { 130, 2 }, { 131, 3 }, { 157, 1 } }));
    std::cout << battles.size() << " formations checked, two duplicate starts and eight blocked starts separated\n";
}

// Replay actual combat. Check occupancy after movement, reordering and deaths,
// including enemy turns between decisions. A zero mask denotes a fixed roster.
void fight(Game& game, int number, int mask, BattleResult expected = BattleResult::Win)
{
    const auto roster = game.battleRoster();
    const auto& b = game.state().battle;
    UNSCOPED_INFO("expected battle " + std::to_string(number));
    REQUIRE((b.battleOperation && b.currentBattle == number && roster.has_value() == (mask != 0)));
    if (roster)
    {
        const auto result = game.beginAction(AnswerBattleRoster{ roster->id, mask });
        UNSCOPED_INFO(result.reason);
        REQUIRE(result.accepted);
    }
    for (int n = 0; n < 100000; ++n)
    {
        const auto tick = game.advanceAutomatic({ 1 });
        if (b.battleControl && b.battleControl->stage != BattleControlStage::Cycle) checkPositions(b);
        if (!b.battleOperation)
        {
            UNSCOPED_INFO(
                std::format("battle {} returned {}, expected {}", number, int(b.battleResult), int(expected)));
            REQUIRE(b.battleResult == expected);
            complete(game, { });
            return;
        }
        if (tick.state == WorkState::NeedsInput)
        {
            const auto choice = std::get<BattleCommandDecision>(game.pendingDecision());
            const auto result = game.beginAction(SubmitBattleAction{ choice.id, { BattleAction::AiTurn } });
            UNSCOPED_INFO(result.reason);
            REQUIRE(result.accepted);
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
    loadWorld(temp, game, data);
    complete(game, game.beginAction(BeginBattleAction{ 210 }));
    const auto roster = game.battleRoster();
    UNSCOPED_INFO("rescue battle roster");
    REQUIRE(roster.has_value());
    complete(game, game.beginAction(AnswerBattleRoster{ roster->id, 7 }));
    const auto& b = game.state().battle;
    auto command = [&](BattleCommand action)
    {
        auto decision = std::get<BattleCommandDecision>(game.pendingDecision());
        return game.beginAction(SubmitBattleAction{ decision.id, action });
    };
    UNSCOPED_INFO("missing cultists");
    REQUIRE((b.actorAt(29, 22) >= 0 && b.actorAt(34, 25) >= 0));
    complete(game, command({ BattleAction::Attack, 29, 22, 0 }));
    UNSCOPED_INFO("single-target strike missed");
    REQUIRE(b.actorAt(29, 22) == -1);
    UNSCOPED_INFO("a single-target strike also killed the distant cultist");
    REQUIRE(b.actorAt(34, 25) >= 0);
    // Linghu Chong occupies the fallen actor's old tile. Reordering the
    // following actor on Wait must not clear that tile, even for one tick.
    complete(game, command({ BattleAction::Move, 29, 22 }));
    complete(game, command({ BattleAction::Rest }));
    UNSCOPED_INFO("Linghu Chong did not reach the empty square");
    REQUIRE((b.actorAt(29, 22) >= 0 && b.battleRoles[b.actorAt(29, 22)].rnum == 35));
    const auto wait = command({ BattleAction::Wait });
    UNSCOPED_INFO(wait.reason);
    REQUIRE(wait.accepted);
    checkPositions(b);
    complete(game, wait);
    checkPositions(b);
}

void ready(CampaignData& data)
{
    for (int scene : { 26, 33, 46, 60, 63, 94, 99, 104 }) data.scenes[scene].EnCondition = SceneAccess::Open;
    strengthen(data.roles[0]);
    data.roles[0].Ethics = 20;
    // Install the event bindings written by K255, K227, K591 and K385.
    for (int slot = 23; slot <= 27; ++slot) data.sceneEvents[33][slot][scene::EventStepScript] = 309;
    data.sceneEvents[60][20][scene::EventBlocking] = 1;
    data.sceneEvents[60][20][scene::EventTalkScript] = 589;
    data.sceneEvents[60][25][scene::EventPicture] = 2286;
    data.sceneEvents[94][16][scene::EventBlocking] = 1;
    data.sceneEvents[94][16][scene::EventTalkScript] = 392;
}

void village(Game& game, const Scratch& temp, CampaignData& data)
{
    // The opening leaves the player in the village. Before any quests,
    // the future spot of Mei Chaofeng must be vacant.
    UNSCOPED_INFO("start at the village before unlocking Hu Fei's house");
    REQUIRE((game.state().exploration.currentScene == 70 && !checkCanEnter(game.view(), 0)));
    const auto& campaign = game.state().campaign;
    interact(game, 59);
    if (std::holds_alternative<ScriptChoiceDecision>(game.pendingDecision())) answer(game, 1);
    UNSCOPED_INFO("recruited Hu Fei from an invisible village event before unlocking his home");
    REQUIRE((!campaign.isPartyMember(1) && campaign.itemQuantity(202) == 0));
    const auto& spot = game.state().campaign.sceneEvents[70][59];
    UNSCOPED_INFO("future companion tile is blocked at the start");
    REQUIRE((spot[scene::EventBlocking] == 0 && spot[scene::EventTalkScript] == 0 && game.navigate(53, 17).reached));

    // K465 sends Mei home if she enters Peach Blossom Island.
    data.scenes[75].EnCondition = SceneAccess::Open;
    data.teamList[1] = 78;
    loadWorld(temp, game, data);
    walkIn(game, 75);
    UNSCOPED_INFO("Mei did not return home");
    REQUIRE((!campaign.isPartyMember(78) && spot[scene::EventTalkScript] == 171 && spot[scene::EventPicture] == 7106));
    exitScene(game);
    walkIn(game, 70);
    interact(game, 59);
    answer(game, 1);
    UNSCOPED_INFO("recruit Mei at her spot");
    REQUIRE((campaign.isPartyMember(78) && !campaign.isPartyMember(1) && spot[scene::EventTalkScript] == 0));
}

void standingEvents(Game& game, const Scratch& temp, CampaignData& data)
{
    // Keep each map's original arrival event. Enter a second time to catch
    // stuck triggers, and verify that the exit still returns to the same road.
    for (int scene : { 7, 15, 35, 45, 75, 86, 87 }) data.scenes[scene].EnCondition = SceneAccess::Open;
    loadWorld(temp, game, data);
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
            UNSCOPED_INFO("the Cheng residence threshold did not clear");
            REQUIRE((pos.sceneX == 42 && pos.sceneY == 25
                && game.state().campaign.sceneEvents[45][2][scene::EventStepScript] == 0));
        }
        exitScene(game);
        UNSCOPED_INFO("arrival event changed world return");
        REQUIRE((pos.worldX == x && pos.worldY == y));
        walkIn(game, scene);
        UNSCOPED_INFO("arrival battle repeated");
        REQUIRE((game.state().control.location == GameLocation::Scene && !needsGameInput(game.state())));
        exitScene(game);
    }
}

void treasure(Game& game, const Scratch& temp, CampaignData& data, int money, int cave, bool evil)
{
    for (int scene : { 3, 24, 50 }) data.scenes[scene].EnCondition = SceneAccess::Open;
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
        UNSCOPED_INFO("fixture inventory space");
        REQUIRE(spot != data.inventory.end());
        *spot = { int16_t(id), int16_t(quantity) };
    };
    add(game.view().content.moneyId, money);
    if (evil)
    {
        // Hu Fei came with the sabre. K3 replaces him with Tian Guinong.
        data.teamList[1] = 1;
        add(202, 1);
        loadWorld(temp, game, data);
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
        data.sceneEvents[24][12][scene::EventBlocking] = 1;
        data.sceneEvents[24][12][scene::EventTalkScript] = 16;
        loadWorld(temp, game, data);
        walkIn(game, 24);
        interact(game, 12);
    }
    exitScene(game);
    for (int scene : { 5, 84, 85 })
    {
        UNSCOPED_INFO("wrong treasure gate");
        REQUIRE(checkCanEnter(game.view(), scene) == (scene == cave));
    }
    const auto& campaign = game.state().campaign;
    UNSCOPED_INFO("missing sabre");
    REQUIRE(campaign.itemQuantity(202) == 1);
    walkIn(game, cave);
    complete(game, game.navigate(37, 28).outcome);
    fight(game, 5, 1);
    complete(game, game.navigate(17, 33).outcome);
    fight(game, 6, 1);
    complete(game, game.interact(8, 202).outcome);
    UNSCOPED_INFO("sabre failed to open door");
    REQUIRE(game.state().campaign.sceneTiles[cave][scene::Building][21][21] == 0);
    interact(game, 9);
    UNSCOPED_INFO("cannot collect Snowy Mountain");
    REQUIRE(campaign.itemQuantity(145) == 1);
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
        UNSCOPED_INFO("K589 leaves the second chance");
        REQUIRE(game.state().campaign.sceneEvents[60][20][scene::EventTalkScript] == 590);
        interact(game, 20);
        answer(game, 0);
    }
    answer(game, 1);
    exitScene(game);
}

void refuse(Game& game, const Scratch& temp, CampaignData& data)
{
    data.roles[0].Ethics = 30;
    loadWorld(temp, game, data);
    const auto& events = game.state().campaign.sceneEvents;
    walkIn(game, 60);
    interact(game, 20);
    answer(game, 0);
    answer(game, 1);
    UNSCOPED_INFO("failed ethics test invited Huo");
    REQUIRE((events[60][20][scene::EventTalkScript] == 590 && events[104][86][scene::EventTalkScript] == 0));
    exitScene(game);
    walkIn(game, 94);
    interact(game, 16);
    answer(game, 0);
    interact(game, 16);
    answer(game, 0);
    UNSCOPED_INFO("second refusal invited Shi");
    REQUIRE((events[94][16][scene::EventTalkScript] == 393 && events[104][43][scene::EventTalkScript] == 0));
    exitScene(game);
    walkIn(game, 99);
    complete(game, game.navigate(36, 49).outcome);
    fight(game, 190, 1);
    answer(game, 0);
    interact(game, 0);
    answer(game, 0);
    UNSCOPED_INFO("second refusal invited Zhong");
    REQUIRE((events[99][0][scene::EventTalkScript] == 518 && events[104][67][scene::EventTalkScript] == 0));
}

void recruitment(Game& game, const Scratch& temp, CampaignData& data, bool retry, bool full, bool songFirst)
{
    constexpr int party[] = { 0, 1, 2, 4, 9, 16 };
    for (int i = 1; i < 6; ++i) data.teamList[i] = full ? party[i] : -1;
    loadWorld(temp, game, data);
    const auto& c = game.state().campaign;
    if (songFirst) song(game);
    huo(game, retry);
    if (!songFirst) song(game);
    enter(game, 94);
    interact(game, 16);
    if (retry)
    {
        answer(game, 0);
        UNSCOPED_INFO("Stone refusal");
        REQUIRE((c.sceneEvents[94][16][scene::EventTalkScript] == 393
            && c.sceneEvents[104][43][scene::EventTalkScript] == 0));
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
        UNSCOPED_INFO("Zhong refusal");
        REQUIRE((c.sceneEvents[99][0][scene::EventTalkScript] == 518
            && c.sceneEvents[104][67][scene::EventTalkScript] == 0));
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
    for (auto m : members)
    {
        UNSCOPED_INFO(std::format("role {} did not join or go home", m.role));
        REQUIRE((full ? c.sceneEvents[70][m.home][scene::EventTalkScript] > 0 :
                        game.state().campaign.isPartyMember(m.role)));
        const auto& event = c.sceneEvents[104][m.slot];
        CAPTURE(m.role, m.slot);
        CHECK(event[scene::EventTalkScript] == m.handler);
        CHECK(event[scene::EventPicture] == m.picture);
        REQUIRE(scene::valid(event[scene::EventX], event[scene::EventY]));
        CHECK(c.sceneTiles[104][scene::Event][event[scene::EventX]][event[scene::EventY]] == m.slot);
    }
    enter(game, 104);    // K996 clears the old party.
    for (auto m : members)
    {
        UNSCOPED_INFO("old companion still on team");
        REQUIRE(!game.state().campaign.isPartyMember(m.role));
        interact(game, m.slot);
        answer(game, 0);
        UNSCOPED_INFO("refusal consumed an invitation");
        REQUIRE(c.sceneEvents[104][m.slot][scene::EventTalkScript] == m.handler);
        interact(game, m.slot);
        answer(game, 1);
        UNSCOPED_INFO(std::format("island selection of {} must consume its own invitation", m.role));
        REQUIRE(
            (game.state().campaign.isPartyMember(m.role) && c.sceneEvents[104][m.slot][scene::EventTalkScript] == 0));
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
    for (int slot = 83; slot <= 85; ++slot) data.sceneEvents[26][slot][scene::EventStepScript] = script;
    loadWorld(temp, game, data);
    enter(game, 26);
    interact(game, 82);    // K897 opens the gate.
    complete(game, game.navigate(28, 28).outcome);
    fight(game, 54, 7);
    interact(game, 11);
    const auto& events = game.state().campaign.sceneEvents;
    UNSCOPED_INFO(std::format("K{} guard ran the sword event, leaders now K{} and K{}", script,
        events[26][0][scene::EventTalkScript], events[26][1][scene::EventTalkScript]));
    REQUIRE((events[26][0][scene::EventTalkScript] == 895 && events[26][1][scene::EventTalkScript] == 895
        && events[26][11][scene::EventTalkScript] == 889));
    exitScene(game);
}

// Combine mutually exclusive recruitment routes only in this stress fixture.
// Use the slot, dialogue and sprite written by each real script.
void island(Game& game, const Scratch& temp, CampaignData& data)
{
    auto& events = data.sceneEvents[104];
    for (int k = 0; k < int(game.view().content.scriptOffsets.size()); ++k)
    {
        for (int offset = 0;; offset += inspection::maxPageSize)
        {
            const auto script = inspectScript(game.view(), k, offset, inspection::maxPageSize);
            for (const auto& op : script.instructions)
            {
                const auto& a = op.args;
                if (op.opcode != event::EditEvent || a[0] != 104 || a[1] < 40 || a[1] > 87) continue;
                const auto fields = event::editFields(a);
                const int talk = fields[scene::EventTalkScript];
                if (talk <= 0) continue;
                auto& record = events[a[1]];
                CAPTURE(a[1], talk, record[scene::EventTalkScript]);
                REQUIRE((record[scene::EventTalkScript] == 0 || record[scene::EventTalkScript] == talk));
                for (size_t field = 0; field < record.size(); ++field)
                    if (fields[field] != event::keepField) record[field] = fields[field];
            }
            if (offset + inspection::maxPageSize >= script.total) break;
        }
    }
    events[91][scene::EventTalkScript] = 1084;    // Qiao Feng's friendly route. Li Yuanzhi already has K1083.
    std::map<int, int> invites;
    std::set<int> roles;
    for (int slot = 40; slot <= 91; ++slot)
    {
        if (slot == 88 || slot == 89) continue;    // services
        const auto& event = events[slot];
        UNSCOPED_INFO(std::format("missing or overlapping island event {}", slot));
        REQUIRE(event[scene::EventTalkScript] > 0);
        REQUIRE(scene::valid(event[scene::EventX], event[scene::EventY]));
        REQUIRE(data.sceneTiles[104][scene::Event][event[scene::EventX]][event[scene::EventY]] == slot);
        for (const auto& op : inspectScript(game.view(), event[scene::EventTalkScript]).instructions)
            if (op.opcode == event::Join)
            {
                const int role = op.args[0];
                UNSCOPED_INFO("duplicate island role " + std::to_string(role));
                REQUIRE(roles.insert(role).second);
                invites[slot] = role;
                strengthen(data.roles[role]);
            }
    }
    UNSCOPED_INFO("all island invitations");
    REQUIRE(invites.size() == 50);
    loadWorld(temp, game, data);
    walkIn(game, 104);
    for (auto [slot, role] : invites)
    {
        interact(game, slot);
        answer(game, 0);
    }
    // Start each group from the same post-K996 save. Even the invitations
    // beyond the twenty places available in the finale must be selectable.
    UNSCOPED_INFO("save the island after declining every invitation");
    REQUIRE(game.saveSlot(temp.dir, 2).accepted);
    for (auto pick = invites.begin(); pick != invites.end();)
    {
        complete(game, game.loadSlot(temp.dir, 2));
        std::set<int> taken;
        for (int i = 1; i < partyCapacity && pick != invites.end(); ++i, ++pick)
        {
            const auto [slot, role] = *pick;
            interact(game, slot);
            answer(game, 1);
            UNSCOPED_INFO(std::format("island slot {} did not recruit role {}", slot, role));
            REQUIRE(game.state().campaign.teamList[i] == role);
            taken.insert(slot);
            for (const auto& [other, expected] : invites)
            {
                const int handler = game.state().campaign.sceneEvents[104][other][scene::EventTalkScript];
                UNSCOPED_INFO(std::format("selecting {} changed the invitation for {}", role, expected));
                REQUIRE((handler == (taken.contains(other) ? 0 : events[other][scene::EventTalkScript])));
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
            UNSCOPED_INFO("previous party must rest");
            REQUIRE(team[i] == -1);
            interact(game, next->first);
            answer(game, 1);
            UNSCOPED_INFO("wrong island companion joined");
            REQUIRE(team[i] == next->second);
            ++next;
        }
        interact(game, next->first);
        answer(game, 1);
        UNSCOPED_INFO("full party consumed next invitation");
        REQUIRE(game.state().campaign.sceneEvents[104][next->first][scene::EventTalkScript] != 0);
        interact(game, 3);
        answer(game, 1);
        fight(game, 128 + round, fullPartyMask);
        std::cout << "battle " << 128 + round << " checked " << game.state().battle.battleRoleCount << " actors over "
                  << game.state().battle.battleRound - 1 << " rounds\n";
    }
    UNSCOPED_INFO("island finale must reach the ending");
    REQUIRE(game.state().control.location == GameLocation::Title);
}

void temple(Game& game, const Scratch& temp, CampaignData& data)
{
    data.sceneEvents[63][17][scene::EventStepScript] = 48;
    loadWorld(temp, game, data);
    enter(game, 63);
    fight(game, 93, 1);
}

void sword(Game& game, const Scratch& temp, CampaignData& data)
{
    data.teamList[1] = 91;
    data.sceneEvents[46][1][scene::EventTalkScript] = 318;
    loadWorld(temp, game, data);
    enter(game, 46);
    interact(game, 1);    // learn about the sword
    interact(game, 0);    // K320 requires Wen, then unlocks K321
    UNSCOPED_INFO("sword encounter not unlocked");
    REQUIRE(game.state().campaign.sceneEvents[46][7][scene::EventTalkScript] == 321);
    complete(game, game.dismiss(91).outcome);
    UNSCOPED_INFO("dismiss Wen before talking to He");
    REQUIRE(!game.state().campaign.isPartyMember(91));
    interact(game, 7);
    fight(game, 157, 1);
}

// On either route, carry the actual head from Cheng Kun to Zhiguang before
// visiting the intended recipient. K584 used to install the abbot's K303 here.
void tiantai(Game& game)
{
    const auto& events = game.state().campaign.sceneEvents;
    const int abbotItem = events[28][12][scene::EventItemScript];
    const int xieItem = events[11][109][scene::EventItemScript];
    enter(game, 100);
    interact(game, 3);
    interact(game, 3);
    const auto& campaign = game.state().campaign;
    UNSCOPED_INFO("Zhiguang gives Mercy Blade once");
    REQUIRE(campaign.itemQuantity(160) == 1);
    complete(game, game.interact(3, 219).outcome);
    UNSCOPED_INFO(std::format("Zhiguang interfered with the hand-in, head={}, book={}", campaign.itemQuantity(219),
        campaign.itemQuantity(155)));
    REQUIRE((campaign.itemQuantity(219) == 1 && campaign.itemQuantity(155) == 0
        && events[100][3][scene::EventItemScript] == 0 && events[28][12][scene::EventItemScript] == abbotItem
        && events[11][109][scene::EventItemScript] == xieItem));
    exitScene(game);
}

void offerSilver(Game& game, int slot, int handIn)
{
    const auto& campaign = game.state().campaign;
    const int money = game.view().content.moneyId;
    const int silver = campaign.itemQuantity(money);
    const int heads = campaign.itemQuantity(219);
    const auto& event = game.state().campaign.sceneEvents[game.state().exploration.currentScene][slot];
    const auto offer = game.interact(slot, money);
    complete(game, offer.outcome);
    UNSCOPED_INFO(std::format("K{} changed the quest or inventory when offered silver", handIn));
    REQUIRE(
        (offer.interacted && silver > 0 && campaign.itemQuantity(money) == silver && campaign.itemQuantity(219) == heads
            && campaign.itemQuantity(155) == 0 && event[scene::EventItemScript] == handIn));
}

void xieXun(Game& game, const Scratch& temp, CampaignData& data)
{
    // K257 opens the entrance. K281 brings Xie Xun to Bright Peak.
    data.scenes[9].EnCondition = data.scenes[11].EnCondition = data.scenes[100].EnCondition = SceneAccess::Open;
    data.roles[0].Ethics = 75;
    data.sceneTiles[11][scene::Building][47][29] = 0;
    data.teamList[1] = 9;
    data.teamList[2] = 66;
    strengthen(data.roles[9]);
    strengthen(data.roles[66]);
    auto& xie = data.sceneEvents[11][109];
    xie[scene::EventBlocking] = 1;
    xie[scene::EventTalkScript] = 282;
    xie[scene::EventPicture] = xie[scene::EventLastFrame] = xie[scene::EventFirstFrame] = 5294;
    loadWorld(temp, game, data);
    const auto& campaign = game.state().campaign;
    const auto& trigger = game.state().campaign.sceneEvents[11][109];
    walkIn(game, 11);
    interact(game, 109);
    UNSCOPED_INFO("K282 must request the head");
    REQUIRE((trigger[scene::EventItemScript] == 285 && campaign.itemQuantity(219) == 0));
    UNSCOPED_INFO("Xie Xun accepted an unowned head");
    REQUIRE(!game.interact(109, 219).outcome.accepted);
    offerSilver(game, 109, 285);
    exitScene(game);
    walkIn(game, 9);
    complete(game, game.navigate(24, 28).outcome);
    fight(game, 13, 7);
    UNSCOPED_INFO("K284 must give the head");
    REQUIRE(campaign.itemQuantity(219) == 1);
    exitScene(game);
    tiantai(game);
    walkIn(game, 11);
    offerSilver(game, 109, 285);
    complete(game, game.interact(109, 219).outcome);
    UNSCOPED_INFO("K285 must exchange exactly one head for the book");
    REQUIRE((trigger[scene::EventTalkScript] == 287 && trigger[scene::EventItemScript] == 0
        && campaign.itemQuantity(219) == 0 && campaign.itemQuantity(155) == 1));
    interact(game, 109);
    UNSCOPED_INFO("the hand-in must be one time");
    REQUIRE((!game.interact(109, 219).outcome.accepted && campaign.itemQuantity(155) == 1));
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
    data.sceneEvents[28][36][scene::EventPicture] = 2286;
    data.sceneEvents[1][15][scene::EventStepScript] = 884;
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
        data.sceneEvents[28][38][scene::EventPicture] = data.sceneEvents[28][37][scene::EventPicture] = 2286;
    }
    loadWorld(temp, game, data);
    const auto& campaign = game.state().campaign;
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
        const int pending = abbot[scene::EventItemScript];
        complete(game, game.debug({ .scene = 1 }).outcome);
        complete(game, game.navigate(26, 22).outcome);
        UNSCOPED_INFO("K884 must enable the rescue");
        REQUIRE((abbot[scene::EventTalkScript] == 885 && events[1][15][scene::EventStepScript] == 0));
        UNSCOPED_INFO("K884 changed the hand-in");
        REQUIRE(abbot[scene::EventItemScript] == pending);
    };
    approach();
    complete(game, game.interact(12, 234).outcome);
    UNSCOPED_INFO("K701 must enable the blade lesson");
    REQUIRE((abbot[scene::EventTalkScript] == 702 && abbot[scene::EventItemScript] == 0));
    if (order == HandIn::DuringRescue)
    {
        inn();
        gate();
        UNSCOPED_INFO("Xuzhu should leave before the other two Shaolin stories");
        REQUIRE((!campaign.isPartyMember(49) && events[28][36][scene::EventPicture] == 2286
            && abbot[scene::EventItemScript] == 0));
    }
    const int pendingTalk = abbot[scene::EventTalkScript];
    gate();
    if (order == HandIn::BeforeTalk)
        fight(game, 80, 1, BattleResult::Loss);
    else
        fight(game, 80, 7);
    UNSCOPED_INFO("K301 must activate both Cheng Kun and the abbot");
    REQUIRE((events[9][0][scene::EventStepScript] == 302 && abbot[scene::EventItemScript] == 303
        && events[28][36][scene::EventPicture] == 0));
    UNSCOPED_INFO("K301 changed the abbot's dialogue");
    REQUIRE(abbot[scene::EventTalkScript] == pendingTalk);
    approach();
    UNSCOPED_INFO("abbot accepted an unowned head");
    REQUIRE(!game.interact(12, 219).outcome.accepted);
    offerSilver(game, 12, 303);
    auto deliver = [&]
    {
        complete(game, game.debug({ .scene = 9 }).outcome);
        complete(game, game.navigate(24, 28).outcome);
        fight(game, 13, campaign.isPartyMember(35) ? 7 : 3);
        UNSCOPED_INFO("K302 must grant one head");
        REQUIRE((events[9][0][scene::EventStepScript] == 0 && campaign.itemQuantity(219) == 1));
        UNSCOPED_INFO("save after defeating Cheng Kun");
        REQUIRE(game.saveSlot(temp.dir, 2).accepted);
        complete(game, game.loadSlot(temp.dir, 2));
        exitScene(game);
        tiantai(game);
        if (order == HandIn::DuringRescue)
        {
            gate();
            for (int battle : { 197, 198, 199, 200 }) fight(game, battle, 0);    // Fixed rosters.
            fight(game, 81, 7);
            UNSCOPED_INFO("Tianlong finale displaced the rescue or the hand-in");
            REQUIRE((campaign.itemQuantity(147) == 1 && abbot[scene::EventTalkScript] == 885
                && abbot[scene::EventItemScript] == 303));
        }
        approach();
        offerSilver(game, 12, 303);
        const int talk = abbot[scene::EventTalkScript];
        complete(game, game.interact(12, 219).outcome);
        UNSCOPED_INFO("K303 must exchange the head without changing dialogue");
        REQUIRE((abbot[scene::EventTalkScript] == talk && abbot[scene::EventItemScript] == 0
            && campaign.itemQuantity(219) == 0 && campaign.itemQuantity(155) == 1));
    };
    if (order == HandIn::BeforeTalk) deliver();
    if (order != HandIn::DuringRescue)
    {
        interact(game, 12);
        UNSCOPED_INFO("K702 changed the hand-in");
        REQUIRE((campaign.itemQuantity(137) == 1 && abbot[scene::EventTalkScript] == 886
            && abbot[scene::EventItemScript] == (order == HandIn::BeforeTalk ? 0 : 303)));
        inn();
    }
    if (order == HandIn::DuringRescue) deliver();
    approach();
    interact(game, 12);
    fight(game, 218, 7);
    UNSCOPED_INFO("K885 changed the hand-in");
    REQUIRE((events[93][26][scene::EventStepScript] == 887 && abbot[scene::EventTalkScript] == 886
        && abbot[scene::EventItemScript] == (order == HandIn::AfterRescue ? 303 : 0)));
    complete(game, game.debug({ .scene = 93, .x = 30, .y = 15 }).outcome);
    complete(game, game.navigate(30, 14).outcome);
    UNSCOPED_INFO("K887 must finish the rescue");
    REQUIRE(campaign.itemQuantity(114) == 1);
    if (order == HandIn::AfterRescue) deliver();
    gate();
    approach();
    interact(game, 12);
    UNSCOPED_INFO("Shaolin hand-in reopened");
    REQUIRE((abbot[scene::EventItemScript] == 0 && events[9][0][scene::EventStepScript] == 0
        && !game.interact(12, 219).outcome.accepted && campaign.itemQuantity(219) == 0
        && campaign.itemQuantity(155) == 1));
}

void spiders(Game& game, const Scratch& temp, CampaignData& data)
{
    data.scenes[10].EnCondition = data.scenes[97].EnCondition = SceneAccess::Open;
    loadWorld(temp, game, data);
    enter(game, 10);
    complete(game, game.navigate(32, 43).outcome);
    fight(game, 61, 1);
    complete(game, game.navigate(27, 28).outcome);
    fight(game, 62, 1);
    complete(game, game.navigate(22, 23).outcome);
    UNSCOPED_INFO("approach the southern spider trigger");
    REQUIRE((game.state().exploration.sceneX == 22 && game.state().exploration.sceneY == 23));
    complete(game, game.navigate(22, 19).outcome);
    UNSCOPED_INFO("approached the wrong spider");
    REQUIRE((game.state().exploration.sceneX == 22 && game.state().exploration.sceneY == 19
        && game.state().campaign.sceneTiles[10][scene::Event][22][19] == 28));
    UNSCOPED_INFO("spider trigger granted Golden Crow Blade from Purple Mist Island");
    REQUIRE(game.state().campaign.itemQuantity(141) == 0);
    for (int slot = 27; slot <= 31; ++slot)
    {
        UNSCOPED_INFO("inconsistent third spider encounter");
        REQUIRE(game.state().campaign.sceneEvents[10][slot][scene::EventStepScript] == 222);
    }
    fight(game, 63, 1);
    for (int slot = 27; slot <= 31; ++slot)
    {
        UNSCOPED_INFO("spider trigger cleared after victory");
        REQUIRE(game.state().campaign.sceneEvents[10][slot][scene::EventStepScript] == 0);
    }
    exitScene(game);
    enter(game, 97);
    interact(game, 1);
    UNSCOPED_INFO("real Purple Mist Island chest");
    REQUIRE(game.state().campaign.itemQuantity(141) == 1);
}
}

struct EventFixture
{
    Scratch temp;
    TestInputs inputs;
    Game game{ requireGame(gameDirectory()), { }, &inputs };
    std::unique_ptr<CampaignData> data;

    EventFixture()
    {
        start(game);
        data = std::make_unique<CampaignData>(game.state().campaign);
        ready(*data);
    }
};

TEST_CASE_METHOD(EventFixture, "The opening village handles conversations and rewards", "[integration][events]")
{ village(game, temp, *data); }

TEST_CASE_METHOD(EventFixture, "Arrival scripts run on standing event tiles", "[integration][events]")
{ standingEvents(game, temp, *data); }

TEST_CASE_METHOD(EventFixture, "Declining invitations preserves later quest choices", "[integration][events]")
{ refuse(game, temp, *data); }

TEST_CASE_METHOD(EventFixture, "Island fights and recruitment complete in order", "[integration][events]")
{ island(game, temp, *data); }

TEST_CASE_METHOD(
    EventFixture, "Dragon formations place living actors on distinct walkable tiles", "[integration][events]")
{ formations(game, temp, *data); }

TEST_CASE_METHOD(EventFixture, "The rescue encounter preserves independent cultist health", "[integration][events]")
{ rescue(game, temp, *data); }

TEST_CASE_METHOD(EventFixture, "Temple encounters resolve their quest state", "[integration][events]")
{ temple(game, temp, *data); }

TEST_CASE_METHOD(EventFixture, "The sword quest updates the intended event", "[integration][events]")
{ sword(game, temp, *data); }

TEST_CASE_METHOD(EventFixture, "Xie Xun accepts the quest item without taking silver", "[integration][events]")
{ xieXun(game, temp, *data); }

TEST_CASE_METHOD(EventFixture, "Spider encounters preserve the quest route", "[integration][events]")
{ spiders(game, temp, *data); }

TEST_CASE_METHOD(EventFixture, "Treasure routes branch on silver and alignment", "[integration][events][treasure]")
{
    const bool evil = GENERATE(false, true);
    const auto [money, cave] = GENERATE(std::pair{ 4999, 85 }, std::pair{ 5000, 84 }, std::pair{ 10000, 5 });
    CAPTURE(evil, money, cave);
    treasure(game, temp, *data, money, cave, evil);
}

TEST_CASE_METHOD(
    EventFixture, "Island recruitment respects retries party capacity and order", "[integration][events][island]")
{
    const bool retry = GENERATE(false, true);
    const bool full = GENERATE(false, true);
    const bool songFirst = GENERATE(false, true);
    CAPTURE(retry, full, songFirst);
    recruitment(game, temp, *data, retry, full, songFirst);
}

TEST_CASE_METHOD(EventFixture, "Quest guards preserve the correct dialogue", "[integration][events]")
{
    const int script = GENERATE(890, 911);
    CAPTURE(script);
    guard(game, temp, *data, script);
}

TEST_CASE_METHOD(EventFixture, "Shaolin hand-in works across rescue stages", "[integration][events][shaolin]")
{
    const auto order = GENERATE(HandIn::BeforeTalk, HandIn::DuringRescue, HandIn::AfterRescue);
    CAPTURE(order);
    shaolinHead(game, temp, *data, order);
}
