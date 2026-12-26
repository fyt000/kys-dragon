#include "kys_sprite.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace kysppc
{
SpriteGroup decodeSprites(std::span<const int> offsets, std::span<const uint8_t> bytes, SDL_Palette* palette, SDL_Surface* (*loadRaster)(const char*, int))
{
    SpriteGroup result(offsets.size());
    size_t begin = 0;
    for (size_t number = 0; number < offsets.size(); ++number)
    {
        const int endWord = offsets[number];
        if (endWord < 0 || static_cast<size_t>(endWord) < begin || static_cast<size_t>(endWord) > bytes.size())
        {
            throw std::runtime_error("Invalid sprite group offset");
        }
        const size_t end = endWord;
        auto& sprite = result[number];
        if (end == begin)
        {
            continue;
        }
        // PNG records stay PNG images. Only RLE records use the indexed palette.
        if (end - begin >= 8 && std::memcmp(bytes.data() + begin, "\x89PNG\r\n\x1a\n", 8) == 0)
        {
            if (!loadRaster)
            {
                throw std::runtime_error("PNG sprite needs an image decoder");
            }
            SurfaceHandle source;
            source = loadRaster(reinterpret_cast<const char*>(bytes.data() + begin), int(end - begin));
            if (!source)
            {
                throw std::runtime_error(SDL_GetError());
            }
            sprite.surface = SDL_ConvertSurface(source, SDL_PIXELFORMAT_ARGB8888);
            if (!sprite.surface)
            {
                throw std::runtime_error(SDL_GetError());
            }
            sprite.coverage.resize(size_t(sprite.surface->w) * sprite.surface->h);
            for (int y = 0; y < sprite.surface->h; ++y)
            {
                const auto* row = reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(sprite.surface->pixels) + y * sprite.surface->pitch);
                for (int x = 0; x < sprite.surface->w; ++x)
                {
                    sprite.coverage[y * sprite.surface->w + x] = (row[x] >> 24) != 0;
                }
            }
            begin = end;
            continue;
        }
        if (end - begin < 8)
        {
            throw std::runtime_error("Truncated sprite header");
        }
        int16_t header[4];
        std::memcpy(header, bytes.data() + begin, sizeof(header));
        const int width = header[0], height = header[1];
        sprite.anchorX = header[2];
        sprite.anchorY = header[3];
        size_t cursor = begin + 8;
        begin = end;
        if (width <= 0 || height <= 0)
        {
            continue;
        }
        sprite.surface = SDL_CreateSurface(width, height, SDL_PIXELFORMAT_INDEX8);
        if (!sprite.surface || !SDL_SetSurfacePalette(sprite.surface, palette))
        {
            throw std::runtime_error(SDL_GetError());
        }
        SDL_FillSurfaceRect(sprite.surface, nullptr, 0);
        sprite.coverage.resize(static_cast<size_t>(width) * height);
        for (int y = 0; y < height; ++y)
        {
            if (cursor >= end)
            {
                throw std::runtime_error("Truncated sprite row");
            }
            const size_t next = cursor + 1 + bytes[cursor];
            ++cursor;
            if (next > end)
            {
                throw std::runtime_error("Truncated sprite runs");
            }
            int x = 0;
            while (cursor < next)
            {
                x += bytes[cursor++];
                // Some RLE rows finish with a transparent skip.
                if (cursor == next)
                {
                    break;
                }
                const int count = bytes[cursor++];
                if (cursor + count > next || x + count > width)
                {
                    throw std::runtime_error("Invalid sprite run");
                }
                if (count == 0)
                {
                    cursor = next;
                    break;
                }
                auto* row = static_cast<uint8_t*>(sprite.surface->pixels) + y * sprite.surface->pitch;
                std::memcpy(row + x, bytes.data() + cursor, count);
                std::fill_n(sprite.coverage.begin() + y * width + x, count, 1);
                cursor += count;
                x += count;
            }
        }
    }
    return result;
}

