#include "kys_gui_menus.h"
#include "kys_gui_renderer.h"
#include "kys_gui_input.h"
#include "kys_gui_preferences.h"
#include "kys_gui_utils.h"
#include "kys_text.h"

#include <algorithm>
#include <format>
#include <map>

namespace kysppc
{
namespace
{
constexpr int linesPerPage = 8;
constexpr Uint32 placeColor = ui::equipment;
constexpr Uint32 personColor = 0xcbbbec;
constexpr Uint32 itemColor = 0xdaa184;

struct GuideLine
{
    struct Run
    {
        std::string text;
        Uint32 color;
        int offset;
    };

    std::vector<Run> runs;
    bool bullet = false;
    int cells = 0;

    void append(std::string_view text, Uint32 color, int width)
    {
        if (runs.empty() || runs.back().color != color) runs.push_back({ { }, color, cells });
        runs.back().text += text;
        cells += width;
    }
};

// Match the longest installed name first, e.g. 玄鐵劍法 before 玄鐵劍.
// Recognize the conventional spellings also used in the walkthrough.
class GuideText
{
    std::map<std::string, Uint32, std::less<>> names;

public:
    explicit GuideText(const GameView& game)
    {
        const auto& data = game.state.campaign;
        for (int i = 0; i < data.sceneAmount; ++i)
        {
            const auto& scene = data.scenes[i];
            names.emplace(cp950toutf8(scene.Name, sizeof(scene.Name)), placeColor);
        }
        for (int i = 0; i < data.itemCount; ++i)
        {
            const auto& item = data.items[i];
            names.emplace(cp950toutf8(item.Name, sizeof(item.Name)), itemColor);
        }
        for (int i = 1; i < data.roleCount; ++i)
        {
            const auto name = roleDisplayName(game, i);
            // Single-character roles like 讀 are also ordinary verbs.
            if (drawLength(name) >= 4) names.emplace(name, personColor);
        }
        for (auto name : { "閻基居", "崑崙派", "崑崙仙境", "華山後山", "蜘蛛洞", "闖王寶庫", "闖王寶藏", "木人巷",
                 "銅人巷", "少林", "華山", "青城", "峨嵋", "崑崙", "崆峒", "嵩山", "武當", "黎山", "洛陽" })
            names.emplace(name, placeColor);
        for (auto name : { "天書", "解藥", "眼毒解藥", "藏寶圖", "頭顱", "聖火神功", "柔雲劍譜", "雲霧十三式",
                 "盟主神杖", "野球拳", "西瓜刀法", "神山劍法", "犽月流空" })
            names.emplace(name, itemColor);
        // Some speakers only appear in dialogue and have no combat record.
        for (auto name : { "南賢", "北丑", "雙兒", "狄雲", "鍾靈", "韋小寶", "陳近南", "李文秀", "程瑛", "馮默風",
                 "向問天", "綠竹翁", "陸大有", "叮噹", "智光", "譚公", "譚婆", "陽頂天", "趙錢孫", "焦公禮", "焦宛兒",
                 "瑛姑", "方丈", "書生", "漁夫", "樵夫", "耕者", "江南七怪", "桃谷六仙", "滅絕師太", "四大惡人",
                 "落花流水", "太白三英", "蔡邕" })
            names.emplace(name, personColor);
    }

