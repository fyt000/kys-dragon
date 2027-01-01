// Synthetic records exercise the backend without a game installation or SDL.
#include "kys_backend.h"
#include "kys_battle.h"
#include "kys_campaign.h"
#include "kys_chinese_conversion.h"
#include "kys_content.h"
#include "kys_event.h"
#include "kys_exploration.h"
#include "kys_item_fields.h"
#include "kys_observation.h"
#include "kys_presentation.h"
#include "kys_queries.h"
#include "kys_random.h"
#include "kys_rule_execution.h"
#include "kys_rule_loading.h"
#include "kys_script.h"
#include "kys_view.h"
#include "rules/dragon_dos12.h"
#include "test_support.h"

#include <algorithm>
#include <fstream>
#include <initializer_list>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace
{
using namespace kysppc;

void loadSettings(GameContent& content, const std::string& settings)
{
    INIReaderNormal ini;
    ini.loadString(settings + "\n");
    loadGameRules(content, ini);
}

TEST_CASE("Rule overrides preserve DOS defaults on reload", "[rules]")
{
    auto content = std::make_unique<GameContent>();
    const auto& config = content->initialRuleConfig;
    loadSettings(*content,
        "[system]\nMODVersion=12\n[rules]\nprofile=dragon_dos12\ngrowth_mode=maximum\n"
        "max_level=4\nxp_thresholds=1, 150 , 65535\nmax_hp=32767\npoison_hurt=0\n"
        "hp_growth_factor=0\nmp_growth_factor=100\nattack_growth_factor=7\n"
        "defence_growth_factor=2\nspeed_growth_factor=5");
    CHECK(config.growthMode == GrowthMode::Maximum);
    CHECK(config.growth.hp == 0);
    CHECK(config.growth.mp == 100);
    CHECK(config.growth.attack == 7);
    CHECK(config.growth.defence == 2);
    CHECK(config.growth.speed == 5);
    CHECK(content->maxLevel == 4);
    CHECK(config.xpThresholds == std::vector<uint16_t>{ 1, 150, 65535 });
    CHECK(content->maxHp == std::numeric_limits<int16_t>::max());
    CHECK(content->poisonHurt == 0);

    for (auto mode : { "", "growth_mode=original", "growth_mode=fixed_random", "growth_mode=average" })
    {
        CAPTURE(mode);
        loadSettings(*content, std::string("[rules]\n") + mode);
        CHECK(config.growthMode == GrowthMode::Original);
        CHECK(config.growth.hp == LevelGrowth{ }.hp);
        CHECK(config.growth.mp == LevelGrowth{ }.mp);
        CHECK(config.growth.attack == LevelGrowth{ }.attack);
        CHECK(config.growth.defence == LevelGrowth{ }.defence);
        CHECK(config.growth.speed == LevelGrowth{ }.speed);
        CHECK(content->maxHp == 999);
        CHECK(content->maxLevel == 30);
        REQUIRE(std::ssize(config.xpThresholds) == content->maxLevel - 1);
        CHECK(config.xpThresholds.front() == 50);
        CHECK(config.xpThresholds.back() == 52000);
    }
}

TEST_CASE("Each level needs an increasing positive 16-bit XP threshold", "[rules]")
{
    auto content = std::make_unique<GameContent>();
    for (auto table : { "10", "1,1", "3,2", "0,1", "-1,2", "1,65536", "1,2x", "1,2,", "1,,2", "1, ,2" })
    {
        CAPTURE(table);
        REQUIRE_THROWS_AS(
            loadSettings(*content, std::string("[rules]\nmax_level=3\nxp_thresholds=") + table), std::runtime_error);
    }
    REQUIRE_THROWS_AS(loadSettings(*content, "[rules]\nmax_level=31"), std::runtime_error);
}

TEST_CASE("Rule selectors and numeric overrides reject incompatible settings", "[rules]")
{
    auto content = std::make_unique<GameContent>();
    for (auto setting : { "profile=other", "combat=other", "progression=other", "growth_mode=random", "max_level=0",
             "max_hp=32768", "max_mp=-1", "max_stamina=0", "min_knowledge=-1", "life_hurt=0", "poison_hurt=-1",
             "defence_growth_factor=101", "speed_growth_factor=-1", "attack_growth_factor=2x" })
    {
        CAPTURE(setting);
        REQUIRE_THROWS_AS(loadSettings(*content, std::string("[rules]\n") + setting), std::runtime_error);
    }
    REQUIRE_THROWS_AS(loadSettings(*content, "[system]\nMODVersion=13"), std::runtime_error);
    REQUIRE_THROWS_AS(loadSettings(*content, "[system]\nMODVersion=12x"), std::runtime_error);
}

struct Fixture
{
    std::unique_ptr<GameContent> content = std::make_unique<GameContent>();
    GameplayRandom random{ 123 };
    std::vector<PresentationEvent> events;
    Campaign campaign{ *content, random, events };
};

TEST_CASE("DOS level growth follows aptitude bands and caps only the three medical and poison skills", "[rules]")
{
    Fixture f;
    auto records = std::make_unique<CampaignData>();
    records->ruleConfig.xpThresholds = { 50 };
    records->ruleConfig.growthMode = GrowthMode::Maximum;
    f.content->maxLevel = 2;
    const std::pair<int, int> bands[]{ { 29, 2 }, { 30, 3 }, { 49, 3 }, { 50, 4 }, { 69, 4 }, { 70, 5 }, { 89, 5 },
        { 90, 6 } };
    for (int i = 0; i < std::ssize(bands); ++i)
    {
        auto& role = records->roles[i];
        role.Aptitude = bands[i].first;
        role.Exp = 50;
        role.Level = 1;
        role.Medicine = role.UsePoi = role.MedPoi = 99;
        role.Sword = role.Fist = role.Knife = 99;
        role.HidWeapon = role.Unusual = role.DefPoi = 20;
    }
    f.campaign.restore(std::move(*records));
    const auto seed = f.random.state();
    for (int i = 0; i < std::ssize(bands); ++i)
    {
        const auto& role = f.campaign.view().roles[i];
        CAPTURE(role.Aptitude);
        REQUIRE(f.campaign.advanceRoleLevels(i) == 1);
        CHECK(role.Attack == bands[i].second);
        CHECK(role.Medicine == 100);
        CHECK(role.UsePoi == 100);
        CHECK(role.MedPoi == 100);
        CHECK(role.Sword == 101);
        CHECK(role.Fist == 101);
        CHECK(role.Knife == 101);
        CHECK(role.HidWeapon == 22);
        CHECK(role.Unusual == 20);
        CHECK(role.DefPoi == 20);
    }
    CHECK(f.random.state() == seed);
}

TEST_CASE("Magic and detox preserve exactly 100 poison while direct poison stops at 99", "[rules]")
{
    Fixture f;
    const RuleExecution inputs{ { f.campaign.view(), *f.content }, f.random };
    TRole actor{ }, target{ };
    TMagic magic{ };
    int16_t experience = 0;
    const auto noNoise = [](int)
    {
        return 0;
    };
    actor.UsePoi = 80;
    actor.AttPoi = 15;
    target.CurrentHP = 500;
    target.Poison = 98;
    CHECK(rules::dragon_dos12::usePoison(inputs, actor, target) == 1);
    CHECK(target.Poison == 99);
    rules::dragon_dos12::applyHpHit(inputs, actor, target, magic, 1, { }, experience, noNoise);
    CHECK(target.Poison == 100);
    CHECK(rules::dragon_dos12::detox(actor, target, noNoise) == 0);
    CHECK(target.Poison == 100);
    rules::dragon_dos12::applyHpHit(inputs, actor, target, magic, 1, { }, experience, noNoise);
    CHECK(target.Poison == 99);
}

TEST_CASE("Displayed technique costs agree with the effective level and resource deductions", "[rules]")
{
    Fixture f;
    const RuleView view{ f.campaign.view(), *f.content };
    const auto& combat = battleRules(view);
    TMagic magic{ };
    magic.NeedMP = 8;
    TRole role{ };
    role.CurrentMP = 17;
    role.PhyPower = 50;
    const auto preview = combat.inspectMagic(&role, magic, 10);
    CHECK(preview.effectiveLevel == 5);
    CHECK(preview.mpCost == 16);
    CHECK(preview.staminaPerAction == 3);
    CHECK(preview.staminaPerStrike == 0);
    rules::dragon_dos12::payMagicCost(role, magic, preview.effectiveLevel);
    combat.finishAttack(role);
    CHECK(role.CurrentMP == 1);
    CHECK(role.PhyPower == 47);
    magic.HurtType = MagicDamage::DrainMP;
    const auto drain = combat.inspectMagic(&role, magic, 10);
    CHECK(drain.effectiveLevel == 10);
    CHECK(drain.mpCost == 0);
}

TEST_CASE("Inventory stacks compact and saturate without losing equipment", "[gameplay]")
{
    Fixture f;
    auto data = std::make_unique<CampaignData>();
    data->inventory = { { 5, 2 }, { }, { 2, 3 }, { 5, 1 }, { 3, 0 } };
    f.content->maxItemAmount = int(data->inventory.size());
    data->items[5].ItemType = ItemCategory::Equipment;
    data->items[5].User = 1;
    data->roles[1].Equip[equipment::Weapon] = 5;
    f.campaign.restore(std::move(*data));
    const auto& records = f.campaign.view();
    const auto& bag = records.inventory;
    REQUIRE(bag.size() == 5);
    f.campaign.changeItemQuantity(5, -2);

    CHECK(bag[0].Number == 5);
    CHECK(bag[0].Amount == 1);
    CHECK(bag[1].Number == 2);
    CHECK(bag[1].Amount == 3);

    CHECK(records.roles[1].Equip[equipment::Weapon] == 5);
    CHECK(records.items[5].User == 1);
    f.campaign.changeItemQuantity(5, -1);

    CHECK(records.roles[1].Equip[equipment::Weapon] == -1);
    CHECK(records.items[5].User == -1);

    // Compact and clear spare slots.
    CHECK(bag[0].Number == 2);
    CHECK(bag[1].Number == -1);
    CHECK(bag[1].Amount == 0);

    constexpr auto maximum = std::numeric_limits<int16_t>::max();
    f.campaign.changeItemQuantity(2, std::numeric_limits<int>::max());
    f.campaign.changeItemQuantity(4, 2 * maximum + 3);

    // Saturate existing and new stacks.
    CHECK(records.itemQuantity(2) == maximum);
    CHECK(records.itemQuantity(4) == maximum);
    f.campaign.changeItemQuantity(2, std::numeric_limits<int>::min());

    CHECK(records.itemQuantity(2) == 0);
    CHECK(bag.front().Number == 4);
    for (int item : { 3, 6, 7, 8, 9 }) f.campaign.changeItemQuantity(item, 1);

    CHECK(records.itemQuantity(9) == 0);
    CHECK(records.itemQuantity(8) == 1);
}

TEST_CASE("Equipment transfers keep both role and item links consistent", "[gameplay]")
{
    Game game;
    const auto& live = game.state();
    Fixture f;
    auto data = std::make_unique<CampaignData>();
    std::ranges::fill(data->teamList, -1);
    data->teamList[0] = 1;
    data->teamList[3] = 7;
    data->inventory = { { 2, 1 }, { 3, 1 }, { 4, 2 } };
    data->items[2].ItemType = data->items[3].ItemType = ItemCategory::Equipment;
    data->items[4].ItemType = ItemCategory::Consumable;
    data->items[2].User = 1;
    data->roles[1].Equip[equipment::Weapon] = 2;
    data->items[3].User = 7;
    data->roles[7].Equip[equipment::Weapon] = 3;
    f.campaign.restore(std::move(*data));
    const auto& records = f.campaign.view();
    const GameView view{ { live.control, records, live.scripts, live.exploration, live.battle, live.random },
        *f.content };
    const auto choices = queryItemUse(view, 2);

    CHECK_FALSE(game.itemChoices(2).availability.accepted);
    CHECK(choices.availability.accepted);

    // Party row retains the slot after a gap.
    CHECK(choices.recipients.size() == 2);
    REQUIRE(choices.recipient(7));
    CHECK(choices.recipient(7)->member.slot == 3);

    // Require a confirmed transfer of the selected item to a member.
    CHECK_FALSE(choices.validate({ 2, 7 }).accepted);
    CHECK_FALSE(choices.validate({ 2, 3, true }).accepted);
    CHECK_FALSE(choices.validate({ 3, 7, true }).accepted);
    CHECK(choices.validate({ 2, 7, true }).accepted);

    // Filter by category while retaining bag slots.
    CHECK(inventorySlots(records, ItemCategory::Consumable) == std::vector<int>{ 2 });
    f.campaign.assignEquipment(2, *choices.recipient(7));

    CHECK(records.items[2].User == 7);
    CHECK(records.roles[7].Equip[equipment::Weapon] == 2);
    CHECK(records.items[3].User == -1);
    CHECK(records.roles[1].Equip[equipment::Weapon] == -1);
    f.campaign.removePartyMember(1);

    // Dismissal preserves the other party member.
    CHECK_FALSE(records.isPartyMember(-1));
    CHECK_FALSE(records.isPartyMember(1));
    CHECK(records.isPartyMember(7));
    CHECK(partyMembers(view).size() == 1);
}

TEST_CASE("Equipment requirements include DOS proficiency exceptions", "[gameplay]")
{
    auto data = std::make_unique<CampaignData>();
    auto& book = data->items[3];
    auto& role = data->roles[1];
    book.OnlyPracRole = -1;
    book.Magic = 5;
    book.NeedAptitude = -40;
    book.NeedAttack = 25;
    role.Aptitude = 40;
    role.Attack = 25;
    UNSCOPED_INFO("requirements include both boundaries");
    REQUIRE(data->canEquip(1, 3));
    role.Aptitude++;
    UNSCOPED_INFO("negative requirements are upper bounds");
    REQUIRE(!data->canEquip(1, 3));
    role.Aptitude--;
    role.Attack--;
    UNSCOPED_INFO("positive requirements are lower bounds");
    REQUIRE(!data->canEquip(1, 3));
    std::ranges::fill(role.Magic, 1);
    role.Magic[magicSlots - 1] = book.Magic;
    role.MagLevel[magicSlots - 1] = 899;
    book.OnlyPracRole = 2;
    UNSCOPED_INFO("unfinished technique overrides restrictions even in a full list");
    REQUIRE(data->canEquip(1, 3));
    role.MagLevel[magicSlots - 1] = 900;
    UNSCOPED_INFO("maximum technique level no longer overrides requirements");
    REQUIRE(!data->canEquip(1, 3));
    role.Magic[0] = book.Magic = 0;
    UNSCOPED_INFO("original zero-slot match is intentional");
    REQUIRE(data->canEquip(1, 3));

    CHECK_FALSE(data->canEquip(data->roleCount, 3));
    CHECK_FALSE(data->canEquip(1, data->itemCount));
}

TEST_CASE("Healing and attack effects respect the correct property limits", "[gameplay]")
{
    Fixture f;
    auto data = std::make_unique<CampaignData>();
    auto& role = data->roles[1];
    role.CurrentHP = role.MaxHP = 100;
    role.CurrentMP = role.MaxMP = 20;
    role.Hurt = 8;
    role.Poison = 4;
    role.AttPoi = 6;
    role.PhyPower = 99;
    auto& item = data->items[2];
    item.ItemType = ItemCategory::Consumable;
    item.AddAttTwice = 1;
    item.AddAttPoi = 7;
    item.AddCurrentHP = 50;
    item.AddMaxHP = 10;
    item.AddCurrentMP = 10;
    item.AddMaxMP = 5;
    item.AddPhyPower = 10;
    item.AddPoi = -10;
    item.ChangeMPType = mpType::balanced;
    data->inventory = { { 2, 1 } };
    // MaxProList57 and 58 are reversed in the packed item effect order.
    f.content->maxProList[int(RoleProperty::AttackPoison)] = 10;
    f.content->maxProList[int(RoleProperty::DoubleAttack)] = 1;
    f.campaign.restore(std::move(*data));
    f.campaign.consumeItem(1, 2);
    const auto& after = f.campaign.view().roles[1];

    CHECK(after.AttPoi == 10);
    CHECK(after.AttTwice == 1);

    // Healing uses the new limit while injury recovery uses the requested amount.
    CHECK(after.MaxHP == 110);
    CHECK(after.CurrentHP == 110);
    CHECK(after.Hurt == 3);

    CHECK(after.MaxMP == 25);
    CHECK(after.CurrentMP == 25);
    CHECK(after.MPType == mpType::balanced);

    // Clamp poison and stamina and consume exactly one unit.
    CHECK(after.Poison == 0);
    CHECK(after.PhyPower == 100);
    CHECK(f.campaign.view().itemQuantity(2) == 0);
}

TEST_CASE("Book practice preserves lesson costs crafting and random draws", "[gameplay]")
{
    Fixture f;
    auto data = std::make_unique<CampaignData>();
    auto& student = data->roles[1];
    student.PracticeBook = 3;
    student.Aptitude = 90;
    student.ExpForBook = 35;
    student.ExpForMakeItem = 10;
    student.MaxHP = f.content->maxHp - 1;
    auto& book = data->items[3];
    book.ItemType = ItemCategory::PracticeBook;
    book.Magic = 5;
    book.NeedExp = 10;
    book.NeedExpForItem = 10;
    book.NeedMaterial = 4;
    std::ranges::fill(book.GetItem, -1);
    book.GetItem[0] = 6;
    book.NeedMatAmount[0] = 2;
    data->inventory.resize(2);
    f.campaign.restore(std::move(*data));
    const auto& role = f.campaign.view().roles[1];
    const auto& manual = f.campaign.view().items[3];
    GameplayRandom expected = f.random;
    UNSCOPED_INFO("show the first lesson's cost");
    REQUIRE(practiceProgress(role, manual).nextCost() == 10);
    f.campaign.practiceBook(1, true);
    expected.next();

    CHECK(role.Magic[0] == 5);
    CHECK(magicLevel(role.MagLevel[0]) == 2);
    CHECK(role.ExpForBook == 15);
    CHECK(practiceProgress(role, manual).nextCost() == 20);

    // Missing ingredients still draw a recipe.
    CHECK(f.random.state() == expected.state());
    CHECK(role.ExpForMakeItem == 10);

    f.campaign.changeItemQuantity(4, 2);
    f.campaign.practiceBook(1, true);
    expected.next();
    const int crafted = 1 + expected.next() % 5;

    // One recipe and quantity draw consume materials.
    CHECK(f.random.state() == expected.state());
    CHECK(f.campaign.view().itemQuantity(6) == crafted);
    CHECK(f.campaign.view().itemQuantity(4) == 0);
    CHECK(role.ExpForMakeItem == 0);
    f.campaign.awardExperience(1, 24);

    // Truncate each share before scaling.
    CHECK(role.Exp == 24);
    CHECK(role.ExpForBook == 31);
    CHECK(role.ExpForMakeItem == 12);

    auto change = std::make_unique<CampaignData>(f.campaign.view());
    change->items[3].Magic = 0;
    change->items[3].AddMaxHP = 2;
    f.campaign.restore(std::move(*change));
    f.campaign.practiceBook(1, false);

    // A stat-only book charges just the useful lessons and skips crafting.
    CHECK(role.MaxHP == f.content->maxHp);
    CHECK(role.ExpForBook == 21);
    CHECK(f.random.state() == expected.state());
}

TEST_CASE("World movement and pathfinding share terrain rules", "[gameplay]")
{
    Game game;
    auto content = std::make_unique<GameContent>();
    auto map = std::make_unique<ExplorationData>();
    const auto& live = game.state();
    const ExplorationView view{ { live.control, live.campaign, live.scripts, *map, live.battle }, *content };

    CHECK(world::valid(0, 0));
    CHECK_FALSE(world::validEntrance(0, 0));
    CHECK_FALSE(world::interior(0, 0));

    CHECK(world::validEntrance(world::last, 1));
    CHECK_FALSE(world::interior(world::last, 1));
    map->inShip = 1;
    for (const int edge : { -1, 0, world::last, world::side })
    {
        CAPTURE(edge);
        const auto step = evaluateWorldStep(view, 1, edge);

        CHECK_FALSE(step.passable);
        CHECK(step.inShip);
        CHECK_FALSE(worldPathTilePassable(view, edge, 1));
    }

    const int x = 1, y = world::last - 1;
    map->entrance[x][y] = -1;
    content->earth[x][y] = 358;
    const auto water = evaluateWorldStep(view, x, y);

    CHECK(water.passable);
    CHECK(water.inShip);
    CHECK(worldPathTilePassable(view, x, y));
    content->earth[x][y] = 612;
    const auto blocked = evaluateWorldStep(view, x, y);

    CHECK_FALSE(blocked.passable);
    CHECK(blocked.inShip);
    CHECK_FALSE(worldPathTilePassable(view, x, y));
    content->earth[x][y] = 0;
    content->surface[x][y] = 1692;
    const auto land = evaluateWorldStep(view, x, y);

    CHECK(land.passable);
    CHECK_FALSE(land.inShip);
    CHECK_FALSE(worldPathTilePassable(view, x, y));
    content->surface[x][y] = 0;
    map->entrance[x][y] = 0;

    CHECK_FALSE(worldPathTilePassable(view, x, y));
    CHECK(canSteerOnWorld(view, x, y));
}

TEST_CASE("A building click finds a door on the same building", "[travel]")
{
    Game game;
    const auto& live = game.state();
    auto content = std::make_unique<GameContent>();
    auto map = std::make_unique<ExplorationData>();
    const ExplorationView view{ { live.control, live.campaign, live.scripts, *map, live.battle }, *content };
    for (auto& row : map->entrance) std::ranges::fill(row, -1);
    auto checkTarget = [&](int x, int y)
    {
        const auto target = worldWalkTarget(view, { 1, 1 });
        REQUIRE(target);
        CHECK(target->x == x);
        CHECK(target->y == y);
    };
    checkTarget(1, 1);
    content->buildX[1][1] = 2;
    content->buildY[1][1] = 3;
    map->entrance[1][2] = 0;
    checkTarget(2, 3);    // The neighboring door belongs to a different building.
    content->buildX[2][2] = 2;
    content->buildY[2][2] = 3;
    map->entrance[2][2] = 1;
    checkTarget(2, 2);
    map->entrance[1][1] = 2;
    checkTarget(1, 1);
    map->entrance[1][1] = -1;
    content->buildX[1][1] = world::side;
    CHECK_FALSE(worldWalkTarget(view, { 1, 1 }));
    CHECK_FALSE(worldWalkTarget(view, { -1, 1 }));
}

struct BattleBoard
{
    BattleData board;

    BattleBoard()
    {
        for (auto& row : board.battleField[battle::Actors]) std::ranges::fill(row, -1);
    }

    TBattleRole& place(int x, int y, BattleTeam team = BattleTeam::Party)
    {
        const int id = board.battleRoleCount++;
        auto& actor = board.battleRoles[id];
        actor.Team = team;
        actor.X = x;
        actor.Y = y;
        board.battleField[battle::Actors][x][y] = id;
        return actor;
    }
};

TEST_CASE_METHOD(
    BattleBoard, "Battle terrain distinguishes packed water tiles and buildings from open ground", "[battle]")
{
    auto& ground = board.battleField[scene::Ground][0][0];
    for (const int word : { 358, 381, 448, 464, 522, 1022, 1324, 1348 })
    {
        CAPTURE(word);
        ground = word;
        CHECK_FALSE(battleTerrainPassable(board, 0, 0));
    }
    for (const int word : { 0, 356, 382, 466, 524, 1024, 1350 })
    {
        CAPTURE(word);
        ground = word;
        CHECK(battleTerrainPassable(board, 0, 0));
    }
    board.battleField[scene::Building][0][0] = 1;
    CHECK_FALSE(battleTerrainPassable(board, 0, 0));
    CHECK_FALSE(battleTerrainPassable(board, -1, 0));
    CHECK_FALSE(battleTerrainPassable(board, 0, scene::side));
}

TEST_CASE_METHOD(BattleBoard, "Only living occupants block movement and enemy contact stops a route", "[battle]")
{
    place(0, 0).Step = 2;
    auto& other = place(1, 1);
    const auto ally = BattleSelection::movement(board, 0);
    CHECK(ally.distance[1][1] < 0);
    CHECK(ally.distance[2][0] == 2);
    CHECK(ally.adjacent[1][0] == 0);

    other.Team = BattleTeam::Enemy;
    const auto enemy = BattleSelection::movement(board, 0);
    CHECK(enemy.distance[1][1] < 0);
    CHECK(enemy.distance[1][0] == 1);
    CHECK(enemy.adjacent[1][0] == 1);
    CHECK(enemy.distance[2][0] < 0);

    other.Dead = 1;
    const auto fallen = BattleSelection::movement(board, 0);
    CHECK(fallen.distance[1][1] == 2);
    CHECK(fallen.distance[2][0] == 2);
    CHECK(fallen.adjacent[1][0] == 0);
    place(0, 1, BattleTeam::Enemy);
    CHECK(BattleSelection::movement(board, 0).distance[2][0] == 2);
}

TEST_CASE_METHOD(
    BattleBoard, "Later movement stays inside the original range without changing the live board", "[battle]")
{
    auto& actor = place(1, 0);
    actor.Step = 2;
    board.battleField[scene::Ground][2][0] = 358;
    board.battleField[scene::Building][1][1] = 1;
    const auto first = BattleSelection::movement(board, 0);
    CHECK(first.distance[0][1] == 2);
    CHECK(first.initialRange[0][1] == 2);
    CHECK(first.distance[1][1] < 0);
    CHECK(first.distance[2][0] < 0);
    CHECK(board.battleField[battle::Selection][0][1] == 0);
    CHECK(board.battleField[battle::InitialRange][0][1] == 0);

    actor.Acted = BattleTurn::Moved;
    board.battleField[battle::InitialRange][0][1] = -1;
    const auto later = BattleSelection::movement(board, 0);
    CHECK(later.distance[0][0] == 1);
    CHECK(later.distance[0][1] < 0);
    CHECK(later.initialRange[0][1] == -1);
    CHECK(board.battleField[battle::Selection][0][0] == 0);
}

TEST_CASE_METHOD(
    BattleBoard, "Battle targeting uses distance while status inspection uses occupied squares", "[battle]")
{
    constexpr int edge = scene::last;
    auto& actor = place(edge, edge);
    place(edge - 2, edge - 1, BattleTeam::Enemy);
    board.battleField[scene::Building][edge - 1][edge] = 1;
    const auto targets = BattleSelection::targets(board, 0, 2);
    CHECK(targets.distance[edge][edge] == 0);
    CHECK(targets.distance[edge - 1][edge] == 0);
    CHECK(targets.distance[edge - 1][edge - 1] == 0);
    CHECK(targets.distance[edge - 2][edge - 1] < 0);
    const auto occupied = BattleSelection::occupied(board);
    CHECK(occupied.distance[edge][edge] == 0);
    CHECK(occupied.distance[edge - 1][edge] < 0);
    CHECK(occupied.distance[edge - 2][edge - 1] == 0);

    CHECK(BattleSelection::targets(board, -1, 2).distance[edge][edge] < 0);
    CHECK(BattleSelection::movement(board, board.battleRoleCount).distance[0][0] < 0);
    actor.X = scene::side;
    CHECK(BattleSelection::targets(board, 0, 2).distance[edge][edge] < 0);
    CHECK(BattleSelection::movement(board, 0).distance[edge][edge] < 0);
}

TEST_CASE("Attack effects stop at the board edges", "[gameplay]")
{
    constexpr BattlePosition origin{ 1, 2 }, aim{ 0, 2 };
    auto mask = [=](AttackArea area)
    {
        return buildBattleEffectMask(123, origin, aim, area, 3, 1);
    };
    auto hits = [](const BattleEffectMask& effect)
    {
        int count = 0;
        for (const auto& row : effect.cells)
            for (auto delay : row) count += delay > 0;
        return count;
    };
    const auto point = mask(AttackArea::Point);

    CHECK(hits(point) == 1);
    CHECK(point.cells[aim.x][aim.y] == 1);
    const auto line = mask(AttackArea::Line);

    CHECK(hits(line) == 1);
    CHECK(line.cells[aim.x][aim.y] == 2);
    const auto cross = mask(AttackArea::Cross);

    // Cross arms originate at the caster, with two delay units per tile.
    CHECK(hits(cross) == 9);
    CHECK(cross.cells[origin.x][origin.y] == 0);
    CHECK(cross.cells[4][2] == 6);
    CHECK(cross.cells[1][0] == 4);
    CHECK(cross.cells[1][5] == 6);
    CHECK(cross.cells[0][2] == 2);
    const auto square = mask(AttackArea::Square);

    CHECK(hits(square) == 6);
    CHECK(square.cells[0][1]);
    CHECK(square.cells[1][3]);
    CHECK(square.cells[2][2] == 0);
    UNSCOPED_INFO("ignore off-board aim");
    REQUIRE(!hits(buildBattleEffectMask(123, origin, { -1, 2 }, AttackArea::Point, 1)));
}

TEST_CASE("Chinese conversion selects each dictionary from the game or common directory", "[text]")
{
    dragon_test::Scratch scratch;
    const auto local = scratch.dir / "local", common = scratch.dir / "shared";
    auto content = std::make_unique<GameContent>();
    content->appPath = local.generic_string() + "/";
    content->appPathCommon = common.generic_string() + "/";
    ChineseConversion names(*content, ChineseConversion::Target::Traditional);
    ChineseConversion labels(*content, ChineseConversion::Target::Simplified);
    std::filesystem::create_directories(local / "cc");
    std::filesystem::create_directories(common / "cc");
    auto write = [](const std::filesystem::path& path, const char* text)
    {
        std::ofstream out(path, std::ios::binary);
        REQUIRE((out << text).good());
    };
    write(common / "cc/STCharacters.txt", "侠\tshared\n");
    write(local / "cc/STCharacters.txt", "侠\t俠\n");
    write(common / "cc/STPhrases.txt", "后山\t後山\n");
    write(common / "cc/TSCharacters.txt", "俠\t侠\n");
    CHECK(names.convert("侠 / 后山") == "俠 / 後山");
    CHECK(labels.convert("俠 / 後山") == "侠 / 後山");
    write(local / "cc/STCharacters.txt", "侠\tnew\n");
    CHECK(names.convert("侠") == "俠");
    ChineseConversion fresh(*content, ChineseConversion::Target::Traditional);
    CHECK(fresh.convert("侠") == "new");
}

TEST_CASE("Script pages count instructions across variable word widths and enforce the search limit", "[script]")
{
    auto content = std::make_unique<GameContent>();
    auto& bytes = content->scriptBytes;
    auto word = [&](int16_t value)
    {
        bytes.push_back(uint8_t(value));
        bytes.push_back(uint8_t(value >> 8));
    };
    for (int i = 0; i < inspection::maxPageSize; ++i) word(event::Refresh);
    word(event::GiveItem);
    word(7);
    word(2);
    word(event::Return);
    content->scriptOffsets = { int(bytes.size()) };
    Game game(std::move(content));
    const auto first = inspectScript(game.view(), 0, 0, inspection::maxPageSize);
    REQUIRE(first.instructions.size() == inspection::maxPageSize);
    const auto last = inspectScript(game.view(), 0, int(first.instructions.size()));
    CHECK(last.total == first.total);
    REQUIRE(last.instructions.size() == 2);
    CHECK(last.instructions.front().args == std::vector<int>{ 7, 2 });
    CHECK(last.instructions.back().pc == last.instructions.front().pc + event::width(event::GiveItem));
    CHECK(inspectScript(game.view(), 0, last.total).instructions.empty());
    for (int limit : { 0, inspection::maxPageSize + 1 })
    {
        CAPTURE(limit);
        CHECK_THROWS_AS(inspectScript(game.view(), 0, 0, limit), std::runtime_error);
        CHECK_THROWS_AS(searchRecords(game.view(), RecordQuery{ .limit = limit }), std::runtime_error);
    }
    CHECK_THROWS_AS(inspectScript(game.view(), 0, -1), std::runtime_error);
}

TEST_CASE("Script and dialogue records validate byte ranges", "[gameplay]")
{
    auto content = std::make_unique<GameContent>();
    content->scriptBytes = { 0x34, 0x12, 0xff, 0xff, 7, 0 };
    content->scriptOffsets = { 4, 4, 6 };
    auto words = content->scriptWords(0);

    // Decode signed words and empty records by byte offset.
    REQUIRE(words == std::vector<int16_t>{ 0x1234, -1 });
    CHECK(content->scriptWords(1).empty());
    CHECK(content->scriptWords(2) == std::vector<int16_t>{ 7 });
    words[0] = 42;
    UNSCOPED_INFO("script patches must stay local to one invocation");
    REQUIRE(content->scriptWords(0)[0] == 0x1234);
    REQUIRE_THROWS_AS(content->scriptWords(-1), std::runtime_error);
    REQUIRE_THROWS_AS(content->scriptWords(3), std::runtime_error);
    for (int end : { 2, 5, 8 })
    {
        CAPTURE(end);
        content->scriptOffsets[1] = end;
        UNSCOPED_INFO("reject descending, odd or oversized script ranges");
        REQUIRE_THROWS_AS(content->scriptWords(1), std::runtime_error);
    }
    content->talkBytes = { 0x81, 0xff, 0x00 };
    content->talkOffsets = { 1, 3 };
    const auto bytes = content->dialogueRecord(1);

    // Dialogue records preserve byte alignment and terminators.
    REQUIRE(bytes.size() == 2);
    CHECK(bytes[0] == 0xff);
    CHECK(bytes[1] == 0);
    content->talkOffsets[0] = -1;
    REQUIRE_THROWS_AS(content->dialogueRecord(1), std::runtime_error);
}

// Feed literal DOS words through the same invocation and answer paths as a
// loaded campaign. The tests deliberately do not build programs with the
// interpreter's opcode or width constants.
struct ScriptFixture : Fixture
{
    GameControlData control;
    ScriptData data;
    ExplorationData map;
    BattleData combat;
    GameplayInputs inputs{ 123 };
    GameView view{ { control, campaign.view(), data, map, combat, random.state() }, *content };
    Exploration exploration{ map, view, campaign, events };
    BattleSystem battle{ combat, view, data.scriptContinuation, campaign, random, events };
    ScriptMachine machine{ data, view, campaign, random, events, exploration, battle, inputs };

    void start(std::initializer_list<int16_t> words)
    {
        machine.reset();
        events.clear();
        content->scriptBytes.clear();
        for (uint16_t word : words)
        {
            content->scriptBytes.push_back(uint8_t(word));
            content->scriptBytes.push_back(uint8_t(word >> 8));
        }
        content->scriptOffsets = { int(content->scriptBytes.size()) };
        machine.invoke({ 0 });
    }

    void advance()
    {
        for (int budget = 0; budget < 64; ++budget)
            if (!machine.advance().advanced) return;
        throw std::runtime_error("Synthetic script did not stop or request input");
    }

    template <class Decision> uint64_t prompt() const
    {
        const auto* pending = std::get_if<Decision>(&data.scriptContinuation.decision);
        UNSCOPED_INFO("expected a script prompt");
        REQUIRE(pending != nullptr);
        return pending->id;
    }
};

TEST_CASE("Balanced AI rolls only for resources below the threshold and stops after one item", "[battle]")
{
    auto f = std::make_unique<ScriptFixture>();
    auto data = std::make_unique<CampaignData>();
    auto& role = data->roles[1];
    role.MaxHP = role.MaxMP = 100;
    role.CurrentMP = 1;
    role.PhyPower = 10;
    data->inventory = { { 1, 1 }, { 2, 1 }, { 3, 1 } };
    for (int id : { 1, 2, 3 }) data->items[id].ItemType = ItemCategory::Consumable;
    data->items[1].AddCurrentHP = 25;
    data->items[2].AddCurrentMP = 25;
    data->items[3].AddPhyPower = 25;

    // With this seed the first roll misses and the second succeeds.
    f->random.seed(123);
    auto expected = f->random;
    expected.next();
    expected.next();
    bool recoverMp = false;
    SECTION("Critical HP gets the first roll and MP gets the second")
    {
        role.CurrentHP = 19;
        recoverMp = true;
    }
    SECTION("At exactly one fifth HP the second roll is for stamina") { role.CurrentHP = 20; }
    f->campaign.restore(std::move(*data));
    auto& board = f->combat;
    board.battleRoleCount = 1;
    auto& actor = board.battleRoles[0];
    actor.rnum = 1;
    actor.Auto = 1;
    actor.AutoMode = BattleStrategy::Balanced;
    board.battleControl.emplace().stage = BattleControlStage::Actor;
    REQUIRE(f->battle.advanceBattleControl());
    const auto& campaign = f->campaign.view();
    CHECK(actor.Acted == BattleTurn::Complete);
    CHECK(campaign.itemQuantity(1) == 1);
    CHECK(campaign.itemQuantity(2) == (recoverMp ? 0 : 1));
    CHECK(campaign.itemQuantity(3) == (recoverMp ? 1 : 0));
    CHECK(campaign.roles[1].CurrentMP == (recoverMp ? 26 : 1));
    CHECK(campaign.roles[1].PhyPower == (recoverMp ? 10 : 35));
    CHECK(f->random.state() == expected.state());
}

TEST_CASE("Attack animations use the first affected enemy and each preceding group of poses", "[battle]")
{
    auto f = std::make_unique<ScriptFixture>();
    auto data = std::make_unique<CampaignData>();
    auto& role = data->roles[1];
    role.AmiFrameNum[0] = 3;
    role.AmiFrameNum[2] = 2;
    role.AmiFrameNum[4] = 5;
    role.SoundDelay[4] = 3;
    data->magics[1].SoundNum = 73;
    f->campaign.restore(std::move(*data));

    auto& board = f->combat;
    board.battleRoleCount = 2;
    auto& actor = board.battleRoles[0];
    actor.rnum = 1;
    board.battleCursorX = actor.X = 4;
    board.battleCursorY = actor.Y = 8;
    f->battle.setAim(4, 11);
    auto& enemy = board.battleRoles[1];
    enemy.Team = BattleTeam::Enemy;
    enemy.X = 6;
    enemy.Y = 6;
    board.battleField[battle::Effect][enemy.X][enemy.Y] = 1;
    f->battle.prepareBattleActionAnimation(0, 4, 1);
    CHECK(actor.Face == facing::PositiveX);
    REQUIRE(f->events.size() == 1);
    const auto& animation = std::get<BattleActionAnimationEvent>(f->events.front());
    REQUIRE(animation.style == 4);
    const auto& recorded = animation.scene.actors.at(animation.actor).role;
    const auto classic = actionTimeline(recorded.AmiFrameNum, animation.style, actor.Face, recorded.SoundDelay[4]);
    CHECK(classic.begin == 35);    // 20 preceding frames, then three five-frame directions.
    CHECK(classic.end == 39);
    CHECK(classic.soundAt == 37);
    CHECK(animation.sound == 73);
    CHECK(actor.Pic == classic.end);
    const std::array<int16_t, animationGroups> numbered{ 0, 0, 10, 0, 10 };
    const auto hd = actionTimeline(numbered, animation.style, actor.Face, recorded.SoundDelay[4]);
    CHECK(hd.begin == 70);
    CHECK(hd.end == 79);
    CHECK(hd.soundAt == 72);
    CHECK(actionTimeline(numbered, 1, actor.Face, 0).end == -1);

    enemy.Dead = 1;
    f->battle.prepareBattleActionAnimation(0, 1);
    CHECK(actor.Face == facing::PositiveY);
    CHECK(f->events.size() == 1);
    f->battle.setAim(actor.X, actor.Y);
    f->battle.prepareBattleActionAnimation(0, 1);
    CHECK(actor.Face == facing::PositiveY);
    CHECK_THROWS_AS(f->battle.prepareBattleActionAnimation(0, animationGroups), std::runtime_error);
    CHECK_THROWS_AS(f->battle.prepareBattleActionAnimation(board.battleRoleCount, 0), std::runtime_error);
}

TEST_CASE("A script shop charges money and stock only for a delivered item", "[gameplay][script]")
{
    auto f = std::make_unique<ScriptFixture>();
    auto data = std::make_unique<CampaignData>();
    f->content->moneyId = 1;
    f->content->talkOffsets.resize(3000);    // Empty synthetic dialogue records.
    auto expectedRandom = f->random;
    const int shop = expectedRandom.next() % 5;
    const int slot = shopSlots - 1;
    auto& stock = data->shops[shop];
    stock.Amount[slot] = 1;
    stock.Item[slot] = 7;
    stock.Price[slot] = 10;
    data->inventory = { { 1, 12 }, { } };
    int answer = 0;
    bool bought = false, full = false;
    SECTION("The first visible option buys the last stocked slot") { bought = true; }
    SECTION("Cancel leaves the offer intact") { answer = -1; }
    SECTION("The player cannot afford the item") { data->inventory[0].Amount = 9; }
    SECTION("The last slot already holds another item")
    {
        data->inventory[1] = { 2, 1 };
        full = true;
    }
    SECTION("The purchased stack is already at the word limit")
    {
        data->inventory[1] = { 7, std::numeric_limits<int16_t>::max() };
        full = true;
    }
    const int money = data->itemQuantity(1), items = data->itemQuantity(7);
    f->campaign.restore(std::move(*data));
    f->start({ event::Shop, event::Return });
    f->advance();
    auto choice = f->prompt<ScriptChoiceDecision>();
    f->events.clear();
    REQUIRE(f->machine.answer(AnswerScriptChoice{ choice, answer }).accepted);
    const auto& records = f->campaign.view();
    CHECK(records.itemQuantity(1) == money - (bought ? 10 : 0));
    CHECK(records.itemQuantity(7) == items + int(bought));
    CHECK(records.shops[shop].Amount[slot] == (bought ? 0 : 1));
    CHECK(f->random.state() == expectedRandom.state());
    if (full)
    {
        REQUIRE_FALSE(f->events.empty());
        CHECK(std::holds_alternative<ScriptNoticeEvent>(f->events.front()));
    }
    CHECK(std::ranges::count_if(f->events,
              [](const auto& cue)
              {
                  return std::holds_alternative<ItemChangeEvent>(cue);
              })
        == int(bought));
    f->advance();
    CHECK(f->data.scriptContinuation.frames.empty());
}

TEST_CASE("Tournament wins advance through all opponent pairs and give one reward", "[gameplay][script]")
{
    auto f = std::make_unique<ScriptFixture>();
    f->content->talkOffsets.resize(3000);
    f->control.location = GameLocation::Scene;
    f->combat.battleResult = BattleResult::Win;
    f->start({ event::Tournament, event::Return });
    int round = 0;
    for (int step = 0; step < 100; ++step)
    {
        const auto result = f->machine.advance();
        if (!result.advanced) break;
        if (const auto* request = std::get_if<ScriptBattleRequest>(&result.control))
        {
            CAPTURE(round, request->battle);
            const int first = 102 + 2 * round;
            CHECK((request->battle == first || request->battle == first + 1));
            ++round;
        }
    }
    CHECK(round == 15);
    CHECK(f->campaign.view().itemQuantity(143) == 1);
    CHECK(f->data.scriptContinuation.frames.empty());
}

TEST_CASE("Event edits preserve untouched channels and move the map marker", "[gameplay][script]")
{
    auto f = std::make_unique<ScriptFixture>();
    auto data = std::make_unique<CampaignData>();
    data->sceneAmount = 2;
    data->sceneEvents[1][3] = { 1, 12, 13, 14, 15, 80, 84, 78, 1, 6, 4 };
    data->sceneTiles[1][scene::Event][4][6] = 3;
    f->campaign.restore(std::move(*data));
    f->map.currentScene = 1;
    f->control.currentEvent = 3;
    // Use the current scene and slot. Clear talk, leave item untouched,
    // replace step and picture, then move to (9, 8) in DOS Y/X order.
    f->start({ 3, -2, -2, -2, -2, 0, -2, 21, 100, 104, 98, 2, 8, 9, 7 });
    f->advance();
    const auto& record = f->campaign.view().sceneEvents[1][3];
    const auto& map = f->campaign.view().sceneTiles[1][scene::Event];
    CHECK(record == scene::EventRecord{ 1, 12, 0, 14, 21, 100, 104, 98, 2, 8, 9 });
    CHECK(map[4][6] == -1);
    CHECK(map[9][8] == 3);

    // Direct invocation without a current event must not touch another slot.
    f->control.currentEvent = -1;
    f->start({ 3, 1, -2, 1, 0, 6, 7, 8, 9, 9, 9, 0, 8, 9, 7 });
    f->advance();
    CHECK(map[9][8] == 3);
    CHECK(record[scene::EventItemScript] == 14);

    f->start({ 3, 1, 200, 1, 0, 6, 7, 8, 9, 9, 9, 0, 8, 9, 7 });
    REQUIRE_THROWS_AS(f->advance(), std::runtime_error);
    CHECK(map[9][8] == 3);
}

TEST_CASE("Reputation installs the DOS event once on crossing above 200", "[gameplay][script]")
{
    auto f = std::make_unique<ScriptFixture>();
    const auto& state = f->campaign.view();
    const auto& record = state.sceneEvents[70][11];
    f->start({ 56, 200, 7 });
    f->advance();
    CHECK(record == scene::EventRecord{ });
    f->start({ 56, 1, 7 });
    f->advance();
    CHECK(record == scene::EventRecord{ 0, 11, 0x3a4, -1, -1, 0x1f20, 0x1f20, 0x1f20, 0, 18, 21 });
    CHECK(state.sceneTiles[70][scene::Event][21][18] == 11);
    // A later gain must preserve any script edits made in the meantime.
    f->start({ 26, 70, 11, 1, 0, 0, 56, 2, 7 });
    f->advance();
    CHECK(state.roles[0].Repute == 203);
    CHECK(record[scene::EventTalkScript] == 933);
}

TEST_CASE("Open scenes preserves the four DOS access exceptions and later maps", "[gameplay][script]")
{
    auto f = std::make_unique<ScriptFixture>();
    for (int id : { 0, 100, 101 }) f->campaign.setSceneEntryCondition(id, SceneAccess::Locked);
    f->start({ 54, 7 });
    f->advance();
    const auto& scenes = f->campaign.view().scenes;
    for (int id : { 0, 100 }) CHECK(scenes[id].EnCondition == SceneAccess::Open);
    for (int id : { 2, 38 }) CHECK(scenes[id].EnCondition == SceneAccess::SpeedGate);
    for (int id : { 75, 80, 101 }) CHECK(scenes[id].EnCondition == SceneAccess::Locked);
}

TEST_CASE("DOS 50 distinguishes extensions from a five-item branch at the operand boundary", "[gameplay][script]")
{
    auto f = std::make_unique<ScriptFixture>();
    auto data = std::make_unique<CampaignData>();
    data->inventory = { { 129, 1 }, { 2, 1 }, { 3, 1 }, { 4, 1 }, { 5, 0 } };
    f->campaign.restore(std::move(*data));
    f->start({ 50, 128, 2, 3, 4, 5, 0, 8,                       // Unsupported extension, no jump.
        50, 0, 1, 10, 0, 0, 0, 0, 50, 129, 2, 3, 4, 5, 8, 0,    // All five slots exist, including an empty stack.
        50, 0, 2, 20, 0, 0, 0, 0, 50, 129, 2, 3, 4, 6, 8, 0,    // Missing the fifth slot.
        50, 0, 3, 30, 0, 0, 0, 0, 7 });
    f->advance();
    CHECK(f->data.x50[1] == 10);
    CHECK(f->data.x50[2] == 0);
    CHECK(f->data.x50[3] == 30);
}

TEST_CASE("Script walks decode Y before X for the player, camera and animation", "[gameplay][script]")
{
    auto f = std::make_unique<ScriptFixture>();
    f->start({ 30, 4, 7, 4, 11, 7 });
    f->advance();
    CHECK(f->map.sceneX == 11);
    CHECK(f->map.sceneY == 4);
    CHECK(f->map.cameraX == 11);
    CHECK(f->map.cameraY == 4);
    CHECK(f->map.sceneFacing == facing::PositiveX);
    const auto animation = std::ranges::find_if(f->events,
        [](const auto& event)
        {
            return std::holds_alternative<SceneAnimationEvent>(event);
        });
    REQUIRE(animation != f->events.end());
    const auto& walk = std::get<SceneAnimationEvent>(*animation);
    CHECK(walk.fromX == 7);
    CHECK(walk.fromY == 4);
    CHECK(walk.toX == 11);
    CHECK(walk.toY == 4);
}

TEST_CASE("Only map pictures use doubled IDs in the script overlay instruction", "[gameplay][script]")
{
    auto f = std::make_unique<ScriptFixture>();
    f->start({ 50, 41, 0, 0, 12, 40, 81, 0,    // Map, including an odd animation step.
        50, 41, 0, 1, 12, 40, 81, 0,           // Portrait.
        50, 41, 0, 2, 12, 40, 81, 0, 7 });     // PNG.
    f->advance();
    std::vector<ScriptPictureEvent> pictures;
    for (const auto& event : f->events)
        if (const auto* picture = std::get_if<ScriptPictureEvent>(&event)) pictures.push_back(*picture);
    REQUIRE(pictures.size() == 3);
    CHECK(pictures[0].kind == ScriptPictureKind::Map);
    CHECK(pictures[0].picture == 40);
    CHECK(pictures[1].kind == ScriptPictureKind::Portrait);
    CHECK(pictures[1].picture == 81);
    CHECK(pictures[2].kind == ScriptPictureKind::Png);
    CHECK(pictures[2].picture == 81);
}

TEST_CASE("Gate animation advances three event strips together and retains the final half step", "[gameplay][script]")
{
    auto f = std::make_unique<ScriptFixture>();
    f->start({ 57, 7 });
    f->advance();
    CHECK(f->map.sceneRolePic == 3844);
    const auto& events = f->campaign.view().sceneEvents[0];
    CHECK(events[2][scene::EventPicture] == 7747);
    CHECK(events[3][scene::EventPicture] == 7805);
    CHECK(events[4][scene::EventPicture] == 7863);
    CHECK(events[4][scene::EventFirstFrame] == 0);
    CHECK(events[4][scene::EventLastFrame] == 0);
}

TEST_CASE("Script decisions resume at the next instruction or branch", "[gameplay][script]")
{
    auto f = std::make_unique<ScriptFixture>();
    const auto& frames = f->data.scriptContinuation.frames;
    const auto& vars = f->data.x50;
    f->start({ 11, 8, 0,                                        // Yes skips the first store.
        50, 0, 20, 1, 0, 0, 0, 0, 50, 51, 21, 0, 0, 0, 0, 0,    // Read number, then key.
        50, 35, 22, 0, 0, 0, 0, 0, 50, 0, 23, 3, 0, 0, 0, 0, 7 });
    f->advance();
    const auto choice = f->prompt<ScriptChoiceDecision>();
    UNSCOPED_INFO("reject invalid option");
    REQUIRE(!f->machine.answer(AnswerScriptChoice{ choice, 2 }).accepted);
    f->advance();

    CHECK(f->prompt<ScriptChoiceDecision>() == choice);
    CHECK(vars[20] == 0);
    UNSCOPED_INFO("take yes branch");
    REQUIRE(f->machine.answer(AnswerScriptChoice{ choice, 1 }).accepted);
    f->advance();
    const auto number = f->prompt<ScriptNumberDecision>();
    UNSCOPED_INFO("reject stale input");
    REQUIRE(!f->machine.answer(AnswerScriptNumber{ choice, 9 }).accepted);
    UNSCOPED_INFO("accept number");
    REQUIRE(f->machine.answer(AnswerScriptNumber{ number, 42 }).accepted);
    f->advance();
    const auto key = f->prompt<ScriptChoiceDecision>();
    UNSCOPED_INFO("accept signed key");
    REQUIRE(f->machine.answer(AnswerScriptKey{ key, -2 }).accepted);
    f->advance();

    CHECK(frames.empty());
    CHECK(vars[20] == 0);
    CHECK(vars[21] == 42);
    CHECK(vars[22] == -2);
    CHECK(vars[23] == 3);
}

TEST_CASE("Script key choices map their visible labels to the original DOS words", "[gameplay][script]")
{
    auto f = std::make_unique<ScriptFixture>();
    const std::pair<const char*, int> keys[]{ { "Enter", 13 }, { "Escape", 27 }, { "Left", 154 }, { "Right", 156 },
        { "Up", 158 }, { "Down", 152 }, { "Y", 'y' }, { "N", 'n' } };
    for (const auto& [label, word] : keys)
    {
        CAPTURE(label);
        f->start({ 50, 35, 2, 0, 0, 0, 0, 0, 7 });
        f->advance();
        const auto key = f->prompt<ScriptChoiceDecision>();
        const auto& labels = std::get<ScriptChoiceDecision>(f->data.scriptContinuation.decision).options;
        const auto option = std::ranges::find(labels, label);
        REQUIRE(option != labels.end());
        REQUIRE(f->machine.answer(AnswerScriptChoice{ key, int(option - labels.begin()) }).accepted);
        CHECK(f->data.x50[2] == word);
    }
    f->start({ 50, 35, 3, 0, 0, 0, 0, 0, 7 });
    f->advance();
    const auto key = f->prompt<ScriptChoiceDecision>();
    CHECK_FALSE(f->machine.answer(AnswerScriptKey{ key, 32768 }).accepted);
    CHECK_FALSE(f->machine.answer(AnswerScriptKey{ key, -32769 }).accepted);
    REQUIRE(f->machine.answer(AnswerScriptChoice{ key, -1 }).accepted);
    CHECK(f->data.x50[3] == 27);
}

TEST_CASE("Script arithmetic keeps signed division and comparison flag semantics", "[gameplay][script]")
{
    auto f = std::make_unique<ScriptFixture>();
    f->start({ 50, 0, 1, -8, 0, 0, 0, 0,    // x[1] = -8
        50, 3, 0, 3, 2, 1, 2, 0,            // Signed division
        50, 3, 0, 5, 3, 1, 2, 0,            // Unsigned dividend
        50, 3, 0, 4, 2, 1, 0, 0,            // A zero divisor leaves the destination unchanged.
        50, 4, 0, 0, 1, 0, 0, 0, 7 });      // -8 < 0
    f->advance();
    CHECK(f->data.x50[2] == -4);
    CHECK(f->data.x50[3] == 32764);
    CHECK(f->data.x50[0x7000] == 0);
    f->start({ 50, 4, 0, 3, 1, 0, 0, 0, 7 });    // 0 != 0
    f->advance();
    CHECK(f->data.x50[0x7000] == 1);
}

TEST_CASE("DOS record instructions address either byte of a packed word", "[gameplay][script]")
{
    auto f = std::make_unique<ScriptFixture>();
    // A scene record is 52 bytes. Slot 200 is addressable even with no scenes loaded.
    f->start({ 50, 16, 0, 2, 200, 51, 123, 0, 50, 17, 0, 2, 200, 50, 1, 0, 7 });
    f->advance();
    CHECK(f->campaign.view().scenes[200].JumpX2 == 123);
    CHECK(f->data.x50[1] == 123);
    f->start({ 50, 16, 0, 2, -1, 0, 99, 0, 7 });    // Negative record IDs are ignored.
    CHECK_NOTHROW(f->advance());
    f->start({ 50, 17, 0, 2, 201, 0, 1, 0, 7 });
    CHECK_THROWS_AS(f->advance(), std::runtime_error);
    f->start({ 50, 16, 0, 2, 200, 52, 99, 0, 7 });
    CHECK_THROWS_AS(f->advance(), std::runtime_error);
    f->start({ 50, 17, 0, 2, 0, -1, 1, 0, 7 });
    CHECK_THROWS_AS(f->advance(), std::runtime_error);
}

TEST_CASE(
    "Script maps have separate capacity from scene records and store tiles in Y/X operand order", "[gameplay][script]")
{
    auto f = std::make_unique<ScriptFixture>();
    f->start({ 17, 400, 1, 63, 7, 42, 50, 24, 0, 400, 1, 63, 7, 1, 50, 23, 0, 400, 5, 7, 63, 90, 50, 21, 0, 400, 199,
        10, 12, 0, 50, 22, 0, 400, 199, 10, 2, 0, 7 });
    f->advance();
    const auto& state = f->campaign.view();
    CHECK(state.sceneTiles[400][scene::Building][7][63] == 42);
    CHECK(state.sceneTiles[400][scene::UpperElevation][63][7] == 90);
    CHECK(state.sceneEvents[400][199][scene::EventX] == 12);
    CHECK(f->data.x50[1] == 42);
    CHECK(f->data.x50[2] == 12);
    f->start({ 17, 401, 1, 0, 0, 1, 7 });
    CHECK_THROWS_AS(f->advance(), std::runtime_error);
    f->start({ 17, 0, 6, 0, 0, 1, 7 });
    CHECK_THROWS_AS(f->advance(), std::runtime_error);
    f->start({ 50, 23, 0, 400, 0, 64, 0, 1, 7 });
    CHECK_THROWS_AS(f->advance(), std::runtime_error);
    f->start({ 50, 21, 0, 400, 200, 0, 12, 0, 7 });
    CHECK_THROWS_AS(f->advance(), std::runtime_error);
    f->start({ 50, 22, 0, -1, 0, 0, 2, 0, 7 });
    CHECK_THROWS_AS(f->advance(), std::runtime_error);
}

TEST_CASE("Battle scripts use actor byte offsets and whole effect rectangles", "[gameplay][script]")
{
    auto f = std::make_unique<ScriptFixture>();
    f->start({ 50, 31, 0, 199, 14, 2, 0, 0, 50, 30, 0, 199, 15, 1, 0, 0, 50, 46, 0, 62, 61, 2, 3, 99, 7 });
    f->advance();
    CHECK(f->combat.battleRoles[199].Acted == BattleTurn::Moved);
    CHECK(f->data.x50[1] == 2);
    const auto& effect = f->combat.battleField[battle::Effect];
    CHECK(effect[62][61] == 99);
    CHECK(effect[63][63] == 99);
    f->start({ 50, 31, 0, 200, 0, 1, 0, 0, 7 });
    CHECK_THROWS_AS(f->advance(), std::runtime_error);
    f->start({ 50, 46, 0, 63, 63, 2, 1, 0, 7 });
    CHECK_THROWS_AS(f->advance(), std::runtime_error);
    CHECK(effect[63][63] == 99);
}

TEST_CASE("DOS inventory addresses select two words per slot and respect the loaded inventory", "[gameplay][script]")
{
    auto f = std::make_unique<ScriptFixture>();
    auto data = std::make_unique<CampaignData>();
    data->inventory = { { 5, 2 }, { 6, 3 } };
    f->campaign.restore(std::move(*data));
    constexpr int16_t low = int16_t(0xfe2c), high = 0x18;
    f->start({ 50, 25, 0, 0, low, high, 8, 5, 50, 25, 0, 0, low, high, 9, 6, 50, 26, 0, 0, low, high, 1, 4, 50, 26, 0,
        0, low, high, 2, 7, 7 });
    f->advance();
    CHECK(f->campaign.view().inventory[1].Number == 8);
    CHECK(f->campaign.view().inventory[1].Amount == 9);
    CHECK(f->data.x50[1] == 8);
    CHECK(f->data.x50[2] == 9);
    f->start({ 50, 25, 0, 0, low, high, 4, 8, 7 });
    CHECK_THROWS_AS(f->advance(), std::runtime_error);
    f->start({ 50, 26, 0, 0, low, high, 1, 8, 7 });
    CHECK_THROWS_AS(f->advance(), std::runtime_error);
}

TEST_CASE("Script patches are relative and private to the current invocation", "[gameplay][script]")
{
    auto f = std::make_unique<ScriptFixture>();
    const auto& frames = f->data.scriptContinuation.frames;
    const auto& vars = f->data.x50;
    f->start({ 50, 0, 5, -123, 0, 0, 0, 0, 50, 32, 0, 5, 3, 0, 0, 0, 50, 0, 6, 99, 0, 0, 0, 0, -1 });
    f->advance();

    // Patch a signed operand relative to the next instruction.
    CHECK(vars[6] == -123);
    CHECK(frames.empty());
    f->machine.invoke({ 0 });
    UNSCOPED_INFO("patches never change the next invocation");
    REQUIRE_FALSE(frames.empty());
    CHECK(frames.back().words == f->content->scriptWords(0));
    f->start(
        { 50, 0, 5, 8, 0, 0, 0, 0, 50, 32, 0, 5, -1, 0, 0, 0, 50, 0, 6, 99, 0, 0, 0, 0, 50, 0, 7, 1, 0, 0, 0, 0, 7 });
    f->advance();

    // Offset -1 performs a relative jump.
    CHECK(frames.empty());
    CHECK(vars[6] == 0);
    CHECK(vars[7] == 1);

    f->start({ 50, 32, 0, 5, 1, 0, 0, 0, 7 });
    UNSCOPED_INFO("reject a patch past the frame");
    REQUIRE_THROWS_AS(f->advance(), std::runtime_error);
    f->start({ 50, 0, 1, 2, 3 });
    REQUIRE_THROWS_AS(f->advance(), std::runtime_error);
    f->start({ 68 });
    REQUIRE_THROWS_AS(f->advance(), std::runtime_error);
}

TEST_CASE("Character names reserve a terminator and only update the home scene on request", "[gameplay]")
{
    Fixture f;
    f.content->beginScene = 3;
    f.campaign.nameCharacter("0123456789", "ABCDEFGHIJK", true);
    const auto& state = f.campaign.view();
    CHECK(std::string_view(state.roles[0].Name, 10) == std::string_view("012345678\0", 10));
    CHECK(std::string_view(state.scenes[3].Name, 10) == std::string_view("ABCDEFGHI\0", 10));
    f.campaign.nameCharacter("New", "Other", false);
    CHECK(std::string_view(state.roles[0].Name, 10) == std::string_view("New\0\0\0\0\0\0\0", 10));
    CHECK(std::string_view(state.scenes[3].Name, 10) == std::string_view("ABCDEFGHI\0", 10));
}

TEST_CASE("Extended dialogue separates the player portrait, placement and color digits", "[gameplay][script]")
{
    auto f = std::make_unique<ScriptFixture>();
    f->campaign.nameCharacter("Hero", "", false);
    f->start({ 50, 43, 0, 201, 412, -20, -2, 304,    // Player name, right portrait, color 3.
        50, 43, 0, 201, 429, -20, -2, 510,           // Last player portrait, hidden, color 5.
        50, 43, 0, 201, 430, -20, -2, 5, 7 });       // Unmatched portrait on the left.
    f->advance();
    std::vector<ExtendedDialogueEvent> dialogue;
    for (const auto& event : f->events)
        if (const auto* cue = std::get_if<ExtendedDialogueEvent>(&event)) dialogue.push_back(*cue);
    REQUIRE(dialogue.size() == 3);
    CHECK(dialogue[0].name == "Hero");
    CHECK(dialogue[0].showPortrait);
    CHECK(dialogue[0].portraitRight);
    CHECK(dialogue[0].color == 3);
    CHECK(dialogue[1].name == "Hero");
    CHECK_FALSE(dialogue[1].showPortrait);
    CHECK(dialogue[1].color == 5);
    CHECK(dialogue[2].name.empty());
    CHECK(dialogue[2].showPortrait);
    CHECK_FALSE(dialogue[2].portraitRight);
}

TEST_CASE("Script names and strings respect packed record boundaries", "[gameplay][script]")
{
    auto f = std::make_unique<ScriptFixture>();
    auto data = std::make_unique<CampaignData>();
    data->sceneAmount = 1;
    data->inventory = { { 5, 2 }, { 6, 0 } };
    f->campaign.restore(std::move(*data));
    f->start({ 50, 50, 0, 2, 0, 0, 9, 0,                           // Rename magic, scene.
        50, 50, 0, 3, 0, 0, 9, 0, 50, 27, 0, 2, 0, 10, 0, 0,       // Read scene, magic in record order.
        50, 27, 0, 3, 0, 20, 0, 0, 50, 11, 30, 10, 20, 0, 0, 0,    // Word-aligned append.
        50, 33, 0, 30, 0, 0, 0, 0, 18, 6, 0, 8,                    // A zero-quantity slot still exists.
        50, 20, 0, 5, 40, 0, 0, 0, 7 });
    for (auto name : { "Art", "Map" })
    {
        f->advance();
        auto id = f->prompt<ScriptTextDecision>();
        CHECK(f->machine.validate(AnswerScriptText{ id, std::string(1024, 'a') }).accepted);
        CHECK_FALSE(f->machine.validate(AnswerScriptText{ id, std::string(1025, 'a') }).accepted);
        UNSCOPED_INFO("rename packed record");
        REQUIRE(f->machine.answer(AnswerScriptText{ id, name }).accepted);
    }
    f->advance();
    const auto& records = f->campaign.view();

    CHECK(std::string_view(records.magics[0].Name) == "Art");
    CHECK(std::string_view(records.scenes[0].Name) == "Map");
    UNSCOPED_INFO("record reads use DOS record order and pad odd byte counts");
    REQUIRE((std::ranges::any_of(f->events,
        [](const auto& event)
        {
            const auto* line = std::get_if<ScriptTextEvent>(&event);
            return line && line->text == "Map Art ";
        })));
    UNSCOPED_INFO("distinguish item presence from amount");
    REQUIRE(f->data.x50[40] == 2);

    f->start({ 50, 0, 32767, 0x4141, 0, 0, 0, 0, 50, 10, 32767, 20, 0, 0, 0, 0 });
    UNSCOPED_INFO("string reads stop at the end of script memory");
    REQUIRE_THROWS_AS(f->advance(), std::runtime_error);
    f->start({ 50, 12, 0, 32767, 8, 0, 0, 0 });
    UNSCOPED_INFO("string writes cannot cross script memory");
    REQUIRE_THROWS_AS(f->advance(), std::runtime_error);
}
}    // namespace
