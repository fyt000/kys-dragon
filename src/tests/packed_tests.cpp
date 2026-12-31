// Exercise the normal save and travel APIs using two synthetic scenes and no installation.
#include "kys_backend.h"
#include "kys_content.h"
#include "kys_packed_save.h"
#include "kys_queries.h"
#include "kys_save_slots.h"
#include "kys_view.h"
#include "test_support.h"
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <memory>
#include <stdexcept>

namespace
{
using namespace kysppc;
namespace fs = std::filesystem;

struct PackedGame
{
    // Byte ends from the DOS format, independent of the engine's structure sizes.
    // One stack, two roles, one item, two scenes, one technique and one shop.
    using Index = std::array<int32_t, 6>;
    static constexpr Index layout{ 40, 404, 594, 698, 834, 864 };
    dragon_test::Scratch scratch;
    const fs::path slots = scratch.dir / "slots";
    Game game{ makeContent() };
    std::unique_ptr<CampaignData> records = std::make_unique<CampaignData>();
    std::unique_ptr<ExplorationData> position = std::make_unique<ExplorationData>();
    const GameStateView& live = game.state();

    std::unique_ptr<GameContent> makeContent() const
    {
        auto content = std::make_unique<GameContent>();
        content->appPath = scratch.dir.string();
        content->saveDirectory = slots.string();
        content->maxItemAmount = 1;
        // Script 1 marks an arrival by setting word 20. Script 0 is empty.
        content->scriptBytes = { 50, 0, 0, 0, 20, 0, 42, 0, 0, 0, 0, 0, 0, 0, 0, 0, 7, 0 };
        content->scriptOffsets = { 0, int(content->scriptBytes.size()) };
        return content;
    }

    void writeIndex(const Index& ends) const
    {
        std::ofstream file(scratch.dir / "save/ranger.idx", std::ios::binary);
        file.write(reinterpret_cast<const char*>(ends.data()), sizeof(ends));
        file.close();
        REQUIRE(file.good());
    }

    PackedGame()
    {
        fs::create_directory(scratch.dir / "save");
        writeIndex(layout);
        records->roleCount = records->sceneAmount = 2;
        records->itemCount = records->magicCount = 1;
        records->inventory = { { 0, 12 } };
        std::ranges::fill(records->teamList, -1);
        records->teamList[0] = 0;
        for (int id = 0; id < records->sceneAmount; ++id)
        {
            records->scenes[id].JumpScene = -1;
            for (auto& row : records->sceneTiles[id][scene::Event]) std::ranges::fill(row, -1);
        }
        auto& gate = records->scenes[0];
        gate.MainEntranceX1 = 20;
        gate.MainEntranceY1 = 30;
        gate.EntranceX = 5;
        gate.EntranceY = 6;
        gate.ExitX[0] = 4;
        gate.ExitY[0] = 6;
        position->worldX = 19;
        position->worldY = 30;
        position->sceneX = 5;
        position->sceneY = 6;
    }

    void load(GameLocation location = GameLocation::World)
    {
        GameControlData control;
        control.location = location;
        writePackedCampaign(
            { { control, *records, live.scripts, *position, live.battle, live.random }, game.view().content }, slots,
            1);
        const auto result = loadGameSlot(game, 1);
        INFO(result.reason);
        REQUIRE(result.accepted);
    }

