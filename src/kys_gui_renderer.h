#pragma once
#include "kys_assets.h"
#include "kys_audio.h"
#include "kys_battle_gui.h"
#include "kys_gui_display.h"
#include "kys_gui_preferences.h"
#include "kys_map_geometry.h"
#include "kys_presentation.h"
#include "kys_presenter.h"
#include "kys_records.h"
#include "kys_text.h"
#include "kys_travel_camera.h"
#include "kys_view.h"
#include <optional>
#include <span>

namespace kysppc
{
enum class GroundMode;
struct SurfaceResources;

enum class CaptureRenderer
{
    Auto,
    Gpu,
    Cpu
};

struct GuiAnimationState
{
    int mainMapStep = 0, mainMapStill = 0, mainMapStillCount = 0;
    bool sceneIdle = false;
    unsigned ambientFrame = 0;
    TravelCamera camera;
};

// Only the active cue changes the captured scene for this frame.
struct BattleFrame
{
    int actionActor = -1, actionFrame = -1;
    const BattleEffectEvent* effect = nullptr;
    EffectTimeline timeline{ };
    int effectTick = 0;
    const BattleMovementEvent* movement = nullptr;
    size_t step = 0;
    int fade = 0;
};

class GuiRenderer
{
public:
    GuiRenderer(GameView view, GuiDisplayState& display, GuiAnimationState& animation, GuiPreferences& preferences,
        AudioPlayer& audio);
    ~GuiRenderer();
    SceneImage sceneImage() const;
    void drawTitleMenu(const ui::List& layout, int active);
    void drawHeadPic(int num, int px, int py, std::string_view variant = { });
    void drawRolePortrait(int id, const TRole& role, int px, int py);
    void portrait(int num, SDL_Rect box, std::string_view variant = { });
    void rolePortrait(int id, const TRole& role, SDL_Rect box);
    void drawIPic(int num, int px, int py, Uint64* decodeDeadline = nullptr);
    void redraw();

    GuiLayer layer(std::function<void()> paint) { return GuiLayer(display, std::move(paint)); }

    GuiLayer floorLayer(std::function<void()> paint) { return GuiLayer(display, std::move(paint), true); }

    GuiBackground background(std::function<void()> paint) { return GuiBackground(display, std::move(paint)); }

    void repaint();
    void paintScriptOverlays();
    int worldActorPicture() const;
    WorldView worldView() const;
    void zoomWorld(int direction);

    bool onWorldMap() const { return view.state.control.location == 0; }

    TPosition mapTileAt(float px, float py) const;
    void drawMapCursor(TPosition tile);

    TPosition cameraShift() const { return animation.camera.shift(); }

    void drawMMap();
    enum class MapView
    {
        Gameplay,
        Preview
    };
    void drawScene();
    void drawScene(const SceneImage& image, MapView mode = MapView::Gameplay);
    uint32_t sceneDepthCrc() const;
    void initialScene();
    void initialScene(const SceneImage& image);
    TPosition calPosOnImage(int x, int y);
    TPosition calLtPosOnImageByCenter(int cx, int cy);
    void drawBattleActorImage(const BattleActorImage& image, int x, int y, int cameraX, int cameraY, int face,
        uint32_t mixColor = 0, int mixAlpha = 0, int alpha = 75, bool marked = false);
    void initialBFieldImage();
    void initialBFieldImage(const BattleMapImage& map);
    void loadBfieldPart(int cx, int cy, MapView mode = MapView::Gameplay);
    int drawBattleCursor(const GuiBattleAim& request, int aimX, int aimY);
    void drawBattleSnapshot(const BattleSceneImage& scene, const BattleFrame& frame = { });
    void readTiles();
    void ensureMapTiles(MapKind tiles);
    void prefetchPortraits(int head);
    void prefetchInventory(std::span<const int> slots);
    int ensurePortraits();
    void ensureEffects();
    void initialFonts();
    void displayImage(const char* fileName, int x, int y);
    uint32_t colColor(uint8_t num);
    void panel(SDL_Rect box, ui::Panel style = ui::Panel::Window);
    void fill(SDL_Rect box, Uint32 color, int opacity = 100);
    void label(const std::string& text, SDL_Rect box, Uint32 color = ui::ivory, int size = 19,
        ui::Align align = ui::Align::Left);
    void list(const ui::List& layout, std::span<const std::string> options, int active, int size = 20,
        std::span<const Uint32> colors = { });
    void caption(const std::string& text, int x, int y, int width);
    void drawRectangleWithoutFrame(SDL_Surface* sur, int x, int y, int w, int h, uint32_t colorin, int alpha);
    TPosition getPositionOnScreen(int x, int y, int centerX, int centerY);
    void drawText(const std::string& word, int xPos, int yPos, uint32_t color);
    void drawEngText(const std::string& word, int xPos, int yPos, uint32_t color);
    void drawShadowText(const std::string& word, int xPos, int yPos, uint32_t color1, uint32_t color2);
    void resizeWindow(int w, int h);
    void switchFullscreen();

