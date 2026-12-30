#pragma once
#include "kys_assets.h"
#include "kys_audio.h"
#include "kys_battle_gui.h"
#include "kys_gui_display.h"
#include "kys_gui_preferences.h"
#include "kys_presentation_events.h"
#include "kys_presenter.h"
#include "kys_records.h"
#include "kys_text.h"
#include "kys_travel_camera.h"
#include "kys_view.h"
#include <span>
namespace kysppc
{
enum class GroundMode;
struct SurfaceResources;
struct GuiAnimationState
{
    int mainMapStep = 0, mainMapStill = 0, mainMapStillCount = 0;
    bool sceneIdle = false;
    unsigned ambientFrame = 0;
    TravelCamera camera;
};
class GuiRenderer
{
public:
    GuiRenderer(GameView view, GuiDisplayState& display, GuiAnimationState& animation, GuiPreferences& preferences, AudioPlayer& audio);
    ~GuiRenderer();
    SceneImage sceneImage() const;
    void drawTitleMenu(const ui::List& layout, int active);
    void drawMPic(int num, int px, int py);
    void drawMPic(int num, int px, int py, int shadow, int alpha, uint32_t mixColor, int mixAlpha);
    void drawMPic(int num, int px, int py, int shadow, int alpha, uint32_t mixColor, int mixAlpha, int totalpix);
    void drawSPic(int num, int px, int py, int xx, int yy, int xw, int yh);
    void drawSPic(int num, int px, int py, int xx, int yy, int xw, int yh, int shadow, int alpha);
    void drawSPic(int num, int px, int py, int xx, int yy, int xw, int yh, int shadow, int alpha, uint32_t mixColor, int mixAlpha);
    void drawSPic(int num, int px, int py, int shadow, int alpha, int depth, uint32_t mixColor, int mixAlpha);
    void initialSPic(int num, int px, int py, SDL_Surface* img, char* blockW, int depth, uint32_t mixColor = 0, int mixAlpha = 0);
    void initialSPic(int num, int px, int py, int areaX, int areaY, int areaW, int areaH, int needBlock = 0, int depth = 0, int layer = 0);
    void drawHeadPic(int num, int px, int py, std::string_view variant = {});
    void drawRolePortrait(int id, const TRole& role, int px, int py);
    void portrait(int num, SDL_Rect box, std::string_view variant = {});
    void rolePortrait(int id, const TRole& role, SDL_Rect box);
    void drawIPic(int num, int px, int py, Uint64* decodeDeadline = nullptr);
    void initialBPic(int num, int px, int py, SDL_Surface* img, char* blockW, int depth, uint32_t mixColor = 0, int mixAlpha = 0);
    void drawEPic(int num, int px, int py);
    void drawEPic(int num, int px, int py, int shadow, int alpha, int depth, uint32_t mixColor, int mixAlpha);
    int drawFighter(const BattleActorImage& image, int num, TPosition pos, int alpha, int depth,
                    uint32_t mixColor, int mixAlpha, bool wmp = false);
    void drawCPic(int num, int px, int py, int shadow, int alpha);
    void drawCPic(int num, int px, int py, int shadow, int alpha, uint32_t mixColor, int mixAlpha);
    void redraw();
    GuiLayer layer(std::function<void()> paint) { return GuiLayer(display, std::move(paint)); }
    GuiLayer floorLayer(std::function<void()> paint) { return GuiLayer(display, std::move(paint), true); }
    GuiBackground background(std::function<void()> paint) { return GuiBackground(display, std::move(paint)); }
    void repaint();
    void paintScriptOverlays();
    int worldActorPicture() const;
    WorldView worldView() const;
    void zoomWorld(int direction);
    bool onWorldMap() const { return view.state.control.location==0; }
    TPosition mapTileAt(float px, float py) const;
    void drawMapCursor(TPosition tile);
    TPosition cameraShift() const { return animation.camera.shift(); }
    void drawMMap();
    void drawScene();
    void drawScene(const SceneImage& image);
    void drawSceneView(const SceneImage& image);
    uint32_t sceneDepthCrc() const;
    void drawSceneWithoutRole();
    void drawSceneWithoutRole(int cx, int cy);
    void drawRoleOnScene();
    void drawRoleOnScene(int cx, int cy);
    void drawRoleOnScene(const SceneImage& image, int cx, int cy);
    void initialScene();
    void initialScene(int onlyvisible);
    void initialScene(const SceneImage& image, int onlyvisible);
    void expandGroundOnImg(SDL_Surface* img);
    GroundMode expandGroundOnImg(SDL_Surface* img, const int16_t (*tiles)[64][64], bool sceneMode);
    void loadScenePart(int cx, int cy);
    TPosition calPosOnImage(int x, int y);
    TPosition calLtPosOnImageByCenter(int cx, int cy);
    void drawBField(int needProgress = 1);
    void drawBfieldWithoutRole();
    void drawRoleOnBfield(int x, int y, uint32_t mixColor = 0, int mixAlpha = 0, int alpha_ = 75);
    void drawBattleActorImage(const BattleActorImage& image, int x, int y, int cameraX, int cameraY,
        int face, uint32_t mixColor = 0, int mixAlpha = 0, int alpha = 75, bool marked = false);
    void initialBFieldImage();
    void initialBFieldImage(const BattleMapImage& map);
    void initialBFieldPosition(const BattleMapImage& map, int x, int y);
    void loadBfieldPart(int cx, int cy);
    int drawBattleCursor(const GuiBattleAim& request, int aimX, int aimY);
    void drawClouds();
    void drawProgress();
    void drawProgress(std::span<const TBattleRole> actors);
    void drawProgress(std::span<const TBattleRole> actors, bool progressMode);
    void drawVirtualKey();
    void initialSceneOnePosition(int x, int y, int x1, int y1, int w, int h, int depth);
    void initialSceneOnePosition(const SceneImage& image, int x, int y, int x1, int y1, int w, int h, int depth);
    void readTiles();
    void ensureMapTiles(MapTiles tiles);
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
              std::span<const Uint32> colors = {});
    void caption(const std::string& text, int x, int y, int width);
    void drawRectangleWithoutFrame(SDL_Surface* sur, int x, int y, int w, int h,
    uint32_t colorin, int alpha);
    bool judgeInScreen(int px, int py, int w, int h, int xs, int ys);
    bool judgeInScreen(int px, int py, int w, int h, int xs, int ys,
    int xx, int yy, int xw, int yh);
    void drawSprite(const char* colorPanel, int num, int px, int py,
        const SpriteGroup& pictures,
        const char* rectArea, SDL_Surface* Image, int shadow);
    void drawSprite(const char* colorPanel, int num, int px, int py,
        const SpriteGroup& pictures,
        const char* rectArea, SDL_Surface* Image,
        int shadow, int alpha);
    int drawSprite(const char* colorPanel, int num, int px, int py,
        const SpriteGroup& pictures,
        const char* rectArea, SDL_Surface* Image,
        int shadow, int alpha,
        char* blockImageW, const char* blockPosition,
        int widthW, int heightW,
        int depth, uint32_t mixColor, int mixAlpha,
        int totalpix = 0, SDL_Point viewport = {}, std::string_view fighter = {});
    TPosition getPositionOnScreen(int x, int y, int centerX, int centerY);
    void drawText(const std::string& word, int xPos, int yPos, uint32_t color);
    void drawEngText(const std::string& word, int xPos, int yPos, uint32_t color);
    void drawShadowText(const std::string& word, int xPos, int yPos, uint32_t color1, uint32_t color2);
    void drawEngShadowText(const std::string& word, int xPos, int yPos, uint32_t color1, uint32_t color2);
    void drawBig5Text(const char* str, int xPos, int yPos, uint32_t color);
    void drawBig5ShadowText(const char* word, int xPos, int yPos, uint32_t color1, uint32_t color2);
    void resizeWindow(int w, int h);
    void switchFullscreen();
    void requestFrame() { if (!display.painting) display.frameRequested = true; }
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
    void initializeSurfaces();
    void captureFrame(SDL_Surface* output);
    void updateEnvironment(std::string notice = {});
    Weather currentWeather() const;
    void loadVirtualKeys();
    void loadInterfaceAssets();
    void prepareBattleMap(const BattleSceneImage& scene);
    void beginBattlePresentation();
    void endBattlePresentation();
    void prepareBattleAssets(const BattleStartedEvent& started);
    void cloudCreate(int num);
    void cloudCreateOnSide(int num);
    void advanceClouds();
    void changeCol();
    void advanceSceneAnimation();
    void refreshPalette();
    void invalidateMap();
    void resetMapVisit();
    void tic();
    void toc();
    void writePalette(const PaletteWriteEvent& cue);
    const SurfaceResources& surfaces() const;
    void clearBattlePortraits();
    bool blit(SDL_Surface* from, const SDL_Rect* source, SDL_Surface* to, SDL_Rect* destination);
    void startTextInput(const SDL_Rect& area);
    void stopTextInput();
private:
    void textCells(const std::string& word, int x, int y, Uint32 color, int size);
    void headPicture(int num, int px, int py, std::string_view variant, const SDL_Rect* box);
    ArtworkStatus preparePortraits(int head);
    void artworkIndicator(SDL_Rect box, ArtworkStatus status);
    void drawWorldTiles();
    void paintFloor();
    void drawWorldLabels();
    TPosition battleCamera{};
    void blitTerrain(int x, int y, bool battle, bool buildings = false);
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
