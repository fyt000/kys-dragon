#include "kys_gui_menus.h"
#include "kys_gui_input.h"
#include "kys_assets.h"
#include "kys_item_fields.h"
#include "kys_draw.h"
#include "kys_gui_renderer.h"
#include "kys_audio.h"
#include "kys_content.h"
#include "kys_gui_preferences.h"
#include "kys_gui_utils.h"
#include "kys_main.h"
#include "kys_queries.h"
#include "kys_rules.h"
#include "kys_save_slots.h"
#include "kys_text.h"
#include "mods/mod.h"
#include "filefunc.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>

#ifdef __EMSCRIPTEN__
#include "kys_web.h"
#endif

namespace kysppc
{

namespace
{
struct InventoryPage
{
    std::optional<ItemCategory> category;
    const char* label;
    Uint32 color;
};

constexpr InventoryPage inventoryPages[]{
    { std::nullopt, "全部物品", ui::ivory },
    { ItemCategory::Story, "劇情物品", ui::bronze },
    { ItemCategory::Equipment, "神兵寶甲", ui::equipment },
    { ItemCategory::PracticeBook, "武功秘笈", ui::technique },
    { ItemCategory::Consumable, "靈丹妙藥", ui::recovery },
    { ItemCategory::HiddenWeapon, "傷人暗器", ui::vitality },
};

const char* areaLabel(AttackArea area)
{
    switch (area)
    {
    case AttackArea::Point: return "點";
    case AttackArea::Line: return "線";
    case AttackArea::Cross: return "十";
    case AttackArea::Square: return "面";
    }
    return "?";
}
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
            if (view.state.control.location == GameLocation::World)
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
        if (view.state.control.location == GameLocation::Title) { break; }
    }

    render.requestFrame();
    co_return;
}

