#include "kys_backend.h"
#include "kys_campaign.h"
#include "kys_content_io.h"
#include "kys_gui_context.h"
#include "kys_gui_utils.h"
#include "kys_packed_save.h"
#include "mods/dragon_guide.h"
#include <SDL3_image/SDL_image.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <format>
#include <fstream>
#include <iostream>
#include <set>
#include <stdexcept>

using namespace kysppc;
using namespace kysppc::mods;
namespace fs = std::filesystem;

namespace
{
void check(bool ok, const std::string& message)
{
    if (!ok) throw std::runtime_error(message);
}

struct TestDirectory
{
    fs::path dir = fs::current_path()
        / ("guide-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));

    TestDirectory() { check(fs::create_directory(dir), "create isolated test directory"); }

    ~TestDirectory()
    {
        std::error_code ignored;
        fs::remove_all(dir, ignored);
    }
};

GuideEntry entry(const DragonGuide& guide, const Game& game, int book)
{
    for (auto& e : guide.entries(game.view()))
        if (e.book == book) return e;
    throw std::runtime_error("Missing guide entry " + std::to_string(book));
}

void scan(const DragonGuide& guide, const Game& game)
{
    constexpr int rumours[]{ 635, 635, 642, 646, 656, 666, 670, 1019, 674, 678, 681, 1035, -1, 687 };
    std::set<int> scripts, groups;
    int grants = 0, instructions = 0;
    const auto& checks = guide.itemChecks();
    for (int i = 0; i < int(checks.size()); ++i) instructions += inspectScript(game.view(), i, 0, 1).total;
    for (int i = 0; i < 14; ++i)
    {
        const auto& b = guide.evidence()[i];
        const auto e = entry(guide, game, 144 + i);
        std::cout << e.book << " " << e.title << " grants";
        for (auto [script, pc] : b.grants)
        {
            std::cout << " " << script << "@" << pc;
            scripts.insert(script);
            ++grants;
        }
        if (e.rumourScript > 0) groups.insert(e.rumourScript);
        std::cout << " rumour K" << e.rumourScript << " scene " << b.rumourScene << " slots";
        for (int slot : b.rumourSlots) std::cout << " " << slot;
        std::cout << " stand " << b.standScene << "/" << b.standSlot << '\n';
        check(!b.grants.empty() && b.standScene == 25 && b.standSlot == 79 + i, "Dragon book grant and stand");
        check(e.rumourScript == rumours[i] && e.hint.empty(), "initial automatic rumour for " + e.title);
    }
    const auto used = std::ranges::count_if(checks,
        [](int id)
        {
            return id >= 0;
        });
    std::cout << checks.size() << " scripts, " << instructions << " instructions, " << grants << " grants in "
              << scripts.size() << " scripts, " << groups.size() << " rumour groups, " << used << " item checks\n";
    check(grants == 29 && scripts.size() == 26 && groups.size() == 12, "Dragon 1.2 book coverage");
    // Corrected Dragon data adds the head check to Xie Xun's hand-in.
    const auto xie = inspectScript(game.view(), 285, 0, 1);
    const bool verifiesHead = xie.instructions.at(0).opcode == 4;
    check(checks.at(285) == (verifiesHead ? 219 : -1) && checks.at(303) == 219,
        "recognize the head hand-ins present in the installed scripts");
    check(used == (verifiesHead ? 65 : 64) && checks.at(18) == 202 && checks.at(15) == -1, "recognized item handlers");
    check(checks.at(203) == 217 && checks.at(206) == 218 && checks.at(634) == -1 && checks.at(1008) == -1,
        "only suggest a possession check when it consumes the item");
}

void checkPage(const GuideEntry::Page& page)
{
    check(!page.steps.empty() && page.steps.size() <= 8, "keep each section on one screen: " + page.title);
    for (const auto& step : page.steps) check(drawLength(step) <= 52, "keep the guide step on one line: " + step);
}

void menu(Game& game, const std::string& file, const fs::path& captures, std::string_view sample = { })
{
    GuiPreferences preferences;
    AudioPlayer audio;
    GuiAnimationState animation;
    GuiDisplayState display;
    GuiRenderer render{ game.view(), display, animation, preferences, audio };
    GuiInput input{ render, preferences, audio };
    GuiSessionCallbacks callbacks;
    GuiMenus menus{ game, render, input, preferences, audio, callbacks };
    preferences.artwork = "";
    preferences.resolutionX = 800;
    preferences.resolutionY = 450;
    menus.readFiles();
    menus.setModVersion();
    render.initializeSurfaces();
    render.initialFonts();
    menus.enableGuide(file);
    std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> surface(
        SDL_CreateSurface(800, 450, SDL_PIXELFORMAT_ARGB8888), SDL_DestroySurface);
    check(bool(surface), SDL_GetError());
    auto frame = [&](const char* name)
    {
        render.captureFrame(surface.get());
        if (!captures.empty())
            check(IMG_SavePNG(surface.get(), (captures / name).string().c_str()), "save guide capture");
        const auto* pixels = static_cast<const char*>(surface->pixels);
        return std::string(pixels, surface->pitch * surface->h);
    };
    auto& ui = input.tasks();
    auto key = [&](SDL_Keycode code, bool running = true)
    {
        SDL_Event ev{ };
        ev.type = code == SDLK_UP || code == SDLK_DOWN || code == SDLK_LEFT || code == SDLK_RIGHT ? SDL_EVENT_KEY_DOWN :
                                                                                                    SDL_EVENT_KEY_UP;
        ev.key.key = code;
        ui.enqueueEvent(ev);
        check(ui.iterate() == running, "guide input and return to exploration");
    };
    auto click = [&](float x, float y)
    {
        SDL_Event ev{ };
        ev.type = SDL_EVENT_MOUSE_BUTTON_UP;
        ev.button.button = SDL_BUTTON_LEFT;
        ev.button.x = x;
        ev.button.y = y;
        input.enqueueEvent(ev);
        check(ui.iterate(), "guide pointer input");
    };
    ui.start(menus.menuEsc());
    check(ui.iterate(), "open exploration menu");
    key(SDLK_UP);
    key(SDLK_RETURN);
    const auto entries = DragonGuide(game.view(), file).entries(game.view());
    if (!sample.empty())
    {
        const auto first = frame(std::format("guide-{}-current.png", sample).c_str());
        int index = 0;
        for (const auto& page : entries.front().pages)
        {
            checkPage(page);
            key(SDLK_RIGHT);
            if (!captures.empty()) frame(std::format("guide-{}-{}.png", sample, ++index).c_str());
        }
        key(SDLK_RIGHT);
        check(first == frame(std::format("guide-{}-return.png", sample).c_str()), "one screen per discovery");
    }
    else if (entries.front().itemUses.size() > (entries.front().sideHint.empty() ? 6 : 5))
    {
        const bool side = !entries.front().sideHint.empty();
        const auto first = frame(side ? "guide-side-page.png" : "guide-item-page.png");
        key(SDLK_RETURN);
        check(frame(side ? "guide-side-next.png" : "guide-item-next.png") != first, "advance the long item list");
        key(SDLK_RETURN);
        check(frame(side ? "guide-side-wrap.png" : "guide-item-wrap.png") == first, "item list wraps");
    }
    else if (game.view().campaign.itemQuantity(144))
    {
        const auto first = frame("guide-tournament.png");
        key(SDLK_LEFT);
        const auto last = frame("guide-island.png");
        key(SDLK_LEFT);
        check(frame("guide-tournament-steps.png") != last, "tournament precedes the island");
        key(SDLK_RETURN);
        check(first == frame("guide-tournament-return.png"), "return to tournament progress");
    }
    else if (game.view().campaign.itemQuantity(234))
        frame("guide-items.png");
    else
    {
        key(SDLK_DOWN);
        const auto hidden = frame("guide-rumour.png");
        key(SDLK_RETURN);
        check(frame("guide-hint.png") != hidden, "reveal the configured hint");
        key(SDLK_RETURN);
        check(frame("guide-hidden.png") == hidden, "hide the configured hint");
        key(SDLK_RIGHT);
        const auto first = frame("guide-route.png");
        check(first != hidden, "show the first route page");
        click(702, 394);
        check(frame("guide-route-next.png") != first, "advance the route with a click");
        click(253, 394);
        check(frame("guide-route-prev.png") == first, "previous route page");
        click(460, 394);
        check(frame("guide-current.png") == hidden, "click to return to current progress");
        key(SDLK_LEFT);
        const auto last = frame("guide-route-last.png");
        check(last != first && last != hidden, "wrap back to the last page");
        key(SDLK_RIGHT);
        check(frame("guide-route-wrap.png") == hidden, "wrap forward to current progress");
        key(SDLK_RIGHT);
        key(SDLK_DOWN);
        key(SDLK_UP);
        check(frame("guide-reset.png") == hidden, "changing books resets the reference page");
        key(SDLK_UP);
        for (const auto& e : entries)
        {
            const auto name = std::format("guide-{}-current.png", e.book);
            const auto current = frame(name.c_str());
            int index = 0;
            for (const auto& page : e.pages)
            {
                checkPage(page);
                key(SDLK_RIGHT);
                if (!captures.empty()) frame(std::format("guide-{}-{}.png", e.book, ++index).c_str());
            }
            key(SDLK_RIGHT);
            check(current == frame(name.c_str()), "one screen per reference section and return to " + e.title);
            key(SDLK_DOWN);
        }
    }
    key(SDLK_ESCAPE);
    key(SDLK_ESCAPE, false);
}

void complete(Game& game, const ActionResult& result)
{
    check(result.accepted, result.reason);
    while (game.advanceAutomatic().state == WorkState::Automatic) { }
}

void choose(Game& game, int index)
{
    const auto choice = std::get<ScriptChoiceDecision>(game.pendingDecision());
    complete(game, game.submitAndDrain(AnswerScriptChoice{ choice.id, index }));
}

// The last actionable trigger for each of the 26 grant scripts. K301 handles
// multiple stories, so the guide keys off the beggars' news (K571) instead.
struct FinalHint
{
    int book, scene, slot, channel, script;
    const char* destination;
    const char* advice;
};

constexpr FinalHint finalHints[]{
    { 144, 24, 8, 2, 15, "苗人鳳居", "單挑" },
    { 144, 24, 0, 4, 33, "苗人鳳居", "都在隊中" },
    { 145, 85, 9, 2, 19, "45, 34", "開箱" },
    { 146, 63, 18, 2, 49, "天寧寺", "大佛" },
    { 147, 51, 25, 2, 571, "少林寺", "助喬峰" },
    { 147, 51, 25, 4, 585, "丐幫", "揭發喬峰" },
    { 148, 19, 27, 2, 498, "重陽宮", "王重陽" },
    { 148, 19, 0, 2, 510, "重陽宮", "九陰真經" },
    { 148, 19, 0, 2, 511, "重陽宮", "接受考驗" },
    { 149, 89, 1, 2, 55, "高昌迷宮", "石門已開" },
    { 150, 91, 2, 2, 95, "32, 104", "天書" },
    { 151, 81, 0, 4, 908, "思過崖", "連戰兩場" },
    { 151, 57, 1, 2, 916, "華山派", "岳不群" },
    { 152, 38, 1, 4, 242, "恒山山麓", "助紅花會" },
    { 152, 38, 1, 4, 243, "恒山山麓", "救張召重" },
    { 153, 19, 24, 4, 227, "重陽宮", "硬搶" },
    { 153, 18, 2, 2, 229, "古墓", "箱子" },
    { 154, 74, 12, 2, 416, "俠客島", "太玄經" },
    { 154, 74, 2, 2, 428, "俠客島", "戰勝" },
    { 155, 11, 109, 3, 285, "光明頂", "謝遜" },
    { 155, 28, 12, 3, 303, "少林寺", "方丈" },
    { 156, 80, 2, 4, 346, "華山", "胡青牛" },
    { 156, 78, 0, 2, 347, "浡泥島", "袁承志" },
    { 156, 78, 0, 2, 348, "浡泥島", "75" },
    { 156, 80, 14, 2, 360, "華山", "箱子" },
    { 157, 79, 2, 2, 208, "425, 37", "鴛鴦刀" },
};

void play(Game& game, const DragonGuide& automatic, const DragonGuide& notes, const fs::path& dir,
    const std::string& file, const fs::path& captures)
{
    complete(game, game.submitAndDrain(BeginNewGameAction{ 9173 }));
    const auto name = std::get<CharacterNameDecision>(game.pendingDecision());
    complete(game, game.submitAndDrain(AnswerCharacterName{ name.id, name.initial }));
    const auto stats = std::get<StartingStatsDecision>(game.pendingDecision());
    complete(game, game.submitAndDrain(AnswerStartingStats{ stats.id, true }));
    scan(automatic, game);
    complete(game, game.interact(2).outcome);
    choose(game, 1);
    check(entry(automatic, game, 0).itemUses.size() == 4, "letter has four destinations");
    check(entry(notes, game, 144).hint.empty(), "Hu Fei's home is still closed");
    check(!entry(automatic, game, 144).rumour.contains("??"), "legacy title is readable");
    menu(game, file, captures);
    // Normal play. Take the Qingcheng opening, invite Hu Fei and visit the inn.
    complete(game, game.navigate(31, 41).outcome);
    complete(game, game.travel(36).outcome);
    complete(game, game.interact(4, 234).outcome);
    constexpr std::string_view openings[]{ "胡斐居", "", "山洞", "無量山", "蒙古包", "破廟", "麗春院", "河洛客棧",
        "回族部落", "山洞", "龍門客棧", "朱府", "高昇客棧", "河洛客棧" };
    for (const auto& e : notes.entries(game.view()))
    {
        std::cout << "Opening " << e.book << " " << e.destination << " " << e.hint << '\n';
        check(!e.pages.empty(), "missing reference pages for " + e.title);
        if (e.book)
            check(!e.hint.empty() && !e.inferred && e.destination.starts_with(openings[e.book - 144]),
                "opening hint for " + e.title);
    }
    check(game.saveSlot(dir, 1).accepted, "save before inspection");
    const auto rng = game.state().random;
    menu(game, file, captures);
    check(game.state().random == rng && std::holds_alternative<std::monostate>(game.pendingDecision()),
        "guide is passive");
    check(game.saveSlot(dir, 2).accepted, "save after inspection");
    for (int i = 0; i < 3; ++i)
        check(readBinaryVector<char>(packedSlotPaths(dir, 1)[i].string())
                == readBinaryVector<char>(packedSlotPaths(dir, 2)[i].string()),
            "guide changed packed records");

    complete(game, game.navigate(45, 29).outcome);
    complete(game, game.travel(0).outcome);
    complete(game, game.interact(4).outcome);
    choose(game, 1);
    check(game.view().campaign.itemQuantity(202) == 1 && entry(automatic, game, 144).rumourScript == 636,
        "Hu Fei brings the sabre and changes inn dialogue");
    check(entry(notes, game, 144).destination.contains("有間客棧"), "find Tian Guinong");
    complete(game, game.navigate(55, 26).outcome);
    complete(game, game.travel(3).outcome);
    check(game.saveSlot(dir, 3).accepted, "checkpoint before inn choice");
    complete(game, game.interact(17).outcome);
    choose(game, 0);
    const auto refused = entry(notes, game, 144);
    check(refused.rumourScript == 637 && refused.destination.contains("苗人鳳居") && refused.hint.contains("仍可"),
        "reversible refusal");
    complete(game, game.interact(17).outcome);
    choose(game, 1);
    check(entry(notes, game, 144).destination.contains("395, 374"), "switch via K4");
    check(game.loadSlot(dir, 3).accepted, "reload at inn");
    check(entry(notes, game, 144).rumourScript == 636, "reload restores original rumour");
    complete(game, game.interact(17).outcome);
    choose(game, 1);
    const auto joined = entry(notes, game, 144);
    check(joined.rumourScript == 638 && joined.destination.contains("395, 374"), "accepted route through Yan Ji");
    const auto gate = entry(automatic, game, 144);
    check(gate.inferred && gate.hint.contains("閻基需在隊中") && gate.hint.contains("田歸農已在隊中"),
        "K33 requires both roles");
    complete(game, game.navigate(52, 21).outcome);
    complete(game, game.travel(50).outcome);
    complete(game, game.interact(1).outcome);
    const auto ready = entry(notes, game, 144);
    check(ready.rumourScript == 639 && ready.destination.contains("苗人鳳居") && ready.hint.contains("都在隊中"),
        "Tian and Yan ready for the ambush");
    complete(game, game.navigate(34, 43).outcome);
    complete(game, game.travel(24).outcome);
    check(game.battleRoster().has_value(), "the advised destination starts the battle");

    // Reuse the Qingcheng save for two other journeys, without debug shortcuts.
    check(game.loadSlot(dir, 1).accepted, "return to Qingcheng");
    complete(game, game.navigate(45, 29).outcome);
    complete(game, game.travel(65).outcome);
    check(!game.interact(0).interacted && entry(notes, game, 146).hint.contains("狄雲"),
        "Di Yun blocks the active chest");
    complete(game, game.interact(1).outcome);
    choose(game, 1);
    check(entry(notes, game, 146).hint.contains("升到 70"), "retry after Di Yun refuses");
    check(game.loadSlot(dir, 1).accepted, "return to Qingcheng again");
    complete(game, game.navigate(45, 29).outcome);
    complete(game, game.travel(61).outcome);
    complete(game, game.interact(13).outcome);
    choose(game, 1);
    check(entry(notes, game, 156).destination.contains("金蛇山洞"),
        "select K318 in scene 46, not the guard at Blackwood Cliff");
    complete(game, game.navigate(51, 22).outcome);
    complete(game, game.travel(46).outcome);
    complete(game, game.interact(1).outcome);
    check(entry(notes, game, 156).hint.contains("70"), "warn before attempting to draw the sword");
}

void fixtures(Game& game, const DragonGuide& automatic, const DragonGuide& guide, const fs::path& dir,
    const std::string& file, const fs::path& captures)
{
    // Deliberately synthetic records, always written to a private test slot.
    auto load = [&](auto edit)
    {
        check(game.loadSlot(dir, 3).accepted, "restore test base");
        auto view = game.view();
        auto data = std::make_unique<CampaignData>(view.state.campaign);
        edit(*data);
        writePackedCampaign({ { view.state.control, *data, view.state.scripts, view.state.exploration,
                                  view.state.battle, view.state.random },
                                view.campaign, view.content, view.derived },
            dir, 4);
        check(game.loadSlot(dir, 4).accepted, "load fixture");
    };
    auto visit = [&](int scene, int x, int y, int slot)
    {
        complete(game, game.debug({ .scene = scene, .x = x, .y = y }).outcome);
        complete(game, game.interact(slot).outcome);
    };
    const auto mentions = [](const GuideEntry& e, std::string_view word)
    {
        return e.hint.contains(word) || e.sideHint.contains(word)
            || std::ranges::any_of(e.pages,
                [&](const auto& p)
                {
                    return p.title.contains(word)
                        || std::ranges::any_of(p.steps,
                            [&](const auto& s)
                            {
                                return s.contains(word);
                            });
                });
    };
    const auto journal = [&]
    {
        return entry(guide, game, 0);
    };

    // The cellar has a live K882 even in a new game. Exercise the doors by walking
    // from the kitchen, including each of the two independent blockers at (37,39).
    struct School
    {
        int manual, magic, weapon;
        const char* name;
    };

    for (auto [manual, magic, weapon, name] : { School{ 134, 110, 55, "神山劍" }, School{ 166, 111, 56, "玄鐵菜刀" },
             School{ 186, 112, 57, "犽月" }, School{ 112, 109, 0, "" } })
    {
        load(
            [&](CampaignData& c)
            {
                for (auto& item : c.inventory) item = { -1, 0 };
                for (int i = 0; i < 14; ++i) c.inventory[i] = { int16_t(144 + i), 1 };
                c.inventory[14] = { int16_t(manual), 1 };
                c.inventory[15] = { 174, 5000 };
                c.inventory[16] = { 195, 1 };
                if (manual == 166)
                    c.teamList[1] = 78;
                else
                    c.inventory[17] = { 101, 1 };
                c.sceneEvents[70][3][2] = 693;
                c.sceneEvents[70][4][2] = 698;
                c.sceneEvents[45][2][4] = 0;
                // K326 and K353 both prepare the same stairs for K343.
                c.scenes[95].EnCondition = 0;
                c.sceneTiles[95][0][48][12] = 986;
                c.sceneEvents[95][10][2] = 343;
            });
        const auto eagle = entry(guide, game, 148), sword = entry(guide, game, 156);
        check(mentions(eagle, "馮默風") && mentions(eagle, "金娃娃") && !mentions(eagle, "地窖")
                && !mentions(eagle, "判官筆"),
            "keep recruitment and fishing in 射鵰, without the shop or the cellar");
        check(mentions(sword, "柴堆") && !mentions(sword, "絕學") && !mentions(journal(), "判官筆")
                && !mentions(journal(), "地窖"),
            "no hidden reward or shop spoilers at the closed stairs");
        const auto buyStock = [&]
        {
            visit(45, 36, 34, 5);
            check(std::ranges::any_of(journal().pages,
                      [](const auto& p)
                      {
                          return p.title.contains("馮默風");
                      }),
                "shop opens on K845");
            complete(game, game.debug({ .scene = 70, .x = 41, .y = 31 }).outcome);
            const auto objective = journal().hint;
            struct Offer
            {
                int item, price;
                const char* name;
            };
            constexpr Offer stock[]{ { 53, 300, "判官筆" }, { 42, 300, "白虹劍" }, { 62, 400, "佛心甲" },
                { 46, 400, "綠波香露刀" }, { 39, 500, "白龍劍" }, { 45, 500, "冷月寶刀" }, { 50, 600, "伏魔杵" } };
            int balance = 5000;
            for (auto offer : stock)
            {
                const auto e = journal();
                check(e.hint == objective && e.sideHint.contains(offer.name)
                        && e.sideHint.contains(std::to_string(offer.price)) && drawLength(e.sideHint) <= 52,
                    "the shop tip follows each sale without replacing the objective");
                if (manual == 134 && offer.item == 46) menu(game, file, captures, "smith");
                complete(game, game.interact(45, 174).outcome);
                balance -= offer.price;
                check(game.view().campaign.itemQuantity(offer.item) == 1
                        && game.view().campaign.itemQuantity(174) == balance,
                    "the offered item and price match the sale");
            }
        };
        if (manual != 166)
        {
            buyStock();
            check(journal().sideHint.empty() && !mentions(journal(), "玄鐵菜刀"),
                "K861 without inspiration offers nothing");
        }
        const auto teach = [&]
        {
            complete(game, game.debug({ .scene = 105, .x = 23, .y = 24 }).outcome);
            complete(game, game.interact(4, 195).outcome);
            choose(game, 1);
            choose(game, 0);
        };
        const auto report = [&]
        {
            visit(70, 41, 8, 3);
        };
        const auto stairs = [&]
        {
            visit(95, 49, 12, 10);
        };
        if (manual == 186)
        {
            teach();
            report();
            check(!mentions(journal(), "暗道"), "the kitchen stairs are still closed");
            stairs();
        }
        else
        {
            stairs();
            if (manual == 166)
                report();
            else
                teach();
            check(!mentions(journal(), "暗道"), "one remaining blocker keeps the secret hidden");
            complete(game, game.debug({ .scene = 83 }).outcome);
            check(!game.navigate(13, 12).outcome.accepted, "the native path is still blocked");
            if (manual == 166)
                teach();
            else
                report();
        }
        const auto unlocked = journal();
        check(unlocked.sideHint.contains("暗道") && unlocked.pages.front().title.contains("大功坊地窖")
                && unlocked.hint.contains("書架"),
            "reveal the passage alongside the tournament objective");
        if (manual == 134)
        {
            menu(game, file, captures, "passage");
            check(game.saveSlot(dir, 6).accepted && game.loadSlot(dir, 6).accepted
                    && journal().sideHint == unlocked.sideHint,
                "rebuild discovery from the saved map");
        }
        complete(game, game.debug({ .scene = 95, .x = 49, .y = 12 }).outcome);
        complete(game, game.navigate(48, 12).outcome);
        check(game.state().exploration.currentScene == 83, "walk downstairs from the firewood");
        complete(game, game.navigate(13, 12).outcome);
        check(game.state().campaign.roles[0].Magic[0] == magic && !journal().sideHint.contains("暗道")
                && mentions(journal(), "暗道"),
            "K882 teaches the right skill and retires only the live tip");
        if (manual == 166) buyStock();
        if (!weapon)
        {
            check(journal().sideHint.empty() && !mentions(journal(), "玄鐵菜刀"), "fist route has no special order");
            continue;
        }
        check(journal().sideHint.contains("靈感") && mentions(journal(), "玄鐵菜刀"),
            "K861's picture flag enables the special order");
        visit(70, 41, 31, 45);
        check(journal().sideHint.contains(name) && journal().sideHint.contains("2000"),
            "show only the actual special offer");
        if (manual == 134) menu(game, file, captures, "special");
        complete(game, game.interact(45, 174).outcome);
        check(game.view().campaign.itemQuantity(weapon) == 1 && !game.view().campaign.itemQuantity(174)
                && journal().sideHint.empty(),
            "K868 leaves no purchase suggestion");
    }
    for (const auto& hint : finalHints)
    {
        load(
            [&](CampaignData& c)
            {
                // Isolate the final step from the new game's unrelated opening events.
                for (int i = 0; i < c.sceneAmount; ++i)
                    for (auto& event : c.sceneEvents[i]) event[2] = event[3] = event[4] = 0;
                c.scenes[hint.scene].EnCondition = 0;
                if (hint.scene == 89) c.scenes[87].EnCondition = 0;
                auto& trigger = c.sceneEvents[hint.scene][hint.slot];
                trigger[hint.channel] = hint.script;
                check(trigger[10] >= 0 && trigger[10] < 64 && trigger[9] >= 0 && trigger[9] < 64, "valid end event");
                c.sceneTiles[hint.scene][3][trigger[10]][trigger[9]] = hint.slot;
                c.inventory[0] = { 219, 1 };
                c.roles[0].Attack = 100;
                c.roles[0].Ethics = 80;
                c.teamList[1] = 72;
                c.teamList[2] = 4;
                c.teamList[3] = 35;
                c.teamList[4] = 37;
                c.teamList[5] = 38;
            });
        const auto current = entry(guide, game, hint.book);
        check(!current.inferred && current.destination.contains(hint.destination) && current.hint.contains(hint.advice),
            std::format(
                "Final hint for {} at K{}: {} {}", current.title, hint.script, current.destination, current.hint));
    }
    // K885 is battle-gated. Inspect its winning write and exercise K702 and
    // K303 directly with the same two live channels on the abbot's tile.
    const auto rescue = inspectScript(game.view(), 885, 0, 100);
    check(std::ranges::any_of(rescue.instructions,
              [](const auto& op)
              {
                  return op.pc == 271 && op.opcode == 3 && op.args[1] == 12 && op.args[4] == 886 && op.args[5] == -2;
              }),
        "K885 must preserve the item event. Check the installed scripts with tools/fix_shaolin.py");
    for (bool deliverFirst : { false, true })
    {
        load(
            [](CampaignData& c)
            {
                c.roles[0].Ethics = 80;
                c.roles[0].Attack = 100;
                c.inventory[0] = { 219, 1 };
                c.sceneEvents[28][12][2] = 702;
                c.sceneEvents[28][12][3] = 303;
            });
        complete(game, game.debug({ .scene = 28, .x = 28, .y = 15 }).outcome);
        const auto& abbot = game.state().campaign.sceneEvents[28][12];
        if (deliverFirst) complete(game, game.interact(12, 219).outcome);
        check(abbot[2] == 702, "the hand-in leaves the conversation available");
        complete(game, game.interact(12).outcome);
        check(abbot[2] == 886 && abbot[3] == (deliverFirst ? 0 : 303) && game.view().campaign.itemQuantity(137) == 1,
            "K702 must preserve the item channel without reopening a completed hand-in");
        if (!deliverFirst) complete(game, game.interact(12, 219).outcome);
        check(abbot[3] == 0 && game.view().campaign.itemQuantity(155) == 1 && !game.view().campaign.itemQuantity(219),
            "K303 clears its own channel and exchanges one head for one book");
    }
    load(
        [](CampaignData& c)
        {
            c.sceneEvents[3][9][2] = 639;
        });
    check(entry(automatic, game, 144).rumour.empty() && entry(guide, game, 144).hint.contains("田歸農"),
        "conflicting inn dialogue is omitted without losing an independent hint");
    load(
        [](CampaignData& c)
        {
            c.sceneEvents[24][8][2] = 348;
        });
    check(entry(automatic, game, 156).hint.empty(), "K348 ethics test has another path to the book");
    for (int attack : { 99, 100 })
    {
        load(
            [&](CampaignData& c)
            {
                c.roles[0].Attack = attack;
                c.sceneEvents[24][8][2] = 15;
                for (int slot : { 9, 10, 11, 12 }) c.sceneEvents[3][slot][2] = 639;
            });
        check(entry(guide, game, 144).hint.contains("100") == (attack < 100), "duel warning boundary");
        const auto gate = entry(automatic, game, 144);
        check(gate.rumourScript == 639 && gate.inferred && gate.hint.contains("100 至 999")
                && gate.hint.contains("目前 " + std::to_string(attack)),
            "K15 automatic base Attack requirement");
        visit(24, 23, 18, 8);
        check(std::holds_alternative<ScriptChoiceDecision>(game.pendingDecision()) == (attack == 100),
            "K15 duel threshold");
    }
    for (auto [money, xy] : { std::pair{ 4999, "45, 34" }, { 5000, "24, 16" }, { 10000, "64, 51" } })
    {
        load(
            [&](CampaignData& c)
            {
                c.teamList[1] = -1;
                c.inventory[0] = { int16_t(game.view().content.moneyId), int16_t(money) };
                c.sceneEvents[24][12][2] = 16;
            });
        visit(24, 22, 18, 12);
        check(entry(guide, game, 145).destination.contains(xy), "use the cave actually opened by K16");
    }
    for (int ethics : { 79, 80 })
    {
        load(
            [&](CampaignData& c)
            {
                c.roles[0].Ethics = ethics;
                c.teamList[1] = 37;
                c.sceneEvents[63][18][2] = 49;
            });
        check(entry(guide, game, 146).hint.contains("神照經") == (ethics < 80), "missable extra warning");
        visit(63, 12, 18, 18);
        check(entry(guide, game, 146).held && (game.view().campaign.itemQuantity(71) > 0) == (ethics == 80),
            "K49 always grants the book, conditionally grants the manual");
    }
    load(
        [&](CampaignData& c)
        {
            c.roles[0].Ethics = 69;
            c.inventory[0] = { int16_t(game.view().content.moneyId), 100 };
        });
    complete(game, game.debug({ .scene = 63, .x = 15, .y = 17 }).outcome);
    complete(game, game.interact(20, 174).outcome);
    check(game.view().state.campaign.roles[0].Ethics == 70 && !game.view().campaign.itemQuantity(174),
        "K51 donation raises ethics by one for 100 silver");
    for (auto [ruins, xy] : { std::pair{ 15, "70, 269" }, { 86, "71, 272" }, { 87, "80, 212" } })
    {
        load(
            [&](CampaignData& c)
            {
                for (int i = 0; i < 3; ++i) c.sceneEvents[62][i][4] = 0;
                c.scenes[ruins].EnCondition = 0;
                c.sceneEvents[ruins][0][4] = 0;
                c.sceneEvents[ruins][1][2] = 0;
                c.roles[0].Attack = 100;
                c.inventory[0] = { 36, 1 };
            });
        const auto door = entry(guide, game, 149);
        check(door.destination.contains(xy) && door.destination.contains("高昌迷宮") && door.hint.contains("玄鐵劍"),
            "K59 uses the open ruins as the entrance to the linked maze");
        visit(game.view().state.campaign.scenes[ruins].JumpScene, 15, 48, 3);
        check(entry(guide, game, 149).hint.contains("石門已開"), "K59 opens with the heavy sword and base Attack 100");
        complete(game, game.interact(1).outcome);
        check(entry(guide, game, 149).held, "K55 awards the book in each maze");
    }
    for (int first : { 0, 1 })
    {
        load(
            [](CampaignData& c)
            {
                c.inventory[0] = { 217, 1 };
                c.inventory[1] = { 218, 1 };
                c.teamList[1] = 77;
            });
        const auto blades = entry(automatic, game, 0).itemUses;
        check(blades.size() == 2 && blades[0].item == "鴛刀" && blades[1].item == "鴦刀"
                && blades[0].destination.contains("425, 37"),
            "both blades have live sockets");
        complete(game, game.debug({ .scene = 79, .x = 47, .y = 21 }).outcome);
        complete(game, game.interact(first, 217 + first).outcome);
        const auto remaining = entry(automatic, game, 0).itemUses;
        check(remaining.size() == 1 && remaining.front().item == blades[1 - first].item
                && entry(guide, game, 157).hint.contains("餘下的刀孔"),
            "relative item trigger update after inserting a blade");
        complete(game, game.interact(1 - first, 218 - first).outcome);
        check(entry(guide, game, 157).hint.contains("夫妻刀法"), "both orders unlock the encounter behind the door");
        complete(game, game.interact(7).outcome);
        check(game.view().campaign.itemQuantity(140) && entry(guide, game, 157).hint.contains("開箱取《鴛鴦刀》"),
            "K207 grants the manual with Xiao Zhonghui and clears the way");
        complete(game, game.interact(2).outcome);
        check(entry(guide, game, 157).held, "K208 awards the book after either blade order");
        const auto book = entry(guide, game, 157);
        check(book.hint.contains("千年靈芝") && !book.pages.empty(), "show optional loot after receiving the book");
    }
    load(
        [](CampaignData& c)
        {
            c.inventory[0] = { 202, 1 };
            for (int slot : { 8, 9, 10, 11, 12, 14, 17 }) c.sceneEvents[28][slot][3] = 18;
        });
    check(entry(guide, game, 0).itemUses.size() == 7, "two pages of quest item uses");
    menu(game, file, captures);
    load(
        [](CampaignData& c)
        {
            c.inventory[0] = { 234, 1 };
            c.inventory[1] = { 202, 1 };
            // The Qingcheng opening cleared all four letter handlers.
            c.sceneEvents[28][12][3] = 701;
            c.sceneEvents[19][0][3] = 722;
            c.sceneEvents[36][4][3] = 729;
            c.sceneEvents[101][1][3] = 737;
            c.sceneEvents[28][8][3] = c.sceneEvents[28][9][3] = 18;
            c.sceneEvents[70][45][3] = 848;
        });
    check(journal().itemUses.size() == 6 && journal().hint.contains("介紹信") && journal().sideHint.contains("判官筆"),
        "six item destinations and a three-line objective leave room for a side tip on both pages");
    menu(game, file, captures);
    load(
        [](CampaignData& c)
        {
            for (int i = 0; i < 14; ++i) c.inventory[i] = { int16_t(144 + i), 1 };
            c.sceneEvents[70][3][2] = 693;
        });
    check(journal().hint.contains("十四部天書已齊") && journal().hint.contains("鐵鏟"),
        "K693 removes 北丑, so remind the player to collect the shovel before reporting");
    visit(70, 41, 8, 3);
    const auto tournament = entry(guide, game, 0);
    check(tournament.itemUses.empty() && tournament.hint.contains("書架")
            && entry(automatic, game, 0).hint.contains("書架"),
        "one instruction covers every book stand");
    menu(game, file, captures);
    complete(game, game.debug({ .scene = 25, .x = 43, .y = 11 }).outcome);
    complete(game, game.interact(79, 144).outcome);
    const auto placed = entry(guide, game, 144), held = entry(guide, game, 145);
    check(placed.placed && !placed.held && placed.hint.empty() && held.held && !held.placed && held.hint.empty(),
        "distinguish a book on its stand from one still in inventory");
    check(!placed.pages.empty() && !held.pages.empty() && entry(guide, game, 0).hint.contains("繼續"),
        "retain the walkthrough after placement and keep placing the remaining books");
    for (int i = 1; i < 14; ++i) complete(game, game.interact(79 + i, 144 + i).outcome);
    check(entry(guide, game, 0).hint.contains("天書已歸位"), "last stand opens the way to the reward");
    check(game.saveSlot(dir, 5).accepted && game.loadSlot(dir, 5).accepted, "reload after book placement");
    for (const auto& e : automatic.entries(game.view()))
        if (e.book) check(e.placed && !e.held, "placed state survives reload");
}
}    // namespace

int main(int argc, char** argv)
try
{
    check(argc == 3 || argc == 4, "Usage: kys_guide_tests GAME GUIDE_JSON [NEW_CAPTURE_DIRECTORY]");
    const char* root = std::getenv("KYS_GAME");
    if (!root || !*root) root = argv[1];
    if (!fs::exists(fs::path(root) / "kysmod.ini")) return 77;
    TestDirectory scratch;
    fs::path captures;
    if (argc == 4) check(fs::create_directories(captures = argv[3]), "use a new capture directory");
    Game game(root);
    const DragonGuide automatic(game.view()), notes(game.view(), argv[2]);
    for (const char* invalid :
        { R"([{"book":144,"takl":15,"text":"typo"}])", R"([{"book":144,"talk":9999,"text":"id"}])",
            R"([{"book":144,"talk":15,"step":5,"text":"ambiguous"}])", R"([{"book":0,"after":true,"text":"no book"}])",
            R"([{"book":144,"page":"route","talk":15,"steps":["conditional page"]}])",
            R"([{"book":144,"page":"route","passable":[{"scene":1,"x":1,"y":1}],"steps":["hidden"]}])",
            R"([{"book":0,"text":"bounds","passable":[{"scene":1,"x":64,"y":1}]}])",
            R"([{"book":0,"text":"missing coordinate","passable":[{"scene":1,"y":1}]}])",
            R"([{"book":0,"text":"bounds","picture":{"scene":70,"slot":200,"id":1}}])",
            R"([{"book":144,"side":true,"text":"misplaced tip"}])",
            R"([{"book":144,"page":"route","after":true,"steps":["after page"]}])",
            R"([{"book":144,"page":"route","steps":[""]}])", R"([{"book":144,"text":"hint","steps":["no page"]}])",
            R"([{"book":144,"also":15,"unless":15,"text":"impossible"}])",
            R"([{"book":144,"unless":15,"talk":15,"text":"impossible"}])",
            R"([{"book":144,"heldBooks":15,"text":"count"}])" })
    {
        const auto path = scratch.dir / "bad.json";
        std::ofstream(path) << invalid;
        bool rejected = false;
        try
        {
            DragonGuide bad(game.view(), path.string());
        } catch (const std::runtime_error&) { rejected = true; }
        check(rejected, "invalid guide was accepted");
    }
    check(SDL_Init(SDL_INIT_EVENTS), SDL_GetError());
    play(game, automatic, notes, scratch.dir, argv[2], captures);
    fixtures(game, automatic, notes, scratch.dir, argv[2], captures);
    SDL_Quit();
    std::cout << "Dragon guide checks passed\n";
    return 0;
} catch (const std::exception& error)
{
    std::cerr << error.what() << '\n';
    return 1;
}
