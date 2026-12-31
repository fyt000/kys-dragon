#include "kys_sprite_batch.h"
#include "kys_pixels.h"
#include <algorithm>

namespace kysppc
{
void SpriteBatch::begin(SDL_Renderer* driver, RenderStats& counters)
{
    if (!renderer)
    {
        renderer = driver;
        const auto properties = SDL_GetRendererProperties(renderer);
        maxSide = int(SDL_GetNumberProperty(properties, SDL_PROP_RENDERER_MAX_TEXTURE_SIZE_NUMBER, 2048));
        if (maxSide <= 0) maxSide = 2048;
    }
    stats = &counters;
    ++frame;
    current = nullptr;
    vertices.clear();
    indices.clear();
}

bool SpriteBatch::resident(const SpriteImage& image) const
{ return image.texture || (image.generation && pages[image.page].generation == image.generation); }

bool SpriteBatch::Page::fits(int w, int h, int side) const { return y + (x + w <= side ? 0 : rowHeight) + h <= side; }

SDL_Rect SpriteBatch::Page::reserve(int w, int h, int side)
{
    if (x + w > side)
    {
        y += rowHeight;
        x = rowHeight = 0;
    }
    const SDL_Rect cell{ x, y, w, h };
    x += w;
    rowHeight = std::max(rowHeight, h);
    return cell;
}

bool SpriteBatch::pack(SpriteImage& image, SDL_Surface* pixels, SDL_ScaleMode filter)
{
    if (!stats->hardware() || pixels->format != SDL_PIXELFORMAT_ARGB8888) return false;
    const bool linear = filter == SDL_SCALEMODE_LINEAR;
#if defined(__EMSCRIPTEN__) || defined(__ANDROID__)
    const int side = std::min(1024, maxSide);
#else
    const int side = std::min(linear ? 2048 : 1024, maxSide);
#endif
    const int border = linear ? 1 : 0;
    const int w = pixels->w + border * 2, h = pixels->h + border * 2;
    if (w > side / 2 || h > side / 2) return false;
    const int start = linear ? pagesPerFilter : 0;
    int slot = -1;
    for (int i = start; i < start + pagesPerFilter; ++i)
    {
        auto& page = pages[i];
        if (page.fits(w, h, side))
        {
            slot = i;
            break;
        }
        if (page.lastFrame != frame && (slot < 0 || page.lastFrame < pages[slot].lastFrame)) slot = i;
    }
    if (slot < 0) return false;
    auto& page = pages[slot];
    if (!page.texture)
    {
        page.texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, side, side);
        const auto blend = linear ? SDL_BLENDMODE_BLEND_PREMULTIPLIED : SDL_BLENDMODE_BLEND;
        if (!page.texture || !SDL_SetTextureBlendMode(page.texture, blend)
            || !SDL_SetTextureScaleMode(page.texture, filter))
        {
            page.texture.reset();
            return false;
        }
        ++page.generation;
    }
    if (!page.fits(w, h, side))
    {
        page.x = page.y = page.rowHeight = 0;
        ++page.generation;
    }
    const auto area = page.reserve(w, h, side);
    if (linear)
    {
        // Filter color times coverage. Transparent texels can otherwise
        // draw black seams at fractional scales, notably 4x art at 3x.
        padded.resize(size_t(w) * h);
        {
            RasterTimer timer{ stats->rasterNs };
            if (!SDL_PremultiplyAlpha(pixels->w, pixels->h, pixels->format, pixels->pixels, pixels->pitch,
                    pixels->format, padded.data() + w + 1, w * 4, false))
                return false;
            // Extend edges so a fractional sample never taps an adjacent cell.
            for (int y = 1; y < h - 1; ++y)
            {
                auto* dest = padded.data() + size_t(w) * y;
                dest[0] = dest[1];
                dest[w - 1] = dest[w - 2];
            }
            std::copy_n(padded.data() + w, w, padded.data());
            std::copy_n(padded.data() + size_t(w) * (h - 2), w, padded.data() + size_t(w) * (h - 1));
        }
        if (!stats->update(page.texture, &area, padded.data(), w * 4)) return false;
    }
    else if (!stats->update(page.texture, &area, pixels->pixels, pixels->pitch))
        return false;
    image.page = unsigned(slot);
    image.generation = page.generation;
    image.origin = { area.x + border, area.y + border };
    return true;
}

bool SpriteBatch::upload(SpriteImage& image, SDL_Surface* pixels, SDL_ScaleMode filter)
{
    if (pack(image, pixels, filter)) return true;
    TextureHandle texture;
    texture = stats->textureFrom(renderer, pixels);
    if (!texture || !SDL_SetTextureScaleMode(texture, filter)) return false;
    image.texture = std::move(texture);
    return true;
}

bool SpriteBatch::draw(const SpriteImage& image, SDL_Rect src, SDL_FRect dst, SDL_Color c)
{
    ++stats->quads;
    if (image.texture)
    {
        if (!flush()) return false;
        ++stats->batches;
        const SDL_FRect source{ float(src.x), float(src.y), float(src.w), float(src.h) };
        return SDL_SetTextureBlendMode(image.texture, SDL_BLENDMODE_BLEND)
            && SDL_SetTextureColorMod(image.texture, c.r, c.g, c.b) && SDL_SetTextureAlphaMod(image.texture, c.a)
            && SDL_RenderTexture(renderer, image.texture, &source, &dst);
    }
    auto& page = pages[image.page];
    page.lastFrame = frame;
    if (current != page.texture && !flush()) return false;
    current = page.texture;
    const float u = float(src.x + image.origin.x) / current->w, v = float(src.y + image.origin.y) / current->h;
    const float r = u + float(src.w) / current->w, b = v + float(src.h) / current->h;
    const float alpha = c.a / 255.f;
    const float rgb = (image.page >= pagesPerFilter ? alpha : 1.f) / 255.f;
    const SDL_FColor color{ c.r * rgb, c.g * rgb, c.b * rgb, alpha };
    const int first = int(vertices.size());
    vertices.push_back({ { dst.x, dst.y }, color, { u, v } });
    vertices.push_back({ { dst.x + dst.w, dst.y }, color, { r, v } });
    vertices.push_back({ { dst.x + dst.w, dst.y + dst.h }, color, { r, b } });
    vertices.push_back({ { dst.x, dst.y + dst.h }, color, { u, b } });
    indices.insert(indices.end(), { first, first + 1, first + 2, first, first + 2, first + 3 });
    return true;
}

bool SpriteBatch::flush()
{
    if (!current) return true;
    ++stats->batches;
    const bool ok = SDL_RenderGeometry(
        renderer, current, vertices.data(), int(vertices.size()), indices.data(), int(indices.size()));
    current = nullptr;
    vertices.clear();
    indices.clear();
    return ok;
}
}
