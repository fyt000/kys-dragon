#include "kys_gui_settings.h"
#include "kys_gui_menus.h"
#include "kys_gui_input.h"
#include "kys_audio.h"
#include "kys_gui_renderer.h"
#include "kys_rules.h"
#include "INIReader.h"

#include <algorithm>
#include <cmath>
#include <string>
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

namespace kysppc
{
void GuiPreferences::load(const std::string& iniPath)
{
    INIReaderNormal ini;
    ini.loadFile(iniPath);
    // INIReader replaces its destination. Preserve the packaged symlink on the web.
#ifdef __EMSCRIPTEN__
    settingsFile = "/persist/kysmod.ini";
#else
    settingsFile = iniPath;
#endif
    const GuiPreferences defaults;
    const SettingsRow* sceneDelay = nullptr;
    for (const auto& row : settingsRows)
    {
        if (const auto field = row.number())
        {
            if (field == &GuiPreferences::walkSpeed2)
                sceneDelay = &row;
            else
                this->*field = ini.getInt(row.section, row.key, defaults.*field);
        }
        else if (const auto field = row.toggle())
            this->*field = ini.getInt(row.section, row.key, defaults.*field) != 0;
    }
    // Resolve this after both rows, regardless of their display order.
    if (sceneDelay) walkSpeed2 = ini.getInt(sceneDelay->section, sceneDelay->key, walkSpeed);
    smooth = ini.getInt("system", "SMOOTH", defaults.smooth);
    worldAnimationEnabled = ini.getInt("system", "MMAPAMI", defaults.worldAnimationEnabled);
    chineseFontSize = ini.getInt("system", "CHINESE_FONT_SIZE", defaults.chineseFontSize);
    englishFontSize = ini.getInt("system", "ENGLISH_FONT_SIZE", defaults.englishFontSize);
    nightEffect = ini.getInt("system", "NIGHT_EFFECT", defaults.nightEffect) == 1;
    rendererDriver = static_cast<RendererDriver>(ini.getInt("system", "RENDERER", int(defaults.rendererDriver)));

    bool touchDevice = phoneMode;
#ifdef __EMSCRIPTEN__
    touchDevice |= EM_ASM_INT({ return Module.touchControls ? 1 : 0; }) != 0;
#endif
    if (!touchDevice) touchWalk = true;
}

namespace
{
void saveSetting(const GuiPreferences& preferences, const SettingsRow& row, const std::string& value)
{
    INIReaderNormal ini;
    if (ini.loadFile(preferences.settingsFile) != 0) return;
    ini.setKey(row.section, row.key, value);
    ini.saveFile(preferences.settingsFile);
}

int settingValue(const SettingsRow& row, const GuiPreferences& preferences, const GameView& view)
{
    if (const auto number = row.number()) return preferences.*number;
    if (const auto toggle = row.toggle()) return preferences.*toggle;
    switch (std::get<GameSetting>(row.target))
    {
    case GameSetting::ExperienceRate: return int(std::lround(view.state.campaign.expRate));
    case GameSetting::ProgressBattle: return view.state.campaign.semiRealTime;
    case GameSetting::MaximumGrowth: return view.state.campaign.maxAddPro;
    case GameSetting::GrowthMode: return int(getGrowthMode(view));
    }
    return 0;
}
}

void GuiMenus::adjustSetting(const SettingsRow& row, int delta)
{
    const int old = settingValue(row, preferences, view);
    if (const auto field = row.number())
    {
        preferences.*field = std::clamp(old + delta, 0, 100);
        if (field == &GuiPreferences::volume || field == &GuiPreferences::soundVolume)
            audio.setVolume(preferences.volume, preferences.soundVolume);
    }
    else if (const auto field = row.toggle())
    {
        if (field == &GuiPreferences::fullscreen)
            render.switchFullscreen();
        else
            preferences.*field = !old;
        if (field == &GuiPreferences::expandGround)
        {
            if (view.state.control.location == GameLocation::Scene) render.initialScene();
            if (view.state.control.location == GameLocation::Battle) render.initialBFieldImage();
        }
    }
    else
    {
        const auto setting = std::get<GameSetting>(row.target);
        int value = !old;
        if (setting == GameSetting::ExperienceRate)
            value = std::clamp(old + delta, minimumExperienceRate, maximumExperienceRate);
        else if (setting == GameSetting::GrowthMode)
            value = int(getGrowthMode(view) == GrowthMode::Maximum ? GrowthMode::Original : GrowthMode::Maximum);
        if (!owner.beginAction(ChangeGameSettingAction{ setting, value }).accepted) return;
    }
    if (row.target == SettingsRow::Target{ GameSetting::GrowthMode })
        saveSetting(preferences, row, growthModeName(getGrowthMode(view)));
    else
        saveSetting(preferences, row, std::to_string(settingValue(row, preferences, view)));
}

UiTask<void> GuiMenus::menuSettings()
{
    auto touchMode = input.touch.enter(TouchMode::Menu);
    auto rows = settingsRows;
    if (!hasConfigurableGrowth(view))
        for (auto& row : rows)
            if (row.target == SettingsRow::Target{ GameSetting::GrowthMode })
                row = { GameSetting::MaximumGrowth, "升級屬性固定", "MAX_ADD_PRO", "constant" };

    constexpr ui::List layout{ 112, 16, 280, int(settingsRows.size()), 22, 11 };
    const auto settings = layout.bounds();
    const int right = settings.x + settings.w - 16;
    const int leftArrow = right - 86, rightArrow = right - 23, arrowWidth = 23;
    int selected = 0;
    auto layer = render.layer(
        [&]
        {
            render.panel(settings);
            for (int i = 0; i < layout.rows; ++i)
            {
                const auto& option = rows[i];
                const auto row = layout.row(i);
                if (i == selected) render.panel(row, ui::Panel::Focus);
                render.label(
                    option.label, { row.x + 12, row.y, 134, row.h }, i == selected ? ui::light : ui::paper, 17);
                if (!option.key) continue;
                const int value = settingValue(option, preferences, view);
                if (option.numeric())
                {
                    render.label("<", { leftArrow, row.y, arrowWidth, row.h }, ui::bronze, 17, ui::Align::Center);
                    render.label(std::to_string(value), { leftArrow + arrowWidth, row.y, 40, row.h }, ui::technique, 18,
                        ui::Align::Center);
                    render.label(">", { rightArrow, row.y, arrowWidth, row.h }, ui::bronze, 17, ui::Align::Center);
                    continue;
                }
                const char* label = value ? "打開" : "關閉";
                Uint32 color = ui::technique;
                if (option.target == SettingsRow::Target{ &GuiPreferences::simple })
                    label = value ? "簡體" : "繁體";
                else if (option.target == SettingsRow::Target{ GameSetting::GrowthMode })
                    label = value == int(GrowthMode::Maximum) ? "最大" : "原版";
                else
                    color = value ? ui::recovery : ui::muted;
                render.label(label, { right - 103, row.y, 103, row.h }, color, 17, ui::Align::Right);
            }
        });

    render.requestFrame();
    while (auto action = co_await input.nextAction())
    {
        int delta = 0;
        bool activate = false;
        switch (action->kind)
        {
        case UiActionKind::Cancel: co_return;
        case UiActionKind::Navigate:
            if (action->dy)
                selected = (selected + action->dy + layout.rows) % layout.rows;
            else if (rows[selected].numeric())
                delta = action->dx;
            else if (action->dx && !action->repeat
                && rows[selected].target == SettingsRow::Target{ GameSetting::GrowthMode })
                activate = true;
            break;
        case UiActionKind::Confirm:
            if (action->fromPointer())
            {
                const int hit = layout.hit(action->x, action->y);
                if (hit < 0) continue;
                selected = hit;
                if (action->x >= leftArrow && action->x < leftArrow + arrowWidth) delta = -1;
                if (action->x >= rightArrow && action->x < right) delta = 1;
            }
            activate = !rows[selected].numeric();
            break;
        case UiActionKind::PointerMove:
            if (const int hit = layout.hit(action->x, action->y); hit >= 0 && hit != selected)
                selected = hit;
            else
                continue;
            render.requestFrame();
            continue;
        default: continue;
        }

        const auto& row = rows[selected];
        if (activate && !row.key) break;
        if (activate || delta) adjustSetting(row, delta);
        render.requestFrame();
        input.setKey(0);
        input.setButton(0);
    }
}
}    // namespace kysppc
