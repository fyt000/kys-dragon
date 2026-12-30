#pragma once
#include "kys_sprite.h"

namespace kysppc
{
// The map is already flattened on cached paths. Only retain foreground
// coverage for the single hovered tile, never modify the cached pixels.
struct FloorCursor
{
    SDL_Rect bounds;
    explicit FloorCursor(SDL_Point center) : bounds{center.x-18,center.y-9,36,18} {}
    void cover(const CachedSprite* sprite, const HdSample& hd, int x, int y);
    void coverDepth(const int16_t* blocks, int width, int height, int scale, int x, int y, int depth);
    bool draw(SDL_Renderer* renderer, TextureHandle& texture, SDL_Rect dst) const;
    void draw(SDL_Surface* target, SDL_Rect dst, SDL_Rect clip) const;

private:
    static constexpr int width = 72, height = 36;
    std::vector<Uint32> mask;
    void attenuate(int u, int v, int alpha);
};
}