    ActionStatus step(int direction)
    {
        const auto result = game.beginAction(StepAction{ direction });
        INFO(result.reason);
        REQUIRE(result.accepted);
        // A single bounded update must finish these short entries, even for reciprocal links.
        REQUIRE(game.advanceAutomatic().state == WorkState::Idle);
        return result.status;
    }
};

TEST_CASE_METHOD(PackedGame, "The DOS index bounds each record table independently", "[save]")
{
    const auto& content = game.view().content;
    const auto parsed = readPackedRecordLayout(content);
    CHECK(parsed.roles == 2);
    CHECK(parsed.items == 1);
    CHECK(parsed.scenes == 2);
    CHECK(parsed.magics == 1);
    CHECK(parsed.shops == 1);
    CHECK(parsed.bytes == layout.back());
    for (size_t section = 0; section < layout.size(); ++section)
    {
        CAPTURE(section);
        auto invalid = layout;
        invalid[section]--;
        writeIndex(invalid);
        REQUIRE_THROWS_AS(readPackedRecordLayout(content), std::runtime_error);
    }
    auto oversized = layout;
    oversized.back() = layout[4] + 12 * 30;    // Twelve shops exceed the eleven-record table.
    writeIndex(oversized);
    REQUIRE_THROWS_AS(readPackedRecordLayout(content), std::runtime_error);
}

TEST_CASE_METHOD(PackedGame, "Player slots are separate from the initial campaign", "[save]")
{
    CHECK_FALSE(validSaveSlot(0));
    CHECK(validSaveSlot(1));
    CHECK(validSaveSlot(autoSaveSlot));
    CHECK_FALSE(validSaveSlot(autoSaveSlot + 1));
    REQUIRE_THROWS_AS(packedSlotPaths(slots, 0), std::runtime_error);
    load();
    CHECK_FALSE(saveGameSlot(game, 0).accepted);
    CHECK_FALSE(loadGameSlot(game, 0).accepted);
    REQUIRE(saveGameSlot(game, autoSaveSlot).accepted);
    CHECK_FALSE(fs::exists(scratch.dir / "save/ranger.grp"));
    CHECK_FALSE(fs::exists(scratch.dir / "save/r1.grp"));
    CHECK(fs::is_regular_file(gameSlotPath(game.view(), autoSaveSlot)));
}

TEST_CASE_METHOD(PackedGame, "All three save files retain their records across a reload", "[save]")
{
    records->roles[1].MaxHP = 421;
    records->items[0].ItemType = ItemCategory::HiddenWeapon;
    records->scenes[1].EnCondition = SceneAccess::Locked;
    records->magics[0].AttAreaType = AttackArea::Line;
    records->shops[0].Amount[4] = 8;
    records->sceneTiles[1][scene::Ground][31][21] = 522;
    records->sceneEvents[1][199][scene::EventTalkScript] = 17;
    load();
    REQUIRE(saveGameSlot(game, 2).accepted);
    CHECK(fs::file_size(slots / "r2.grp") == 864);
    CHECK(fs::file_size(slots / "s2.grp") == 2 * 49152);
    CHECK(fs::file_size(slots / "d2.grp") == 2 * 4400);

    REQUIRE(game.beginAction(TeleportAction{ 12, 7 }).accepted);
    REQUIRE(loadGameSlot(game, 2).accepted);
    CHECK(live.exploration.worldX == 19);
    CHECK(live.exploration.worldY == 30);
    CHECK(live.campaign.itemQuantity(0) == 12);
    CHECK(live.campaign.roles[1].MaxHP == 421);
    CHECK(live.campaign.items[0].ItemType == ItemCategory::HiddenWeapon);
    CHECK(live.campaign.scenes[1].EnCondition == SceneAccess::Locked);
    CHECK(live.campaign.magics[0].AttAreaType == AttackArea::Line);
    CHECK(live.campaign.shops[0].Amount[4] == 8);
    CHECK(live.campaign.sceneTiles[1][scene::Ground][31][21] == 522);
    CHECK(live.campaign.sceneEvents[1][199][scene::EventTalkScript] == 17);
}

TEST_CASE_METHOD(PackedGame, "A truncated save cannot replace any live state", "[save]")
{
    const auto file = GENERATE("r1.grp", "s1.grp", "d1.grp");
    CAPTURE(file);
    load();
    REQUIRE(game.beginAction(TeleportAction{ 12, 7 }).accepted);
    const auto seed = live.random;
    const auto damaged = slots / file;
    fs::resize_file(damaged, fs::file_size(damaged) - 1);
    const auto result = loadGameSlot(game, 1);
    REQUIRE_FALSE(result.accepted);
    CHECK(result.reason.contains(file));
    CHECK(live.control.campaignStarted);
    CHECK(live.exploration.worldX == 12);
    CHECK(live.exploration.worldY == 7);
    CHECK(live.random == seed);
    CHECK(game.saveAvailability().accepted);
}

TEST_CASE_METHOD(PackedGame, "An interrupted replacement rolls back the entire slot", "[save]")
{
    load();
    REQUIRE(game.beginAction(TeleportAction{ 12, 7 }).accepted);
    const auto previous = slots / "d1.grp.bak";
    std::ofstream(previous) << "preserve";
    REQUIRE_FALSE(saveGameSlot(game, 1).accepted);
    CHECK(fs::file_size(previous) == 8);
    REQUIRE(loadGameSlot(game, 1).accepted);
    CHECK(live.exploration.worldX == 19);
    CHECK(live.exploration.worldY == 30);
    for (const auto& entry : fs::directory_iterator(slots)) CHECK(entry.path().extension() != ".tmp");
}

TEST_CASE_METHOD(PackedGame, "The last position word holds either scene or ship facing", "[save]")
{
    const auto location = GENERATE(GameLocation::World, GameLocation::Scene);
    const int direction = GENERATE(0, 1, 2, 3);
    CAPTURE(location, direction);
    const bool indoors = location == GameLocation::Scene;
    position->worldFacing = 3 - direction;
    position->sceneFacing = indoors ? direction : 3 - direction;
    position->shipFace = indoors ? 3 - direction : direction;
    load(location);
    CHECK(live.control.location == location);
    CHECK(live.exploration.worldFacing == 3 - direction);
    CHECK(live.exploration.sceneFacing == (indoors ? direction : 0));
    CHECK(live.exploration.shipFace == (indoors ? 0 : direction));
    if (indoors) CHECK(live.exploration.sceneRolePic == game.view().content.beginWalkPic + 7 * direction);

    for (int16_t invalid : { -1, 4, 32767 })
    {
        CAPTURE(invalid);
        std::fstream file(slots / "r1.grp", std::ios::binary | std::ios::in | std::ios::out);
        for (auto offset : { 12, 22 })
            file.seekp(offset).write(reinterpret_cast<const char*>(&invalid), sizeof(invalid));
        file.close();
        REQUIRE(file.good());
        REQUIRE(loadGameSlot(game, 1).accepted);
        CHECK(live.exploration.worldFacing == 0);
        CHECK(live.exploration.sceneFacing == 0);
        CHECK(live.exploration.shipFace == 0);
    }
}

TEST_CASE_METHOD(PackedGame, "Speed gates consider every occupied party slot", "[travel]")
{
    const int speed = GENERATE(70, 71);
    CAPTURE(speed);
    records->scenes[0].EnCondition = SceneAccess::SpeedGate;
    records->teamList[3] = 1;
    records->roles[1].Speed = speed;
    load();
    CHECK_FALSE(checkCanEnter(game.view(), -1));
    CHECK_FALSE(checkCanEnter(game.view(), records->sceneAmount));
    CHECK(checkCanEnter(game.view(), 0) == (speed > 70));
    const auto result = game.travel(0);
    CHECK(result.reached == (speed > 70));
    CHECK(result.outcome.accepted == (speed > 70));
    REQUIRE(game.advanceAutomatic().state == WorkState::Idle);
    CHECK(live.control.location == (speed > 70 ? GameLocation::Scene : GameLocation::World));
}

TEST_CASE_METHOD(PackedGame, "Locked doors on open ground behave like ordinary tiles", "[travel]")
{
    records->scenes[0].EnCondition = SceneAccess::Locked;
    load();
    CHECK_FALSE(game.travel(0).outcome.accepted);
    CHECK_FALSE(game.beginAction(TeleportAction{ .scene = 0 }).accepted);
    CHECK(canSteerOnWorld(game.view(), 20, 30));
    REQUIRE(step(3) == ActionStatus::Completed);
    CHECK(live.control.location == GameLocation::World);
    CHECK(live.exploration.worldX == 20);
    CHECK(live.exploration.worldY == 30);
}

TEST_CASE_METHOD(PackedGame, "Entering a world door remembers the last adjacent ground", "[travel]")
{
    const int direction = GENERATE(0, 1, 2, 3);
    const int distance = GENERATE(1, 2);
    CAPTURE(direction, distance);
    const auto [dx, dy] = facing::offsets[direction];
    position->worldX = 20 - dx * distance;
    position->worldY = 30 - dy * distance;
    load();
    REQUIRE(step(direction) == ActionStatus::Interrupted);
    REQUIRE(live.control.location == GameLocation::Scene);
    CHECK(live.exploration.currentScene == 0);
    CHECK(live.exploration.sceneFacing == direction);
    CHECK(live.exploration.sceneX == 5);
    CHECK(live.exploration.sceneY == 6);
    REQUIRE(step(0) == ActionStatus::Interrupted);
    CHECK(live.control.location == GameLocation::World);
    CHECK(live.exploration.worldX == 20 - dx);
    CHECK(live.exploration.worldY == 30 - dy);
    CHECK(live.exploration.worldFacing == 3 - direction);
}

TEST_CASE_METHOD(PackedGame, "Event approaches choose the nearest reachable side in map order", "[travel][script]")
{
    auto& tiles = records->sceneTiles[0];
    tiles[scene::Event][6][7] = tiles[scene::Event][7][6] = 3;
    auto& event = records->sceneEvents[0][3];
    event[scene::EventBlocking] = 1;
    event[scene::EventTalkScript] = 1;
    const bool raised = GENERATE(false, true);
    CAPTURE(raised);
    if (raised) tiles[scene::Elevation][5][7] = 11;
    load(GameLocation::Scene);

    const auto result = game.interact(3);
    REQUIRE(result.outcome.accepted);
    REQUIRE(result.interacted);
    CHECK(result.interacted_slot == 3);
    // Both markers can be reached in one step. The first marker has two
    // equally close sides unless its northern approach is too high.
    CHECK(live.exploration.sceneX == (raised ? 6 : 5));
    CHECK(live.exploration.sceneY == (raised ? 6 : 7));
    CHECK(live.exploration.sceneFacing == (raised ? 1 : 3));
    REQUIRE(game.advanceAutomatic().state == WorkState::Idle);
    CHECK(live.scripts.x50[20] == 42);
}

TEST_CASE_METHOD(PackedGame, "A standing event interrupts travel before the requested conversation", "[travel][script]")
{
    auto& tiles = records->sceneTiles[0];
    tiles[scene::Event][6][6] = 4;
    records->sceneEvents[0][4][scene::EventStepScript] = 1;
    tiles[scene::Event][8][6] = 3;
    records->sceneEvents[0][3][scene::EventTalkScript] = 1;
    load(GameLocation::Scene);
    const auto result = game.interact(3);
    CHECK_FALSE(result.interacted);
    CHECK(result.outcome.status == ActionStatus::Interrupted);
    CHECK(live.control.currentEvent == 4);
    CHECK(live.exploration.sceneX == 6);
    CHECK(live.exploration.sceneY == 6);
    REQUIRE(game.advanceAutomatic().state == WorkState::Idle);
    REQUIRE(game.interact(3).interacted);
    CHECK(live.control.currentEvent == 3);
    CHECK(live.exploration.sceneX == 7);
}

TEST_CASE_METHOD(PackedGame, "An unreachable event leaves position and facing unchanged", "[travel]")
{
    auto& tiles = records->sceneTiles[0];
    tiles[scene::Event][0][0] = 3;
    tiles[scene::Building][0][1] = tiles[scene::Building][1][0] = 1;
    load(GameLocation::Scene);
    for (int slot : { -2, 3, 4, scene::eventSlots })
    {
        CAPTURE(slot);
        CHECK_FALSE(game.interact(slot).outcome.accepted);
        CHECK(live.exploration.sceneX == 5);
        CHECK(live.exploration.sceneY == 6);
        CHECK(live.exploration.sceneFacing == 0);
    }
}

TEST_CASE_METHOD(PackedGame, "Arrival executes the standing script before accepting another step", "[travel][script]")
{
    records->sceneTiles[0][scene::Event][5][6] = 4;
    records->sceneEvents[0][4][scene::EventStepScript] = 1;
    load();
    REQUIRE(game.beginAction(StepAction{ 3 }).status == ActionStatus::Interrupted);
    CHECK_FALSE(game.legalActions().step);
    CHECK_FALSE(game.saveAvailability().accepted);
    CHECK(live.scripts.x50[20] == 0);
    REQUIRE(game.advanceAutomatic().state == WorkState::Idle);
    CHECK(live.scripts.x50[20] == 42);
    CHECK(live.control.currentEvent == -1);
    CHECK(game.legalActions().step);
    CHECK(game.saveAvailability().accepted);
}

TEST_CASE_METHOD(PackedGame, "A linked entrance cannot send the player back until they leave its tile", "[travel]")
{
    auto& outside = records->scenes[0];
    outside.JumpScene = 1;
    outside.JumpX1 = outside.JumpX2 = 6;
    outside.JumpY1 = outside.JumpY2 = 6;
    auto& inside = records->scenes[1];
    inside.JumpScene = 0;
    inside.JumpX1 = inside.EntranceX = 12;
    inside.JumpY1 = inside.EntranceY = 16;
    records->sceneTiles[1][scene::Building][13][16] = 1;
    load(GameLocation::Scene);
    REQUIRE(step(3) == ActionStatus::Interrupted);
    REQUIRE(live.exploration.currentScene == 1);
    CHECK(live.exploration.sceneX == 12);
    CHECK(live.exploration.sceneY == 16);
    CHECK(step(3) == ActionStatus::Blocked);
    CHECK(live.exploration.currentScene == 1);
    REQUIRE(step(1) == ActionStatus::Completed);
    REQUIRE(step(2) == ActionStatus::Interrupted);
    CHECK(live.exploration.currentScene == 0);
    CHECK(live.exploration.sceneX == 6);
    CHECK(live.exploration.sceneY == 6);
    REQUIRE(step(0) == ActionStatus::Completed);
    REQUIRE(step(0) == ActionStatus::Interrupted);
    CHECK(live.control.location == GameLocation::World);
    CHECK(live.exploration.worldX == 19);
    CHECK(live.exploration.worldY == 30);
}

}    // namespace
