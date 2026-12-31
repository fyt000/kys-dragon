#include "kys_gui_menus.h"
#include "kys_frame_timing.h"
#include "kys_gui_input.h"
#include "kys_menu_cursor.h"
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
// Pause menus keep their selection while a child is open. The row position
// belongs to the list, never to the gameplay action it invokes.
template <class Action> class MenuPage
{
public:
    explicit MenuPage(int x) : layout_{ x, 34, 78, 0 } { }

    void add(Action action, const char* label, Uint32 color = ui::ivory)
    {
        actions_.push_back(action);
        labels_.emplace_back(label);
        colors_.push_back(color);
        layout_.rows = int(actions_.size());
    }

    UiTask<std::optional<Action>> select(GuiMenus& menus)
    {
        selected_ = co_await menus.menu(layout_.x, layout_.y, layout_.w, labels_, selected_, colors_);
        if (selected_ < 0) co_return std::nullopt;
        co_return actions_[selected_];
    }

    GuiLayer show(GuiRenderer& render) const
    {
        return render.layer(
            [this, &render]
            {
                render.list(layout_, labels_, selected_, 21, colors_);
            });
    }

private:
    std::vector<Action> actions_;
    ui::List layout_;
    std::vector<std::string> labels_;
    std::vector<Uint32> colors_;
    int selected_ = 0;
};

constexpr const char* vitalLabels[]{ "等級", "生命", "內力", "體力" };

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

UiTask<int> choose(GuiInput& input, GuiRenderer& render, ui::MenuCursor& cursor, const auto& layout,
    std::span<const bool> disabled = { }, UiBindings bindings = { })
{
    while (auto action = co_await input.nextAction(bindings))
    {
        const int selected = cursor.selected(), first = cursor.first();
        const auto result = cursor.apply(*action, layout.hit(action->x, action->y));
        if (result && (*result < 0 || size_t(*result) >= disabled.size() || !disabled[*result])) co_return *result;
        if (selected != cursor.selected() || first != cursor.first()) render.requestFrame();
    }
    co_return -1;
}

void drawScrollBar(GuiRenderer& render, const ui::MenuCursor& cursor, int x, int y, int step)
{
    if (cursor.rows() >= cursor.totalRows()) return;
    const int height = cursor.rows() * step;
    render.fill(
        { x, y + height * cursor.topRow() / cursor.totalRows(), 2, height * cursor.rows() / cursor.totalRows() },
        ui::bronze, 85);
}
}

UiTask<int> GuiMenus::menu(
    int x, int y, int w, std::span<const std::string> options, int selected, std::span<const Uint32> colors)
{
    if (options.empty()) co_return -1;
    auto touchMode = input.touch.enter(TouchMode::Menu);
    const int rows = std::clamp((render.screenHeight() - 50) / 28, 1, std::min(int(options.size()), 14));
    ui::MenuCursor cursor(ui::MenuCursor::Navigation::List, int(options.size()), 1, rows, selected);
    w = std::clamp(w, 76, render.screenWidth() - 32);
    const ui::List layout{ std::clamp(x, 16, render.screenWidth() - 16 - w),
        std::clamp(y, 16, render.screenHeight() - 34 - rows * 28), w, rows };
    auto layer = render.layer(
        [&]
        {
            render.list(layout, options.subspan(cursor.first(), rows), cursor.selected() - cursor.first(),
                w < 90 ? 21 : 19, colors.subspan(std::min(colors.size(), size_t(cursor.first()))));
            drawScrollBar(render, cursor, layout.x + w - 7, layout.y + layout.pad, layout.step);
        });
    co_return co_await choose(input, render, cursor, layout);
}