namespace
{
// Both the presenter and the map cache use straight ARGB. The isolated battle
// building layer can itself be transparent, including soft shadows at its edge.
uint32_t over(uint32_t color, uint32_t below, int opacity)
{
    if (opacity == 255) return color | 0xff000000u;
    if (!opacity) return below;
    const int behind = ((below >> 24) * (255 - opacity) + 127) / 255;
    const int a = opacity + behind;
    uint32_t result = uint32_t(a) << 24;
    for (int shift : {0, 8, 16})
        result |= ((((color >> shift) & 255) * opacity + ((below >> shift) & 255) * behind + a / 2) / a) << shift;
    return result;
}

// Interpolate premultiplied colors so the RGB values of transparent texels
// cannot draw dark outlines around a fighter. At 4x -> 2x the four taps
// are an exact area average. A 1:1 sample bypasses this function entirely.
uint32_t filtered(const uint32_t* a, const uint32_t* b, int x, int right, int fx, int fy)
{
    const uint32_t colors[] = {a[x], a[right], b[x], b[right]};
    const int weights[] = {(256-fx)*(256-fy), fx*(256-fy), (256-fx)*fy, fx*fy};
    unsigned alpha = 0, r = 0, g = 0, blue = 0;
    for (int i = 0; i < 4; ++i)
    {
        const unsigned weight = (colors[i] >> 24) * weights[i];
        alpha += weight;
        r += (colors[i] >> 16 & 255) * weight;
        g += (colors[i] >> 8 & 255) * weight;
        blue += (colors[i] & 255) * weight;
    }
    if (!alpha) return 0;
    return ((alpha + 32768) >> 16) << 24 | ((r+alpha/2)/alpha) << 16
        | ((g+alpha/2)/alpha) << 8 | ((blue+alpha/2)/alpha);
}

void executeHd(const SpriteDraw& d, SDL_Surface* target, float sx, float sy)
{
    const auto& h = d.hd;
    const int left = d.x - h.x, top = d.y - h.y;
    const int right = left + h.source.w / h.scale, bottom = top + h.source.h / h.scale;
    SDL_Rect clip;
    SDL_GetSurfaceClipRect(target, &clip);
    const int x0 = std::max(clip.x, int(std::round(std::max(d.clip.x, left) * sx)));
    const int x1 = std::min(clip.x + clip.w, int(std::round(std::min(d.clip.x + d.clip.w, right) * sx)));
    const int y0 = std::max(clip.y, int(std::round(std::max(d.clip.y, top) * sy)));
    const int y1 = std::min(clip.y + clip.h, int(std::round(std::min(d.clip.y + d.clip.h, bottom) * sy)));
    if (x0 >= x1 || y0 >= y1) return;
    const float dx = h.scale / sx, dy = h.scale / sy;
    const float bx = d.blockScale / sx, by = d.blockScale / sy;
    const bool filter = dx != 1.f || dy != 1.f;
    const auto row = [](SDL_Surface* s, int y) {
        return reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(s->pixels) + y * s->pitch);
    };
    // A camera move usually redraws thousands of aligned tiles. A source
    // texel is already one output pixel here, including on a 2x mip page.
    // Avoid the fractional sampling math without changing alpha or sorting.
    if (!filter && !d.totalPixels && (d.terrain || (!d.blocks && !d.alpha && !d.shadow && !d.mixAlpha)))
    {
        for (int y=y0; y<y1; ++y)
        {
            const int v=y-top*h.scale;
            const auto* src=row(h.image.get(),h.source.y+v)+h.source.x;
            const auto* mask=h.occlusion ? row(h.occlusion.get(),v) : nullptr;
            auto* dst=row(target,y);
            for (int x=x0; x<x1; ++x)
            {
                const int u=x-left*h.scale;
                const uint32_t color=src[u];
                const int opacity=color>>24;
                if (!opacity) continue;
                if (d.blocks && x<d.blockWidth && y<d.blockHeight && (mask ? int(mask[u]&255) : opacity)>=128)
                    const_cast<int16_t*>(d.blocks)[x*d.blockHeight+y]=int16_t(d.depth);
                if (!d.depthOnly) dst[x]=opacity==255 ? color : over(color,dst[x],opacity);
            }
        }
        return;
    }
    int total = 0;
    for (int y = y0; y < y1; ++y)
    {
        const float vExact = std::clamp((y + .5f) * dy - top*h.scale - .5f, 0.f, float(h.source.h-1));
        const int v = int(vExact), fy = int((vExact-v)*256 + .5f);
        const auto* src = row(h.image.get(), h.source.y + v) + h.source.x;
        const auto* next = v+1 < h.source.h ? row(h.image.get(), h.source.y+v+1) + h.source.x : src;
        const auto* mask = h.occlusion ? row(h.occlusion.get(), std::min(v + int(fy >= 128), h.source.h-1)) : nullptr;
        auto* dst = row(target, y);
        const int blockY = d.terrain ? y : int((y + .5f) * by) + d.blockY * d.blockScale;
        for (int x = x0; x < x1; ++x)
        {
            const float uExact = std::clamp((x + .5f) * dx - left*h.scale - .5f, 0.f, float(h.source.w-1));
            const int u = int(uExact);
            auto color = filter ? filtered(src, next, u, std::min(u+1, h.source.w-1),
                                           int((uExact-u)*256 + .5f), fy) : src[u];
            int opacity = color >> 24;
            if (!opacity) continue;
            const int blockX = d.terrain ? x : int((x + .5f) * bx) + d.blockX * d.blockScale;
            const auto* block = d.blocks && blockX >= 0 && blockX < d.blockWidth && blockY >= 0 && blockY < d.blockHeight
                ? d.blocks + blockX * d.blockHeight + blockY : nullptr;
            if (d.terrain)
            {
                const int mu = std::min(int(uExact + .5f), h.source.w - 1);
                if (block && (mask ? int(mask[mu] & 255) : opacity) >= 128)
                    *const_cast<int16_t*>(block) = int16_t(d.depth);
                if (d.depthOnly) continue;
            }
            else
            {
                const int depth = block ? *block : 0;
                if (d.alpha >= 100 && depth > d.depth) continue;
                const int fade = !d.blocks || depth >= d.depth ? (d.alpha < 100 ? d.alpha : 0) : ((d.alpha >> 8) & 255);
                if (fade > 0 && fade <= 100) opacity = opacity * (100 - fade) / 100;
                if (d.shadow || d.mixAlpha)
                {
                    uint32_t tint = 0;
                    for (int shift : {0, 8, 16})
                    {
                        int channel = int(color >> shift & 255) * (4 + d.shadow) / 4;
                        channel = (d.mixAlpha * int(d.mixColor >> shift & 255) + (100 - d.mixAlpha) * channel) / 100;
                        tint |= uint32_t(std::clamp(channel, 0, 255)) << shift;
                    }
                    color = tint;
                }
            }
            dst[x] = over(color, dst[x], opacity);
            if (d.totalPixels > 0 && ++total >= int(std::ceil(d.totalPixels * sx * sy))) return;
        }
    }
}
}

