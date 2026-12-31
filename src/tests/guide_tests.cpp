#include "kys_backend.h"
#include "kys_event.h"
#include "kys_observation.h"
#include "kys_view.h"
#include "kys_content_io.h"
#include "kys_gui_context.h"
#include "kys_content.h"
#include "kys_frontend.h"
#include "kys_gui_utils.h"
#include "kys_packed_save.h"
#include "mods/dragon_guide.h"
#include <SDL3_image/SDL_image.h>

#include <algorithm>
#include "test_support.h"
#include "sdl_events.h"
#include <catch2/catch_session.hpp>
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
        UNSCOPED_INFO("Dragon book grant and stand");
        REQUIRE((!b.grants.empty() && b.standScene == 25 && b.standSlot == 79 + i));
        UNSCOPED_INFO("initial automatic rumour for " + e.title);
        REQUIRE((e.rumourScript == rumours[i] && e.hint.empty()));
    }
    const auto used = std::ranges::count_if(checks,
        [](int id)
        {
            return id >= 0;
        });
    std::cout << checks.size() << " scripts, " << instructions << " instructions, " << grants << " grants in "
              << scripts.size() << " scripts, " << groups.size() << " rumour groups, " << used << " item checks\n";
    UNSCOPED_INFO("Dragon 1.2 book coverage");
    REQUIRE((grants == 29 && scripts.size() == 26 && groups.size() == 12));
    // Corrected Dragon data adds the head check to Xie Xun's hand-in.
    const auto xie = inspectScript(game.view(), 285, 0, 1);
    const bool verifiesHead = xie.instructions.at(0).opcode == event::IfUsingItem;
    UNSCOPED_INFO("recognize the head hand-ins present in the installed scripts");
    REQUIRE((checks.at(285) == (verifiesHead ? 219 : -1) && checks.at(303) == 219));
    UNSCOPED_INFO("recognized item handlers");
    REQUIRE((used == (verifiesHead ? 65 : 64) && checks.at(18) == 202 && checks.at(15) == -1));
    UNSCOPED_INFO("only suggest a possession check when it consumes the item");
    REQUIRE((checks.at(203) == 217 && checks.at(206) == 218 && checks.at(634) == -1 && checks.at(1008) == -1));
}

void checkPage(const GuideEntry::Page& page)
{
    UNSCOPED_INFO("keep each section on one screen: " + page.title);
    REQUIRE((!page.steps.empty() && page.steps.size() <= 8));
    for (const auto& step : page.steps)
    {
        UNSCOPED_INFO("keep the guide step on one line: " + step);
        REQUIRE(drawLength(step) <= 52);
    }
}