UiTask<int> GuiMenus::commonGridMenu(int x, int y, int cols, int cellW, int maxShowRows,
    std::span<const std::string> menuString, std::span<const bool> disabled)
{
    if (menuString.empty()) co_return -1;
    auto touchMode = input.touch.enter(TouchMode::Menu);
    ui::MenuCursor cursor(ui::MenuCursor::Navigation::Grid, int(menuString.size()), cols, maxShowRows);
    const ui::Grid layout{ x, y + 3, cols, cursor.rows(), cellW, 22 };
    auto layer = render.layer(
        [&]
        {
            render.panel({ x - 7, y - 5, cols * cellW + 14, layout.rows * layout.height + 16 });
            drawScrollBar(render, cursor, x + cols * cellW, layout.y, layout.height);
            for (int i = cursor.first(); i < cursor.end(); ++i)
            {
                const bool locked = size_t(i) < disabled.size() && disabled[i];
                const auto cell = layout.cell(i - cursor.first());
                if (i == cursor.selected()) render.panel(cell, ui::Panel::Focus);
                render.label(menuString[i], cell,
                    locked                     ? 0x9c938a :
                        i == cursor.selected() ? ui::light :
                                                 ui::ivory,
                    17, ui::Align::Center);
            }
        });
    co_return co_await choose(input, render, cursor, layout, disabled);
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
    enum class Action
    {
        Medicine,
        Detox,
        Inventory,
        Status,
        Dismiss,
        Travel,
        System,
        Guide
    };
    MenuPage<Action> page(24);
    page.add(Action::Medicine, "醫療", ui::recovery);
    page.add(Action::Detox, "解毒", ui::recovery);
    page.add(Action::Inventory, "物品", ui::technique);
    page.add(Action::Status, "狀態");
    page.add(Action::Dismiss, "離隊");
    page.add(Action::Travel, "傳送");
    page.add(Action::System, "系統");
    if (guide) page.add(Action::Guide, "攻略");
    while (auto action = co_await page.select(*this))
    {
        switch (*action)
        {
        case Action::Medicine: co_await session.useGuiPartySkill(PartySkill::Medicine); break;
        case Action::Detox: co_await session.useGuiPartySkill(PartySkill::Detox); break;
        case Action::Inventory:
        {
            auto parent = page.show(render);
            for (int item = co_await selectGuiItem(); item >= 0; item = co_await selectGuiItem())
                co_await session.useGuiItem(item);
            break;
        }
        case Action::Status: co_await menuStatus(); break;
        case Action::Dismiss: co_await menuLeave(); break;
        case Action::Travel:
        {
            auto parent = page.show(render);
            if (view.state.control.location != GameLocation::World)
            {
                auto notice = render.layer(
                    [&]
                    {
                        render.caption("子場景不可傳送!", 112, 34, 172);
                    });
                co_await waitAnyKey();
                break;
            }
            enum class Picker
            {
                Map,
                List
            };
            MenuPage<Picker> travel(112);
            travel.add(Picker::Map, "地圖");
            travel.add(Picker::List, "列表");
            if (auto picker = co_await travel.select(*this))
            {
                parent.hide();
                if (co_await (*picker == Picker::Map ? teleport() : teleportByList())) co_return;
            }
            break;
        }
        case Action::System:
        {
            auto parent = page.show(render);
            co_await menuSystem();
            break;
        }
        case Action::Guide: co_await menuGuide(); break;
        }
        if (view.state.control.location == GameLocation::Title) break;
    }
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
        menu = co_await this->menu(xm, ym, 108, menuString, menu, colors);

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
            ui::MenuCursor cursor(ui::MenuCursor::Navigation::Inventory, amount, columns, rows);
            const ui::Grid layout{ gridX, gridY, columns, cursor.rows(), pitch, pitch };
            int requested = -1;
            auto draw = [&]
            {
                using enum ui::Align;
                const int bottom = gridY + layout.rows * pitch;
                render.panel({ left, top, width, bottom + 15 - top });
                if (!amount)
                {
                    render.label(menuString[menu], { gridX, top + 11, width - 36, 30 }, ui::light, 21);
                    render.label("暫無物品", { gridX, top + 46, width - 36, 40 }, ui::muted, 18, Center);
                    return;
                }
                const int selected = cursor.selected(), first = cursor.first();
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
                const int end = cursor.end();
                if (first != requested)
                {
                    requested = first;
                    render.prefetchInventory(std::span{ itemSlots }.subspan(first, end - first));
                }
                Uint64 deadline = 0;
                for (int i = first; i < end; ++i)
                {
                    const auto cell = layout.cell(i - first);
                    render.drawIPic(view.state.campaign.inventory[itemSlots[i]].Number, cell.x + 3, cell.y + 3,
                        usesAssetBundles() ? &deadline : nullptr);
                    if (i == selected)
                        render.panel({ cell.x + 1, cell.y + 1, cell.w - 2, cell.h - 2 }, ui::Panel::Cursor);
                }
                drawScrollBar(render, cursor, left + width - 12, gridY, pitch);
                if (item.ItemType > ItemCategory::Story) drawItemDetails(entry.Number, left, bottom + 24, width);
            };
            auto layer = render.layer(draw);
            const int selected = co_await choose(input, render, cursor, layout);
            if (selected >= 0) co_return view.state.campaign.inventory[itemSlots[selected]].Number;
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
    auto promptLayer = render.layer(
        [&]
        {
            render.caption("要求誰離隊？", 80, 30, 132);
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
    const int menu = co_await this->menu(80, 65, 125, labels);
    if (menu >= 0)
    {
        const auto result = owner.dismiss(members[menu].role);
        if (result.outcome.accepted) co_await session.driveGuiGameOperation();
        co_await session.playGuiGameEvents();
    }

    render.requestFrame();
    co_return;
}

UiTask<int> GuiMenus::waitAnyKey()
{
    while (co_await input.nextEvent())
    {
        if (auto key = input.releasedKey()) co_return *key;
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
    if (co_await confirm(preferences.centerX - 48, preferences.centerY - 37, 96)) requestQuit();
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
        const auto& board = view.state.battle;
        constexpr int statusRange = 32;
        const GuiBattleAim request{ .originX = board.battleCursorX,
            .originY = board.battleCursorY,
            .range = statusRange,
            .selection = BattleSelection::occupied(board) };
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
    for (int i = 0; i < std::ssize(vitalLabels); ++i) text(vitalLabels[i], 24, 162 + i * 22, 60, ui::bronze);
    text("經驗", 24, 250, 60, ui::bronze);
    text("升級", 24, 272, 60, ui::bronze);
    number(role.Level, 198, 162, ui::light);
    drawVitals(role, { x + 82, y + 184, 116, 22 });
    number(uint16_t(role.Exp), 198, 250, ui::light);
    const int next = nextLevelExperience(view, role);
    text(next >= 0 ? std::to_string(next) : "—", 82, 272, 116, ui::ivory, Right, 19);

    struct Stat
    {
        const char* label;
        int value;
        int16_t TItem::* bonus = nullptr;
    };

    const Stat stats[]{
        { "攻擊", role.Attack, &TItem::AddAttack },
        { "防禦", role.Defence, &TItem::AddDefence },
        { "輕功", role.Speed, &TItem::AddSpeed },
        { "醫療能力", role.Medicine },
        { "用毒能力", role.UsePoi },
        { "解毒能力", role.MedPoi },
        { "拳掌功夫", role.Fist },
        { "御劍能力", role.Sword },
        { "耍刀技巧", role.Knife },
        { "特殊兵器", role.Unusual },
        { "暗器技巧", role.HidWeapon },
    };
    for (int i = 0; i < std::ssize(stats); ++i)
    {
        const auto& stat = stats[i];
        int bonus = 0;
        if (stat.bonus)
            for (int equipment : role.Equip)
                if (equipment >= 0 && equipment < view.state.campaign.itemCount)
                    bonus += view.state.campaign.items[equipment].*stat.bonus;
        text(stat.label, 242, 13 + i * 20, 100, ui::paper);
        number(stat.value + bonus, 393, 13 + i * 20, bonus > 0 ? ui::equipment : ui::change(bonus));
    }

    text("所會武功", 435, 13, 122, ui::bronze, Left, 19);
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
    text("裝備物品", 242, 242, 151, ui::bronze);
    text("修煉物品", 435, 242, 140, ui::bronze);
    bool equipped = false;
    for (int i = 0; i < std::ssize(role.Equip); ++i)
    {
        if (role.Equip[i] < 0 || role.Equip[i] >= view.state.campaign.itemCount) continue;
        equipped = true;
        const auto& item = view.state.campaign.items[role.Equip[i]];
        text(cp950toutf8(item.Name, sizeof(item.Name)), 242, 263 + i * 19, 151, ui::equipment, Left, 17);
    }
    if (!equipped) text("未裝備", 242, 263, 151, ui::muted, Left, 16);
    if (role.PracticeBook >= 0 && role.PracticeBook < view.state.campaign.itemCount)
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

    struct Attribute
    {
        const char* label;
        std::string value;
        Uint32 color = ui::ivory;
    };

    const Attribute details[]{
        { "序號", std::to_string(rnum) },
        { "受傷", std::to_string(role.Hurt), role.Hurt ? ui::wounded : ui::ivory },
        { "中毒", std::to_string(role.Poison), role.Poison ? ui::poison : ui::ivory },
        { "抗毒", std::to_string(role.DefPoi) },
        { "攻擊帶毒", std::to_string(role.AttPoi) },
        { "資質", std::to_string(role.Aptitude) },
        { "學識", std::to_string(role.Knowledge) },
        { "體質", std::to_string(role.IncLife) },
        { "左右互搏", std::to_string(role.AttTwice) },
        { "道德", std::to_string(role.Ethics) },
        { "聲望", std::to_string(role.Repute) },
        { "性別",
            role.Sexual == roleSex::female          ? "女" :
                role.Sexual == roleSex::transformed ? "太監" :
                                                      "男" },
    };
    constexpr int columns = 6;
    for (int i = 0; i < std::ssize(details); ++i)
    {
        const int left = 23 + i % columns * 115, top = 316 + i / columns * 21;
        text(details[i].label, left, top, 62, ui::muted, Left, 15);
        text(details[i].value, left + 62, top, 37, details[i].color, Right, 16);
    }
}

void GuiMenus::drawVitals(const TRole& role, SDL_Rect line)
{
    const auto hp = role.Hurt > ailment::moderateLimit ? ui::wounded :
        role.Hurt > ailment::mildLimit                 ? ui::yang :
                                                         ui::vitality;
    const auto maxHp = role.Poison > ailment::moderateLimit ? ui::poison :
        role.Poison > ailment::mildLimit                    ? 0xe3caf5u :
                                                              ui::ivory;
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
    for (int i = 0; i < std::ssize(vitalLabels); ++i)
        render.label(vitalLabels[i], { x + 15, y + 184 + i * 22, 40, 22 }, ui::paper, 18);
    render.label(std::to_string(role.Level), { x + 55, y + 184, 40, 22 }, ui::light, 19, ui::Align::Right);
    drawVitals(role, { x + 55, y + 206, 100, 22 });
}

UiTask<void> GuiMenus::menuSystem()
{
    enum class Action
    {
        Load,
        Save,
        Settings,
        Title
    };
    MenuPage<Action> page(112);
    page.add(Action::Load, "讀取");
    page.add(Action::Save, "存檔");
    page.add(Action::Settings, "設置");
    page.add(Action::Title, "離開");
    while (auto action = co_await page.select(*this))
    {
        auto parent = page.show(render);
        switch (*action)
        {
        case Action::Load: co_await menuSlots(SlotMenu::Load); break;
        case Action::Save: co_await menuSlots(SlotMenu::Save); break;
        case Action::Settings:
            parent.hide();
            co_await menuSettings();
            break;
        case Action::Title:
            if (co_await confirm(200, 34, 78)) owner.beginAction(ReturnToTitleAction{ });
            break;
        }
        if (view.state.control.location == GameLocation::Title) break;
    }
}

static std::string getFileDateStr(const std::string& filename)
{
    auto t = filefunc::getFileTime(filename);
    return t.empty() ? "-------------------" : t;
}

UiTask<void> GuiMenus::showActionFailure(const ActionResult& outcome)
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
        = co_await menu(title ? preferences.centerX - 164 : 200, title ? 62 : 34, title ? 328 : 298, labels);
    if (selected < 0) co_return -1;

    const int slot = selected + 1;
    const auto outcome = saving ? saveGameSlot(owner, slot) : loadGameSlot(owner, slot);
    if (!outcome.accepted)
    {
        co_await showActionFailure(outcome);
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

UiTask<bool> GuiMenus::confirm(int x, int y, int width)
{
    const std::string options[]{ "取消", "確認" };
    co_return co_await menu(x, y, width, options) == 1;
}

UiTask<bool> GuiMenus::travelTo(TeleportAction destination, GuiLayer& picker)
{
    const auto result = owner.beginAction(destination);
    if (!result.accepted)
    {
        co_await showActionFailure(result);
        co_return false;
    }
    picker.hide();
    co_await session.driveGuiGameOperation();
    if (view.state.control.location == GameLocation::Scene) saveGameSlot(owner, autoSaveSlot);
    co_return true;
}

UiTask<bool> GuiMenus::teleport()
{
    auto touchMode = input.touch.enter(TouchMode::Menu);
    WorldMapOverview overview(render.screenWidth(), render.screenHeight());

    struct Entrance
    {
        int scene;
        TPosition point;
    };

    std::vector<Entrance> entrances;
    const auto& campaign = view.state.campaign;
    for (int i = 0; i < campaign.sceneAmount; ++i)
    {
        const auto& scene = campaign.scenes[i];
        const int x = scene.MainEntranceX1, y = scene.MainEntranceY1;
        if (world::validEntrance(x, y)) entrances.push_back({ i, overview.screenPosition(x, y) });
    }
    auto entranceAt = [&](int x, int y)
    {
        constexpr int hitRadius = 3;
        const Entrance* nearest = nullptr;
        int best = 0;
        for (const auto& entrance : entrances)
        {
            const int dx = x - entrance.point.x, dy = y - entrance.point.y;
            if (std::abs(dx) > hitRadius || std::abs(dy) > hitRadius) continue;
            const int distance = dx * dx + dy * dy;
            if (!nearest || distance < best)
            {
                nearest = &entrance;
                best = distance;
            }
        }
        return nearest;
    };

    auto drawOverview = [&](const Entrance* hover)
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
        for (const auto& entrance : entrances) marker(entrance.point, &entrance == hover ? ui::light : ui::ivory, 2);
        marker(overview.screenPosition(p.worldX, p.worldY), ui::wounded, 3);
        render.label("大地圖", { 56, 48, 140, 26 }, ui::light, 21);
        marker({ 61, 91 }, ui::wounded, 3);
        render.label(std::format("位置  {}，{}", p.worldY, p.worldX), { 72, 79, 165, 23 }, ui::paper, 16);
        if (hover)
        {
            const auto& scene = campaign.scenes[hover->scene];
            const auto point = hover->point;
            const auto name = cp950toutf8(scene.Name, sizeof(scene.Name));
            const int width = drawLength(name) * 10 + 18;
            const int x = std::clamp(point.x - width / 2, 22, render.screenWidth() - width - 22);
            const int y = point.y > 60 ? point.y - 39 : point.y + 10;
            render.caption(name, x, y, width);
        }
    };

    const auto point = input.mousePosition();
    int mx = int(std::lround(point.x)), my = int(std::lround(point.y));
    const Entrance* hover = entranceAt(mx, my);
    auto overviewLayer = render.layer(
        [&]
        {
            drawOverview(hover);
        });
    render.requestFrame();
    while (auto action = co_await input.nextAction())
    {
        // Preserve event coordinates while draining queued pointer motion.
        do
        {
            if (action->kind == UiActionKind::Cancel) co_return false;
            if (action->kind == UiActionKind::PointerMove
                || (action->kind == UiActionKind::Confirm && action->fromPointer()))
            {
                mx = int(std::lround(action->x));
                my = int(std::lround(action->y));
            }
            if (action->kind == UiActionKind::Confirm)
            {
                if (!action->fromPointer()) co_return false;
                const auto* entrance = entranceAt(mx, my);
                const auto tile = overview.mapPosition(float(mx), float(my));
                if (entrance || world::valid(tile.x, tile.y))
                {
                    const auto destination
                        = entrance ? TeleportAction{ .scene = entrance->scene } : TeleportAction{ tile.x, tile.y };
                    if (co_await travelTo(destination, overviewLayer)) co_return true;
                }
            }
        } while ((action = co_await input.nextAction({ }, std::chrono::milliseconds(0))));
        const auto* nextHover = entranceAt(mx, my);
        if (nextHover != hover)
        {
            hover = nextHover;
            render.requestFrame();
        }
    }
    co_return false;
}

UiTask<bool> GuiMenus::teleportByList()
{
    if (view.state.campaign.sceneAmount <= 0) { co_return false; }

    struct Destination
    {
        int scene;
        std::string name;
        std::string suffix;
    };

    std::vector<Destination> destinations;
    for (int i = 0; i < view.state.campaign.sceneAmount; ++i)
    {
        if (!owner.validateAction(TeleportAction{ .scene = i }).accepted) continue;
        const auto& scene = view.state.campaign.scenes[i];
        auto name = cp950toutf8(scene.Name, sizeof(scene.Name));
        if (name.empty()) name = std::format("場景{}", i);
        // Sort by the last UTF-8 character and keep scene ID order for ties.
        size_t last = name.size() - 1;
        while (last > 0 && (static_cast<unsigned char>(name[last]) & 0xC0) == 0x80) --last;
        destinations.push_back({ i, name, name.substr(last) });
    }

    if (destinations.empty())
    {
        auto promptLayer = render.layer(
            [&]
            {
                render.caption("無可傳送場景", 80, 30, 172);
            });
        render.requestFrame();
        co_await waitAnyKey();
        co_return false;
    }

    std::ranges::stable_sort(destinations, { }, &Destination::suffix);
    std::vector<std::string> labels;
    labels.reserve(destinations.size());
    for (auto& destination : destinations) labels.push_back(std::move(destination.name));

    auto promptLayer = render.layer(
        [&]
        {
            render.caption("傳送列表", 73, 22, 654);
        });
    render.requestFrame();
    const int menu = co_await commonGridMenu(80, 64, 5, 128, preferences.phoneMode ? 8 : 16, labels);
    if (menu < 0) co_return false;

    co_return co_await travelTo(TeleportAction{ .scene = destinations[menu].scene }, promptLayer);
}

static SDL_Keycode numberKey(SDL_Keycode key)
{
    if (key >= SDLK_KP_1 && key <= SDLK_KP_9) return SDLK_1 + (key - SDLK_KP_1);
    switch (key)
    {
    case SDLK_KP_0: return SDLK_0;
    case SDLK_KP_MINUS:
    case SDLK_KP_PLUSMINUS: return SDLK_MINUS;
    case SDLK_DELETE:
    case SDLK_KP_BACKSPACE: return SDLK_BACKSPACE;
    case SDLK_KP_CLEAR:
    case SDLK_KP_CLEARENTRY: return SDLK_CLEAR;
    default: return key;
    }
}

UiTask<int> GuiMenus::enterNumber(ScriptNumberDecision decision)
{
    auto touchMode = input.touch.enter(TouchMode::Menu);
    const int x = preferences.centerX - 90, y = preferences.centerY - 100;

    struct Button
    {
        SDL_Keycode key;
        const char* label;
        SDL_Rect rect;
    };

    const auto button = [=](SDL_Keycode key, const char* label, int col, int row, int width = 25, int height = 23)
    {
        return Button{ key, label, { x + 20 + col * 35, y + 50 + row * 30, width, height } };
    };
    const Button buttons[]{
        button(SDLK_7, "7", 0, 0),
        button(SDLK_8, "8", 1, 0),
        button(SDLK_9, "9", 2, 0),
        button(SDLK_4, "4", 0, 1),
        button(SDLK_5, "5", 1, 1),
        button(SDLK_6, "6", 2, 1),
        button(SDLK_1, "1", 0, 2),
        button(SDLK_2, "2", 1, 2),
        button(SDLK_3, "3", 2, 2),
        button(SDLK_MINUS, "±", 0, 3, 60),
        button(SDLK_0, "0", 2, 3),
        button(SDLK_BACKSPACE, "←", 3, 0, 35),
        button(SDLK_CLEAR, "AC", 3, 1, 35),
        button(SDLK_RETURN, "OK", 3, 2, 35, 53),
    };

    int magnitude = std::abs(int(decision.initial));
    bool negative = decision.initial < 0;
    SDL_Keycode hover = SDLK_UNKNOWN;
    const auto range = std::format("{}~{}", decision.minimum, decision.maximum);
    auto numberLayer = render.layer(
        [&]
        {
            render.panel({ x, y - 26, 180, 208 });
            render.label(range, { x + 14, y - 18, 152, 22 }, ui::muted, 15, ui::Align::Center);
            render.fill({ x + 18, y + 8, 144, 28 }, ui::coal, 58);
            const auto text = std::format("{}{}", negative ? "-" : "", magnitude);
            render.label(text, { x + 22, y + 8, 128, 28 }, ui::light, 21, ui::Align::Right);
            for (const auto& [key, label, rect] : buttons)
            {
                render.fill(rect, ui::rule, key == hover ? 34 : 11);
                render.label(
                    label, rect, key == hover || key == SDLK_RETURN ? ui::light : ui::ivory, 18, ui::Align::Center);
            }
        });
    while (auto action = co_await input.nextAction())
    {
        SDL_Keycode key;
        if (action->kind == UiActionKind::PointerMove
            || (action->kind == UiActionKind::Confirm && action->fromPointer()))
        {
            const SDL_Point point{ int(action->x), int(action->y) };
            hover = SDLK_UNKNOWN;
            for (const auto& b : buttons)
                if (SDL_PointInRect(&point, &b.rect)) hover = b.key;
            render.requestFrame();
            if (action->kind == UiActionKind::PointerMove) continue;
            key = hover;
        }
        else if (action->kind == UiActionKind::Confirm)
            break;
        else if (action->kind == UiActionKind::Key || action->kind == UiActionKind::Backspace)
        {
            hover = SDLK_UNKNOWN;
            key = numberKey(action->key);
        }
        else
            continue;

        // A signed script word uses at most five digits. Clamp to the prompt's range only on confirmation.
        constexpr int maxMagnitude = 99'999;
        if (key >= SDLK_0 && key <= SDLK_9)
        {
            if (magnitude <= maxMagnitude / 10) magnitude = magnitude * 10 + int(key - SDLK_0);
        }
        else if (key == SDLK_MINUS)
            negative = !negative;
        else if (key == SDLK_BACKSPACE)
            magnitude /= 10;
        else if (key == SDLK_CLEAR)
        {
            magnitude = 0;
            negative = false;
        }
        else if (key == SDLK_RETURN)
            break;
        else
            continue;
        render.requestFrame();
    }
    numberLayer.hide();
    const int value = negative ? -magnitude : magnitude;
    const int result = std::clamp<int>(value, decision.minimum, decision.maximum);
    if (result != value)
    {
        const auto message = std::format("依據範圍自動調整為{}！", result);
        auto notice = render.layer(
            [&]
            {
                render.caption(message, x, y, drawLength(message) * 10 + 7);
            });
        co_await waitAnyKey();
    }
    co_return result;
}

UiTask<bool> GuiMenus::enterString(std::string& str, int x, int y, int w, int h)
{
    auto touchMode = input.touch.enter(TouchMode::Text);
#ifdef __EMSCRIPTEN__
    webBeginString(str);
    for (;;)
    {
        const int result = webPollString(str);
        if (result) co_return result == 1;
        co_await input.delay(frameTiming::interval);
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
            const char* end = str.data() + str.size();
            SDL_StepBackUTF8(str.data(), &end);
            str.resize(end - str.data());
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

    int result = 0, allMask = 0;
    std::vector<std::string> labels{ "全員參戰" };
    for (const auto& entry : roster->entries)
    {
        labels.push_back(entry.name);
        allMask |= 1 << entry.slot;
    }
    const int start = int(labels.size());
    labels.emplace_back("開始戰鬥");
    const ui::List layout{ preferences.centerX - 104, 108, 208, int(labels.size()), 29 };
    ui::MenuCursor cursor(layout.rows);
    auto showMultiMenu = [&]
    {
        auto box = layout.bounds();
        box.y -= 32;
        box.h += 32;
        render.panel(box);
        render.label("選擇參戰人物", { box.x, box.y + 8, box.w, 25 }, ui::light, 19, ui::Align::Center);
        render.fill({ box.x + 16, box.y + 36, box.w - 32, 1 }, ui::rule, 46);
        for (int i = 0; i < layout.rows; ++i)
        {
            const auto row = layout.row(i);
            if (i == cursor.selected()) render.panel(row, ui::Panel::Focus);
            render.label(labels[i], { row.x + 15, row.y, 130, row.h }, i == cursor.selected() ? ui::light : ui::ivory);
            if (i > 0 && i < start && (result & (1 << roster->entries[i - 1].slot)))
                render.label("參戰", { row.x + 136, row.y, 48, row.h }, ui::bronze, 16, ui::Align::Right);
        }
    };
    auto showMultiMenuLayer = render.layer(showMultiMenu);

    const UiBindings controls{ .navigation = UiNavigation::Release };
    for (;;)
    {
        const int choice = co_await choose(input, render, cursor, layout, { }, controls);
        if (choice < 0) continue;    // A battle needs a roster.
        if (choice == start)
        {
            if (result) co_return result;
        }
        else if (choice > 0)
            result ^= 1 << roster->entries[choice - 1].slot;
        else
            result = result == allMask ? 0 : allMask;
        render.requestFrame();
    }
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
            request.selection = command.action == BattleAction::Move ?
                BattleSelection::movement(view.state.battle, actor) :
                BattleSelection::targets(view.state.battle, actor, info.range);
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
                                   battleTerrainPassable(battle, tile.x, tile.y) ? "空地" : "障礙"),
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
    const ui::List layout{ 28, 76, 88, int(actions.size()), 31, 10 };
    ui::MenuCursor cursor(layout.rows);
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
                if (i == cursor.selected()) render.panel(row, ui::Panel::Focus);
                render.label(actions[i].label, row, i == cursor.selected() ? ui::light : actions[i].color, 22,
                    ui::Align::Center);
            }
            showSimpleStatus(view.state.battle.battleRoles[bnum].rnum, render.screenWidth() - 198, box.y);
        });
    const UiBindings controls{ .navigation = UiNavigation::Release };
    while (auto action = co_await input.nextAction(controls))
    {
        const int row = layout.hit(action->x, action->y);
        if (action->fromTouch() && row < 0
            && (action->kind == UiActionKind::Confirm || action->kind == UiActionKind::Inspect))
        {
            const auto& battle = view.state.battle;
            co_await inspectBattleTile(
                battleTouch(action->x, action->y, battle.battleCursorX, battle.battleCursorY, true));
            continue;
        }
        const int previous = cursor.selected();
        if (const auto choice = cursor.apply(*action, row))
            co_return *choice < 0 ? BattleAction::Cancel : actions[*choice].action;
        if (cursor.selected() != previous) render.requestFrame();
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
    const auto slots = learnedMagicSlots(view.state.campaign, rnum);
    if (slots.empty()) co_return -1;
    const ui::List layout{ 28, 44, 188, int(slots.size()), 30 };
    ui::MenuCursor cursor(layout.rows);
    auto layer = render.layer(
        [&]
        {
            render.panel(layout.bounds());
            for (int i = 0; i < layout.rows; ++i)
            {
                const auto& move = view.state.campaign.magics[role.Magic[slots[i]]];
                const auto row = layout.row(i);
                if (i == cursor.selected())
                {
                    render.panel(row, ui::Panel::Focus);
                    render.panel({ row.x + 2, row.y + 8, 12, 14 }, ui::Panel::SkillMark);
                }
                render.label(cp950toutf8(move.Name, sizeof(move.Name)), { row.x + 17, row.y, 125, row.h },
                    i == cursor.selected() ? ui::light : ui::technique, 19);
                render.label(std::to_string(magicLevel(role.MagLevel[slots[i]])), { row.x + 142, row.y, 24, row.h },
                    ui::bronze, 19, ui::Align::Right);
            }
        });
    const UiBindings controls{ .navigation = UiNavigation::Release };
    const int choice = co_await choose(input, render, cursor, layout, { }, controls);
    co_return choice < 0 ? -1 : slots[choice];
}

UiTask<bool> GuiMenus::teamModeMenu(std::vector<BattleAutoMode>& choices)
{
    auto touchMode = input.touch.enter(TouchMode::Menu);
    static constexpr const char* labels[]{ "手動", "全攻", "平衡", "混子" };
    constexpr int strategies = int(std::size(labels));
    static_assert(strategies == int(BattleStrategy::Rest) + 1);
    auto pending = battleAutoModeChoices(view.state.battle);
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