    // Wrap a location, item, coordinate pair or number as a unit. Continuation
    // lines align with the first character of the step, inside its bullet.
    std::vector<GuideLine> wrap(std::string_view text, bool bullet) const
    {
        std::vector<GuideLine> lines;
        const int limit = bullet ? 52 : 54;
        while (!text.empty())
        {
            if (text.front() == '\n')
            {
                text.remove_prefix(1);
                if (!text.empty()) lines.emplace_back().bullet = bullet;
                continue;
            }
            if (lines.empty()) lines.emplace_back().bullet = bullet;
            const auto first = text.substr(0, utf8follow(text.front()));
            auto token = first;
            Uint32 color = ui::ivory;
            if (first == "（")
            {
                // World coordinates have at most two three-digit numbers.
                const auto close = text.find("）");
                if (close <= 12 && text.find("，") < close)
                {
                    token = text.substr(0, close + first.size());
                    color = ui::muted;
                }
            }
            else if (text.front() >= '0' && text.front() <= '9')
                token = text.substr(0, std::min<size_t>(text.find_first_not_of("0123456789"), limit));
            else if (first.size() >= 3)
            {
                for (auto it = names.lower_bound(first); it != names.end() && it->first.starts_with(first); ++it)
                    if (text.starts_with(it->first))
                    {
                        token = it->first;
                        color = it->second;
                    }
            }
            const int width = drawLength(token);
            const bool closing = std::string_view("。，、？！）》」").contains(token);
            if (lines.back().cells + width > limit + (closing ? 2 : 0)) lines.emplace_back();
            lines.back().append(token, color, width);
            text.remove_prefix(token.size());
            if (bullet && token == "。" && !text.empty() && !text.starts_with('\n')) lines.emplace_back().bullet = true;
        }
        return lines;
    }
};

struct GuideSheet
{
    std::string heading;
    std::vector<GuideLine> lines;
};
}

UiTask<void> GuiMenus::menuGuide()
{
    const auto entries = guide->entries(view);
    if (entries.empty()) co_return;
    const int itemsPerPage = entries.front().sideHint.empty() ? 6 : 5;
    const GuideText text(view);
    const int count = int(entries.size());
    const ui::List list{ 16, 21, 170, count, 26 };
    const SDL_Rect back{ 218, 378, 103, 34 }, more{ 660, 378, 108, 34 }, center{ 334, 378, 313, 34 };
    std::vector<std::string> labels;
    std::vector<Uint32> colors;
    std::vector<std::vector<GuideSheet>> sheets(count);
    int collected = 0;
    for (int i = 0; i < count; ++i)
    {
        const auto& e = entries[i];
        labels.push_back((e.placed ? "置 " : e.held ? "得 " : "   ") + e.title);
        colors.push_back(e.placed || e.held ? ui::recovery : e.book ? ui::ivory : ui::technique);
        if (e.placed || e.held) ++collected;
        for (const auto& page : e.pages)
        {
            sheets[i].push_back({ page.title });
            for (const auto& step : page.steps)
            {
                auto lines = text.wrap(step, true);
                if (!sheets[i].back().lines.empty() && sheets[i].back().lines.size() + lines.size() > linesPerPage)
                    sheets[i].push_back({ page.title });
                for (auto& line : lines)
                {
                    if (sheets[i].back().lines.size() == linesPerPage) sheets[i].push_back({ page.title });
                    sheets[i].back().lines.push_back(std::move(line));
                }
            }
        }
    }
    int selected = 0, sheet = 0, items = 0;
    bool reveal = false;
    auto select = [&](int row)
    {
        if (row == selected) return;
        selected = row;
        sheet = items = 0;
        reveal = false;
    };
    auto turn = [&](int direction)
    {
        const int total = int(sheets[selected].size()) + 1;
        sheet = (sheet + direction + total) % total;
    };
    auto confirm = [&]
    {
        const auto& e = entries[selected];
        if (sheet)
            sheet = 0;
        else if (e.itemUses.size() > itemsPerPage)
            items = (items + 1) % ((int(e.itemUses.size()) + itemsPerPage - 1) / itemsPerPage);
        else if (e.book && !e.hint.empty())
            reveal = !reveal;
        else
            turn(1);
    };
    auto layer = render.layer(
        [&]
        {
            const auto& e = entries[selected];
            const int total = int(sheets[selected].size());
            render.list(list, labels, selected, 19, colors);
            render.panel({ 196, 21, 588, 408 });
            auto line = [&](const std::string& s, int y, Uint32 color = ui::ivory)
            {
                render.label(s, { 220, y, 540, 24 }, color, 19);
            };
            auto styledLine = [&](const GuideLine& row, int y, bool indent)
            {
                if (row.bullet)
                {
                    for (int i = 0; i < 4; ++i) render.fill({ 222 + i, y + 11 - i, 7 - 2 * i, 1 + 2 * i }, ui::bronze);
                }
                for (const auto& run : row.runs)
                    render.label(run.text, { (indent ? 240 : 220) + run.offset * 19 / 2, y, 540, 24 }, run.color, 19);
            };
            auto paragraph = [&](const std::string& s, int y, int limit, bool bullets = true)
            {
                const auto lines = text.wrap(s, bullets);
                const bool compact = limit == 3 && lines.size() == 3 && !e.sideHint.empty();
                const int pitch = bullets && lines.size() <= 4 && !compact ? 29 : 24;
                for (int j = 0; j < std::min(limit, int(lines.size())); ++j)
                    styledLine(lines[j], y + pitch * j, bullets);
                if (int(lines.size()) > limit)
                    render.label("…", { 753, y + pitch * (limit - 1), 20, 24 }, ui::muted, 18);
            };
            render.label(e.title, { 218, 34, 273, 31 }, ui::light, 24);
            render.label("地點", { 397, 35, 50, 31 }, placeColor, 16);
            render.label("人物", { 451, 35, 50, 31 }, personColor, 16);
            render.label("物品", { 505, 35, 50, 31 }, itemColor, 16);
            render.fill({ 560, 43, 1, 15 }, ui::rule, 50);
            render.label(
                std::format("天書  {} / 14", collected), { 573, 34, 188, 31 }, ui::bronze, 19, ui::Align::Right);
            render.fill({ 218, 70, 544, 1 }, ui::rule, 50);
            std::string action;
            if (sheet)
            {
                const auto& page = sheets[selected][sheet - 1];
                line(page.heading, 80, ui::technique);
                const int pitch = page.lines.size() == linesPerPage ? 32 : 36;
                for (size_t i = 0; i < page.lines.size(); ++i) styledLine(page.lines[i], 113 + pitch * int(i), true);
                action = std::format("回到現況    攻略 {} / {}", sheet, total);
            }
            else if (!e.book)
            {
                if (!e.itemUses.empty())
                {
                    line("行囊物品  ·  可嘗試使用的地點", 80, ui::technique);
                    for (int i = 0; i < itemsPerPage && items * itemsPerPage + i < int(e.itemUses.size()); ++i)
                    {
                        const auto& use = e.itemUses[items * itemsPerPage + i];
                        render.label(use.item, { 220, 108 + i * 24, 158, 24 }, itemColor, 19);
                        render.label(use.destination, { 389, 108 + i * 24, 373, 24 }, placeColor, 19);
                    }
                    if (e.itemUses.size() > itemsPerPage)
                        action = std::format(
                            "確定翻頁  {} / {}", items + 1, (e.itemUses.size() + itemsPerPage - 1) / itemsPerPage);
                }
                const int y = e.itemUses.empty() ? 80 : 112 + itemsPerPage * 24;
                if (!e.hint.empty())
                {
                    line(e.destination.empty() ? "行動提示" : e.destination, y,
                        e.destination.empty() ? ui::light : placeColor);
                    paragraph(e.hint, y + 28, e.itemUses.empty() ? (e.sideHint.empty() ? 8 : 7) : 3);
                }
                if (!e.sideHint.empty())
                {
                    render.fill({ 218, 339, 544, 1 }, ui::rule, 50);
                    paragraph(e.sideHint, 344, 1);
                }
            }
            else
            {
                if (e.placed || e.held)
                    line(e.placed ? "已放上書架。" : "已收入行囊。", 80, ui::recovery);
                else
                {
                    if (e.source.empty())
                        line("暫無相關傳聞", 80, ui::technique);
                    else
                    {
                        line("江湖傳聞  ·", 80, ui::technique);
                        render.label(e.source, { 343, 80, 410, 24 }, placeColor, 19);
                    }
                    paragraph(e.rumour, 108, 4, false);
                }
                if (!e.hint.empty())
                {
                    if (reveal)
                    {
                        line(e.inferred               ? "事件條件  ·  " + e.destination :
                                e.destination.empty() ? "行動提示" :
                                                        e.destination,
                            207, e.destination.empty() ? ui::light : placeColor);
                        paragraph(e.hint, 237, 5);
                    }
                    action = reveal        ? "確定收起提示" :
                        e.inferred         ? "確定查看事件條件" :
                        e.held || e.placed ? "確定查看後續提示" :
                                             "確定查看行動提示";
                }
                else if (!e.held && !e.placed && total)
                    line("可翻閱攻略，查找路線與獎勵。", 223, ui::muted);
            }
            auto button = [&](const std::string& label, SDL_Rect rect, Uint32 color)
            {
                render.panel(rect, ui::Panel::Caption);
                render.label(label, rect, color, 17, ui::Align::Center);
            };
            if (total)
            {
                button(sheet ? "上一頁" : "末頁", back, ui::paper);
                button(sheet ? (sheet == total ? "現況" : "下一頁") : "攻略  >", more, ui::light);
                if (action.empty()) action = "確定查看攻略";
            }
            if (!action.empty()) button(action, center, ui::light);
        });
    render.requestFrame();
    while (auto action = co_await input.nextAction())
    {
        const int hit = list.hit(action->x, action->y);
        if (action->kind == UiActionKind::Cancel) break;
        if (action->kind == UiActionKind::Navigate)
        {
            if (action->dy)
                select((selected + action->dy + count) % count);
            else if (action->dx)
                turn(action->dx);
        }
        else if (action->kind == UiActionKind::PageSelection)
            turn(action->dy);
        else if (action->kind == UiActionKind::PointerMove && hit >= 0)
            select(hit);
        else if (action->kind == UiActionKind::Confirm)
        {
            const SDL_Point p{ int(action->x), int(action->y) };
            if (!action->fromPointer() || SDL_PointInRect(&p, &center))
                confirm();
            else if (hit >= 0)
            {
                select(hit);
                confirm();
            }
            else if (SDL_PointInRect(&p, &back))
                turn(-1);
            else if (SDL_PointInRect(&p, &more))
                turn(1);
        }
        render.requestFrame();
    }
    input.setKey(0);
    input.setButton(0);
}
}    // namespace kysppc