std::shared_ptr<SDL_Surface> halfSizeArgb(SDL_Surface* image)
{
    if (!image || image->w % 2 || image->h % 2 || image->format != SDL_PIXELFORMAT_ARGB8888) return {};
    std::shared_ptr<SDL_Surface> out(SDL_CreateSurface(image->w/2, image->h/2, SDL_PIXELFORMAT_ARGB8888), SDL_DestroySurface);
    if (!out) return {};
    for (int y = 0; y < out->h; ++y)
    {
        const auto* src = static_cast<const uint8_t*>(image->pixels) + (2*y)*image->pitch;
        const auto* a = reinterpret_cast<const uint32_t*>(src);
        const auto* b = reinterpret_cast<const uint32_t*>(src + image->pitch);
        auto* dst = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(out->pixels) + y*out->pitch);
        for (int x = 0; x < out->w; ++x)
            dst[x] = filtered(a, b, x*2, x*2+1, 128, 128);
    }
    return out;
}

void executeSprite(const SpriteDraw& draw, SDL_Surface* target, float sx, float sy)
{
    if (target && draw.hd.image)
    {
        executeHd(draw, target, sx, sy);
        return;
    }
    if (!draw.sprite || !draw.sprite->surface || !target)
    {
        return;
    }
    const auto& sprite = *draw.sprite;
    const int width = sprite.surface->w, height = sprite.surface->h;
    const bool indexed = sprite.surface->format == SDL_PIXELFORMAT_INDEX8;
    if (indexed && width <= 1 && height <= 1)
    {
        return;
    }
    const int left = draw.x - sprite.anchorX + (indexed ? 1 : 0), top = draw.y - sprite.anchorY + (indexed ? 1 : 0);
    SDL_Rect clip;
    SDL_GetSurfaceClipRect(target, &clip);
    SDL_Rect requested{ int(std::round(draw.clip.x * sx)), int(std::round(draw.clip.y * sy)),
        int(std::round((draw.clip.x + draw.clip.w) * sx)) - int(std::round(draw.clip.x * sx)),
        int(std::round((draw.clip.y + draw.clip.h) * sy)) - int(std::round(draw.clip.y * sy)) };
    if (!SDL_GetRectIntersection(&clip, &requested, &clip))
    {
        return;
    }
    const int x0 = std::max(0, int(std::floor(clip.x / sx)) - left);
    const int y0 = std::max(0, int(std::floor(clip.y / sy)) - top);
    const int x1 = std::min(width, int(std::ceil((clip.x + clip.w) / sx)) - left);
    const int y1 = std::min(height, int(std::ceil((clip.y + clip.h) / sy)) - top);
    int total = 0;
    for (int iy = y0; iy < y1; ++iy)
    {
        const auto* indices = static_cast<const uint8_t*>(sprite.surface->pixels) + iy * sprite.surface->pitch;
        for (int ix = x0; ix < x1; ++ix)
        {
            if (!sprite.coverage[iy * width + ix])
            {
                continue;
            }
            const int x = left + ix, y = top + iy;
            int depth = 0;
            if (draw.blocks && !draw.terrain)
            {
                const int bx = (x + draw.blockX) * draw.blockScale + draw.blockScale / 2;
                const int by = (y + draw.blockY) * draw.blockScale + draw.blockScale / 2;
                if (bx >= 0 && bx < draw.blockWidth && by >= 0 && by < draw.blockHeight)
                {
                    depth = draw.blocks[bx * draw.blockHeight + by];
                }
            }
            if (!draw.terrain && draw.alpha >= 100 && depth > draw.depth)
            {
                continue;
            }
            const int index = indexed ? indices[ix] * 3 : 0;
            const uint32_t raster = indexed ? 0 : reinterpret_cast<const uint32_t*>(indices)[ix];
            const int opacity = indexed ? 255 : raster >> 24;
            uint8_t r = indexed ? draw.palette[index] * (4 + draw.shadow) : (raster >> 16 & 255) * (4 + draw.shadow) / 4;
            uint8_t g = indexed ? draw.palette[index + 1] * (4 + draw.shadow) : (raster >> 8 & 255) * (4 + draw.shadow) / 4;
            uint8_t b = indexed ? draw.palette[index + 2] * (4 + draw.shadow) : (raster & 255) * (4 + draw.shadow) / 4;
            if (!draw.terrain && draw.mixAlpha)
            {
                r = (draw.mixAlpha * ((draw.mixColor >> 16) & 255) + (100 - draw.mixAlpha) * r) / 100;
                g = (draw.mixAlpha * ((draw.mixColor >> 8) & 255) + (100 - draw.mixAlpha) * g) / 100;
                b = (draw.mixAlpha * (draw.mixColor & 255) + (100 - draw.mixAlpha) * b) / 100;
            }
            const bool occluded = !draw.blocks || depth >= draw.depth;
            const int alpha = draw.terrain ? 0 : occluded ? (draw.alpha < 100 ? draw.alpha : 0) :
                                                            ((draw.alpha >> 8) & 255);
            for (int yy = std::max(clip.y, int(std::round(y * sy))); yy < std::min(clip.y + clip.h, int(std::round((y + 1) * sy))); ++yy)
            {
                auto* row = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(target->pixels) + yy * target->pitch);
                for (int xx = std::max(clip.x, int(std::round(x * sx))); xx < std::min(clip.x + clip.w, int(std::round((x + 1) * sx))); ++xx)
                {
                    uint32_t color = 0xff000000u | (r << 16) | (g << 8) | b;
                    if (alpha > 0 && alpha <= 100)
                    {
                        const uint32_t old = row[xx];
                        color = 0xff000000u | (((alpha * ((old >> 16) & 255) + (100 - alpha) * r) / 100) << 16)
                            | (((alpha * ((old >> 8) & 255) + (100 - alpha) * g) / 100) << 8)
                            | ((alpha * (old & 255) + (100 - alpha) * b) / 100);
                    }
                    if (opacity < 255)
                    {
                        uint32_t blended = 0xff000000u;
                        for (int shift : { 0, 8, 16 })
                        {
                            blended |= (((color >> shift & 255) * opacity + (row[xx] >> shift & 255) * (255 - opacity)) / 255) << shift;
                        }
                        color = blended;
                    }
                    row[xx] = color;
                }
            }
            if (draw.terrain && draw.blocks && x >= 0 && y >= 0)
            {
                for (int dx = 0; dx < draw.blockScale && x * draw.blockScale + dx < draw.blockWidth; ++dx)
                    for (int dy = 0; dy < draw.blockScale && y * draw.blockScale + dy < draw.blockHeight; ++dy)
                        const_cast<int16_t*>(draw.blocks)[(x * draw.blockScale + dx) * draw.blockHeight + y * draw.blockScale + dy] = draw.depth;
            }
            if (draw.totalPixels > 0 && ++total >= draw.totalPixels)
            {
                return;
            }
        }
    }
}
}    //namespace kysppc