void menu(Game& game, const std::string& file, const fs::path& captures, std::string_view sample = { })
{
    GuiPreferences preferences;
    AudioPlayer audio;
    GuiAnimationState animation;
    GuiDisplayState display;
    GuiRenderer render{ game.view(), display, animation, preferences };
    GuiInput input{ render, preferences, audio };
    GuiSessionCallbacks callbacks;
    GuiMenus menus{ game, render, input, preferences, audio, callbacks };
    preferences.artwork = "";
    preferences.resolutionX = 800;
    preferences.resolutionY = 450;
    initializePresentation(game.view(), preferences, render);
    render.initializeSurfaces();
    render.initialFonts();
    menus.enableGuide(file);
    SurfaceHandle surface;
    auto frame = [&](const char* name)
    {
        render.captureFrame(surface);
        if (!captures.empty())
        {
            UNSCOPED_INFO("save guide capture");
            REQUIRE(IMG_SavePNG(surface.get(), (captures / name).string().c_str()));
        }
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
        UNSCOPED_INFO("guide input and return to exploration");
        REQUIRE(ui.iterate() == running);
    };
    auto click = [&](float x, float y)
    {
        SDL_Event ev{ };
        ev.type = SDL_EVENT_MOUSE_BUTTON_UP;
        ev.button.button = SDL_BUTTON_LEFT;
        ev.button.x = x;
        ev.button.y = y;
        input.enqueueEvent(ev);
        UNSCOPED_INFO("guide pointer input");
        REQUIRE(ui.iterate());
    };
    ui.start(menus.menuEsc());
    UNSCOPED_INFO("open exploration menu");
    REQUIRE(ui.iterate());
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
        UNSCOPED_INFO("one screen per discovery");
        REQUIRE(first == frame(std::format("guide-{}-return.png", sample).c_str()));
    }
    else if (entries.front().itemUses.size() > (entries.front().sideHint.empty() ? 6 : 5))
    {
        const bool side = !entries.front().sideHint.empty();
        const auto first = frame(side ? "guide-side-page.png" : "guide-item-page.png");
        key(SDLK_RETURN);
        UNSCOPED_INFO("advance the long item list");
        REQUIRE((frame(side ? "guide-side-next.png" : "guide-item-next.png") != first));
        key(SDLK_RETURN);
        UNSCOPED_INFO("item list wraps");
        REQUIRE((frame(side ? "guide-side-wrap.png" : "guide-item-wrap.png") == first));
    }
    else if (game.state().campaign.itemQuantity(144))
    {
        const auto first = frame("guide-tournament.png");
        key(SDLK_LEFT);
        const auto last = frame("guide-island.png");
        key(SDLK_LEFT);
        UNSCOPED_INFO("tournament precedes the island");
        REQUIRE(frame("guide-tournament-steps.png") != last);
        key(SDLK_RETURN);
        UNSCOPED_INFO("return to tournament progress");
        REQUIRE(first == frame("guide-tournament-return.png"));
    }
    else if (game.state().campaign.itemQuantity(234))
        frame("guide-items.png");
    else
    {
        key(SDLK_DOWN);
        const auto hidden = frame("guide-rumour.png");
        key(SDLK_RETURN);
        UNSCOPED_INFO("reveal the configured hint");
        REQUIRE(frame("guide-hint.png") != hidden);
        key(SDLK_RETURN);
        UNSCOPED_INFO("hide the configured hint");
        REQUIRE(frame("guide-hidden.png") == hidden);
        key(SDLK_RIGHT);
        const auto first = frame("guide-route.png");
        UNSCOPED_INFO("show the first route page");
        REQUIRE(first != hidden);
        click(702, 394);
        UNSCOPED_INFO("advance the route with a click");
        REQUIRE(frame("guide-route-next.png") != first);
        click(253, 394);
        UNSCOPED_INFO("previous route page");
        REQUIRE(frame("guide-route-prev.png") == first);
        click(460, 394);
        UNSCOPED_INFO("click to return to current progress");
        REQUIRE(frame("guide-current.png") == hidden);
        key(SDLK_LEFT);
        const auto last = frame("guide-route-last.png");
        UNSCOPED_INFO("wrap back to the last page");
        REQUIRE((last != first && last != hidden));
        key(SDLK_RIGHT);
        UNSCOPED_INFO("wrap forward to current progress");
        REQUIRE(frame("guide-route-wrap.png") == hidden);
        key(SDLK_RIGHT);
        key(SDLK_DOWN);
        key(SDLK_UP);
        UNSCOPED_INFO("changing books resets the reference page");
        REQUIRE(frame("guide-reset.png") == hidden);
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
            UNSCOPED_INFO("one screen per reference section and return to " + e.title);
            REQUIRE(current == frame(name.c_str()));
            key(SDLK_DOWN);
        }
    }
    key(SDLK_ESCAPE);
    key(SDLK_ESCAPE, false);
}

void complete(Game& game, const ActionResult& result)
{
    UNSCOPED_INFO(result.reason);
    REQUIRE(result.accepted);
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
    int book, scene, slot;
    scene::EventField channel;
    int script;
    const char* destination;
    const char* advice;
};

