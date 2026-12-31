#include "kys_gui_menus.h"
#include "kys_content_io.h"
#include "kys_draw.h"
#include "kys_frontend.h"
#include "kys_gui_context.h"
#include "kys_gui_resources.h"
#include "kys_gui_utils.h"
#include "kys_main.h"
#include "kys_queries.h"
#include "kys_rules.h"
#include "kys_text.h"
#include "mods/mod.h"
#include "rules/growth_state.h"
#include "INIReader.h"
#include "filefunc.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <format>
#include <stdexcept>

#ifdef __EMSCRIPTEN__
#include "kys_web.h"
#include <emscripten.h>
#endif

namespace kysppc
{

namespace
{
// The five item types occupy rows 1..5. Battle offers just the last two.
constexpr const char* bagLabels[]{ "全部物品", "劇情物品", "神兵寶甲", "武功秘笈", "靈丹妙藥", "傷人暗器", "整理物品" };
constexpr Uint32 bagColors[]{ ui::ivory, ui::bronze, ui::equipment, ui::technique, ui::recovery, ui::vitality,
    ui::ivory };

const char* areaLabel(int type)
{
    constexpr const char* labels[]{ "點", "線", "十", "面" };
    return type >= 0 && type < 4 ? labels[type] : "?";
}
}

void GuiMenus::setModVersion()
{
    audio.configure(200, 300, 200);
    preferences.startMusic = 16;
    preferences.title = "All Heros in Kam Yung's Stories - Replicated Edition";
    preferences.openPicPosition = { -1, -1 };
    preferences.titlePosition.x = preferences.centerX - 320 + 275;
    preferences.titlePosition.y = preferences.centerY - 220 + 125;

    const auto defaults = mods::active(view).presentationDefaults();
    if (defaults.title) preferences.title = *defaults.title;
    if (defaults.titleX) preferences.titlePosition.x = *defaults.titleX;
    if (defaults.titleY) preferences.titlePosition.y = *defaults.titleY;
    if (defaults.startMusic) preferences.startMusic = *defaults.startMusic;
    audio.configure(defaults.musicCount, 300, 200);
}

void GuiMenus::readFiles()
{
    INIReaderNormal ini;
    ini.loadFile(view.content.appPath + "kysmod.ini");
    preferences.battleSpeed = ini.getInt("system", "BATTLE_SPEED", 10);
    preferences.walkSpeed = ini.getInt("system", "WALK_SPEED", 10);
    preferences.walkSpeed2 = ini.getInt("system", "WALK_SPEED2", preferences.walkSpeed);
    preferences.walkSlowStart = ini.getInt("system", "WALK_SLOW_START", 0) != 0;
    preferences.smooth = ini.getInt("system", "SMOOTH", 1);
    preferences.simple = ini.getInt("system", "SIMPLE", 1);
    preferences.volume = ini.getInt("music", "VOLUME", 30);
    preferences.soundVolume = ini.getInt("music", "VOLUMEWAV", 30);
    preferences.sound3D = ini.getInt("music", "SOUND3D", 1);
    preferences.worldAnimationEnabled = ini.getInt("system", "MMAPAMI", 1);
    preferences.showSubsceneName = ini.getInt("system", "SHOW_SUBSCENE_NAME", 0);
    preferences.showBattleHp = ini.getInt("system", "SHOW_BATTLE_HP", 1);
    preferences.fullscreen = ini.getInt("system", "FULLSCREEN", 0);
    preferences.showFps = ini.getInt("system", "SHOW_FPS", 0) != 0;
    preferences.chineseFontSize = ini.getInt("system", "CHINESE_FONT_SIZE", 20);
    preferences.englishFontSize = ini.getInt("system", "ENGLISH_FONT_SIZE", 19);
    preferences.nightEffect = ini.getInt("system", "NIGHT_EFFECT", 0);
    preferences.expandGround = ini.getInt("system", "EXPAND_GROUND", 0);
    preferences.touchWalk = ini.getInt("system", "TOUCH_WALK", 1);
    preferences.rendererDriverIndex = ini.getInt("system", "RENDERER", 0);

    // Browser touch controls use the web canvas, without phone-mode fullscreen.
    bool touchDevice = preferences.cellPhone != 0;
#ifdef __EMSCRIPTEN__
    touchDevice |= EM_ASM_INT({ return Module.touchControls ? 1 : 0; }) != 0;
#endif
    if (!touchDevice) preferences.touchWalk = 1;
    render.loadInterfaceAssets();
}

// ---- 菜单系统 ----

// 保留Pascal版的按键、鼠标悬停和左右键行为，等待通过Asio挂起。

UiTask<int> GuiMenus::commonMenu(
    int x, int y, int w, std::span<const std::string> options, int selected, std::function<void(int)> fn)
{ co_return co_await menu(x, y, w, std::vector<std::string>(options.begin(), options.end()), selected, std::move(fn)); }

UiTask<int> GuiMenus::menu(int x, int y, int w, std::vector<std::string> options, int default_,
    std::function<void(int)> fn, std::span<const Uint32> colors)
{
    auto touchMode = input.touch.enter(TouchMode::Menu);
    if (options.empty()) co_return -1;
    const int max = static_cast<int>(options.size()) - 1;
    int menu = std::clamp(default_, 0, max);
    const int rows = std::clamp((render.screenHeight() - 50) / 28, 1, std::min(max + 1, 14));
    w = std::clamp(w, 76, render.screenWidth() - 32);
    const ui::List layout{ std::clamp(x, 16, render.screenWidth() - 16 - w),
        std::clamp(y, 16, render.screenHeight() - 34 - rows * 28), w, rows };
    int first = std::max(0, menu - rows + 1);
    auto hit = [&](float px, float py)
    {
        const int row = layout.hit(px, py);
        return row < 0 ? -1 : first + row;
    };
    auto showCommonMenu = [&]
    {
        render.list(layout, std::span{ options }.subspan(first, rows), menu - first, w < 90 ? 21 : 19,
            colors.subspan(std::min(colors.size(), size_t(first))));
        if (rows <= max)
        {
            const int h = rows * layout.step;
            render.fill({ layout.x + w - 7, layout.y + layout.pad + h * first / (max + 1), 2, h * rows / (max + 1) },
                ui::bronze, 85);
        }
    };
    auto showCommonMenuLayer = render.layer(
        [&]
        {
            showCommonMenu();
            if (fn) { fn(menu); }
        });
    render.requestFrame();

    auto finishCommonMenu = [&](int result)
    {
        input.setKey(0);
        input.setButton(0);
        return result;
    };

    while (auto action = co_await input.nextAction())
    {
        switch (action->kind)
        {
        case UiActionKind::Scroll:
            first = std::clamp(first + action->dy, 0, max + 1 - rows);
            menu = std::clamp(menu, first, first + rows - 1);
            render.requestFrame();
            break;
        case UiActionKind::Navigate:
            menu = (menu + action->dy + max + 1) % (max + 1);
            first = std::clamp(first, std::max(0, menu - rows + 1), menu);
            render.requestFrame();
            break;
        case UiActionKind::Confirm:
            if (action->fromPointer())
            {
                const int selected = hit(action->x, action->y);
                if (selected < 0) break;
                menu = selected;
            }
            co_return finishCommonMenu(menu);
        case UiActionKind::Cancel: co_return finishCommonMenu(-1);
        case UiActionKind::PointerMove:
            if (const int selected = hit(action->x, action->y); selected >= 0 && selected != menu)
            {
                menu = selected;
                render.requestFrame();
            }
            break;
        default: break;
        }
    }
    co_return finishCommonMenu(-1);
}

// 仅有两个选项的横排选单 - 严格按Pascal版
UiTask<int> GuiMenus::commonMenu2(int x, int y, int w, std::span<const std::string, 2> menuString)
{
    auto touchMode = input.touch.enter(TouchMode::Menu);

    int menu = 0;
    const int half = w / 2;
    auto hit = [&](float px, float py)
    {
        if (px < x || px >= x + half * 2 || py < y || py >= y + 34) return -1;
        return (int(px) - x) / half;
    };
    auto showCommonMenu2 = [&]
    {
        render.panel({ x, y, half * 2, 34 }, ui::Panel::Caption);
        for (int i = 0; i < 2; ++i)
        {
            SDL_Rect cell{ x + i * half + 3, y + 3, half - 6, 28 };
            if (i == menu) render.panel(cell, ui::Panel::Focus);
            render.label(menuString[i], cell, i == menu ? ui::light : ui::paper, 18, ui::Align::Center);
        }
    };
    auto showCommonMenu2Layer = render.layer(showCommonMenu2);
    render.requestFrame();

    auto finishCommonMenu2 = [&](int result)
    {
        input.setKey(0);
        input.setButton(0);
        return result;
    };

    while (auto action = co_await input.nextAction())
    {
        switch (action->kind)
        {
        case UiActionKind::Navigate:
            if (action->dx)
            {
                menu = 1 - menu;
                render.requestFrame();
            }
            break;
        case UiActionKind::Confirm:
            if (action->fromPointer())
            {
                const int selected = hit(action->x, action->y);
                if (selected < 0) break;
                menu = selected;
            }
            co_return finishCommonMenu2(menu);
        case UiActionKind::Cancel: co_return finishCommonMenu2(-1);
        case UiActionKind::PointerMove:
            if (const int selected = hit(action->x, action->y); selected >= 0 && selected != menu)
            {
                menu = selected;
                render.requestFrame();
            }
            break;
        default: break;
        }
    }
    co_return finishCommonMenu2(-1);
}

UiTask<int> GuiMenus::commonGridMenu(int x, int y, int cols, int cellW, int maxShowRows,
    std::span<const std::string> menuString, std::span<const bool> disabled)
{
    auto touchMode = input.touch.enter(TouchMode::Menu);
    const int maxItem = static_cast<int>(menuString.size()) - 1;

    if (maxItem < 0) { co_return -1; }
    int menu = 0, topRow = 0;
    const int totalRows = (maxItem + cols) / cols;
    maxShowRows = std::min(totalRows, maxShowRows);
    auto hit = [&](float px, float py)
    {
        if (px < x || px >= x + cols * cellW || py < y + 3 || py >= y + 3 + maxShowRows * 22) return -1;
        const int item = (topRow + (int(py) - y - 3) / 22) * cols + (int(px) - x) / cellW;
        return item <= maxItem ? item : -1;
    };

    auto showGrid = [&]()
    {
        render.panel({ x - 7, y - 5, cols * cellW + 14, maxShowRows * 22 + 16 });
        if (totalRows > maxShowRows)
        {
            const int h = maxShowRows * 22;
            render.fill(
                { x + cols * cellW, y + 3 + h * topRow / totalRows, 2, h * maxShowRows / totalRows }, ui::bronze, 85);
        }
        for (int r = 0; r < maxShowRows; ++r)
            for (int c = 0; c < cols; ++c)
            {
                const int idx = (topRow + r) * cols + c;
                if (idx > maxItem) break;
                const bool locked = size_t(idx) < disabled.size() && disabled[idx];
                const SDL_Rect cell{ x + c * cellW, y + 3 + r * 22, cellW, 22 };
                if (idx == menu) render.panel(cell, ui::Panel::Focus);
                render.label(menuString[idx], cell,
                    locked          ? 0x9c938a :
                        idx == menu ? ui::light :
                                      ui::ivory,
                    17, ui::Align::Center);
            }
    };
    auto showGridLayer = render.layer(showGrid);
    render.requestFrame();

    while (auto action = co_await input.nextAction())
    {
        switch (action->kind)
        {
        case UiActionKind::Scroll:
            topRow = std::clamp(topRow + action->dy, 0, totalRows - maxShowRows);
            menu = std::clamp(menu, topRow * cols, std::min(maxItem, (topRow + maxShowRows) * cols - 1));
            render.requestFrame();
            break;
        case UiActionKind::Navigate:
        case UiActionKind::PageSelection:
        {
            int previous = menu;
            const bool page = action->kind == UiActionKind::PageSelection;
            menu = std::clamp(menu + action->dx + action->dy * cols * (page ? maxShowRows : 1), 0, maxItem);
            if (page) topRow = std::clamp(topRow + action->dy * maxShowRows, 0, std::max(0, totalRows - maxShowRows));
            topRow = std::clamp(topRow, std::max(0, menu / cols - maxShowRows + 1), menu / cols);
            if (menu != previous) render.requestFrame();
            break;
        }
        case UiActionKind::Cancel: input.cleanKeyValue(); co_return -1;
        case UiActionKind::Confirm:
            if (action->fromPointer())
            {
                const int selected = hit(action->x, action->y);
                if (selected < 0) break;
                if (selected != menu)
                {
                    menu = selected;
                    render.requestFrame();
                }
            }
            if (static_cast<size_t>(menu) < disabled.size() && disabled[menu]) break;
            input.cleanKeyValue();
            co_return menu;
        case UiActionKind::PointerMove:
            if (const int selected = hit(action->x, action->y); selected >= 0 && selected != menu)
            {
                menu = selected;
                render.requestFrame();
            }
            break;
        default: break;
        }
    }
    input.setKey(0);
    input.setButton(0);
    co_return -1;
}

// 严格按Pascal版: 返回team INDEX (0-5), 不是role编号
UiTask<int> GuiMenus::selectOneTeamMember(int x, int y, const std::string& str, int list1, int list2, int list3)
{
    std::string menuString[6];
    int amount = 0;
    for (int i = 0; i < 6; i++)
    {
        if (view.state.campaign.teamList[i] >= 0)
        {
            menuString[i] = roleDisplayName(view, view.state.campaign.teamList[i]);
            if (!str.empty())
            {
                char buf[32];
                snprintf(buf, sizeof(buf), str.c_str(),
                    view.state.campaign.roles[view.state.campaign.teamList[i]].Data[list1],
                    view.state.campaign.roles[view.state.campaign.teamList[i]].Data[list2],
                    list3 >= 0 ? (int)view.state.campaign.roles[view.state.campaign.teamList[i]].Data[list3] : 0);
                // Keep Pascal's eight-column name area in display cells.
                menuString[i].append(std::max(0, 8 - drawLength(menuString[i])), ' ');
                menuString[i] += std::format("{:>4}", buf);
            }
            amount++;
        }
    }
    if (amount == 0) { co_return -1; }
    int w2 = 105;
    if (!str.empty())
    {
        // 计算额外宽度
        char buf[32];
        snprintf(buf, sizeof(buf), str.c_str(), 0, 0, 0);
        w2 = 105 + (int)strlen(buf) * 10 - 10;
    }
    co_return co_await commonMenu(x, y, w2, std::span{ menuString }.first(static_cast<size_t>(amount)));
}

UiTask<void> GuiMenus::menuEsc()
{
    auto touchMode = input.touch.enter(TouchMode::Menu);
    for (int member : view.state.campaign.teamList)
    {
        if (size_t(member) >= std::size(view.state.campaign.roles)) continue;
        render.prefetchPortraits(view.state.campaign.roles[member].HeadNum);
        break;
    }
    std::vector<std::string> menuStr{ "醫療", "解毒", "物品", "狀態", mods::active(view).partyMenuLabel(), "傳送",
        "系統" };
    if (guide) menuStr.emplace_back("攻略");
    static constexpr Uint32 colors[]{ ui::recovery, ui::recovery, ui::technique };

    int i = 0;
    bool childOpen = false;
    auto parentLayer = render.layer(
        [&]
        {
            if (childOpen && (i == 2 || i == 5 || i == 6))
                render.list({ 24, 34, 78, int(menuStr.size()) }, menuStr, i, 21, colors);
        });
    while (i >= 0)
    {
        childOpen = false;
        i = co_await menu(24, 34, 78, menuStr, i, { }, colors);
        childOpen = true;
        switch (i)
        {
        case 0: co_await session.useGuiPartySkill(PartySkill::Medicine); break;
        case 1: co_await session.useGuiPartySkill(PartySkill::Detox); break;
        case 2:
        {
            for (int item = co_await selectGuiItem(); item >= 0; item = co_await selectGuiItem())
                co_await session.useGuiItem(item);
            break;
        }
        case 5:
        {
            if (view.state.control.location == 0)
            {
                std::string transportMenu[] = { "地圖", "列表" };
                int i2 = co_await commonMenu(112, 34, 78, transportMenu);
                childOpen = false;
                int i1 = 0;
                if (i2 == 0) { i1 = co_await teleport(); }
                else if (i2 == 1) { i1 = co_await teleportByList(); }

                render.requestFrame();
                if (i1 != 0)
                {
                    i = -1;
                    continue;
                }
            }
            else
            {
                auto noticeLayer = render.layer(
                    [&]
                    {
                        render.caption("子場景不可傳送!", 112, 34, 172);
                    });
                render.requestFrame();
                co_await waitAnyKey();
            }
            break;
        }
        case 6:
        {
            int i1 = co_await menuSystem();
            if (i1 >= 2)
            {
                i = -1;
                continue;
            }
            break;
        }
        case 4: co_await menuLeave(); break;
        case 7: co_await menuGuide(); break;
        case 3:
        {
            if (int statusEvent = mods::active(view).statusMenuEvent(); statusEvent >= 0)
            {
                owner.beginAction(InvokeScriptAction{ statusEvent });
                while (hasAutomaticWork(view.state) || needsGameInput(view.state)) co_await session.driveGuiGameStep();

                render.requestFrame();
            }
            else
            {
                co_await menuStatus();
            }
            break;
        }
        }

        render.requestFrame();
        if (view.state.control.location == 3) { break; }
    }

    render.requestFrame();
    co_return;
}

UiTask<int> GuiMenus::selectGuiItem()
{
    auto touchMode = input.touch.enter(TouchMode::Menu);
    auto& sortById = sortInventoryById;
    if (unsigned(view.state.control.location) > 2) co_return -1;
    const bool battle = view.state.control.location == 2;
    const int xm = battle ? 28 : 112, ym = battle ? 44 : 34;
    const int offset = battle ? 4 : 0, count = battle ? 2 : 7;
    const std::vector<std::string> menuString(bagLabels + offset, bagLabels + offset + count);
    const auto colors = std::span{ bagColors }.subspan(offset, count);

    // Leave room for HUD and fighter textures in the HD cache.
    constexpr int columns = 12, pitch = 46;
    if (usesAssetBundles())
    {
        const auto slots = inventorySlots(view.state, view.state.control.location == 2 ? 3 : 100);
        render.prefetchInventory(std::span{ slots }.first(std::min(slots.size(), size_t(columns))));
    }
    int menu = 0;
    while (menu >= 0)
    {
        menu = co_await this->menu(xm, ym, 108, menuString, menu, { }, colors);

        int itemType = -1;
        switch (view.state.control.location)
        {
        case 0:
        case 1:
            if (menu == 0) { itemType = 100; }
            else if (menu > 0) { itemType = menu - 1; }
            break;
        case 2:
            if (menu >= 0) { itemType = menu + 3; }
            break;
        }

        if (menu < 0) { co_return -1; }

        if (menu == 6)
        {
            sortById = true;

            continue;
        }

        if (menu >= 0 && menu < 6)
        {
            auto itemSlots = inventorySlots(view.state, itemType);
            if (sortById)
                std::stable_sort(itemSlots.begin(), itemSlots.end(),
                    [&](int first, int second)
                    {
                        return view.state.campaign.inventory[first].Number
                            < view.state.campaign.inventory[second].Number;
                    });
            const int amount = int(itemSlots.size());
            const int rows = view.state.control.location == 2 ? 3 : 5;
            constexpr int left = 112, top = 34, gridX = left + 18, gridY = top + 66;
            constexpr int width = columns * pitch + 36;
            const int visible = std::clamp((amount + columns - 1) / columns, 1, rows);
            int selected = 0, first = 0, requested = -1;
            auto hit = [&](float px, float py)
            {
                if (px < gridX || py < gridY || px >= gridX + columns * pitch || py >= gridY + visible * pitch)
                    return -1;
                const int index = first + (int(py) - gridY) / pitch * columns + (int(px) - gridX) / pitch;
                return index < amount ? index : -1;
            };
            auto draw = [&]
            {
                using enum ui::Align;
                const int bottom = gridY + visible * pitch;
                render.panel({ left, top, width, bottom + 15 - top });
                if (!amount)
                {
                    render.label(menuString[menu], { gridX, top + 11, width - 36, 30 }, ui::light, 21);
                    render.label("暫無物品", { gridX, top + 46, width - 36, 40 }, ui::muted, 18, Center);
                    return;
                }
                const auto& entry = view.state.campaign.inventory[itemSlots[selected]];
                const auto& item = view.state.campaign.items[entry.Number];
                const auto name = cp950toutf8(item.Name, sizeof(item.Name));
                const auto description = cp950toutf8(item.Introduction, sizeof(item.Introduction));
                const int nameWidth = std::min(170, drawLength(name) * 11);
                render.label(name, { gridX, top + 9, nameWidth, 27 }, ui::light, 22);
                if (item.ItemType >= 0 && item.ItemType < 5)
                    render.label(bagLabels[item.ItemType + 1], { gridX + nameWidth + 15, top + 10, 78, 26 },
                        bagColors[item.ItemType + 1], 16);
                if (entry.Number == view.content.compassId)
                    render.label(
                        std::format("位置  {}，{}", view.state.exploration.worldY, view.state.exploration.worldX),
                        { gridX + 260, top + 10, 165, 26 }, ui::paper, 17, Right);
                else if (item.User >= 0)
                    render.label("使用人  " + roleDisplayName(view, item.User), { gridX + 260, top + 10, 165, 26 },
                        ui::light, 17, Right);
                render.label(std::format("數量  {}", entry.Amount), { left + width - 135, top + 9, 117, 27 }, ui::ivory,
                    18, Right);
                render.label(description, { gridX, top + 35, width - 36, 23 }, ui::paper, 17);
                render.fill({ gridX, gridY - 5, width - 36, 1 }, ui::rule, 48);
                const int end = std::min(amount, first + rows * columns);
                if (first != requested)
                {
                    requested = first;
                    render.prefetchInventory(std::span{ itemSlots }.subspan(first, end - first));
                }
                Uint64 deadline = 0;
                for (int i = first; i < end; ++i)
                {
                    const int x = gridX + (i - first) % columns * pitch;
                    const int y = gridY + (i - first) / columns * pitch;
                    render.drawIPic(view.state.campaign.inventory[itemSlots[i]].Number, x + 3, y + 3,
                        usesAssetBundles() ? &deadline : nullptr);
                    if (i == selected) render.panel({ x + 1, y + 1, 44, 44 }, ui::Panel::Cursor);
                }
                if (amount > columns * rows)
                {
                    const int lines = (amount + columns - 1) / columns;
                    render.fill({ left + width - 12, gridY + first / columns * rows * pitch / lines, 2,
                                    rows * rows * pitch / lines },
                        ui::bronze, 85);
                }
                if (item.ItemType > 0) drawItemDetails(entry.Number, left, bottom + 24, width);
            };
            auto layer = render.layer(draw);
            while (auto action = co_await input.nextAction())
            {
                if (action->kind == UiActionKind::Cancel) break;
                if (!amount)
                {
                    if (action->kind == UiActionKind::Confirm) break;
                    continue;
                }
                const bool pointer = action->fromPointer() || action->kind == UiActionKind::PointerMove;
                const int index = hit(action->x, action->y);
                if (action->kind == UiActionKind::Scroll)
                {
                    const int lastRow = std::max(0, (amount + columns - 1) / columns - rows);
                    first = std::clamp(first / columns + action->dy, 0, lastRow) * columns;
                    selected = std::clamp(selected, first, std::min(amount - 1, first + columns * rows - 1));
                    render.requestFrame();
                    continue;
                }
                if (action->kind == UiActionKind::Confirm)
                {
                    if (pointer && index < 0) continue;
                    co_return view.state.campaign.inventory[itemSlots[pointer ? index : selected]].Number;
                }
                int next = selected;
                if (action->kind == UiActionKind::PointerMove && index >= 0) next = index;
                if (action->kind == UiActionKind::Navigate)
                {
                    if (action->dx)
                    {
                        const int start = selected / columns * columns;
                        const int length = std::min(columns, amount - start);
                        next = start + (selected - start + length + action->dx) % length;
                    }
                    else if (selected / columns + action->dy >= 0
                        && selected / columns + action->dy <= (amount - 1) / columns)
                        next = std::min(amount - 1, selected + action->dy * columns);
                }
                if (action->kind == UiActionKind::PageSelection)
                    next = std::clamp(selected + action->dy * columns * rows, 0, amount - 1);
                if (next == selected) continue;
                selected = next;
                first = std::clamp(
                    first, std::max(0, selected / columns - rows + 1) * columns, selected / columns * columns);
                render.requestFrame();
            }
        }

        if (view.state.control.location == 2) break;
    }
    co_return -1;
}

void GuiMenus::drawItemDetails(int id, int x, int y, int width)
{
    const auto& item = view.state.campaign.items[id];
    constexpr const char* requirements[]{ "內力門路", "內力", "攻擊", "輕功", "用毒", "醫療", "解毒", "拳掌", "御劍",
        "耍刀", "特殊", "暗器", "資質" };

    struct Field
    {
        const char* key;
        std::string value;
        Uint32 color;
    };

    std::vector<Field> modifiers, required;
    for (const auto& effect : ItemEffects)
    {
        if (!effect.item) continue;
        const int value = item.*effect.item;
        if (effect.kind == ItemEffectKind::MPType)
        {
            if (value == 2) modifiers.push_back({ effect.label, "調和", ui::balanced });
        }
        else if (value)
            modifiers.push_back({ effect.label, std::format("{:+d}", value), itemEffectColor(effect, value) });
    }
    if ((item.NeedMPType == 0 || item.NeedMPType == 1) && item.ItemType != 3)
        required.push_back({ requirements[0], item.NeedMPType ? "陽" : "陰", ui::energy(item.NeedMPType) });
    for (int i = 1; i < int(std::size(requirements)); ++i)
        if (item.Data[69 + i])
            required.push_back({ requirements[i], std::to_string(item.Data[69 + i]), ui::technique });

    const bool restricted = item.OnlyPracRole >= 0 && item.OnlyPracRole < 2032;
    const bool practice = item.Magic > 0 && item.Magic < 999;
    // Leave space for the full effect name, including current vs maximum HP/MP.
    constexpr int columns = 4;
    const auto rows = [](int count)
    {
        return (count + columns - 1) / columns;
    };
    const int lines = rows(int(modifiers.size())) + rows(int(required.size())) + restricted + practice;
    if (!lines) return;
    const int step = std::min(22, (render.screenHeight() - y - 25) / lines);
    render.panel({ x, y, width, step * lines + 18 });
    y += 9;
    const int cell = (width - 84) / columns;
    auto row = [&](const char* title, const std::vector<Field>& data)
    {
        if (data.empty()) return;
        render.label(title, { x + 16, y, 48, step }, ui::bronze, 16);
        for (int i = 0; i < int(data.size()); ++i)
        {
            const int left = x + 67 + i % columns * cell, top = y + i / columns * step;
            const auto& [key, value, color] = data[i];
            const int labelWidth = std::min(75, drawLength(key) * 8);
            render.label(key, { left, top, labelWidth, step }, ui::paper, 15);
            render.label(value, { left + labelWidth + 6, top, cell - labelWidth - 16, step }, color, 16);
        }
        y += rows(int(data.size())) * step;
    };
    row("效果", modifiers);
    row("需求", required);
    if (restricted)
    {
        render.label("僅限修煉", { x + 16, y, 78, step }, ui::bronze, 16);
        render.label(roleDisplayName(view, item.OnlyPracRole), { x + 102, y, width - 120, step }, ui::light);
        y += step;
    }
    if (practice)
    {
        const auto& move = view.state.campaign.magics[item.Magic];
        render.label("修煉", { x + 16, y, 48, step }, ui::bronze, 16);
        render.label(cp950toutf8(move.Name, sizeof(move.Name)), { x + 67, y, 156, step }, ui::technique, 17);
        render.label(std::format("威力  {}     經驗  {}     範圍  {}", move.Attack[9], item.NeedExp,
                         areaLabel(move.AttAreaType)),
            { x + 225, y, width - 243, step }, ui::ivory, 16, ui::Align::Right);
    }
}

UiTask<void> GuiMenus::menuLeave()
{
    std::string str = mods::active(view).partySelectionPrompt();
    auto promptLayer = render.layer(
        [&]
        {
            render.caption(str, 80, 30, 132);
        });
    int menu = co_await selectOneTeamMember(80, 65, "%3d", 15, 0);
    if (menu >= 0)
    {
        const auto result = owner.dismiss(view.state.campaign.teamList[menu]);
        if (result.outcome.accepted) co_await session.driveGuiGameOperation();
        co_await session.playGuiGameEvents();
    }

    render.requestFrame();
    co_return;
}

UiTask<int> GuiMenus::waitAnyKey() { co_return co_await key(); }

UiTask<int> GuiMenus::key()
{
    input.cleanKeyValue();
    while (co_await input.nextEvent())
    {
        if (auto key = input.releasedKey())
        {
            input.cleanKeyValue();
            co_return *key;
        }
    }
    co_return 0;
}

// ---- 行走（严格按Pascal版: 连续按键+速度加速+动画+鼠标寻路） ----

UiTask<void> GuiMenus::quitConfirm()
{
    // A second close request while the prompt is open exits immediately.
    if (preferences.exitGame == 0 || askingQuit)
    {
        requestQuit();
        co_return;
    }
    askingQuit = true;
    auto dimmer = render.layer(
        [&]
        {
            render.drawRectangleWithoutFrame(
                render.surfaces().screen, 0, 0, render.screenWidth(), render.screenHeight(), 0, 50);
        });
    std::string menuStr[2] = { "取消", "確認" };
    if (co_await commonMenu(preferences.centerX - 48, preferences.centerY - 37, 96, menuStr) == 1) { requestQuit(); }
    dimmer.hide();
    render.requestFrame();

    askingQuit = false;
    co_return;
}

std::string GuiMenus::settingsIniPath()
{
#ifdef __EMSCRIPTEN__
    // INIReader saves by replacing the destination, so write to the IDBFS
    // target rather than replacing the symlink at the packaged game path.
    return "/persist/kysmod.ini";
#else
    return view.content.appPath + "kysmod.ini";
#endif
}

void GuiMenus::saveToggleOptionToIni(const char* section, const char* key, int value)
{
    std::string filename = settingsIniPath();
    INIReaderNormal ini;
    if (ini.loadFile(filename) != 0) { return; }
    ini.setKey(section, key, std::to_string(value));
    ini.saveFile(filename);
}

void GuiMenus::saveOptionToIni(const char* section, const char* key, const std::string& value)
{
    std::string filename = settingsIniPath();
    INIReaderNormal ini;
    if (ini.loadFile(filename) != 0) { return; }
    ini.setKey(section, key, value);
    ini.saveFile(filename);
}

void GuiMenus::saveSystemToggleSettings()
{
    saveToggleOptionToIni("system", "SIMPLE", preferences.simple);
    saveToggleOptionToIni("system", "FULLSCREEN", preferences.fullscreen);
    saveToggleOptionToIni("system", "SEMIREAL", view.state.campaign.semiRealTime);
    saveToggleOptionToIni("system", "TOUCH_WALK", preferences.touchWalk);
    saveToggleOptionToIni("constant", "MAX_ADD_PRO", view.state.campaign.maxAddPro);
    saveToggleOptionToIni("system", "SHOW_SUBSCENE_NAME", preferences.showSubsceneName);
    saveToggleOptionToIni("system", "SHOW_BATTLE_HP", preferences.showBattleHp);
    saveToggleOptionToIni("system", "EXPAND_GROUND", preferences.expandGround);
}

std::string GuiMenus::growthSettingLabel()
{
    switch (getGrowthMode(view))
    {
    case GrowthMode::Original: return "原版";
    case GrowthMode::FixedRandom: return "固定隨機";
    case GrowthMode::Average: return "平均";
    case GrowthMode::Maximum: return getGrowthMaxPriority(view) == GrowthMaxPriority::Stats ? "最大三維" : "最大內力";
    }
    return "";
}

UiTask<void> GuiMenus::menuGrowthSettings(const SDL_Rect& parent)
{
    auto touchMode = input.touch.enter(TouchMode::Menu);
    const int x = parent.x + parent.w + 7, y = parent.y;
    const int width = std::min(390, render.screenWidth() - x - 10);
    constexpr int rowHeight = 48;
    const int priorityY = 52 + 4 * rowHeight + 8;
    const int height = std::max(parent.h, priorityY + 122);
    const SDL_Rect panel = { x, y, width, height };
    const std::string names[] = { "原版隨機", "固定隨機", "平均成長", "最大成長" };
    const std::string descriptions[] = { "連升共用抽籤，可讀檔重抽。", "逐級隨機，讀檔不會重抽。",
        "各項取平均，符合條件的能力 +1。", "生命與能力最高，三維、內力擇一。" };
    SDL_Rect targets[7];
    for (int i = 0; i < 4; ++i) targets[i] = { x + 8, y + 52 + i * rowHeight, width - 16, rowHeight - 2 };
    targets[4] = { x + 8, y + priorityY + 24, width - 16, 28 };
    targets[5] = { x + 8, y + priorityY + 56, width - 16, 28 };
    targets[6] = { x + 8, y + height - 36, 88, 25 };
    int selected = static_cast<int>(getGrowthMode(view));
    auto enabled = [&](int index)
    {
        return index < 4 || index == 6 || getGrowthMode(view) == GrowthMode::Maximum;
    };
    auto draw = [&]()
    {
        using enum ui::Align;
        render.panel(panel);
        render.label("升級成長", { x + 18, y + 11, 120, 30 }, ui::light, 21);
        render.label("戰鬥隨機不變", { x + width - 144, y + 11, 126, 30 }, ui::muted, 15, Right);
        render.fill({ x + 17, y + 45, width - 34, 1 }, ui::rule, 46);
        for (int i = 0; i < 7; ++i)
        {
            const auto& rect = targets[i];
            const bool active = i < 4 ? i == static_cast<int>(getGrowthMode(view)) :
                                        i < 6 && i - 4 == static_cast<int>(getGrowthMaxPriority(view));
            const Uint32 color = !enabled(i) ? 0xa49990 : i == selected ? ui::light : ui::ivory;
            if (i == selected) render.panel(rect, ui::Panel::Focus);
            if (active && enabled(i)) render.fill({ rect.x + 9, rect.y + 8, 3, 11 }, ui::bronze);
            if (i < 4)
            {
                render.label(names[i], { rect.x + 18, rect.y, 142, 24 }, color, 18);
                if (active) render.label("使用中", { rect.x + rect.w - 86, rect.y, 76, 24 }, ui::recovery, 15, Right);
                render.label(descriptions[i], { rect.x + 18, rect.y + 23, rect.w - 30, 21 }, ui::muted, 15);
            }
            else if (i < 6)
                render.label(i == 4 ? "三維高、內力低" : "內力高、三維低", { rect.x + 18, rect.y, rect.w - 36, rect.h },
                    color, 17);
            else
                render.label("返回", rect, color, 17, Center);
        }
        render.fill({ x + 17, y + priorityY - 6, width - 34, 1 }, ui::rule, 46);
        render.label("最大檔取捨", { x + 18, y + priorityY, 138, 23 }, ui::bronze, 17);
        render.label("僅最大檔生效", { x + width - 140, y + priorityY, 122, 23 }, ui::muted, 15, Right);
        render.label("選擇即保存", { x + width - 132, y + height - 36, 114, 25 }, ui::muted, 15, Right);
    };
    auto growthLayer = render.layer(draw);
    auto hit = [&](float px, float py)
    {
        int mx = int(px), my = int(py);
        for (int i = 0; i < 7; ++i)
        {
            const auto& rect = targets[i];
            if (enabled(i) && mx >= rect.x && mx < rect.x + rect.w && my >= rect.y && my < rect.y + rect.h) return i;
        }
        return -1;
    };
    render.requestFrame();
    const UiBindings controls{ .leftCancels = true };
    while (auto action = co_await input.nextAction(controls))
    {
        bool activate = false, close = false;
        switch (action->kind)
        {
        case UiActionKind::Navigate:
            if (!action->dy) continue;
            do { selected = (selected + action->dy + 7) % 7; } while (!enabled(selected));
            break;
        case UiActionKind::Cancel: close = true; break;
        case UiActionKind::Confirm:
            if (!action->fromPointer())
            {
                activate = true;
                break;
            }
            if (action->x >= parent.x && action->x < parent.x + parent.w && action->y >= parent.y
                && action->y < parent.y + parent.h)
            {
                // Replay the original pointer event to the parent after closing.
                input.push();
                close = true;
            }
            else
            {
                int index = hit(action->x, action->y);
                if (index < 0) continue;
                selected = index;
                activate = true;
            }
            break;
        case UiActionKind::PointerMove:
        {
            int index = hit(action->x, action->y);
            if (index < 0 || index == selected) continue;
            selected = index;
            break;
        }
        default: continue;
        }
        if (close || (activate && selected == 6)) break;
        if (activate)
        {
            if (selected < 4)
                owner.beginAction(ChangeGameSettingAction{ GameSetting::GrowthMode, selected });
            else
                owner.beginAction(ChangeGameSettingAction{ GameSetting::GrowthPriority, selected - 4 });
            saveOptionToIni("rules", "growth_mode", growthModeName(getGrowthMode(view)));
            saveOptionToIni("rules", "growth_max_priority", growthMaxPriorityName(getGrowthMaxPriority(view)));
        }
        render.requestFrame();
    }
    input.setKey(0);
    input.setButton(0);
    growthLayer.hide();
    render.requestFrame();
    co_return;
}

UiTask<void> GuiMenus::menuSettings()
{
    auto touchMode = input.touch.enter(TouchMode::Menu);
    constexpr int settingsMenuMax = 17;
    constexpr ui::List layout{ 112, 16, 280, settingsMenuMax + 1, 22, 11 };
    const SDL_Rect settings = layout.bounds();
    const int right = settings.x + settings.w - 16;

    auto clampSetting = [](int value, int minValue, int maxValue)
    {
        if (value < minValue) { return minValue; }
        if (value > maxValue) { return maxValue; }
        return value;
    };

    auto saveIntegerSetting = [&](const char* section, const char* key, int value)
    {
        saveOptionToIni(section, key, std::to_string(value));
    };

    auto isNumericSetting = [](int menu)
    {
        return menu >= 0 && menu <= 5;
    };

    auto formatNumericState = [](int value)
    {
        return std::to_string(value);
    };

    auto adjustNumericSetting = [&](int menu, int delta)
    {
        switch (menu)
        {
        case 0:
            preferences.walkSpeed = clampSetting(preferences.walkSpeed + delta, 0, 100);
            saveIntegerSetting("system", "WALK_SPEED", preferences.walkSpeed);
            return true;
        case 1:
            preferences.walkSpeed2 = clampSetting(preferences.walkSpeed2 + delta, 0, 100);
            saveIntegerSetting("system", "WALK_SPEED2", preferences.walkSpeed2);
            return true;
        case 2:
            preferences.battleSpeed = clampSetting(preferences.battleSpeed + delta, 0, 100);
            saveIntegerSetting("system", "BATTLE_SPEED", preferences.battleSpeed);
            return true;
        case 3:
            preferences.volume = clampSetting(preferences.volume + delta, 0, 100);
            saveIntegerSetting("music", "VOLUME", preferences.volume);
            audio.setVolume(preferences.volume, preferences.soundVolume);
            return true;
        case 4:
            preferences.soundVolume = clampSetting(preferences.soundVolume + delta, 0, 100);
            saveIntegerSetting("music", "VOLUMEWAV", preferences.soundVolume);
            audio.setVolume(preferences.volume, preferences.soundVolume);
            return true;
        case 5:
            owner.beginAction(ChangeGameSettingAction{ GameSetting::ExperienceRate,
                clampSetting((int)std::lround(view.state.campaign.expRate) + delta, 1, 100) });
            saveOptionToIni("system", "EXP_RATE", std::to_string((int)std::lround(view.state.campaign.expRate)));
            return true;
        default: return false;
        }
    };

    auto showSettingsMenu = [&](int menu)
    {
        render.panel(settings);

        const std::string labels[settingsMenuMax + 1]
            = { "地圖延時", "場景延時", "戰鬥延時", "音樂音量", "音效音量", "經驗倍率", "簡繁體", "全屏", "半即時",
                  "觸摸行走", "行走慢啟動", "戰鬥顯示血條", hasConfigurableGrowth(view) ? "升級成長" : "升級屬性固定",
                  "顯示場景名", "擴展地面", "畫面風格", "顯示 FPS", "返回" };
        const std::string states[settingsMenuMax] = { formatNumericState(preferences.walkSpeed),
            formatNumericState(preferences.walkSpeed2), formatNumericState(preferences.battleSpeed),
            formatNumericState(preferences.volume), formatNumericState(preferences.soundVolume),
            formatNumericState((int)std::lround(view.state.campaign.expRate)), preferences.simple ? "簡體" : "繁體",
            preferences.fullscreen ? "打開" : "關閉", view.state.campaign.semiRealTime ? "打開" : "關閉",
            preferences.touchWalk ? "打開" : "關閉", preferences.walkSlowStart ? "打開" : "關閉",
            preferences.showBattleHp ? "打開" : "關閉",
            hasConfigurableGrowth(view)       ? growthSettingLabel() :
                view.state.campaign.maxAddPro ? "打開" :
                                                "關閉",
            preferences.showSubsceneName ? "打開" : "關閉", preferences.expandGround ? "打開" : "關閉",
            preferences.smooth == 0 ? "銳利" : "平滑", preferences.showFps ? "打開" : "關閉" };
        for (int i = 0; i <= settingsMenuMax; ++i)
        {
            const auto row = layout.row(i);
            if (i == menu) render.panel(row, ui::Panel::Focus);
            const auto color = i == menu ? ui::light : ui::paper;
            render.label(labels[i], { row.x + 12, row.y, 134, row.h }, color, 17);
            if (i == settingsMenuMax) continue;
            if (isNumericSetting(i))
            {
                render.label("<", { right - 86, row.y, 23, row.h }, ui::bronze, 17, ui::Align::Center);
                render.label(states[i], { right - 63, row.y, 40, row.h }, ui::technique, 18, ui::Align::Center);
                render.label(">", { right - 23, row.y, 23, row.h }, ui::bronze, 17, ui::Align::Center);
            }
            else
            {
                const bool submenu = i == 12 && hasConfigurableGrowth(view);
                render.label(states[i] + (submenu ? "  >" : ""), { right - 103, row.y, 103, row.h },
                    states[i] == "關閉"     ? ui::muted :
                        states[i] == "打開" ? ui::recovery :
                                              ui::technique,
                    17, ui::Align::Right);
            }
        }
    };

    int i = 0;
    auto settingsLayer = render.layer(
        [&]
        {
            showSettingsMenu(i);
        });
    render.requestFrame();
    while (auto action = co_await input.nextAction())
    {
        bool activate = false;
        switch (action->kind)
        {
        case UiActionKind::Navigate:
            if (action->dy)
                i = (i + action->dy + settingsMenuMax + 1) % (settingsMenuMax + 1);
            else if (!adjustNumericSetting(i, action->dx) && action->dx > 0 && i == 12 && hasConfigurableGrowth(view)
                && !action->repeat)
                activate = true;
            render.requestFrame();
            break;
        case UiActionKind::Cancel: i = -1; break;
        case UiActionKind::Confirm:
            if (!action->fromPointer())
            {
                activate = true;
                break;
            }
            if (layout.hit(action->x, action->y) < 0) continue;
            i = layout.hit(action->x, action->y);
            render.requestFrame();
            if (isNumericSetting(i))
            {
                if (action->x >= right - 86 && action->x < right - 63)
                    adjustNumericSetting(i, -1);
                else if (action->x >= right - 23 && action->x < right)
                    adjustNumericSetting(i, 1);
            }
            else
                activate = true;
            break;
        case UiActionKind::PointerMove:
            if (const int next = layout.hit(action->x, action->y); next >= 0 && next != i)
            {
                i = next;
                render.requestFrame();
            }
            continue;
        default: continue;
        }

        if (i < 0) { break; }

        if (!activate)
        {
            input.setKey(0);
            input.setButton(0);
            continue;
        }

        switch (i)
        {
        case 0:
        case 1:
        case 2:
        case 3:
        case 4:
        case 5: break;
        case 6:
            preferences.simple = 1 - preferences.simple;
            saveSystemToggleSettings();
            break;
        case 7:
            render.switchFullscreen();
            saveSystemToggleSettings();
            break;
        case 8:
            owner.beginAction(
                ChangeGameSettingAction{ GameSetting::ProgressBattle, 1 - view.state.campaign.semiRealTime });
            saveSystemToggleSettings();
            break;
        case 9:
            preferences.touchWalk = 1 - preferences.touchWalk;
            saveSystemToggleSettings();
            break;
        case 10:
            preferences.walkSlowStart = !preferences.walkSlowStart;
            saveToggleOptionToIni("system", "WALK_SLOW_START", preferences.walkSlowStart);
            break;
        case 11:
            preferences.showBattleHp = 1 - preferences.showBattleHp;
            saveSystemToggleSettings();
            break;
        case 12:
            if (hasConfigurableGrowth(view)) { co_await menuGrowthSettings(settings); }
            else
            {
                owner.beginAction(
                    ChangeGameSettingAction{ GameSetting::MaximumGrowth, 1 - view.state.campaign.maxAddPro });
                saveSystemToggleSettings();
            }
            break;
        case 13:
            preferences.showSubsceneName = 1 - preferences.showSubsceneName;
            saveSystemToggleSettings();
            break;
        case 14:
            preferences.expandGround = 1 - preferences.expandGround;
            saveSystemToggleSettings();
            if (view.state.control.location == 1) { render.initialScene(); }
            else if (view.state.control.location == 2) { render.initialBFieldImage(); }

            break;
        case 15:
            preferences.smooth = preferences.smooth == 0 ? 2 : 0;
            saveIntegerSetting("system", "SMOOTH", preferences.smooth);
            render.applyRenderScale();
            break;
        case 16:
            preferences.showFps = !preferences.showFps;
            saveToggleOptionToIni("system", "SHOW_FPS", preferences.showFps);
            break;
        case settingsMenuMax: i = -1; break;
        }

        if (i < 0) { break; }
        render.requestFrame();

        input.setKey(0);
        input.setButton(0);
    }

    settingsLayer.hide();
    render.requestFrame();
    co_return;
}

UiTask<void> GuiMenus::menuStatus()
{
    auto touchMode = input.touch.enter(TouchMode::Menu);
    render.requestFrame();

    if (view.state.control.location == 2)
    {
        const GuiBattleAim request{ 0, view.state.battle.battleCursorX, view.state.battle.battleCursorY, 32, 0, 0,
            buildBattleSelection(view.state, 0, BattleSelectionMode::Occupied, 32) };
        const auto aim = co_await selectGuiBattleAim(request);
        if (aim.accepted)
        {
            const int actor = view.state.battle.battleField[2][aim.x][aim.y];
            if (actor >= 0 && actor < view.state.battle.battleRoleCount)
            {
                auto statusLayer = render.layer(
                    [&]
                    {
                        showStatus(view.state.battle.battleRoles[actor].rnum);
                    });
                render.requestFrame();
                co_await waitAnyKey();
            }
        }
    }
    else
    {
        std::vector<int> party;
        for (int id : view.state.campaign.teamList)
            if (id >= 0) party.push_back(id);
        if (party.empty()) co_return;
        int selected = 0;
        const int count = int(party.size());
        const int tab = std::min(116, 552 / count);
        const int left = preferences.centerX - count * tab / 2;
        const auto hit = [&](float x, float y)
        {
            return count > 1 && y >= 9 && y < 42 && x >= left && x < left + count * tab ? (int(x) - left) / tab : -1;
        };
        auto sheet = render.layer(
            [&]
            {
                const int y = count > 1 ? 50 : 39;
                showStatus(party[selected], 40, y);
                if (count < 2) return;
                render.panel({ left - 6, 9, count * tab + 12, 33 }, ui::Panel::Caption);
                for (int i = 0; i < count; ++i)
                {
                    SDL_Rect cell{ left + i * tab, 11, tab, 29 };
                    if (selected == i) render.panel(cell, ui::Panel::Focus);
                    render.label(roleDisplayName(view, party[i]), cell, selected == i ? ui::light : ui::paper, 18,
                        ui::Align::Center);
                }
            });
        while (auto action = co_await input.nextAction())
        {
            if (action->kind == UiActionKind::Cancel) break;
            const int index = hit(action->x, action->y);
            if (action->kind == UiActionKind::Confirm && (!action->fromPointer() || index < 0)) break;
            if (action->kind == UiActionKind::Navigate)
                selected = (selected + action->dx + action->dy + count) % count;
            else if ((action->kind == UiActionKind::PointerMove || action->kind == UiActionKind::Confirm) && index >= 0
                && index != selected)
                selected = index;
            else
                continue;
            render.requestFrame();
        }
    }

    render.requestFrame();
    co_return;
}

void GuiMenus::showStatus(int rnum) { showStatus(rnum, 40, 34); }

void GuiMenus::showStatus(int rnum, int x, int y) { showStatus(rnum, view.state.campaign.roles[rnum], x, y); }

void GuiMenus::showStatus(int rnum, const TRole& role, int x, int y)
{
    std::string strs[22];
    strs[0] = "等級";
    strs[1] = "生命";
    strs[2] = "內力";
    strs[3] = "體力";
    strs[4] = "經驗";
    strs[5] = "升級";
    strs[6] = "攻擊";
    strs[7] = "防禦";
    strs[8] = "輕功";
    strs[9] = "醫療能力";
    strs[10] = "用毒能力";
    strs[11] = "解毒能力";
    strs[12] = "拳掌功夫";
    strs[13] = "御劍能力";
    strs[14] = "耍刀技巧";
    strs[15] = "特殊兵器";
    strs[16] = "暗器技巧";
    strs[17] = "裝備物品";
    strs[18] = "修煉物品";
    strs[19] = "所會武功";
    strs[20] = "受傷";
    strs[21] = "中毒";

    mods::active(view).customizeStatusLabels(strs);
    using enum ui::Align;
    constexpr int width = 720;
    render.panel({ x, y, width, 372 });
    auto text = [&](const std::string& value, int left, int top, int w, Uint32 color = ui::ivory,
                    ui::Align align = ui::Align::Left, int size = 18, int height = 21)
    {
        render.label(value, { x + left, y + top, w, height }, color, size, align);
    };
    auto number = [&](int value, int right, int top, Uint32 color = ui::ivory)
    {
        text(std::to_string(value), right - 70, top, 70, color, Right, 19);
    };
    for (int col : { 221, 414 }) render.fill({ x + col, y + 19, 1, 273 }, ui::rule, 42);
    render.rolePortrait(rnum, role, { x + 54, y + 15, 114, 114 });
    text(roleDisplayName(view, rnum, role), 15, 132, 192, ui::light, Center, 23, 26);
    for (int i = 0; i < 6; ++i) text(strs[i], 24, 162 + i * 22, 60, ui::bronze);
    number(role.Level, 198, 162, ui::light);
    drawVitals(role, { x + 82, y + 184, 116, 22 });
    number(uint16_t(role.Exp), 198, 250, ui::light);
    const int next = nextLevelExperience(view, role);
    text(next >= 0 ? std::to_string(next) : "—", 82, 272, 116, ui::ivory, Right, 19);

    const int stats[]{ role.Attack, role.Defence, role.Speed, role.Medicine, role.UsePoi, role.MedPoi, role.Fist,
        role.Sword, role.Knife, role.Unusual, role.HidWeapon };
    int bonus[std::size(stats)]{ };
    for (int equipment : role.Equip)
    {
        if (equipment < 0) continue;
        const auto& item = view.state.campaign.items[equipment];
        bonus[0] += item.AddAttack;
        bonus[1] += item.AddDefence;
        bonus[2] += item.AddSpeed;
    }
    for (int i = 0; i < 11; ++i)
    {
        text(strs[6 + i], 242, 13 + i * 20, 100, ui::paper);
        number(stats[i] + bonus[i], 393, 13 + i * 20, bonus[i] > 0 ? ui::equipment : ui::change(bonus[i]));
    }

    text(strs[19], 435, 13, 122, ui::bronze, Left, 19);
    text("等級", 558, 13, 36, ui::muted, Right, 15);
    text("威力", 604, 13, 42, ui::muted, Right, 15);
    text("範圍", 656, 13, 41, ui::muted, Right, 15);
    bool learned = false;
    for (int i = 0; i < 10; ++i)
    {
        const int id = role.Magic[i];
        if (id <= 0 || id >= 999) continue;
        learned = true;
        const auto& move = view.state.campaign.magics[id];
        const int level = std::clamp(role.MagLevel[i] / 100, 0, 9);
        const int line = 33 + i * 20;
        text(cp950toutf8(move.Name, sizeof(move.Name)), 435, line, 124, ui::technique);
        number(level + 1, 594, line, ui::light);
        number(move.Attack[level], 646, line);
        text(areaLabel(move.AttAreaType), 660, line, 34, ui::paper, Right, 16);
    }
    if (!learned) text("尚未習得", 435, 41, 240, ui::muted, Left, 16);

    render.fill({ x + 242, y + 237, 151, 1 }, ui::rule, 36);
    render.fill({ x + 435, y + 237, 262, 1 }, ui::rule, 36);
    text(strs[17], 242, 242, 151, ui::bronze);
    text(strs[18], 435, 242, 140, ui::bronze);
    for (int i = 0; i < 2; ++i)
    {
        if (role.Equip[i] < 0) continue;
        const auto& item = view.state.campaign.items[role.Equip[i]];
        text(cp950toutf8(item.Name, sizeof(item.Name)), 242, 263 + i * 19, 151, ui::equipment, Left, 17);
    }
    if (role.Equip[0] < 0 && role.Equip[1] < 0) text("未裝備", 242, 263, 151, ui::muted, Left, 16);
    if (role.PracticeBook >= 0)
    {
        const auto& book = view.state.campaign.items[role.PracticeBook];
        int level = 1;
        for (int i = 0; book.Magic > 0 && i < 10; ++i)
            if (role.Magic[i] == book.Magic)
            {
                level = role.MagLevel[i] / 100 + 1;
                break;
            }
        const int needed = level * book.NeedExp * (7 - role.Aptitude / 15);
        text(cp950toutf8(book.Name, sizeof(book.Name)), 435, 263, 262, ui::technique);
        const auto progress = level >= 10 ? std::format("已練滿    經驗 {}", role.ExpForBook) :
                                            std::format("{} / {}", role.ExpForBook, needed);
        text(progress, 435, 282, 262, level >= 10 ? ui::recovery : ui::light, Left, 17);
    }
    else
        text("未修煉", 435, 263, 262, ui::muted, Left, 16);

    // Keep Dragon's extra attributes together below the three main columns.
    render.fill({ x + 22, y + 309, width - 44, 1 }, ui::rule, 53);
    const char* sex = role.Sexual == 1 ? "女" : role.Sexual == 2 ? "太監" : "男";
    const std::string names[]{ "序號", strs[20], strs[21], "抗毒", "攻擊帶毒", "資質", "學識", "體質", "左右互搏",
        "道德", "聲望", "性別" };
    const int values[]{ rnum, role.Hurt, role.Poison, role.DefPoi, role.AttPoi, role.Aptitude, role.Knowledge,
        role.IncLife, role.AttTwice, role.Ethics, role.Repute };
    for (int i = 0; i < 12; ++i)
    {
        const int left = 23 + i % 6 * 115, top = 316 + i / 6 * 21;
        const auto color = i == 1 && role.Hurt ? ui::wounded : i == 2 && role.Poison ? ui::poison : ui::ivory;
        text(names[i], left, top, 62, ui::muted, Left, 15);
        text(i == 11 ? sex : std::to_string(values[i]), left + 62, top, 37, color, Right, 16);
    }
}

void GuiMenus::drawVitals(const TRole& role, SDL_Rect line)
{
    const auto hp = role.Hurt >= 67 ? ui::wounded : role.Hurt >= 34 ? ui::yang : ui::vitality;
    const auto maxHp = role.Poison >= 67 ? ui::poison : role.Poison >= 34 ? 0xe3caf5u : ui::ivory;
    const int split = line.x + line.w / 2;
    auto pair = [&](int now, int limit, Uint32 value, Uint32 maximum)
    {
        render.label(std::to_string(now), { line.x, line.y, split - line.x - 10, line.h }, value, 19, ui::Align::Right);
        render.label("/", { split - 5, line.y, 10, line.h }, ui::muted, 18, ui::Align::Center);
        render.label(std::to_string(limit), { split + 10, line.y, line.x + line.w - split - 10, line.h }, maximum, 19);
        line.y += line.h;
    };
    pair(role.CurrentHP, role.MaxHP, hp, maxHp);
    pair(role.CurrentMP, role.MaxMP, ui::energy(role.MPType), ui::ivory);
    pair(role.PhyPower, view.content.maxPhysicalPower, ui::recovery, ui::ivory);
}

void GuiMenus::showSimpleStatus(int rnum, int x, int y)
{ showSimpleStatus(rnum, view.state.campaign.roles[rnum], x, y); }

void GuiMenus::showSimpleStatus(int rnum, const TRole& role, int x, int y)
{
    constexpr int width = 170;
    render.panel({ x, y, width, 284 });
    render.rolePortrait(rnum, role, { x + 21, y + 15, 128, 128 });
    render.label(
        roleDisplayName(view, rnum, role), { x + 12, y + 147, width - 24, 28 }, ui::light, 23, ui::Align::Center);
    render.fill({ x + 15, y + 179, width - 30, 1 }, ui::rule, 48);
    const char* labels[]{ "等級", "生命", "內力", "體力" };
    for (int i = 0; i < 4; ++i) render.label(labels[i], { x + 15, y + 184 + i * 22, 40, 22 }, ui::paper, 18);
    render.label(std::to_string(role.Level), { x + 55, y + 184, 40, 22 }, ui::light, 19, ui::Align::Right);
    drawVitals(role, { x + 55, y + 206, 100, 22 });
}

UiTask<int> GuiMenus::menuSystem()
{
    std::string word[4];
    word[0] = "讀取";
    word[1] = "存檔";
    word[2] = "設置";
    word[3] = "離開";
    int i = 0;
    bool childOpen = false;
    auto parentLayer = render.layer(
        [&]
        {
            if (childOpen && i != 2) render.list({ 112, 34, 78, 4 }, word, i, 21);
        });
    while (i >= 0)
    {
        childOpen = false;
        i = co_await commonMenu(112, 34, 78, word, i);
        childOpen = true;
        switch (i)
        {
        case 0: co_await menuLoad(); break;
        case 1: co_await menuSave(); break;
        case 2: co_await menuSettings(); break;
        case 3: co_await menuQuit(); break;
        }
        if (view.state.control.location == 3) { break; }

        render.requestFrame();
    }
    co_return i;
}

static std::string getFileDateStr(const std::string& filename)
{
    auto t = filefunc::getFileTime(filename);
    return t.empty() ? "-------------------" : t;
}

UiTask<void> GuiMenus::showSaveFailure(const ActionResult& outcome)
{
    if (outcome.accepted) co_return;
    auto errorLayer = render.layer(
        [&]
        {
            render.caption(outcome.reason, 120, 230, 560);
        });
    render.requestFrame();
    co_await waitAnyKey();
    co_return;
}

UiTask<void> GuiMenus::menuLoad()
{
    const char* names[] = { "進度一", "進度二", "進度三", "進度四", "進度五", "進度六", "進度七", "進度八", "進度九",
        "進度十", "自動檔" };
    std::string menuStr[11];
    for (int i = 0; i < 11; i++)
    {
        const auto filename = gameSlotPath(view, i + 1).string();
        menuStr[i] = std::string(names[i]) + " " + getFileDateStr(filename);
    }
    int sel = co_await commonMenu(200, 34, 298, menuStr);
    if (sel >= 0)
    {
        const auto outcome = loadGameSlot(owner, sel + 1);
        if (!outcome.accepted)
        {
            co_await showSaveFailure(outcome);
            co_return;
        }
        session.resetPresentation();
        co_await session.playGuiGameEvents();

        if (view.state.control.location == 1) { co_await session.showSceneName(view.state.exploration.currentScene); }
        render.requestFrame();
    }
    co_return;
}

UiTask<int> GuiMenus::menuLoadAtBeginning()
{
    const char* names[] = { "載入進度一", "載入進度二", "載入進度三", "載入進度四", "載入進度五", "載入進度六",
        "載入進度七", "載入進度八", "載入進度九", "載入進度十", "載入自動檔" };

    render.requestFrame();
    std::string menuStr[11];
    for (int i = 0; i < 11; i++)
    {
        const auto filename = gameSlotPath(view, i + 1).string();
        menuStr[i] = std::string(names[i]) + " " + getFileDateStr(filename);
    }
    int sel = co_await commonMenu(preferences.centerX - 164, 62, 328, menuStr);
    if (sel >= 0)
    {
        const auto outcome = loadGameSlot(owner, sel + 1);
        if (!outcome.accepted)
        {
            co_await showSaveFailure(outcome);
            co_return -1;
        }
        session.resetPresentation();
        co_await session.playGuiGameEvents();
        co_await session.playScreenFade(true);
    }
    co_return sel;
}

UiTask<void> GuiMenus::menuSave()
{
    const auto availability = evaluateGameSave(view.state);
    if (!availability.accepted)
    {
        auto noticeLayer = render.layer(
            [&]
            {
                render.caption("請先完成事件後再存檔", 200, 34, 240);
            });
        render.requestFrame();
        co_await waitAnyKey();
        co_return;
    }
    const char* names[]
        = { "進度一", "進度二", "進度三", "進度四", "進度五", "進度六", "進度七", "進度八", "進度九", "進度十" };
    std::string menuStr[10];
    for (int i = 0; i < 10; i++)
    {
        const auto filename = gameSlotPath(view, i + 1).string();
        menuStr[i] = std::string(names[i]) + " " + getFileDateStr(filename);
    }
    int sel = co_await commonMenu(200, 34, 298, menuStr);
    if (sel >= 0) { co_await showSaveFailure(saveGameSlot(owner, sel + 1)); }
    co_return;
}

UiTask<void> GuiMenus::menuQuit()
{
    std::string menuStr[2];
    menuStr[0] = "取消";
    menuStr[1] = "確認";
    int menu = co_await commonMenu(200, 34, 78, menuStr);
    if (menu == 1)
    {
        owner.beginAction(ReturnToTitleAction{ });
        co_return;
    }
    co_return;
}

UiTask<int> GuiMenus::teleport()
{
    auto touchMode = input.touch.enter(TouchMode::Menu);
    WorldMapOverview overview(render.screenWidth(), render.screenHeight());
    auto sceneAt = [&](int x, int y)
    {
        int scene = -1;
        int nearest = 19;
        for (int i = 0; i < view.state.campaign.sceneAmount; i++)
        {
            int sx = view.state.campaign.scenes[i].MainEntranceX1;
            int sy = view.state.campaign.scenes[i].MainEntranceY1;
            if (sx <= 0 || sx >= 480 || sy <= 0 || sy >= 480) { continue; }
            auto point = overview.screenPosition(sx, sy);
            int dx = x - point.x, dy = y - point.y;
            int distance = dx * dx + dy * dy;
            if (std::abs(dx) <= 3 && std::abs(dy) <= 3 && distance < nearest)
            {
                scene = i;
                nearest = distance;
            }
        }
        return scene;
    };

    auto drawOverview = [&](int hoverScene)
    {
        render.panel({ 36, 33, render.screenWidth() - 72, render.screenHeight() - 66 });
        overview.draw(render);
        const auto& p = view.state.exploration;
        const auto marker = [&](TPosition point, Uint32 color, int radius)
        {
            const int s = 2 * radius + 1;
            render.fill({ point.x - radius - 1, point.y - radius - 1, s + 2, s + 2 }, ui::coal, 90);
            render.fill({ point.x - radius, point.y - radius, s, s }, color);
        };
        for (int i = 0; i < view.state.campaign.sceneAmount; i++)
        {
            const auto& scene = view.state.campaign.scenes[i];
            const int sx = scene.MainEntranceX1, sy = scene.MainEntranceY1;
            if (sx > 0 && sx < 480 && sy > 0 && sy < 480)
                marker(overview.screenPosition(sx, sy), i == hoverScene ? ui::light : ui::ivory, 2);
        }
        marker(overview.screenPosition(p.worldX, p.worldY), ui::wounded, 3);
        render.label("大地圖", { 56, 48, 140, 26 }, ui::light, 21);
        marker({ 61, 91 }, ui::wounded, 3);
        render.label(std::format("位置  {}，{}", p.worldY, p.worldX), { 72, 79, 165, 23 }, ui::paper, 16);
        if (hoverScene >= 0)
        {
            const auto& scene = view.state.campaign.scenes[hoverScene];
            const auto point = overview.screenPosition(scene.MainEntranceX1, scene.MainEntranceY1);
            const auto name = cp950toutf8(scene.Name, sizeof(scene.Name));
            const int width = drawLength(name) * 10 + 18;
            const int x = std::clamp(point.x - width / 2, 22, render.screenWidth() - width - 22);
            const int y = point.y > 60 ? point.y - 39 : point.y + 10;
            render.caption(name, x, y, width);
        }
    };

    int mx, my;
    input.getMouseState(mx, my);
    int hoverScene = sceneAt(mx, my);
    auto overviewLayer = render.layer(
        [&]
        {
            drawOverview(hoverScene);
        });
    render.requestFrame();
    while (auto action = co_await input.nextAction())
    {
        // Preserve event coordinates while draining queued pointer motion.
        do
        {
            if (action->kind == UiActionKind::Cancel) co_return 0;
            if (action->kind == UiActionKind::PointerMove
                || (action->kind == UiActionKind::Confirm && action->fromPointer()))
            {
                mx = int(std::lround(action->x));
                my = int(std::lround(action->y));
            }
            if (action->kind == UiActionKind::Confirm)
            {
                if (!action->fromPointer()) co_return 0;
                int scene = sceneAt(mx, my);
                auto tile = overview.mapPosition(float(mx), float(my));
                if (scene >= 0)
                    tile = { view.state.campaign.scenes[scene].MainEntranceX1,
                        view.state.campaign.scenes[scene].MainEntranceY1 };
                if (inRegion(tile.x, tile.y, 0, 0, 480, 480))
                {
                    const auto result = owner.beginAction(TeleportAction{ tile.x, tile.y, scene });
                    if (!result.accepted)
                    {
                        co_await showSaveFailure(result);
                        continue;
                    }
                    overviewLayer.hide();
                    co_await session.driveGuiGameOperation();
                    if (view.state.control.location == 1)
                    {
                        saveGameSlot(owner, 11);
                        co_await session.walkInScene();
                    }
                    input.cleanKeyValue();
                    co_return 1;
                }
            }
        } while ((action = co_await input.nextAction({ }, std::chrono::milliseconds(0))));
        int nextHover = sceneAt(mx, my);
        if (nextHover != hoverScene)
        {
            hoverScene = nextHover;
            render.requestFrame();
        }
    }
    co_return 0;
}

UiTask<int> GuiMenus::teleportByList()
{
    if (view.state.campaign.sceneAmount <= 0) { co_return 0; }

    std::vector<std::string> sceneMenu;
    std::vector<int> sceneIdx;
    std::vector<std::string> sortKey;
    sceneMenu.reserve(view.state.campaign.sceneAmount);
    sceneIdx.reserve(view.state.campaign.sceneAmount);
    sortKey.reserve(view.state.campaign.sceneAmount);

    // 仅显示当前可进入的场景，并提取排序键（末字符）
    for (int i = 0; i < view.state.campaign.sceneAmount; i++)
    {
        if (!owner.validateAction(TeleportAction{ -1, -1, i }).accepted) { continue; }
        sceneIdx.push_back(i);
        std::string nameStr
            = cp950toutf8(view.state.campaign.scenes[i].Name, sizeof(view.state.campaign.scenes[i].Name));
        if (drawLength(nameStr) <= 0) { nameStr = std::format("場景{}", i); }
        // 取最后一个UTF-8字符
        int k = (int)nameStr.size();
        if (k > 0)
        {
            k--;
            while (k > 0 && ((unsigned char)nameStr[k] & 0xC0) == 0x80) { k--; }
            sortKey.push_back(nameStr.substr(k));
        }
        else
        {
            sortKey.push_back("");
        }
        sceneMenu.push_back(nameStr);
    }

    if (sceneIdx.empty())
    {
        auto promptLayer = render.layer(
            [&]
            {
                render.caption("無可傳送場景", 80, 30, 172);
            });
        render.requestFrame();
        co_await waitAnyKey();
        co_return 0;
    }

    // 插入排序（按末字符+编号）
    for (int i = 1; i < (int)sceneIdx.size(); i++)
    {
        int tmpI = sceneIdx[i];
        std::string tmpS = sortKey[i];
        int j = i - 1;
        while (j >= 0 && (sortKey[j] > tmpS || (sortKey[j] == tmpS && sceneIdx[j] > tmpI)))
        {
            sceneIdx[j + 1] = sceneIdx[j];
            sortKey[j + 1] = sortKey[j];
            j--;
        }
        sceneIdx[j + 1] = tmpI;
        sortKey[j + 1] = tmpS;
    }

    // 重建菜单字符串（排序后）
    for (int i = 0; i < (int)sceneIdx.size(); i++)
    {
        int sc = sceneIdx[i];
        std::string nameStr
            = cp950toutf8(view.state.campaign.scenes[sc].Name, sizeof(view.state.campaign.scenes[sc].Name));
        if (drawLength(nameStr) <= 0) { nameStr = std::format("場景{}", sc); }
        sceneMenu[i] = nameStr;
    }

    auto promptLayer = render.layer(
        [&]
        {
            render.caption("傳送列表", 73, 22, 654);
        });
    render.requestFrame();
    int maxShowRows = 16;
    if (preferences.cellPhone == 1) { maxShowRows = 8; }
    int menu = co_await commonGridMenu(80, 64, 5, 128, maxShowRows, sceneMenu);
    if (menu < 0) { co_return 0; }

    int scene = sceneIdx[menu];
    const auto result = owner.beginAction(TeleportAction{ -1, -1, scene });
    if (!result.accepted)
    {
        co_await showSaveFailure(result);
        co_return 0;
    }
    promptLayer.hide();
    co_await session.driveGuiGameOperation();
    saveGameSlot(owner, 11);
    co_await session.walkInScene();
    co_return 1;
}

// EnterString (from event system, moved here for accessibility)
UiTask<bool> GuiMenus::enterString(std::string& str, int x, int y, int w, int h)
{
    auto touchMode = input.touch.enter(TouchMode::Text);
#ifdef __EMSCRIPTEN__
    webBeginString(str);
    for (;;)
    {
        const int result = webPollString(str);
        if (result) co_return result == 1;
        co_await input.delay(std::chrono::milliseconds(16));
    }
#endif
    int drawX = x;
    int drawY = y;
    if (preferences.cellPhone != 0)
    {
        // On phone, keep input box away from IME by pinning it near top-left.
        drawX = 8;
        drawY = 8;
    }
    SDL_Rect r = { drawX, drawY, w, h };
    render.startTextInput(r);

    struct StopTextInput
    {
        GuiRenderer& render;

        ~StopTextInput() { render.stopTextInput(); }
    } stop{ render };

    using Clock = std::chrono::steady_clock;
    constexpr auto blinkInterval = std::chrono::milliseconds(500);
    auto blinkStart = Clock::now();
    auto inputLayer = render.layer(
        [&]
        {
            const bool visible = ((Clock::now() - blinkStart) / blinkInterval) % 2 == 0;
            // Balance the cursor cell on both sides so the name stays centered.
            render.caption(" " + str + (visible ? "_" : " "), drawX, drawY, w);
        });
    const UiBindings controls{ .space = UiActionKind::Key, .primary = UiActionKind::None };
    while (true)
    {
        render.requestFrame();
        const auto remaining = blinkInterval - (Clock::now() - blinkStart) % blinkInterval;
        auto action = co_await input.nextAction(controls, std::chrono::ceil<std::chrono::milliseconds>(remaining));
        if (!action) continue;

        switch (action->kind)
        {
        case UiActionKind::Text:
            str += input.text();
            blinkStart = Clock::now();
            break;
        case UiActionKind::Confirm: co_return true;
        case UiActionKind::Cancel: co_return false;
        case UiActionKind::Backspace:
        {
            blinkStart = Clock::now();
            int l = (int)str.size();
            if (l >= 3 && (uint8_t)str[l - 1] >= 128) { str.resize(l - 3); }
            else if (l >= 1) { str.resize(l - 1); }
        }
        break;
        default: break;
        }
    }
}

UiTask<int> GuiMenus::selectTeamMembers()
{
    auto touchMode = input.touch.enter(TouchMode::Menu);
    const auto roster = owner.battleRoster();
    if (!roster) co_return 0;

    int result = 0, max = static_cast<int>(roster->entries.size()) + 1, menu = 0;
    int allMask = 0;
    std::string menuStr[9];
    for (size_t index = 0; index < roster->entries.size(); ++index)
    {
        menuStr[index + 1] = roster->entries[index].name;
        allMask |= 1 << roster->entries[index].slot;
    }
    menuStr[0] = "全員參戰";
    menuStr[max] = "開始戰鬥";
    const ui::List layout{ preferences.centerX - 104, 108, 208, max + 1, 29 };
    auto showMultiMenu = [&]
    {
        auto box = layout.bounds();
        box.y -= 32;
        box.h += 32;
        render.panel(box);
        render.label("選擇參戰人物", { box.x, box.y + 8, box.w, 25 }, ui::light, 19, ui::Align::Center);
        render.fill({ box.x + 16, box.y + 36, box.w - 32, 1 }, ui::rule, 46);
        for (int i = 0; i <= max; ++i)
        {
            const auto row = layout.row(i);
            if (i == menu) render.panel(row, ui::Panel::Focus);
            render.label(menuStr[i], { row.x + 15, row.y, 130, row.h }, i == menu ? ui::light : ui::ivory);
            if (i > 0 && i < max && (result & (1 << roster->entries[i - 1].slot)))
                render.label("參戰", { row.x + 136, row.y, 48, row.h }, ui::bronze, 16, ui::Align::Right);
        }
    };
    auto showMultiMenuLayer = render.layer(showMultiMenu);

    render.requestFrame();
    const UiBindings controls{ .navigation = UiNavigation::Release };
    while (auto action = co_await input.nextAction(controls))
    {
        const int row = layout.hit(action->x, action->y);
        if (action->kind == UiActionKind::Navigate)
            menu = (menu + action->dy + max + 1) % (max + 1);
        else if (action->kind == UiActionKind::PointerMove && row >= 0)
            menu = row;
        else if (action->kind == UiActionKind::Confirm && (!action->fromPointer() || row >= 0))
        {
            if (action->fromPointer()) menu = row;
            if (menu == max)
            {
                if (result) break;
            }
            else if (menu > 0)
                result ^= 1 << roster->entries[menu - 1].slot;
            else
                result = result < allMask ? allMask : 0;
        }
        else
            continue;
        render.requestFrame();
    }
    co_return result;
}

UiTask<BattleCommand> GuiMenus::selectGuiBattleCommand(int actor)
{
    auto touchMode = input.touch.enter(TouchMode::Battle);
    int menu = co_await battleMenu(actor);
    BattleCommand command;
    if (menu < 0) co_return command;
    command.action = static_cast<BattleAction>(menu);
    int role = view.state.battle.battleRoles[actor].rnum;
    if (command.action == BattleAction::Auto)
    {
        if (mods::active(view).battleSpecialEvent() >= 0)
            command.action = BattleAction::Special;
        else if (!co_await teamModeMenu(command.autoModes))
            command.action = BattleAction::None;
        co_return command;
    }
    if (command.action == BattleAction::Status)
    {
        co_await menuStatus();
        co_return BattleCommand{ BattleAction::None };
    }
    int magic = -1;
    if (command.action == BattleAction::Attack)
    {
        magic = co_await selectMagic(role);
        if (magic < 0) co_return BattleCommand{ BattleAction::None };
        for (int slot = 0; slot < 10; ++slot)
            if (view.state.campaign.roles[role].Magic[slot] == magic)
            {
                command.magicSlot = slot;
                break;
            }
    }
    if (command.action == BattleAction::Item)
    {
        command.item = co_await selectGuiItem();
        if (command.item < 0) co_return BattleCommand{ BattleAction::None };
    }
    auto info = evaluateBattleAction(view, actor, command, false);
    if (!info.available) co_return BattleCommand{ BattleAction::None };
    if (info.needsTarget || (command.action == BattleAction::Attack && info.area == 2))
    {
        const auto& b = view.state.battle.battleRoles[actor];
        GuiBattleAim request{ actor, b.X, b.Y, info.range, info.area, info.radius, { }, command.action, magic };
        if (info.needsTarget)
        {
            const auto mode = command.action == BattleAction::Move ? BattleSelectionMode::Movement :
                                                                     BattleSelectionMode::TargetInRange;
            request.selection = buildBattleSelection(view.state, actor, mode, info.range);
        }
        const auto selected = co_await selectGuiBattleAim(request);
        if (!selected.accepted) co_return BattleCommand{ BattleAction::None };
        if (info.needsTarget)
        {
            command.x = selected.x;
            command.y = selected.y;
        }
    }
    if (!evaluateBattleAction(view, actor, command).available) co_return BattleCommand{ BattleAction::None };
    co_return command;
}

TPosition GuiMenus::battleTouch(float px, float py, int originX, int originY, bool preferActor)
{
    const float dx = px - preferences.centerX, dy = py - preferences.centerY;
    TPosition tile{ originX + int(std::lround((2 * dy - dx) / 36)), originY + int(std::lround((2 * dy + dx) / 36)) };
    if (!preferActor) return tile;
    const auto& battle = view.state.battle;
    float best = 1;
    for (int i = 0; i < battle.battleRoleCount; ++i)
    {
        const auto& actor = battle.battleRoles[i];
        if (actor.Dead) continue;
        const auto p = render.getPositionOnScreen(actor.X, actor.Y, originX, originY);
        const float distance = std::hypot((px - p.x) / 13, (py - p.y + 16) / 21);
        if (distance < best)
        {
            tile = { actor.X, actor.Y };
            best = distance;
        }
    }
    return tile;
}

UiTask<void> GuiMenus::inspectBattleTile(TPosition tile)
{
    if (unsigned(tile.x) >= 64 || unsigned(tile.y) >= 64) co_return;
    const auto& battle = view.state.battle;
    const int actor = battle.battleField[2][tile.x][tile.y];
    auto mode = input.touch.enter(TouchMode::Menu);
    auto sheet = render.layer(
        [&]
        {
            if (actor >= 0 && actor < battle.battleRoleCount)
                showStatus(battle.battleRoles[actor].rnum);
            else
                render.caption(std::format("位置 {}，{}   {}", tile.y, tile.x,
                                   battleTerrainPassable(view.state, tile.x, tile.y) ? "空地" : "障礙"),
                    preferences.centerX - 125, 90, 250);
        });
    render.requestFrame();
    co_await waitAnyKey();
    sheet.hide();
    render.requestFrame();
}

UiTask<int> GuiMenus::battleMenu(int bnum)
{
    auto touchMode = input.touch.enter(TouchMode::Battle);
    static const char* word[] = { "移動", "攻擊", "用毒", "解毒", "醫療", "物品", "等待", "狀態", "休息", "自動" };
    constexpr Uint32 colors[]{ ui::ivory, ui::vitality, ui::poison, ui::recovery, ui::recovery, ui::technique,
        ui::ivory, ui::ivory, ui::ivory, ui::ivory };
    std::vector<int> actions;
    for (int i = 0; i < 10; ++i)
    {
        BattleCommand command;
        command.action = static_cast<BattleAction>(i);
        if (evaluateBattleAction(view, bnum, command, false).available) actions.push_back(i);
    }
    if (actions.empty()) co_return -1;
    int menu = 0;
    const ui::List layout{ 28, 76, 88, int(actions.size()), 31, 10 };
    const auto round = std::format("回合 {}", view.state.battle.battleRound);
    auto layer = render.layer(
        [&]
        {
            auto box = layout.bounds();
            box.y -= 32;
            box.h += 32;
            render.panel(box);
            render.label(round, { box.x + 9, box.y + 8, box.w - 18, 24 }, ui::bronze, 16, ui::Align::Center);
            render.fill({ box.x + 14, box.y + 35, box.w - 28, 1 }, ui::rule, 56);
            for (int i = 0; i < layout.rows; ++i)
            {
                const auto row = layout.row(i);
                if (i == menu) render.panel(row, ui::Panel::Focus);
                render.label(word[actions[i]], row, i == menu ? ui::light : colors[actions[i]], 22, ui::Align::Center);
            }
            showSimpleStatus(view.state.battle.battleRoles[bnum].rnum, render.screenWidth() - 198, box.y);
        });
    const UiBindings controls{ .navigation = UiNavigation::Release };
    while (auto action = co_await input.nextAction(controls))
    {
        if (action->kind == UiActionKind::Cancel) break;
        const int row = layout.hit(action->x, action->y);
        if (action->fromTouch() && row < 0
            && (action->kind == UiActionKind::Confirm || action->kind == UiActionKind::Inspect))
        {
            const auto& battle = view.state.battle;
            co_await inspectBattleTile(
                battleTouch(action->x, action->y, battle.battleCursorX, battle.battleCursorY, true));
            continue;
        }
        if (action->kind == UiActionKind::Confirm)
        {
            if (!action->fromPointer()) co_return actions[menu];
            if (row >= 0) co_return actions[row];
        }
        if (action->kind == UiActionKind::Navigate)
            menu = (menu + action->dy + layout.rows) % layout.rows;
        else if (action->kind == UiActionKind::PointerMove && row >= 0 && row != menu)
            menu = row;
        else
            continue;
        render.requestFrame();
    }
    co_return -1;
}

UiTask<GuiBattleAimResult> GuiMenus::selectGuiBattleAim(const GuiBattleAim& request)
{
    auto touchMode = input.touch.enter(TouchMode::Target);
    int x = request.originX, y = request.originY;
    if (request.area == 1)
    {
        const auto face = view.state.battle.battleRoles[request.actor].Face;
        const int dx[]{ -1, 0, 0, 1 }, dy[]{ 0, 1, -1, 0 };
        const int tx = x + dx[face], ty = y + dy[face];
        if (request.selectable(tx, ty))
        {
            x = tx;
            y = ty;
        }
    }
    std::string title;
    if (request.magic > 0 && request.magic < view.state.campaign.magicCount)
    {
        const auto& move = view.state.campaign.magics[request.magic];
        title = cp950toutf8(move.Name, sizeof(move.Name));
    }
    else if (request.action == BattleAction::Move)
        title = "移動";
    const int nameWidth = std::clamp(drawLength(title) * 10, 48, 138);
    const int left = preferences.centerX - (nameWidth + 130) / 2;
    bool preview = false;
    auto draw = [&]
    {
        const int targets = render.drawBattleCursor(request, x, y);
        if (preview) render.caption("再點一次確認 · 長按查看", preferences.centerX - 130, 66, 260);
        const int actor = view.state.battle.battleField[2][x][y];
        if (actor >= 0 && actor < view.state.battle.battleRoleCount)
            showSimpleStatus(view.state.battle.battleRoles[actor].rnum, render.screenWidth() - 198, 44);
        if (!title.empty())
        {
            render.panel({ left, 30, nameWidth + 130, 32 }, ui::Panel::Caption);
            render.label(title, { left + 14, 30, nameWidth, 32 }, ui::light, 19, ui::Align::Center);
            render.fill({ left + nameWidth + 26, 38, 1, 16 }, ui::rule, 60);
            const SDL_Rect hint{ left + nameWidth + 34, 30, 84, 32 };
            if (request.action == BattleAction::Move)
                render.label(std::format("{} / {} 步", request.selection.distance[x][y], request.range), hint,
                    ui::technique, 16, ui::Align::Center);
            else if (request.area == 1)
                render.label("選擇方向", hint, ui::ivory, 16, ui::Align::Center);
            else
                render.label(std::format("敵方 {} 人", targets), hint, targets ? ui::vitality : ui::muted, 16,
                    ui::Align::Center);
        }
        else if (request.area == 1)
            render.caption("選擇攻擊方向", preferences.centerX - 74, 32, 148);
    };
    auto aimBackground = render.background(draw);
    render.requestFrame();
    const UiBindings controls{ .navigation = request.area == 1 ? UiNavigation::Release : UiNavigation::Press };
    while (auto action = co_await input.nextAction(controls))
    {
        if (action->kind == UiActionKind::Cancel) break;
        const bool direction = request.area == 1;
        if (action->kind == UiActionKind::Inspect)
        {
            preview = false;
            co_await inspectBattleTile(battleTouch(action->x, action->y, request.originX, request.originY, true));
            continue;
        }
        if (action->kind == UiActionKind::FocusLost || action->kind == UiActionKind::Navigate) preview = false;
        if (action->kind == UiActionKind::Navigate)
        {
            const int tx = (direction ? request.originX : x) + action->dy;
            const int ty = (direction ? request.originY : y) + action->dx;
            if (!request.selectable(tx, ty)) continue;
            x = tx;
            y = ty;
        }
        if (action->kind == UiActionKind::PointerMove || action->fromPointer())
        {
            if (!preferences.touchWalk && !action->fromTouch()) continue;
            // A tap can arrive without a motion event. Round the inverse
            // projection symmetrically on both sides of the camera.
            const float dx = action->x - preferences.centerX, dy = action->y - preferences.centerY;
            int tx = request.originX, ty = request.originY;
            if (direction)
            {
                if (dx < 0 && dy < 0)
                    --ty;
                else if (dx < 0)
                    ++tx;
                else if (dy < 0)
                    --tx;
                else
                    ++ty;
            }
            else
            {
                const auto cell = battleTouch(action->x, action->y, request.originX, request.originY,
                    action->fromTouch() && request.action != BattleAction::Move);
                tx = cell.x;
                ty = cell.y;
            }
            if (!request.selectable(tx, ty))
            {
                preview = false;
                render.requestFrame();
                continue;
            }
            if (action->fromTouch() && (!preview || x != tx || y != ty))
            {
                x = tx;
                y = ty;
                preview = true;
                render.requestFrame();
                continue;
            }
            preview = false;
            if (action->kind == UiActionKind::PointerMove && tx == x && ty == y) continue;
            x = tx;
            y = ty;
        }
        if (action->kind == UiActionKind::Confirm && request.selectable(x, y))
        {
            co_return GuiBattleAimResult{ true, x, y };
        }
        render.requestFrame();
    }
    co_return GuiBattleAimResult{ false, x, y };
}

UiTask<int> GuiMenus::selectMagic(int rnum)
{
    const auto& role = view.state.campaign.roles[rnum];
    const auto slots = learnedMagicSlots(view.state, rnum);
    if (slots.empty()) co_return -1;
    const ui::List layout{ 28, 44, 188, int(slots.size()), 30 };
    int menu = 0;
    auto layer = render.layer(
        [&]
        {
            render.panel(layout.bounds());
            for (int i = 0; i < layout.rows; ++i)
            {
                const auto& move = view.state.campaign.magics[role.Magic[slots[i]]];
                const auto row = layout.row(i);
                if (i == menu)
                {
                    render.panel(row, ui::Panel::Focus);
                    render.panel({ row.x + 2, row.y + 8, 12, 14 }, ui::Panel::SkillMark);
                }
                render.label(cp950toutf8(move.Name, sizeof(move.Name)), { row.x + 17, row.y, 125, row.h },
                    i == menu ? ui::light : ui::technique, 19);
                render.label(std::to_string(role.MagLevel[slots[i]] / 100 + 1), { row.x + 142, row.y, 24, row.h },
                    ui::bronze, 19, ui::Align::Right);
            }
        });
    const UiBindings controls{ .navigation = UiNavigation::Release };
    while (auto action = co_await input.nextAction(controls))
    {
        if (action->kind == UiActionKind::Cancel) break;
        const int row = layout.hit(action->x, action->y);
        if (action->kind == UiActionKind::Confirm)
        {
            if (!action->fromPointer()) co_return role.Magic[slots[menu]];
            if (row >= 0) co_return role.Magic[slots[row]];
        }
        if (action->kind == UiActionKind::Navigate)
            menu = (menu + action->dy + layout.rows) % layout.rows;
        else if (action->kind == UiActionKind::PointerMove && row >= 0 && row != menu)
            menu = row;
        else
            continue;
        render.requestFrame();
    }
    co_return -1;
}

UiTask<bool> GuiMenus::teamModeMenu(std::vector<BattleAutoMode>& choices)
{
    auto touchMode = input.touch.enter(TouchMode::Menu);
    // Pascal: per-character auto mode selection

    std::string modestring[4] = { "手動", "全攻", "平衡", "混子" };
    std::string confirmStr = "確認";

    // Collect alive team 0 members
    int amount = 0;
    std::vector<std::string> namestr;
    std::vector<int> a;    // brole indices
    for (const auto& choice : battleAutoModeChoices(view.state))
    {
        namestr.push_back(roleDisplayName(view, view.state.battle.battleRoles[choice.actor].rnum));
        a.push_back(choice.actor);
        amount++;
    }
    const ui::List layout{ 28, 44, 204, amount + 1, std::min(29, 342 / (amount + 1)) };

    // Save current modes in case of cancel
    std::vector<int> tempmode(view.state.battle.battleRoleCount);
    for (int i = 0; i < view.state.battle.battleRoleCount; i++)
    {
        tempmode[i] = view.state.battle.battleRoles[i].AutoMode;
    }

    int menu = 0;

    auto showTeamModeMenu = [&]
    {
        render.panel(layout.bounds());
        for (int i = 0; i <= amount; ++i)
        {
            const auto row = layout.row(i);
            const bool active = menu == (i == amount ? -2 : i);
            if (active) render.panel(row, ui::Panel::Focus);
            render.label(i == amount ? confirmStr : namestr[i], { row.x + 12, row.y, 108, row.h },
                active ? ui::light : ui::ivory, 18);
            if (i < amount)
                render.label(
                    modestring[tempmode[a[i]]], { row.x + 123, row.y, 59, row.h }, ui::bronze, 18, ui::Align::Right);
        }
    };
    auto showTeamModeMenuLayer = render.layer(showTeamModeMenu);

    bool result = true;

    render.requestFrame();

    const UiBindings controls{ .navigation = UiNavigation::Release, .primary = UiActionKind::ToggleSelection };
    while (auto action = co_await input.nextAction(controls))
    {
        if (action->kind == UiActionKind::Confirm) break;
        if (action->kind == UiActionKind::Cancel)
        {
            result = false;
            break;
        }
        const int hit = layout.hit(action->x, action->y);
        if (action->kind == UiActionKind::ToggleSelection && hit >= 0)
        {
            menu = hit == amount ? -2 : hit;
            if (menu == -2) break;
            if (menu >= 0 && menu < amount) tempmode[a[menu]] = (tempmode[a[menu]] + 1) % 4;
        }
        else if (action->kind == UiActionKind::Navigate)
        {
            if (action->dy)
            {
                int row = menu == -2 ? amount : menu;
                row = (row + action->dy + amount + 1) % (amount + 1);
                menu = row == amount ? -2 : row;
            }
            else if (menu >= 0 && menu < amount)
                tempmode[a[menu]] = (tempmode[a[menu]] + action->dx + 4) % 4;
        }
        else if (action->kind == UiActionKind::PointerMove && hit >= 0)
            menu = hit == amount ? -2 : hit;
        else
            continue;
        render.requestFrame();
    }

    render.requestFrame();
    if (result)
        for (int actor : a) choices.push_back({ actor, tempmode[actor] });
    co_return result;
}

}    // namespace kysppc
