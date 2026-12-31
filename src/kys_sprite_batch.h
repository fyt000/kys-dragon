#pragma once
#include "kys_render_stats.h"
#include "kys_resource_handle.h"
#include <array>
#include <vector>

namespace kysppc
{
// Large images keep their own texture. A small image may instead refer to
// one cell of a shared page until the page is recycled.
struct SpriteImage
{
    TextureHandle texture;
    SDL_Point origin{ };
    unsigned page{ };
    uint64_t generation{ };
};

// Only consecutive quads from the same page are batched. The caller
// flushes at clip, target and blend changes, preserving painter order.
class SpriteBatch
{
public:
    void begin(SDL_Renderer* renderer, RenderStats& stats, int textureLimit);
    bool resident(const SpriteImage& image) const;
    bool upload(SpriteImage& image, SDL_Surface* pixels, SDL_ScaleMode filter);
    bool draw(const SpriteImage& image, SDL_Rect src, SDL_FRect dst, SDL_Color color);
    bool flush();

private:
    struct Page
    {
        TextureHandle texture;
        uint64_t generation{ }, lastFrame{ };
        int x{ }, y{ }, rowHeight{ };

        bool fits(int w, int h, int side) const;
        SDL_Rect reserve(int w, int h, int side);
    };

    // Independent nearest and linear pages. Never evict a page referenced
    // by this frame, even if an inventory fills the whole budget.
    static constexpr int pagesPerFilter = 2;
    std::array<Page, 2 * pagesPerFilter> pages;
    SDL_Renderer* renderer{ };
    RenderStats* stats{ };
    uint64_t frame{ };
    int maxSide{ };
    SDL_Texture* current{ };
    std::vector<uint32_t> padded;
    std::vector<SDL_Vertex> vertices;
    std::vector<int> indices;

    bool pack(SpriteImage& image, SDL_Surface* pixels, SDL_ScaleMode filter);
};
}
