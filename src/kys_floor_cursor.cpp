#include "kys_floor_cursor.h"
#include <algorithm>
#include <cmath>

namespace kysppc
{
namespace
{
constexpr SDL_FColor coral{.92f, .56f, .40f, .72f};
// Reimagined uses 36x18 and 32x16 half-extents at twice Dragon's scale.
constexpr float inner = 8.f/9.f;
}

void FloorCursor::attenuate(int u, int v, int alpha)
{
    if (!alpha) return;
    if (mask.empty()) mask.assign(width*height, 0xffffffffu);
    auto& pixel = mask[v*width+u];
    pixel = (((pixel>>24)*(255-alpha)/255)<<24) | 0xffffffu;
}

void FloorCursor::cover(const CachedSprite* sprite, const HdSample& hd, int x, int y)
{
    const bool art = bool(hd.image);
    if (!art && (!sprite || !sprite->surface)) return;
    const int adjust = !art && sprite->surface->format == SDL_PIXELFORMAT_INDEX8 ? 1 : 0;
    const int left = x - (art ? hd.x : sprite->anchorX-adjust);
    const int top = y - (art ? hd.y : sprite->anchorY-adjust);
    const SDL_Rect box{left, top, art ? hd.source.w/hd.scale : sprite->surface->w,
                                  art ? hd.source.h/hd.scale : sprite->surface->h};
    SDL_Rect part;
    if (!SDL_GetRectIntersection(&bounds, &box, &part)) return;
    const auto* image = art ? hd.image.get() : sprite->surface.get();
    const int scale = art ? hd.scale : 1;
    for (int v=2*(part.y-bounds.y); v<2*(part.y+part.h-bounds.y); ++v)
    {
        const int sy = (bounds.y-top)*scale + (2*v+1)*scale/4 + (art ? hd.source.y : 0);
        const auto* row = static_cast<const Uint8*>(image->pixels) + sy*image->pitch;
        for (int u=2*(part.x-bounds.x); u<2*(part.x+part.w-bounds.x); ++u)
        {
            const int sx = (bounds.x-left)*scale + (2*u+1)*scale/4 + (art ? hd.source.x : 0);
            const int alpha = adjust ? (sprite->coverage[sy*image->w+sx] ? 255 : 0) :
                                      int(reinterpret_cast<const Uint32*>(row)[sx]>>24);
            attenuate(u,v,alpha);
        }
    }
}

void FloorCursor::coverDepth(const int16_t* blocks, int w, int h, int scale, int x, int y, int depth)
{
    for (int v=0; v<height; ++v)
    {
        const int sy = (bounds.y+y)*scale + (2*v+1)*scale/4;
        if (unsigned(sy)>=unsigned(h)) continue;
        for (int u=0; u<width; ++u)
        {
            const int sx = (bounds.x+x)*scale + (2*u+1)*scale/4;
            if (unsigned(sx)<unsigned(w) && blocks[sy*w+sx]>depth) attenuate(u,v,255);
        }
    }
}

bool FloorCursor::draw(SDL_Renderer* renderer, TextureHandle& texture, SDL_Rect dst) const
{
    SDL_Texture* coverage = nullptr;
    if (!mask.empty())
    {
        if (!texture)
        {
            texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, width, height);
            if (!texture) return false;
            SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
            SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_LINEAR);
        }
        if (!SDL_UpdateTexture(texture, nullptr, mask.data(), width*4)) return false;
        coverage = texture.get();
    }
    const auto vertex = [&](float x, float y) {
        const SDL_FPoint uv{.5f+.5f*x, .5f+.5f*y};
        return SDL_Vertex{{dst.x+uv.x*dst.w, dst.y+uv.y*dst.h}, coral, uv};
    };
    const SDL_Vertex vertices[]{
        vertex(0,-1), vertex(1,0), vertex(0,1), vertex(-1,0),
        vertex(0,-inner), vertex(inner,0), vertex(0,inner), vertex(-inner,0)
    };
    constexpr int indices[]{0,1,5, 0,5,4, 1,2,6, 1,6,5, 2,3,7, 2,7,6, 3,0,4, 3,4,7};
    SDL_BlendMode previous;
    SDL_GetRenderDrawBlendMode(renderer,&previous);
    SDL_SetRenderDrawBlendMode(renderer,SDL_BLENDMODE_BLEND);
    const bool ok = SDL_RenderGeometry(renderer,coverage,vertices,8,indices,24);
    SDL_SetRenderDrawBlendMode(renderer,previous);
    return ok;
}

void FloorCursor::draw(SDL_Surface* target, SDL_Rect dst, SDL_Rect clip) const
{
    // Software frames and captures use the same two diamond boundaries.
    SDL_Rect area;
    if (!SDL_GetRectIntersection(&dst,&clip,&area)) return;
    for (int y=area.y; y<area.y+area.h; ++y)
    {
        const float v = (y-dst.y+.5f)/dst.h;
        auto* row = static_cast<Uint32*>(target->pixels) + y*(target->pitch/4);
        for (int x=area.x; x<area.x+area.w; ++x)
        {
            const float u = (x-dst.x+.5f)/dst.w;
            const float d = std::abs(2*u-1)+std::abs(2*v-1);
            if (d>1 || d<inner) continue;
            const float a = coral.a * (mask.empty() ? 1.f : (mask[int(v*height)*width+int(u*width)]>>24)/255.f);
            const auto channel = [&](int shift, float value) {
                return Uint32(((row[x]>>shift)&255)*(1-a)+value*255*a+.5f)<<shift;
            };
            row[x] = 0xff000000u | channel(16,coral.r) | channel(8,coral.g) | channel(0,coral.b);
        }
    }
}
}