constexpr FinalHint finalHints[]{
    { 144, 24, 8, scene::EventTalkScript, 15, "苗人鳳居", "單挑" },
    { 144, 24, 0, scene::EventStepScript, 33, "苗人鳳居", "都在隊中" },
    { 145, 85, 9, scene::EventTalkScript, 19, "45, 34", "開箱" },
    { 146, 63, 18, scene::EventTalkScript, 49, "天寧寺", "大佛" },
    { 147, 51, 25, scene::EventTalkScript, 571, "少林寺", "助喬峰" },
    { 147, 51, 25, scene::EventStepScript, 585, "丐幫", "揭發喬峰" },
    { 148, 19, 27, scene::EventTalkScript, 498, "重陽宮", "王重陽" },
    { 148, 19, 0, scene::EventTalkScript, 510, "重陽宮", "九陰真經" },
    { 148, 19, 0, scene::EventTalkScript, 511, "重陽宮", "接受考驗" },
    { 149, 89, 1, scene::EventTalkScript, 55, "高昌迷宮", "石門已開" },
    { 150, 91, 2, scene::EventTalkScript, 95, "32, 104", "天書" },
    { 151, 81, 0, scene::EventStepScript, 908, "思過崖", "連戰兩場" },
    { 151, 57, 1, scene::EventTalkScript, 916, "華山派", "岳不群" },
    { 152, 38, 1, scene::EventStepScript, 242, "恒山山麓", "助紅花會" },
    { 152, 38, 1, scene::EventStepScript, 243, "恒山山麓", "救張召重" },
    { 153, 19, 24, scene::EventStepScript, 227, "重陽宮", "硬搶" },
    { 153, 18, 2, scene::EventTalkScript, 229, "古墓", "箱子" },
    { 154, 74, 12, scene::EventTalkScript, 416, "俠客島", "太玄經" },
    { 154, 74, 2, scene::EventTalkScript, 428, "俠客島", "戰勝" },
    { 155, 11, 109, scene::EventItemScript, 285, "光明頂", "謝遜" },
    { 155, 28, 12, scene::EventItemScript, 303, "少林寺", "方丈" },
    { 156, 80, 2, scene::EventStepScript, 346, "華山", "胡青牛" },
    { 156, 78, 0, scene::EventTalkScript, 347, "浡泥島", "袁承志" },
    { 156, 78, 0, scene::EventTalkScript, 348, "浡泥島", "75" },
    { 156, 80, 14, scene::EventTalkScript, 360, "華山", "箱子" },
    { 157, 79, 2, scene::EventTalkScript, 208, "425, 37", "鴛鴦刀" },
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
    UNSCOPED_INFO("letter has four destinations");
    REQUIRE(entry(automatic, game, 0).itemUses.size() == 4);
    UNSCOPED_INFO("Hu Fei's home is still closed");
    REQUIRE(entry(notes, game, 144).hint.empty());
    UNSCOPED_INFO("legacy title is readable");
    REQUIRE((!entry(automatic, game, 144).rumour.contains("??")));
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
        UNSCOPED_INFO("missing reference pages for " + e.title);
        REQUIRE(!e.pages.empty());
        if (e.book)
        {
            UNSCOPED_INFO("opening hint for " + e.title);
            REQUIRE((!e.hint.empty() && !e.inferred && e.destination.starts_with(openings[e.book - 144])));
        }
    }
    UNSCOPED_INFO("save before inspection");
    REQUIRE(game.saveSlot(dir, 1).accepted);
    const auto rng = game.state().random;
    menu(game, file, captures);
    UNSCOPED_INFO("guide is passive");
    REQUIRE((game.state().random == rng && std::holds_alternative<std::monostate>(game.pendingDecision())));
    UNSCOPED_INFO("save after inspection");
    REQUIRE(game.saveSlot(dir, 2).accepted);
    const auto before = packedSlotPaths(dir, 1), after = packedSlotPaths(dir, 2);
    for (size_t i = 0; i < before.size(); ++i)
    {
        CAPTURE(before[i], after[i]);
        REQUIRE(readBinaryVector<char>(before[i].string()) == readBinaryVector<char>(after[i].string()));
    }

    complete(game, game.navigate(45, 29).outcome);
    complete(game, game.travel(0).outcome);
    complete(game, game.interact(4).outcome);
    choose(game, 1);
    UNSCOPED_INFO("Hu Fei brings the sabre and changes inn dialogue");
    REQUIRE((game.state().campaign.itemQuantity(202) == 1 && entry(automatic, game, 144).rumourScript == 636));
    UNSCOPED_INFO("find Tian Guinong");
    REQUIRE(entry(notes, game, 144).destination.contains("有間客棧"));
    complete(game, game.navigate(55, 26).outcome);
    complete(game, game.travel(3).outcome);
    UNSCOPED_INFO("checkpoint before inn choice");
    REQUIRE(game.saveSlot(dir, 3).accepted);
    complete(game, game.interact(17).outcome);
    choose(game, 0);
    const auto refused = entry(notes, game, 144);
    UNSCOPED_INFO("reversible refusal");
    REQUIRE((refused.rumourScript == 637 && refused.destination.contains("苗人鳳居") && refused.hint.contains("仍可")));
    complete(game, game.interact(17).outcome);
    choose(game, 1);
    UNSCOPED_INFO("switch via K4");
    REQUIRE(entry(notes, game, 144).destination.contains("395, 374"));
    UNSCOPED_INFO("reload at inn");
    REQUIRE(game.loadSlot(dir, 3).accepted);
    UNSCOPED_INFO("reload restores original rumour");
    REQUIRE(entry(notes, game, 144).rumourScript == 636);
    complete(game, game.interact(17).outcome);
    choose(game, 1);
    const auto joined = entry(notes, game, 144);
    UNSCOPED_INFO("accepted route through Yan Ji");
    REQUIRE((joined.rumourScript == 638 && joined.destination.contains("395, 374")));
    const auto gate = entry(automatic, game, 144);
    UNSCOPED_INFO("K33 requires both roles");
    REQUIRE((gate.inferred && gate.hint.contains("閻基需在隊中") && gate.hint.contains("田歸農已在隊中")));
    complete(game, game.navigate(52, 21).outcome);
    complete(game, game.travel(50).outcome);
    complete(game, game.interact(1).outcome);
    const auto ready = entry(notes, game, 144);
    UNSCOPED_INFO("Tian and Yan ready for the ambush");
    REQUIRE((ready.rumourScript == 639 && ready.destination.contains("苗人鳳居") && ready.hint.contains("都在隊中")));
    complete(game, game.navigate(34, 43).outcome);
    complete(game, game.travel(24).outcome);
    UNSCOPED_INFO("the advised destination starts the battle");
    REQUIRE(game.battleRoster().has_value());

    // Reuse the Qingcheng save for two other journeys, without debug shortcuts.
    UNSCOPED_INFO("return to Qingcheng");
    REQUIRE(game.loadSlot(dir, 1).accepted);
    complete(game, game.navigate(45, 29).outcome);
    complete(game, game.travel(65).outcome);
    UNSCOPED_INFO("Di Yun blocks the active chest");
    REQUIRE((!game.interact(0).interacted && entry(notes, game, 146).hint.contains("狄雲")));
    complete(game, game.interact(1).outcome);
    choose(game, 1);
    UNSCOPED_INFO("retry after Di Yun refuses");
    REQUIRE(entry(notes, game, 146).hint.contains("升到 70"));
    UNSCOPED_INFO("return to Qingcheng again");
    REQUIRE(game.loadSlot(dir, 1).accepted);
    complete(game, game.navigate(45, 29).outcome);
    complete(game, game.travel(61).outcome);
    complete(game, game.interact(13).outcome);
    choose(game, 1);
    UNSCOPED_INFO("select K318 in scene 46, not the guard at Blackwood Cliff");
    REQUIRE(entry(notes, game, 156).destination.contains("金蛇山洞"));
    complete(game, game.navigate(51, 22).outcome);
    complete(game, game.travel(46).outcome);
    complete(game, game.interact(1).outcome);
    UNSCOPED_INFO("warn before attempting to draw the sword");
    REQUIRE(entry(notes, game, 156).hint.contains("70"));
}

