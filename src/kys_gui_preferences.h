#pragma once
#include "kys_map_geometry.h"
#include <kys/map_effects/options.hpp>
#include "kys_travel_camera.h"
#include <SDL3/SDL_rect.h>
#include <algorithm>
#include <string>
#include <optional>

namespace kysppc
{
using maps::CombatArtwork;
using maps::EnvironmentOptions;

// Numeric codes from the RENDERER option in kysmod.ini.
enum class RendererDriver
{
    Automatic = 0,
    OpenGL = 1,
    Software = 2
};

struct GuiPreferences
{
    void load(const std::string& iniPath);
    std::string settingsFile;

    // Unset discovers resource/ or the legacy hd/ pack. An empty path forces classic art.
    std::optional<std::string> artwork;
    CombatArtwork combat;
    EnvironmentOptions environment;
    std::optional<WorldZoom> worldZoom;    // Resolve the default after discovering the local artwork.
    std::string title = "All Heros in Kam Yung's Stories";
    const char* chineseFontPath = "resource/chinese.ttf";
    int chineseFontSize = 20;
    const char* englishFontPath = "resource/eng.ttf";
    int englishFontSize = 19;
    int centerX = 400;
    int centerY = 225;
    bool fullscreen = false;    // 是否全屏
    int resolutionX = 1280;
    int resolutionY = 720;
    bool simple = true;    // 是否简体
    int smooth = 1;        // 平滑设置: 0-完全不平滑, 1-仅标准分辨率不平滑, 2-任何时候都使用平滑
    int volume = 30, soundVolume = 30;
    int startMusic = 16;
    int sceneAnimationMode = 2;                               // 0: off; legacy modes 1/2 use the session frame clock
    int walkSpeed = 10, walkSpeed2 = 10, battleSpeed = 10;    // 行走时的主延时, 如果觉得行走速度慢可以修改这里
    bool walkSlowStart = false;
    bool showFps = false;
    int worldAnimationEnabled = 1;    // 主地图动态效果
    bool showSubsceneName = false;    // 主地图是否显示当前子场景名称
    bool showBattleHp = true;         // 战斗时是否显示头顶血条
    bool nightEffect = false;         // 是否使用白昼和黑夜效果
    bool expandGround = false;
    TPosition titlePosition = { };
    TPosition openPicPosition = { -1, -1 };
    bool phoneMode = false;
    RendererDriver rendererDriver = RendererDriver::Automatic;
    bool touchWalk = true;

    SDL_Rect gameRect(int width, int height) const
    {
        if (!phoneMode) return { 0, 0, width, height };
        const int w = std::max(1, std::min(width, height * centerX / centerY));
        const int h = std::max(1, std::min(height, width * centerY / centerX));
        return { (width - w) / 2, (height - h) / 2, w, h };
    }
};
}