    void requestFrame()
    {
        if (!display.painting) display.frameRequested = true;
    }

    void presentFrame();
    bool beginMapTransition();
    bool mapTransitionActive() const;
    bool mapTransitionTimedOut(uint64_t requestedAt) const;
    void endMapTransition();
    void applyRenderScale();
    int screenWidth();
    int screenHeight();
    int displayRefreshRate() const;
    void initializeWindow();
    void initializeCapture(CaptureRenderer mode);
    void initializeSurfaces();
    void setCaptureTime(uint64_t timeMs);
    std::string_view captureFrame(SurfaceHandle& output);
    const RenderStats& renderStats() const;
    void updateEnvironment(std::string notice = { });
    Weather currentWeather() const;
    void loadInterfaceAssets();
    void prepareBattleMap(const BattleSceneImage& scene);
    void beginBattlePresentation();
    void endBattlePresentation();
    void prepareBattleAssets(const BattleSceneImage& scene);
    void changeCol();
    void advanceSceneAnimation();
    void refreshPalette();
    void invalidateMap();
    void resetMapVisit();
    void writePalette(const PaletteWriteEvent& cue);
    const SurfaceResources& surfaces() const;
    void clearBattlePortraits();
    bool blit(SDL_Surface* from, const SDL_Rect* source, SDL_Surface* to, SDL_Rect* destination);
    void startTextInput(const SDL_Rect& area);
    void stopTextInput();

private:
    bool initializeCaptureRenderer();
    struct SpriteOptions;
    // Classic sprites and HD poses with a zero pivot both draw successfully at height zero.
    std::optional<int> drawSprite(const SpriteGroup& pictures, int num, int px, int py, const SpriteOptions& options);
    void drawMPic(int num, int px, int py);
    void drawSceneActor(int num, int px, int py, int alpha, int depth);
    void drawRoleOnScene(const SceneImage& image, int cx, int cy);
    void addSceneCell(const SceneImage& image, int x, int y);
    int drawStandingFighter(
        const BattleActorImage& image, int face, TPosition pos, int alpha, int depth, uint32_t mixColor, int mixAlpha);
    void addSceneTile(int num, int px, int py, int depth, DrawLayer layer = DrawLayer::Ground, int shiftedCell = -1);
    GroundMode addGround(const scene::Grid* tiles, MapKind kind);
    void addBattleCell(const BattleMapImage& map, int x, int y);
    int drawBattleActors(const BattleEffectMask* hitArea = nullptr, int ownTeam = 0);
    void drawProgress(const BattleSceneImage* scene = nullptr);
    void drawEPic(int num, int px, int py, int depth);
    int drawFighter(
        const BattleActorImage& image, int num, TPosition pos, int alpha, int depth, uint32_t mixColor, int mixAlpha);
    bool environmentPending = false;
    void ensureEnvironment();
    void textCells(const std::string& word, int x, int y, Uint32 color, int size);
    void headPicture(int num, int px, int py, std::string_view variant, const SDL_Rect* box);
    ArtworkStatus preparePortraits(int head);
    void artworkIndicator(SDL_Rect box, ArtworkStatus status);
    void drawWorldTiles();
    void paintFloor();
    void drawWorldLabels();
    int mapScale(int outputW, int outputH, int viewW, int viewH);
    int mapDensity(MapView mode);
    TPosition battleCamera{ };
    void blitTerrain(int x, int y, bool battle);
    void ensureTerrainResolution();
    GuiDisplayState& display;
    GuiPreferences& preferences;
    AudioPlayer& audio;
    GameView view;
    GuiAnimationState& animation;
    ChineseConversion conversion;
    struct Data;
    std::unique_ptr<Data> gui;
    friend class WorldMapOverview;
    TTF_Font* chineseGlyphFont(uint32_t codepoint);
};
}
