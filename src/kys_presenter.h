#pragma once
#include "kys_sprite.h"
#include <memory>
namespace kysppc
{
class Environment;
class Presenter
{
public:
    Presenter();
    ~Presenter();
    Presenter(const Presenter&) = delete;
    Presenter& operator=(const Presenter&) = delete;
    void bindTarget(const SurfaceHandle& screen);
    bool blit(SDL_Surface* source, const SDL_Rect* sourceRect, SDL_Surface* target, SDL_Rect* targetRect);
    bool blitScaled(SDL_Surface* source, const SDL_Rect* sourceRect, SDL_Surface* target, const SDL_Rect* targetRect,
                    bool filterArt = false);
    bool fill(SDL_Surface* target, const SDL_Rect* rect, Uint32 color);
    void rectangle(SDL_Rect rect, Uint32 inside, Uint32 frame, int alpha, bool framed);
    void sprite(SpriteDraw draw, SDL_Surface* target, SDL_Point viewport = {});
    void environment(Environment& effect, SDL_Point viewport = {});
    // A nonzero revision identifies immutable lit pixels, even when the
    // same surface is reused after a page swap. Zero always refreshes.
    void mapPage(SDL_Surface* page, SDL_Rect view, SDL_Surface* patch, SDL_Rect source, SDL_Rect destination,
               uint64_t revision = 0);
    void glyph(TTF_Font* font, const char* text, int x, int y, SDL_Color color);
    void clear(SDL_Surface* target);
    void shutdown();
    void execute(SDL_Surface* target);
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
struct SurfaceDeleter
{
    void operator()(SDL_Surface* surface) const { SDL_DestroySurface(surface); }
};
using SurfacePtr = std::unique_ptr<SDL_Surface, SurfaceDeleter>;
}    //namespace kysppc