void fixtures(Game& game, const DragonGuide& automatic, const DragonGuide& guide, const fs::path& dir,
    const std::string& file, const fs::path& captures)
{
    // Deliberately synthetic records, always written to a private test slot.
    auto load = [&](auto edit)
    {
        UNSCOPED_INFO("restore test base");
        REQUIRE(game.loadSlot(dir, 3).accepted);
        auto view = game.view();
        auto data = std::make_unique<CampaignData>(view.state.campaign);
        edit(*data);
        writePackedCampaign({ { view.state.control, *data, view.state.scripts, view.state.exploration,
                                  view.state.battle, view.state.random },
                                view.content },
            dir, 4);
        UNSCOPED_INFO("load fixture");
        REQUIRE(game.loadSlot(dir, 4).accepted);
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
                c.sceneEvents[70][3][scene::EventTalkScript] = 693;
                c.sceneEvents[70][4][scene::EventTalkScript] = 698;
                c.sceneEvents[45][2][scene::EventStepScript] = 0;
                // K326 and K353 both prepare the same stairs for K343.
                c.scenes[95].EnCondition = SceneAccess::Open;
                c.sceneTiles[95][scene::Ground][48][12] = 986;
                c.sceneEvents[95][10][scene::EventTalkScript] = 343;
            });
        const auto eagle = entry(guide, game, 148), sword = entry(guide, game, 156);
        UNSCOPED_INFO("keep recruitment and fishing in 射鵰, without the shop or the cellar");
        REQUIRE((mentions(eagle, "馮默風") && mentions(eagle, "金娃娃") && !mentions(eagle, "地窖")
            && !mentions(eagle, "判官筆")));
        UNSCOPED_INFO("no hidden reward or shop spoilers at the closed stairs");
        REQUIRE((mentions(sword, "柴堆") && !mentions(sword, "絕學") && !mentions(journal(), "判官筆")
            && !mentions(journal(), "地窖")));
        const auto buyStock = [&]
        {
            visit(45, 36, 34, 5);
            UNSCOPED_INFO("shop opens on K845");
            REQUIRE((std::ranges::any_of(journal().pages,
                [](const auto& p)
                {
                    return p.title.contains("馮默風");
                })));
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
                UNSCOPED_INFO("the shop tip follows each sale without replacing the objective");
                REQUIRE((e.hint == objective && e.sideHint.contains(offer.name)
                    && e.sideHint.contains(std::to_string(offer.price)) && drawLength(e.sideHint) <= 52));
                if (manual == 134 && offer.item == 46) menu(game, file, captures, "smith");
                complete(game, game.interact(45, 174).outcome);
                balance -= offer.price;
                UNSCOPED_INFO("the offered item and price match the sale");
                REQUIRE((game.state().campaign.itemQuantity(offer.item) == 1
                    && game.state().campaign.itemQuantity(174) == balance));
            }
        };
        if (manual != 166)
        {
            buyStock();
            UNSCOPED_INFO("K861 without inspiration offers nothing");
            REQUIRE((journal().sideHint.empty() && !mentions(journal(), "玄鐵菜刀")));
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
            UNSCOPED_INFO("the kitchen stairs are still closed");
            REQUIRE(!mentions(journal(), "暗道"));
            stairs();
        }
        else
        {
            stairs();
            if (manual == 166)
                report();
            else
                teach();
            UNSCOPED_INFO("one remaining blocker keeps the secret hidden");
            REQUIRE(!mentions(journal(), "暗道"));
            complete(game, game.debug({ .scene = 83 }).outcome);
            UNSCOPED_INFO("the native path is still blocked");
            REQUIRE(!game.navigate(13, 12).outcome.accepted);
            if (manual == 166)
                teach();
            else
                report();
        }
        const auto unlocked = journal();
        UNSCOPED_INFO("reveal the passage alongside the tournament objective");
        REQUIRE((unlocked.sideHint.contains("暗道") && unlocked.pages.front().title.contains("大功坊地窖")
            && unlocked.hint.contains("書架")));
        if (manual == 134)
        {
            menu(game, file, captures, "passage");
            UNSCOPED_INFO("rebuild discovery from the saved map");
            REQUIRE((game.saveSlot(dir, 6).accepted && game.loadSlot(dir, 6).accepted
                && journal().sideHint == unlocked.sideHint));
        }
        complete(game, game.debug({ .scene = 95, .x = 49, .y = 12 }).outcome);
        complete(game, game.navigate(48, 12).outcome);
        UNSCOPED_INFO("walk downstairs from the firewood");
        REQUIRE(game.state().exploration.currentScene == 83);
        complete(game, game.navigate(13, 12).outcome);
        UNSCOPED_INFO("K882 teaches the right skill and retires only the live tip");
        REQUIRE((game.state().campaign.roles[0].Magic[0] == magic && !journal().sideHint.contains("暗道")
            && mentions(journal(), "暗道")));
        if (manual == 166) buyStock();
        if (!weapon)
        {
            UNSCOPED_INFO("fist route has no special order");
            REQUIRE((journal().sideHint.empty() && !mentions(journal(), "玄鐵菜刀")));
            continue;
        }
        UNSCOPED_INFO("K861's picture flag enables the special order");
        REQUIRE((journal().sideHint.contains("靈感") && mentions(journal(), "玄鐵菜刀")));
        visit(70, 41, 31, 45);
        UNSCOPED_INFO("show only the actual special offer");
        REQUIRE((journal().sideHint.contains(name) && journal().sideHint.contains("2000")));
        if (manual == 134) menu(game, file, captures, "special");
        complete(game, game.interact(45, 174).outcome);
        UNSCOPED_INFO("K868 leaves no purchase suggestion");
        REQUIRE((game.state().campaign.itemQuantity(weapon) == 1 && !game.state().campaign.itemQuantity(174)
            && journal().sideHint.empty()));
    }
    for (const auto& hint : finalHints)
    {
        load(
            [&](CampaignData& c)
            {
                // Isolate the final step from the new game's unrelated opening events.
                for (int i = 0; i < c.sceneAmount; ++i)
                    for (auto& event : c.sceneEvents[i])
                        event[scene::EventTalkScript] = event[scene::EventItemScript] = event[scene::EventStepScript]
                            = 0;
                c.scenes[hint.scene].EnCondition = SceneAccess::Open;
                if (hint.scene == 89) c.scenes[87].EnCondition = SceneAccess::Open;
                auto& trigger = c.sceneEvents[hint.scene][hint.slot];
                trigger[hint.channel] = hint.script;
                UNSCOPED_INFO("valid end event");
                REQUIRE(scene::valid(trigger[scene::EventX], trigger[scene::EventY]));
                c.sceneTiles[hint.scene][scene::Event][trigger[scene::EventX]][trigger[scene::EventY]] = hint.slot;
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
        UNSCOPED_INFO(std::format(
            "Final hint for {} at K{}: {} {}", current.title, hint.script, current.destination, current.hint));
        REQUIRE((
            !current.inferred && current.destination.contains(hint.destination) && current.hint.contains(hint.advice)));
    }
    // The event integration suite plays through the battle. Here exercise
    // the two live channels on the abbot's tile in both hand-in orders.
    for (bool deliverFirst : { false, true })
    {
        load(
            [](CampaignData& c)
            {
                c.roles[0].Ethics = 80;
                c.roles[0].Attack = 100;
                c.inventory[0] = { 219, 1 };
                c.sceneEvents[28][12][scene::EventTalkScript] = 702;
                c.sceneEvents[28][12][scene::EventItemScript] = 303;
            });
        complete(game, game.debug({ .scene = 28, .x = 28, .y = 15 }).outcome);
        const auto& abbot = game.state().campaign.sceneEvents[28][12];
        if (deliverFirst) complete(game, game.interact(12, 219).outcome);
        UNSCOPED_INFO("the hand-in leaves the conversation available");
        REQUIRE(abbot[scene::EventTalkScript] == 702);
        complete(game, game.interact(12).outcome);
        UNSCOPED_INFO("K702 must preserve the item channel without reopening a completed hand-in");
        REQUIRE((abbot[scene::EventTalkScript] == 886 && abbot[scene::EventItemScript] == (deliverFirst ? 0 : 303)
            && game.state().campaign.itemQuantity(137) == 1));
        if (!deliverFirst) complete(game, game.interact(12, 219).outcome);
        UNSCOPED_INFO("K303 clears its own channel and exchanges one head for one book");
        REQUIRE((abbot[scene::EventItemScript] == 0 && game.state().campaign.itemQuantity(155) == 1
            && !game.state().campaign.itemQuantity(219)));
    }
    load(
        [](CampaignData& c)
        {
            c.sceneEvents[3][9][scene::EventTalkScript] = 639;
        });
    UNSCOPED_INFO("conflicting inn dialogue is omitted without losing an independent hint");
    REQUIRE((entry(automatic, game, 144).rumour.empty() && entry(guide, game, 144).hint.contains("田歸農")));
    load(
        [](CampaignData& c)
        {
            c.sceneEvents[24][8][scene::EventTalkScript] = 348;
        });
    UNSCOPED_INFO("K348 ethics test has another path to the book");
    REQUIRE(entry(automatic, game, 156).hint.empty());
    for (int attack : { 99, 100 })
    {
        load(
            [&](CampaignData& c)
            {
                c.roles[0].Attack = attack;
                c.sceneEvents[24][8][scene::EventTalkScript] = 15;
                for (int slot : { 9, 10, 11, 12 }) c.sceneEvents[3][slot][scene::EventTalkScript] = 639;
            });
        UNSCOPED_INFO("duel warning boundary");
        REQUIRE(entry(guide, game, 144).hint.contains("100") == (attack < 100));
        const auto gate = entry(automatic, game, 144);
        UNSCOPED_INFO("K15 automatic base Attack requirement");
        REQUIRE((gate.rumourScript == 639 && gate.inferred && gate.hint.contains("100 至 999")
            && gate.hint.contains("目前 " + std::to_string(attack))));
        visit(24, 23, 18, 8);
        UNSCOPED_INFO("K15 duel threshold");
        REQUIRE(std::holds_alternative<ScriptChoiceDecision>(game.pendingDecision()) == (attack == 100));
    }
    for (auto [money, xy] : { std::pair{ 4999, "45, 34" }, { 5000, "24, 16" }, { 10000, "64, 51" } })
    {
        load(
            [&](CampaignData& c)
            {
                c.teamList[1] = -1;
                c.inventory[0] = { int16_t(game.view().content.moneyId), int16_t(money) };
                c.sceneEvents[24][12][scene::EventTalkScript] = 16;
            });
        visit(24, 22, 18, 12);
        UNSCOPED_INFO("use the cave actually opened by K16");
        REQUIRE(entry(guide, game, 145).destination.contains(xy));
    }
    for (int ethics : { 79, 80 })
    {
        load(
            [&](CampaignData& c)
            {
                c.roles[0].Ethics = ethics;
                c.teamList[1] = 37;
                c.sceneEvents[63][18][scene::EventTalkScript] = 49;
            });
        UNSCOPED_INFO("missable extra warning");
        REQUIRE(entry(guide, game, 146).hint.contains("神照經") == (ethics < 80));
        visit(63, 12, 18, 18);
        UNSCOPED_INFO("K49 always grants the book, conditionally grants the manual");
        REQUIRE((entry(guide, game, 146).held && (game.state().campaign.itemQuantity(71) > 0) == (ethics == 80)));
    }
    load(
        [&](CampaignData& c)
        {
            c.roles[0].Ethics = 69;
            c.inventory[0] = { int16_t(game.view().content.moneyId), 100 };
        });
    complete(game, game.debug({ .scene = 63, .x = 15, .y = 17 }).outcome);
    complete(game, game.interact(20, 174).outcome);
    UNSCOPED_INFO("K51 donation raises ethics by one for 100 silver");
    REQUIRE((game.view().state.campaign.roles[0].Ethics == 70 && !game.state().campaign.itemQuantity(174)));
    for (auto [ruins, xy] : { std::pair{ 15, "70, 269" }, { 86, "71, 272" }, { 87, "80, 212" } })
    {
        load(
            [&](CampaignData& c)
            {
                for (int i = 0; i < 3; ++i) c.sceneEvents[62][i][scene::EventStepScript] = 0;
                c.scenes[ruins].EnCondition = SceneAccess::Open;
                c.sceneEvents[ruins][0][scene::EventStepScript] = 0;
                c.sceneEvents[ruins][1][scene::EventTalkScript] = 0;
                c.roles[0].Attack = 100;
                c.inventory[0] = { 36, 1 };
            });
        const auto door = entry(guide, game, 149);
        UNSCOPED_INFO("K59 uses the open ruins as the entrance to the linked maze");
        REQUIRE(
            (door.destination.contains(xy) && door.destination.contains("高昌迷宮") && door.hint.contains("玄鐵劍")));
        visit(game.view().state.campaign.scenes[ruins].JumpScene, 15, 48, 3);
        UNSCOPED_INFO("K59 opens with the heavy sword and base Attack 100");
        REQUIRE(entry(guide, game, 149).hint.contains("石門已開"));
        complete(game, game.interact(1).outcome);
        UNSCOPED_INFO("K55 awards the book in each maze");
        REQUIRE(entry(guide, game, 149).held);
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
        UNSCOPED_INFO("both blades have live sockets");
        REQUIRE((blades.size() == 2 && blades[0].item == "鴛刀" && blades[1].item == "鴦刀"
            && blades[0].destination.contains("425, 37")));
        complete(game, game.debug({ .scene = 79, .x = 47, .y = 21 }).outcome);
        complete(game, game.interact(first, 217 + first).outcome);
        const auto remaining = entry(automatic, game, 0).itemUses;
        UNSCOPED_INFO("relative item trigger update after inserting a blade");
        REQUIRE((remaining.size() == 1 && remaining.front().item == blades[1 - first].item
            && entry(guide, game, 157).hint.contains("餘下的刀孔")));
        complete(game, game.interact(1 - first, 218 - first).outcome);
        UNSCOPED_INFO("both orders unlock the encounter behind the door");
        REQUIRE(entry(guide, game, 157).hint.contains("夫妻刀法"));
        complete(game, game.interact(7).outcome);
        UNSCOPED_INFO("K207 grants the manual with Xiao Zhonghui and clears the way");
        REQUIRE((game.state().campaign.itemQuantity(140) && entry(guide, game, 157).hint.contains("開箱取《鴛鴦刀》")));
        complete(game, game.interact(2).outcome);
        UNSCOPED_INFO("K208 awards the book after either blade order");
        REQUIRE(entry(guide, game, 157).held);
        const auto book = entry(guide, game, 157);
        UNSCOPED_INFO("show optional loot after receiving the book");
        REQUIRE((book.hint.contains("千年靈芝") && !book.pages.empty()));
    }
    load(
        [](CampaignData& c)
        {
            c.inventory[0] = { 202, 1 };
            for (int slot : { 8, 9, 10, 11, 12, 14, 17 }) c.sceneEvents[28][slot][scene::EventItemScript] = 18;
        });
    UNSCOPED_INFO("two pages of quest item uses");
    REQUIRE(entry(guide, game, 0).itemUses.size() == 7);
    menu(game, file, captures);
    load(
        [](CampaignData& c)
        {
            c.inventory[0] = { 234, 1 };
            c.inventory[1] = { 202, 1 };
            // The Qingcheng opening cleared all four letter handlers.
            c.sceneEvents[28][12][scene::EventItemScript] = 701;
            c.sceneEvents[19][0][scene::EventItemScript] = 722;
            c.sceneEvents[36][4][scene::EventItemScript] = 729;
            c.sceneEvents[101][1][scene::EventItemScript] = 737;
            c.sceneEvents[28][8][scene::EventItemScript] = c.sceneEvents[28][9][scene::EventItemScript] = 18;
            c.sceneEvents[70][45][scene::EventItemScript] = 848;
        });
    UNSCOPED_INFO("six item destinations and a three-line objective leave room for a side tip on both pages");
    REQUIRE(
        (journal().itemUses.size() == 6 && journal().hint.contains("介紹信") && journal().sideHint.contains("判官筆")));
    menu(game, file, captures);
    load(
        [](CampaignData& c)
        {
            for (int i = 0; i < 14; ++i) c.inventory[i] = { int16_t(144 + i), 1 };
            c.sceneEvents[70][3][scene::EventTalkScript] = 693;
        });
    UNSCOPED_INFO("K693 removes 北丑, so remind the player to collect the shovel before reporting");
    REQUIRE((journal().hint.contains("十四部天書已齊") && journal().hint.contains("鐵鏟")));
    visit(70, 41, 8, 3);
    const auto tournament = entry(guide, game, 0);
    UNSCOPED_INFO("one instruction covers every book stand");
    REQUIRE((tournament.itemUses.empty() && tournament.hint.contains("書架")
        && entry(automatic, game, 0).hint.contains("書架")));
    menu(game, file, captures);
    complete(game, game.debug({ .scene = 25, .x = 43, .y = 11 }).outcome);
    complete(game, game.interact(79, 144).outcome);
    const auto placed = entry(guide, game, 144), held = entry(guide, game, 145);
    UNSCOPED_INFO("distinguish a book on its stand from one still in inventory");
    REQUIRE((placed.placed && !placed.held && placed.hint.empty() && held.held && !held.placed && held.hint.empty()));
    UNSCOPED_INFO("retain the walkthrough after placement and keep placing the remaining books");
    REQUIRE((!placed.pages.empty() && !held.pages.empty() && entry(guide, game, 0).hint.contains("繼續")));
    for (int i = 1; i < 14; ++i) complete(game, game.interact(79 + i, 144 + i).outcome);
    UNSCOPED_INFO("last stand opens the way to the reward");
    REQUIRE(entry(guide, game, 0).hint.contains("天書已歸位"));
    UNSCOPED_INFO("reload after book placement");
    REQUIRE((game.saveSlot(dir, 5).accepted && game.loadSlot(dir, 5).accepted));
    for (const auto& e : automatic.entries(game.view()))
        if (e.book)
        {
            UNSCOPED_INFO("placed state survives reload");
            REQUIRE((e.placed && !e.held));
        }
}
}    // namespace

namespace
{
const char* gamePath = dragon_test::gameDirectory();
const char* guidePath = "examples/dragon-guide.json";
fs::path captureDirectory;
}

TEST_CASE_METHOD(
    dragon_test::SdlEvents, "Dragon guide pages track the campaign and authored notes", "[integration][guide]")
{
    dragon_test::Scratch scratch;
    Game game(dragon_test::requireGame(gamePath));
    const DragonGuide automatic(game.view()), notes(game.view(), guidePath);
    if (!captureDirectory.empty()) REQUIRE(fs::create_directories(captureDirectory));
    play(game, automatic, notes, scratch.dir, guidePath, captureDirectory);
    fixtures(game, automatic, notes, scratch.dir, guidePath, captureDirectory);
}

int main(int argc, char** argv)
{
    if ((argc == 3 || argc == 4) && fs::is_directory(argv[1]))
    {
        gamePath = argv[1];
        guidePath = argv[2];
        if (argc == 4) captureDirectory = argv[3];
        return Catch::Session().run();
    }
    return Catch::Session().run(argc, argv);
}
