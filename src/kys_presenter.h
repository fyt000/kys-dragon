#pragma once
#include "kys_gui_style.h"
#include "kys_render_stats.h"
#include "kys_sprite.h"
#include <memory>

namespace kysppc
{
class Environment;
class TerrainCache;
struct EnvironmentOptions;
struct RainLayer;
struct NightLights;
struct CaveLayer;

class Presenter
{
public:
    Presenter();
    ~Presenter();
    Presenter(const Presenter&) = delete;
    Presenter& operator=(const Presenter&) = delete;
    RenderStats stats;
    int maxTextureSide(SDL_Renderer* renderer);
    void bindTarget(const SurfaceHandle& screen);
    bool blit(SDL_Surface* source, const SDL_Rect* sourceRect, SDL_Surface* target, SDL_Rect* targetRect);
    bool blitScaled(SDL_Surface* source, const SDL_Rect* sourceRect, SDL_Surface* target, const SDL_Rect* targetRect,
        bool filterArt = false, uint64_t cacheKey = 0);
    void terrain(TerrainCache& map, SDL_Rect source);
    bool fill(SDL_Surface* target, const SDL_Rect* rect, Uint32 color);
    void rectangle(SDL_Rect rect, Uint32 inside, Uint32 frame, int alpha, bool framed);
    void panel(SDL_Rect rect, ui::Panel style, Uint8 edges = ui::AllEdges);
    void mapCursor(SDL_Point center, SDL_Point viewport = { });
    void picture(const HdSample& art, SDL_Rect rect, Uint32 color = 0xffffff);
    void titleCover(const std::shared_ptr<SDL_Surface>& image, SDL_Rect rect, uint64_t timeMs);
    void sprite(SpriteDraw draw, SDL_Surface* target, SDL_Point viewport = { });
    // The background and world sprites form one image at artwork density.
    // Subsequent labels and UI still draw at display resolution.
    void finishWorldTiles(SDL_Point pixelSize, SDL_ScaleMode filter = SDL_SCALEMODE_LINEAR);
    void environment(Environment& effect, SDL_Point viewport = { });
    // A nonzero revision identifies immutable lit pixels, even when the
    // same surface is reused after a page swap. Zero always refreshes.
    void mapPage(SDL_Surface* page, SDL_Rect view, SDL_Surface* patch, SDL_Rect source, SDL_Rect destination,
        uint64_t revision = 0, SDL_Color sky = { }, uint64_t patchRevision = 0, const RainLayer* rain = nullptr,
        const NightLights* lights = nullptr, SDL_Rect lightView = { }, const CaveLayer* cave = nullptr);
    // Optional battle contact shadow/reflection overlay rendered over the
    // resident map page before dynamic fighter sprites.
    void setBattleContacts(Environment* light, const EnvironmentOptions& settings);
    // Incrementally pre-upload a completed back page to a second GPU texture
    // while the current page remains displayed. No-op on software presenters.
    void stageMapPage(SDL_Surface* page, SDL_Rect view, uint64_t revision);
    bool canStagePage(uint64_t revision = 0) const;
    bool pageStaged(uint64_t revision) const;
    void glyph(TTF_Font* font, const char* text, int x, int y, SDL_Color color, float size = 0);
    void clear(SDL_Surface* target);
    void shutdown();
    void execute(SDL_Surface* target);
    // Leaves the commands queued for software drawing if the driver or
    // frame cannot use the texture path.
    bool drawAccelerated(SDL_Renderer* renderer, int width, int height, SurfaceHandle* capture = nullptr);
    bool present(SDL_Renderer* renderer);
    bool holdFrame();
    bool repeatFrame(SDL_Renderer* renderer);
    void blendHeldFrame(SDL_Renderer* renderer, Uint8 opacity);
    void releaseFrame();
    size_t commandCount() const;
    void setScaleMode(SDL_ScaleMode mode);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}    //namespace kysppc
