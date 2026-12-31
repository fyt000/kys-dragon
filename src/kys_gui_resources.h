#pragma once
#include "kys_map_geometry.h"
#include "kys_gui_renderer.h"
#include "kys_presentation_events.h"
#include "kys_presenter.h"
#include "kys_hd_pack.h"
#include "kys_world.h"
#include <SDL3/SDL.h>
#include "kys_text.h"
#include "kys_resource_handle.h"
#include <SDL3_ttf/SDL_ttf.h>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace kysppc
{
struct SurfaceResources
{
    SurfaceHandle titleBackdrop, screen;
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
    bool initializeVideo();
    void initializeFonts();

private:
    // SDL must outlive all of its resources. The presenter borrows the screen
    // handle and caches textures for the renderer until shutdown.
    SdlSubsystems subsystems_;

public:
    std::mutex sceneMutex;
    WindowHandle window;
    RendererHandle renderer;
    CaptureRenderer captureRenderer = CaptureRenderer::Cpu;
    FontHandle chineseFont, englishFont, fullChineseFont;
    SurfaceResources surfaces;
    Presenter presenter;
    ChineseConversion conversion;
    bool fullChineseFontAttempted = false;
    uint64_t nextTitleFrame = 0;
    FpsCounter fps;
    int displayedBattleMap = -1;
    int activeScene = -1;
    decltype(SceneImage::tiles) sceneTiles{ };
    bool sceneExpansion = false;
    int sceneAnimationMode{ };
    bool mapDirty = true;
    bool sceneAnimationDirty = false;
    bool battleSnapshotPrepared = false;

    uint8_t aCol[769] = { };
    uint8_t aCol1[769] = { };
    uint8_t aCol2[769] = { };

    TPosition blockScreen;

    ResourceHandle<SDL_Palette, SDL_DestroyPalette> palette;
    HdPack hd;
    Environment environment;
    TerrainCache terrain;
    SpriteGroup mSprites, sSprites, wSprites, eSprites, hSprites;
    SpriteGroup fSprites[1000];
    // Release pending terrain work before its bound sprite groups.
    MapScroll map;
    bool scrolling = false;
    size_t travelLayer{ };
    bool waitingForWorld{ };
    std::optional<uint64_t> travelStart;

    bool packedNinja = false, looseYouJu = false, packedInnkeeper = false;
    bool looseItems = false;
    bool headIndexLoaded = false;
    std::vector<int> headEnds;
    std::vector<uint8_t> headBytes;
    std::vector<std::pair<int, std::string>> progressHeads;

    scene::Grid extendedGround{ };    // 用来使场景边缘的显示效果改善
    int imageWidth = 0, imageHeight = 0;
};

}    // namespace kysppc
