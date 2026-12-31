// Synthetic records exercise the backend without a game installation or SDL.
#include "kys_backend.h"
#include "kys_battle.h"
#include "kys_campaign.h"
#include "kys_content.h"
#include "kys_exploration.h"
#include "kys_item_fields.h"
#include "kys_queries.h"
#include "kys_random.h"
#include "kys_script.h"
#include "kys_view.h"
#include "test_support.h"

#include <algorithm>
#include <initializer_list>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string_view>

namespace
{
using namespace kysppc;

struct Fixture
{
    std::unique_ptr<GameContent> content = std::make_unique<GameContent>();
    GameplayRandom random{ 123 };
    std::vector<PresentationEvent> events;
    Campaign campaign{ *content, random, events };
};

TEST_CASE("Inventory stacks compact and saturate without losing equipment", "[gameplay]")
{
    Fixture f;
    auto data = std::make_unique<CampaignData>();
    data->inventory = { { 5, 2 }, { }, { 2, 3 }, { 5, 1 }, { 3, 0 } };
    f.content->maxItemAmount = int(data->inventory.size());
    data->items[5].ItemType = ItemCategory::Equipment;
    data->items[5].User = 1;
    data->roles[1].Equip[0] = 5;
    f.campaign.restore(std::move(*data));
    const auto& records = f.campaign.view();
    auto& bag = records.inventory;
    f.campaign.changeItemQuantity(5, -2);
    UNSCOPED_INFO("merge duplicate stacks in first-seen order before subtracting");
    REQUIRE((bag[0].Number == 5 && bag[0].Amount == 1 && bag[1].Number == 2 && bag[1].Amount == 3));
    UNSCOPED_INFO("retain equipment until the last copy");
    REQUIRE((records.roles[1].Equip[0] == 5 && records.items[5].User == 1));
    f.campaign.changeItemQuantity(5, -1);
    UNSCOPED_INFO("unlink both sides on last removal");
    REQUIRE((records.roles[1].Equip[0] == -1 && records.items[5].User == -1));
    UNSCOPED_INFO("compact and clear spare slots");
    REQUIRE((bag[0].Number == 2 && bag[1].Number == -1 && bag[1].Amount == 0));

    constexpr auto maximum = std::numeric_limits<int16_t>::max();
    f.campaign.changeItemQuantity(2, std::numeric_limits<int>::max());
    f.campaign.changeItemQuantity(4, 2 * maximum + 3);
    UNSCOPED_INFO("saturate existing and new stacks");
    REQUIRE((records.itemQuantity(2) == maximum && records.itemQuantity(4) == maximum));
    f.campaign.changeItemQuantity(2, std::numeric_limits<int>::min());
    UNSCOPED_INFO("large withdrawal cannot wrap");
    REQUIRE((!records.itemQuantity(2) && bag.front().Number == 4));
    for (int item : { 3, 6, 7, 8, 9 }) f.campaign.changeItemQuantity(item, 1);
    UNSCOPED_INFO("full inventory cannot overwrite another stack");
    REQUIRE((!records.itemQuantity(9) && records.itemQuantity(8) == 1));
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
    data->roles[1].Equip[0] = 2;
    data->items[3].User = 7;
    data->roles[7].Equip[0] = 3;
    f.campaign.restore(std::move(*data));
    const auto& records = f.campaign.view();
    const GameView view{ { live.control, records, live.scripts, live.exploration, live.battle, live.random },
        *f.content };
    const auto choices = queryItemUse(view, 2);
    UNSCOPED_INFO("query uses the inventory in the supplied view");
    REQUIRE((!game.itemChoices(2).availability.accepted && choices.availability.accepted));
    UNSCOPED_INFO("party row retains the slot after a gap");
    REQUIRE((choices.recipients.size() == 2 && choices.recipient(7) && choices.recipient(7)->member.slot == 3));
    UNSCOPED_INFO("require a confirmed transfer of the selected item to a member");
    REQUIRE((!choices.validate({ 2, 7 }).accepted && !choices.validate({ 2, 3, true }).accepted
        && !choices.validate({ 3, 7, true }).accepted && choices.validate({ 2, 7, true }).accepted));
    UNSCOPED_INFO("filter by category while retaining bag slots");
    REQUIRE((inventorySlots(records, ItemCategory::Consumable) == std::vector<int>{ 2 }));
    f.campaign.assignEquipment(2, *choices.recipient(7));
    UNSCOPED_INFO("transfer clears both previous links");
    REQUIRE((records.items[2].User == 7 && records.roles[7].Equip[0] == 2 && records.items[3].User == -1
        && records.roles[1].Equip[0] == -1));
    f.campaign.removePartyMember(1);
    UNSCOPED_INFO("dismissal preserves the other party member");
    REQUIRE((!records.isPartyMember(-1) && !records.isPartyMember(1) && records.isPartyMember(7)
        && partyMembers(view).size() == 1));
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
    UNSCOPED_INFO("reject missing records");
    REQUIRE((!data->canEquip(data->roleCount, 3) && !data->canEquip(1, data->itemCount)));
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
    f.content->maxProList[14] = 10;
    f.content->maxProList[15] = 1;
    f.campaign.restore(std::move(*data));
    f.campaign.consumeItem(1, 2);
    const auto& after = f.campaign.view().roles[1];
    UNSCOPED_INFO("use each role property's own cap");
    REQUIRE((after.AttPoi == 10 && after.AttTwice == 1));
    UNSCOPED_INFO("healing uses the new limit while injury recovery uses the requested amount");
    REQUIRE((after.MaxHP == 110 && after.CurrentHP == 110 && after.Hurt == 3));
    UNSCOPED_INFO("MP type and gain coexist");
    REQUIRE((after.MaxMP == 25 && after.CurrentMP == 25 && after.MPType == mpType::balanced));
    UNSCOPED_INFO("clamp poison and stamina and consume exactly one unit");
    REQUIRE((after.Poison == 0 && after.PhyPower == 100 && f.campaign.view().itemQuantity(2) == 0));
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
    UNSCOPED_INFO("learning and the next level share the initial cost");
    REQUIRE((role.Magic[0] == 5 && magicLevel(role.MagLevel[0]) == 2 && role.ExpForBook == 15
        && practiceProgress(role, manual).nextCost() == 20));
    UNSCOPED_INFO("missing ingredients still draw a recipe");
    REQUIRE((f.random.state() == expected.state() && role.ExpForMakeItem == 10));

    f.campaign.changeItemQuantity(4, 2);
    f.campaign.practiceBook(1, true);
    expected.next();
    const int crafted = 1 + expected.next() % 5;
    UNSCOPED_INFO("one recipe and quantity draw consume materials");
    REQUIRE((f.random.state() == expected.state() && f.campaign.view().itemQuantity(6) == crafted
        && !f.campaign.view().itemQuantity(4) && !role.ExpForMakeItem));
    f.campaign.awardExperience(1, 24);
    UNSCOPED_INFO("truncate each share before scaling");
    REQUIRE((role.Exp == 24 && role.ExpForBook == 31 && role.ExpForMakeItem == 12));

    auto change = std::make_unique<CampaignData>(f.campaign.view());
    change->items[3].Magic = 0;
    change->items[3].AddMaxHP = 2;
    f.campaign.restore(std::move(*change));
    f.campaign.practiceBook(1, false);
    UNSCOPED_INFO("a stat-only book charges just the useful lessons and skips crafting");
    REQUIRE((role.MaxHP == f.content->maxHp && role.ExpForBook == 21 && f.random.state() == expected.state()));
}

TEST_CASE("World movement and pathfinding share terrain rules", "[gameplay]")
{
    Game game;
    auto content = std::make_unique<GameContent>();
    auto map = std::make_unique<ExplorationData>();
    const auto& live = game.state();
    const ExplorationView view{ { live.control, live.campaign, live.scripts, *map, live.battle }, *content };
    UNSCOPED_INFO("zero is a border, not a gate");
    REQUIRE((world::valid(0, 0) && !world::validEntrance(0, 0) && !world::interior(0, 0)));
    UNSCOPED_INFO("entrance records can name the last row");
    REQUIRE((world::validEntrance(world::last, 1) && !world::interior(world::last, 1)));
    map->inShip = 1;
    for (const int edge : { -1, 0, world::last, world::side })
    {
        const auto step = evaluateWorldStep(view, 1, edge);
        UNSCOPED_INFO("a border or out-of-map step cannot change the ship");
        REQUIRE((!step.passable && step.inShip && !worldPathTilePassable(view, edge, 1)));
    }

    const int x = 1, y = world::last - 1;
    map->entrance[x][y] = -1;
    content->earth[x][y] = 358;
    const auto water = evaluateWorldStep(view, x, y);
    UNSCOPED_INFO("sail on open water");
    REQUIRE((water.passable && water.inShip && worldPathTilePassable(view, x, y)));
    content->earth[x][y] = 612;
    const auto blocked = evaluateWorldStep(view, x, y);
    UNSCOPED_INFO("the blocked water bank still counts as water");
    REQUIRE((!blocked.passable && blocked.inShip && !worldPathTilePassable(view, x, y)));
    content->earth[x][y] = 0;
    content->surface[x][y] = 1692;
    const auto land = evaluateWorldStep(view, x, y);
    UNSCOPED_INFO("a path-only restriction does not prevent a keyboard landing");
    REQUIRE((land.passable && !land.inShip && !worldPathTilePassable(view, x, y)));
    content->surface[x][y] = 0;
    map->entrance[x][y] = 0;
    UNSCOPED_INFO("paths avoid entrances while steering can approach a walkable doorway");
    REQUIRE((!worldPathTilePassable(view, x, y) && canSteerOnWorld(view, x, y)));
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
    UNSCOPED_INFO("a point hits only the aim tile");
    REQUIRE((hits(point) == 1 && point.cells[aim.x][aim.y] == 1));
    const auto line = mask(AttackArea::Line);
    UNSCOPED_INFO("the line stops at the map edge");
    REQUIRE((hits(line) == 1 && line.cells[aim.x][aim.y] == 2));
    const auto cross = mask(AttackArea::Cross);
    UNSCOPED_INFO("cross arms originate at the caster, with two delay units per tile");
    REQUIRE((hits(cross) == 9 && !cross.cells[origin.x][origin.y] && cross.cells[4][2] == 6 && cross.cells[1][0] == 4
        && cross.cells[1][5] == 6 && cross.cells[0][2] == 2));
    const auto square = mask(AttackArea::Square);
    UNSCOPED_INFO("the square is clipped at the aim tile's edge");
    REQUIRE((hits(square) == 6 && square.cells[0][1] && square.cells[1][3] && !square.cells[2][2]));
    UNSCOPED_INFO("ignore off-board aim");
    REQUIRE(!hits(buildBattleEffectMask(123, origin, { -1, 2 }, AttackArea::Point, 1)));
}

TEST_CASE("Script and dialogue records validate byte ranges", "[gameplay]")
{
    auto content = std::make_unique<GameContent>();
    content->scriptBytes = { 0x34, 0x12, 0xff, 0xff, 7, 0 };
    content->scriptOffsets = { 4, 4, 6 };
    auto words = content->scriptWords(0);
    UNSCOPED_INFO("decode signed words and empty records by byte offset");
    REQUIRE((words == std::vector<int16_t>{ 0x1234, -1 } && content->scriptWords(1).empty()
        && content->scriptWords(2) == std::vector<int16_t>{ 7 }));
    words[0] = 42;
    UNSCOPED_INFO("script patches must stay local to one invocation");
    REQUIRE(content->scriptWords(0)[0] == 0x1234);
    UNSCOPED_INFO("reject negative script ID");
    REQUIRE_THROWS_AS(content->scriptWords(-1), std::runtime_error);
    UNSCOPED_INFO("reject script past the index");
    REQUIRE_THROWS_AS(content->scriptWords(3), std::runtime_error);
    for (int end : { 2, 5, 8 })
    {
        content->scriptOffsets[1] = end;
        UNSCOPED_INFO("reject descending, odd or oversized script ranges");
        REQUIRE_THROWS_AS(content->scriptWords(1), std::runtime_error);
    }
    content->talkBytes = { 0x81, 0xff, 0x00 };
    content->talkOffsets = { 1, 3 };
    const auto bytes = content->dialogueRecord(1);
    UNSCOPED_INFO("dialogue records preserve byte alignment and terminators");
    REQUIRE((bytes.size() == 2 && bytes[0] == 0xff && bytes[1] == 0));
    content->talkOffsets[0] = -1;
    UNSCOPED_INFO("reject negative dialogue offsets");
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
    UNSCOPED_INFO("rejected answer leaves the same prompt");
    REQUIRE((f->prompt<ScriptChoiceDecision>() == choice && !vars[20]));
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
    UNSCOPED_INFO("each prompt resumes once at the correct instruction");
    REQUIRE((frames.empty() && !vars[20] && vars[21] == 42 && vars[22] == -2 && vars[23] == 3));

    f->start({ 50, 0, 5, -123, 0, 0, 0, 0, 50, 32, 0, 5, 3, 0, 0, 0, 50, 0, 6, 99, 0, 0, 0, 0, -1 });
    f->advance();
    UNSCOPED_INFO("patch a signed operand relative to the next instruction");
    REQUIRE((vars[6] == -123 && frames.empty()));
    f->machine.invoke({ 0 });
    UNSCOPED_INFO("patches never change the next invocation");
    REQUIRE(frames.back().words == f->content->scriptWords(0));
    f->start(
        { 50, 0, 5, 8, 0, 0, 0, 0, 50, 32, 0, 5, -1, 0, 0, 0, 50, 0, 6, 99, 0, 0, 0, 0, 50, 0, 7, 1, 0, 0, 0, 0, 7 });
    f->advance();
    UNSCOPED_INFO("offset -1 performs a relative jump");
    REQUIRE((frames.empty() && vars[6] == 0 && vars[7] == 1));

    f->start({ 50, 32, 0, 5, 1, 0, 0, 0, 7 });
    UNSCOPED_INFO("reject a patch past the frame");
    REQUIRE_THROWS_AS(f->advance(), std::runtime_error);
    f->start({ 50, 0, 1, 2, 3 });
    UNSCOPED_INFO("reject a truncated extension before reading its operands");
    REQUIRE_THROWS_AS(f->advance(), std::runtime_error);
    f->start({ 68 });
    UNSCOPED_INFO("reject unknown primary opcodes");
    REQUIRE_THROWS_AS(f->advance(), std::runtime_error);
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
        UNSCOPED_INFO("rename packed record");
        REQUIRE(f->machine.answer(AnswerScriptText{ id, name }).accepted);
    }
    f->advance();
    const auto& records = f->campaign.view();
    UNSCOPED_INFO("name input uses the prompt's record order");
    REQUIRE((std::string_view(records.magics[0].Name) == "Art" && std::string_view(records.scenes[0].Name) == "Map"));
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
