#pragma once
#include "kys_records.h"
#include "kys_gui_renderer.h"
#include "kys_presentation_events.h"
#include "kys_presenter.h"
#include "kys_hd_pack.h"
#include "kys_world.h"
#include <SDL3/SDL.h>
#include "kys_audio.h"
#include "kys_resource_handle.h"
#include <SDL3_ttf/SDL_ttf.h>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace kysppc
{
struct SurfaceResources
{
    SurfaceHandle titleBackdrop, screen, mapGround, mapBuildings, virtualKeyU, virtualKeyD, virtualKeyL, virtualKeyR, virtualKeyA, virtualKeyB;
    std::shared_ptr<SDL_Surface> titleCover, titleLabels, overview;
    bool titleLabelsLoaded = false;
    std::map<int, std::shared_ptr<SDL_Surface>> itemSurface, headSurface, classicHeads;
    std::map<std::string, SurfaceHandle> images;
};

struct SdlSubsystems
{
    bool video = false, fonts = false;
    ~SdlSubsystems();
};

struct FpsCounter
{
    std::optional<uint64_t> sampleStart;
    unsigned frames = 0;
    std::string label = "-- FPS";
    void draw(SDL_Renderer* renderer, uint64_t now);
};

// Private renderer storage owns its caches and native resources.
// Never copied: every SDL handle has exactly one teardown owner.
struct GuiRenderer::Data
{
public:
    Data();
    ~Data();
    Data(const Data&) = delete;
    Data& operator=(const Data&) = delete;
    void initializeVideo();
    void initializeFonts();
    void releaseSurfaces();
private:
    // Declaration order keeps SDL and the presenter alive until their dependants die.
    SdlSubsystems subsystems_;
public:
    Presenter presenter;
private:
    std::unique_ptr<SurfaceResources> surfaces_;
public:
    SurfaceResources& surfaces() { return *surfaces_; }
    const SurfaceResources& surfaces() const { return *surfaces_; }
    MutexHandle mutex;
    WindowHandle window;
    RendererHandle renderer;
    FontHandle chineseFont, englishFont, fullChineseFont;
    bool fullChineseFontAttempted = false;
    uint64_t nextTitleFrame = 0;
    FpsCounter fps;
    int displayedBattleMap = -1;
    int activeScene = -1;
    decltype(SceneImage::tiles) sceneTiles{};
    int sceneExpansion{}, sceneAnimationMode{};
    bool mapDirty = true;
    bool sceneAnimationDirty = false;
    bool battleSnapshotPrepared = false;

    uint8_t aCol[769] = { };
    uint8_t aCol1[769] = { };
    uint8_t aCol2[769] = { };

    std::vector<int16_t> blockImg;    // 场景和战场的遮挡信息
    TPosition blockScreen;

    int mPicAmount = 0, sPicAmount = 0, bPicAmount = 0;
    int ePicAmount = 0, cPicAmount = 0;

    ResourceHandle<SDL_Palette, SDL_DestroyPalette> palette;
    HdPack hd;
    Environment environment;
    HdMapCache terrain;
    SpriteGroup mSprites, sSprites, wSprites, eSprites, hSprites, cSprites;
    SpriteGroup fSprites[1000];
    // Release pending terrain work before its bound sprite groups.
    MapScroll map;
    // Foreground already flattened into the direct renderer's lit backdrop.
    std::vector<HdDraw> directForeground;
    bool scrolling = false;
    size_t travelLayer{};
    bool waitingForWorld{};
    std::optional<uint64_t> travelStart;

    bool packedNinja = false, looseYouJu = false, packedInnkeeper = false;
    bool looseItems = false;
    bool headIndexLoaded = false;
    std::vector<int> headEnds;
    std::vector<uint8_t> headBytes;
    std::vector<std::pair<int, std::string>> progressHeads;

    std::vector<TCloud> cloud;


    int16_t extendedGround[64][64]{};    // 用来使场景边缘的显示效果改善
    int imageWidth = 0, imageHeight = 0;

    uint64_t timerStart = 0;
};

constexpr uint32 rMask = 0xFF0000;
constexpr uint32 gMask = 0xFF00;
constexpr uint32 bMask = 0xFF;
constexpr uint32 aMask = 0xFF000000;
} // namespace kysppc