UiTask<int> GuiMenus::selectGuiItem()
{
    auto touchMode = input.touch.enter(TouchMode::Menu);
    auto& sortById = sortInventoryById;
    if (!isMapLocation(view.state.control.location)) co_return -1;
    const bool battle = view.state.control.location == GameLocation::Battle;
    const int xm = battle ? 28 : 112, ym = battle ? 44 : 34;
    std::vector<std::optional<ItemCategory>> categories;
    std::vector<std::string> menuString;
    std::vector<Uint32> colors;
    for (const auto& page : inventoryPages)
    {
        if (battle && (!page.category || !isBattleItem(*page.category))) continue;
        categories.push_back(page.category);
        menuString.emplace_back(page.label);
        colors.push_back(page.color);
    }
    if (!battle)
    {
        menuString.emplace_back("整理物品");
        colors.push_back(ui::ivory);
    }

    // Leave room for HUD and fighter textures in the HD cache.
    constexpr int columns = 12, pitch = 46;
    if (usesAssetBundles())
    {
        const auto slots = inventorySlots(view.state.campaign, categories.front());
        render.prefetchInventory(std::span{ slots }.first(std::min(slots.size(), size_t(columns))));
    }
    int menu = 0;
    while (menu >= 0)
    {
        menu = co_await this->menu(xm, ym, 108, menuString, menu, { }, colors);

        if (menu < 0) co_return -1;
        if (menu == std::ssize(categories))
        {
            sortById = true;
            continue;
        }

        {
            auto itemSlots = inventorySlots(view.state.campaign, categories[menu]);
            if (sortById)
                std::stable_sort(itemSlots.begin(), itemSlots.end(),
                    [&](int first, int second)
                    {
                        return view.state.campaign.inventory[first].Number
                            < view.state.campaign.inventory[second].Number;
                    });
            const int amount = int(itemSlots.size());
            const int rows = battle ? 3 : 5;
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
                for (const auto& page : inventoryPages)
                    if (page.category == item.ItemType)
                        render.label(page.label, { gridX + nameWidth + 15, top + 10, 78, 26 }, page.color, 16);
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
                if (item.ItemType > ItemCategory::Story) drawItemDetails(entry.Number, left, bottom + 24, width);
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

        if (battle) break;
    }
    co_return -1;
}

void GuiMenus::drawItemDetails(int id, int x, int y, int width)
{
    const auto& item = view.state.campaign.items[id];

    struct Field
    {
        const char* key;
        std::string value;
        Uint32 color;
    };

    std::vector<Field> modifiers, required;
    for (const auto& effect : itemEffects)
    {
        if (!effect.item) continue;
        const int value = item.*effect.item;
        if (effect.kind == ItemEffectKind::MPType)
        {
            if (value == mpType::balanced) modifiers.push_back({ effect.label, "調和", ui::balanced });
        }
        else if (value)
            modifiers.push_back({ effect.label, std::format("{:+d}", value), itemEffectColor(effect, value) });
    }
    if ((item.NeedMPType == mpType::yin || item.NeedMPType == mpType::yang)
        && item.ItemType != ItemCategory::Consumable)
        required.push_back({ "內力門路", item.NeedMPType == mpType::yang ? "陽" : "陰", ui::energy(item.NeedMPType) });
    for (const auto& field : itemRequirements)
        if (const int value = item.*field.item)
            required.push_back({ field.label, std::to_string(value), ui::technique });

    const bool restricted = item.OnlyPracRole >= 0 && item.OnlyPracRole < view.state.campaign.roleCount;
    const bool practice = item.Magic > 0 && item.Magic < view.state.campaign.magicCount;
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
        render.label(std::format("威力  {}     經驗  {}     範圍  {}", move.Attack[magicLevels - 1], item.NeedExp,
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
    // Keep the eight-column name area, including double-width characters.
    const auto members = partyMembers(view);
    std::vector<std::string> labels;
    for (const auto& member : members)
    {
        auto name = member.name;
        name.append(std::max(0, 8 - drawLength(name)), ' ');
        labels.push_back(std::format("{}{:>4}", name, view.state.campaign.roles[member.role].Level));
    }
    const int menu = co_await commonMenu(80, 65, 125, labels);
    if (menu >= 0)
    {
        const auto result = owner.dismiss(members[menu].role);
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

UiTask<void> GuiMenus::quitConfirm()
{
    // A second close request while the prompt is open exits immediately.
    if (askingQuit) requestQuit();
    askingQuit = true;
    auto dimmer = render.layer(
        [&]
        {
            render.dimScreen(50);
        });
    std::string menuStr[2] = { "取消", "確認" };
    if (co_await commonMenu(preferences.centerX - 48, preferences.centerY - 37, 96, menuStr) == 1) { requestQuit(); }
    dimmer.hide();
    render.requestFrame();

    askingQuit = false;
    co_return;
}

UiTask<void> GuiMenus::menuStatus()
{
    auto touchMode = input.touch.enter(TouchMode::Menu);
    render.requestFrame();

    if (view.state.control.location == GameLocation::Battle)
    {
        const GuiBattleAim request{ 0, view.state.battle.battleCursorX, view.state.battle.battleCursorY, 32,
            AttackArea::Point, 0, buildBattleSelection(view.state, 0, BattleSelectionMode::Occupied, 32) };
        const auto aim = co_await selectGuiBattleAim(request);
        if (aim.accepted)
        {
            const int actor = view.state.battle.actorAt(aim.x, aim.y);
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
    for (int i = 0; i < magicSlots; ++i)
    {
        const int id = role.Magic[i];
        if (id <= 0 || id >= view.state.campaign.magicCount) continue;
        learned = true;
        const auto& move = view.state.campaign.magics[id];
        const int level = magicLevelIndex(role.MagLevel[i]);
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
        const auto practice = practiceProgress(role, book);
        text(cp950toutf8(book.Name, sizeof(book.Name)), 435, 263, 262, ui::technique);
        const auto progress = practice.mastered() ? std::format("已練滿    經驗 {}", role.ExpForBook) :
                                                    std::format("{} / {}", role.ExpForBook, practice.nextCost());
        text(progress, 435, 282, 262, practice.mastered() ? ui::recovery : ui::light, Left, 17);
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
        case 0: co_await menuSlots(SlotMenu::Load); break;
        case 1: co_await menuSlots(SlotMenu::Save); break;
        case 2: co_await menuSettings(); break;
        case 3: co_await menuQuit(); break;
        }
        if (view.state.control.location == GameLocation::Title) { break; }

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

UiTask<int> GuiMenus::menuSlots(SlotMenu mode)
{
    const bool saving = mode == SlotMenu::Save;
    const bool title = mode == SlotMenu::TitleLoad;
    if (saving && !owner.saveAvailability().accepted)
    {
        auto noticeLayer = render.layer(
            [&]
            {
                render.caption("請先完成事件後再存檔", 200, 34, 240);
            });
        render.requestFrame();
        co_await waitAnyKey();
        co_return -1;
    }

    constexpr const char* names[]{ "進度一", "進度二", "進度三", "進度四", "進度五", "進度六", "進度七", "進度八",
        "進度九", "進度十", "自動檔" };
    static_assert(std::size(names) == autoSaveSlot);
    std::vector<std::string> labels;
    const int last = saving ? manualSaveSlots : autoSaveSlot;
    for (int slot = 1; slot <= last; ++slot)
    {
        const auto date = getFileDateStr(gameSlotPath(view, slot).string());
        labels.push_back(std::format("{}{} {}", title ? "載入" : "", names[slot - 1], date));
    }
    if (title) render.requestFrame();
    const int selected
        = co_await commonMenu(title ? preferences.centerX - 164 : 200, title ? 62 : 34, title ? 328 : 298, labels);
    if (selected < 0) co_return -1;

    const int slot = selected + 1;
    const auto outcome = saving ? saveGameSlot(owner, slot) : loadGameSlot(owner, slot);
    if (!outcome.accepted)
    {
        co_await showSaveFailure(outcome);
        co_return -1;
    }
    if (saving) co_return selected;

    session.resetPresentation();
    co_await session.playGuiGameEvents();
    // The title screen dissolves directly into the restored map.
    if (title)
        co_await session.changeMap();
    else
    {
        if (view.state.control.location == GameLocation::Scene)
            co_await session.showSceneName(view.state.exploration.currentScene);
        render.requestFrame();
    }
    co_return selected;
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
                    if (view.state.control.location == GameLocation::Scene)
                    {
                        saveGameSlot(owner, autoSaveSlot);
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
    if (preferences.phoneMode) { maxShowRows = 8; }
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
    saveGameSlot(owner, autoSaveSlot);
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
    if (preferences.phoneMode)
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
    BattleCommand command;
    command.action = co_await battleMenu(actor);
    if (command.action == BattleAction::Cancel) co_return command;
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
        command.magicSlot = co_await selectMagicSlot(role);
        if (command.magicSlot < 0) co_return BattleCommand{ BattleAction::None };
        magic = view.state.campaign.roles[role].Magic[command.magicSlot];
    }
    if (command.action == BattleAction::Item)
    {
        command.item = co_await selectGuiItem();
        if (command.item < 0) co_return BattleCommand{ BattleAction::None };
    }
    auto info = evaluateBattleAction(view, actor, command, false);
    if (!info.available) co_return BattleCommand{ BattleAction::None };
    if (info.needsTarget || (command.action == BattleAction::Attack && info.area == AttackArea::Cross))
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
    if (!scene::valid(tile.x, tile.y)) co_return;
    const auto& battle = view.state.battle;
    const int actor = battle.actorAt(tile.x, tile.y);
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

UiTask<BattleAction> GuiMenus::battleMenu(int bnum)
{
    auto touchMode = input.touch.enter(TouchMode::Battle);

    struct Entry
    {
        BattleAction action;
        const char* label;
        Uint32 color;
    };

    static constexpr Entry menuItems[]{
        { BattleAction::Move, "移動", ui::ivory },
        { BattleAction::Attack, "攻擊", ui::vitality },
        { BattleAction::Poison, "用毒", ui::poison },
        { BattleAction::Detox, "解毒", ui::recovery },
        { BattleAction::Medicine, "醫療", ui::recovery },
        { BattleAction::Item, "物品", ui::technique },
        { BattleAction::Wait, "等待", ui::ivory },
        { BattleAction::Status, "狀態", ui::ivory },
        { BattleAction::Rest, "休息", ui::ivory },
        { BattleAction::Auto, "自動", ui::ivory },
    };
    std::vector<Entry> actions;
    for (auto entry : menuItems)
        if (evaluateBattleAction(view, bnum, BattleCommand{ entry.action }, false).available) actions.push_back(entry);
    if (actions.empty()) co_return BattleAction::Cancel;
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
                render.label(actions[i].label, row, i == menu ? ui::light : actions[i].color, 22, ui::Align::Center);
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
            if (!action->fromPointer()) co_return actions[menu].action;
            if (row >= 0) co_return actions[row].action;
        }
        if (action->kind == UiActionKind::Navigate)
            menu = (menu + action->dy + layout.rows) % layout.rows;
        else if (action->kind == UiActionKind::PointerMove && row >= 0 && row != menu)
            menu = row;
        else
            continue;
        render.requestFrame();
    }
    co_return BattleAction::Cancel;
}

UiTask<GuiBattleAimResult> GuiMenus::selectGuiBattleAim(const GuiBattleAim& request)
{
    auto touchMode = input.touch.enter(TouchMode::Target);
    int x = request.originX, y = request.originY;
    if (request.area == AttackArea::Line)
    {
        const auto face = view.state.battle.battleRoles[request.actor].Face;
        const int tx = x + facing::offsets[face].x, ty = y + facing::offsets[face].y;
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
        const int actor = view.state.battle.actorAt(x, y);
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
            else if (request.area == AttackArea::Line)
                render.label("選擇方向", hint, ui::ivory, 16, ui::Align::Center);
            else
                render.label(std::format("敵方 {} 人", targets), hint, targets ? ui::vitality : ui::muted, 16,
                    ui::Align::Center);
        }
        else if (request.area == AttackArea::Line)
            render.caption("選擇攻擊方向", preferences.centerX - 74, 32, 148);
    };
    auto aimBackground = render.background(draw);
    render.requestFrame();
    const UiBindings controls{ .navigation
        = request.area == AttackArea::Line ? UiNavigation::Release : UiNavigation::Press };
    while (auto action = co_await input.nextAction(controls))
    {
        if (action->kind == UiActionKind::Cancel) break;
        const bool direction = request.area == AttackArea::Line;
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

UiTask<int> GuiMenus::selectMagicSlot(int rnum)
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
                render.label(std::to_string(magicLevel(role.MagLevel[slots[i]])), { row.x + 142, row.y, 24, row.h },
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
            if (!action->fromPointer()) co_return slots[menu];
            if (row >= 0) co_return slots[row];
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
    static constexpr const char* labels[]{ "手動", "全攻", "平衡", "混子" };
    constexpr int strategies = int(std::size(labels));
    static_assert(strategies == int(BattleStrategy::Rest) + 1);
    auto pending = battleAutoModeChoices(view.state);
    const int confirm = int(pending.size());
    const ui::List layout{ 28, 44, 204, confirm + 1, std::min(29, 342 / (confirm + 1)) };
    std::vector<std::string> names;
    for (const auto& choice : pending)
        names.push_back(roleDisplayName(view, view.state.battle.battleRoles[choice.actor].rnum));
    names.emplace_back("確認");

    int menu = 0;
    auto changeMode = [&](int delta)
    {
        auto& mode = pending[menu].mode;
        mode = static_cast<BattleStrategy>((int(mode) + delta + strategies) % strategies);
    };
    auto layer = render.layer(
        [&]
        {
            render.panel(layout.bounds());
            for (int i = 0; i < layout.rows; ++i)
            {
                const auto row = layout.row(i);
                if (i == menu) render.panel(row, ui::Panel::Focus);
                render.label(names[i], { row.x + 12, row.y, 108, row.h }, i == menu ? ui::light : ui::ivory, 18);
                if (i == confirm) continue;
                const int mode = int(pending[i].mode);
                render.label(mode >= 0 && mode < strategies ? labels[mode] : "?", { row.x + 123, row.y, 59, row.h },
                    ui::bronze, 18, ui::Align::Right);
            }
        });
    render.requestFrame();
    const UiBindings controls{ .navigation = UiNavigation::Release, .primary = UiActionKind::ToggleSelection };
    while (auto action = co_await input.nextAction(controls))
    {
        if (action->kind == UiActionKind::Cancel) co_return false;
        const int hit = layout.hit(action->x, action->y);
        if (action->kind == UiActionKind::Confirm || (action->kind == UiActionKind::ToggleSelection && hit == confirm))
        {
            choices = std::move(pending);
            co_return true;
        }
        if (action->kind == UiActionKind::ToggleSelection && hit >= 0)
        {
            menu = hit;
            changeMode(1);
        }
        else if (action->kind == UiActionKind::Navigate)
        {
            if (action->dy)
                menu = (menu + action->dy + layout.rows) % layout.rows;
            else if (menu != confirm)
                changeMode(action->dx);
        }
        else if (action->kind == UiActionKind::PointerMove && hit >= 0)
            menu = hit;
        else
            continue;
        render.requestFrame();
    }
    co_return false;
}

}    // namespace kysppc
