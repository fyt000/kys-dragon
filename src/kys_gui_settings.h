#pragma once

#include "kys_game.h"
#include "kys_gui_preferences.h"
#include <array>
#include <variant>

namespace kysppc
{
// Each row edits a presentation preference or submits a campaign command.
// The return row has no binding. Keyboard, pointer and display use this order.
struct SettingsRow
{
    using Number = int GuiPreferences::*;
    using Toggle = bool GuiPreferences::*;
    using Target = std::variant<std::monostate, Number, Toggle, GameSetting>;
    Target target;
    const char* label;
    const char* key = nullptr;
    const char* section = "system";

    Number number() const
    {
        const auto* field = std::get_if<Number>(&target);
        return field ? *field : nullptr;
    }

    Toggle toggle() const
    {
        const auto* field = std::get_if<Toggle>(&target);
        return field ? *field : nullptr;
    }

    bool numeric() const { return number() || target == Target{ GameSetting::ExperienceRate }; }
};

inline constexpr auto settingsRows = std::to_array<SettingsRow>({
    { &GuiPreferences::walkSpeed, "地圖延時", "WALK_SPEED" },
    { &GuiPreferences::walkSpeed2, "場景延時", "WALK_SPEED2" },
    { &GuiPreferences::battleSpeed, "戰鬥延時", "BATTLE_SPEED" },
    { &GuiPreferences::volume, "音樂音量", "VOLUME", "music" },
    { &GuiPreferences::soundVolume, "音效音量", "VOLUMEWAV", "music" },
    { GameSetting::ExperienceRate, "經驗倍率", "EXP_RATE" },
    { &GuiPreferences::simple, "簡繁體", "SIMPLE" },
    { &GuiPreferences::fullscreen, "全屏", "FULLSCREEN" },
    { GameSetting::ProgressBattle, "半即時", "SEMIREAL" },
    { &GuiPreferences::touchWalk, "觸摸行走", "TOUCH_WALK" },
    { &GuiPreferences::walkSlowStart, "行走慢啟動", "WALK_SLOW_START" },
    { &GuiPreferences::showBattleHp, "戰鬥顯示血條", "SHOW_BATTLE_HP" },
    { GameSetting::GrowthMode, "升級成長", "growth_mode", "rules" },
    { &GuiPreferences::showSubsceneName, "顯示場景名", "SHOW_SUBSCENE_NAME" },
    { &GuiPreferences::expandGround, "擴展地面", "EXPAND_GROUND" },
    { &GuiPreferences::showFps, "顯示 FPS", "SHOW_FPS" },
    { std::monostate{ }, "返回" },
});
}    // namespace kysppc
