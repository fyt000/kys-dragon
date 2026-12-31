#include "kys_effect_layers.h"
#include "kys_pixels.h"
#include <algorithm>
#include <cmath>

namespace kysppc
{
const SDL_BlendMode RendererBlends::coverage = SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_ONE,
    SDL_BLENDOPERATION_ADD, SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ZERO, SDL_BLENDOPERATION_ADD);
const SDL_BlendMode RendererBlends::subtractShade = SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE,
    SDL_BLENDOPERATION_REV_SUBTRACT, SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_REV_SUBTRACT);
const SDL_BlendMode RendererBlends::maskAlpha
    = SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_SRC_ALPHA, SDL_BLENDOPERATION_ADD,
        SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_SRC_ALPHA, SDL_BLENDOPERATION_ADD);
const SDL_BlendMode RendererBlends::tintShadow = SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ZERO,
    SDL_BLENDOPERATION_ADD, SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_SRC_ALPHA, SDL_BLENDOPERATION_ADD);
const SDL_BlendMode RendererBlends::screen
    = SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE_MINUS_SRC_COLOR, SDL_BLENDOPERATION_ADD,
        SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_ADD);

RendererBlends::RendererBlends(SDL_Renderer* renderer, RenderStats& stats)
{
    TextureHandle source, target;
    source = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, 1, 1);
    if (!source) return;
    const auto supports = [&](SDL_BlendMode mode)
    {
        return SDL_SetTextureBlendMode(source, mode);
    };
    glow = supports(screen);
    tint = supports(coverage);
    if (!supports(subtractShade) || !supports(maskAlpha) || !supports(tintShadow)
        || !supports(SDL_BLENDMODE_BLEND_PREMULTIPLIED))
        return;
    strongest = SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_MAXIMUM,
        SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_MAXIMUM);
    if (!supports(strongest))
    {
        // GLES3 exposes alpha MAX even on some SDL GLES2 backends that
        // reject color MAX. The next pass replaces the color with a tint.
        int major = 0;
        if (stats.driver != "opengles2" || !SDL_GL_GetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, &major) || major < 3)
            return;
        strongest = SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_ADD,
            SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_MAXIMUM);
        if (!supports(strongest)) return;
    }
    // Some drivers accept the enum but silently add coverage. Draw half and quarter
    // coverage at the same pixel, then verify the stronger alpha survived.
    constexpr uint32_t pixel = 0x80ffffff;
    target = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, 1, 1);
    if (!target || !stats.update(source, nullptr, &pixel, 4)) return;
    auto* previous = SDL_GetRenderTarget(renderer);
    SDL_Color color;
    if (!SDL_GetRenderDrawColor(renderer, &color.r, &color.g, &color.b, &color.a)
        || !SDL_SetRenderTarget(renderer, target))
        return;
    SurfaceHandle result;
    if (SDL_SetRenderDrawColor(renderer, 0, 0, 0, 0) && SDL_RenderClear(renderer)
        && SDL_RenderTexture(renderer, source, nullptr, nullptr) && SDL_SetTextureAlphaMod(source, 128)
        && SDL_RenderTexture(renderer, source, nullptr, nullptr))
        result = SDL_RenderReadPixels(renderer, nullptr);
    SDL_SetRenderTarget(renderer, previous);
    SDL_SetRenderDrawColor(renderer, color.r, color.g, color.b, color.a);
    Uint8 r, g, b, a;
    if (result) stats.readbackBytes += 4;
    shadows = result && SDL_ReadSurfacePixel(result, 0, 0, &r, &g, &b, &a) && std::abs(int(a) - 128) <= 2;
}

namespace
{
SDL_Rect bounds(std::span<const SDL_Vertex> mesh)
{
    if (mesh.empty()) return { };
    auto [left, top] = mesh.front().position;
    auto right = left, bottom = top;
    for (const auto& vertex : mesh)
    {
        left = std::min(left, vertex.position.x);
        top = std::min(top, vertex.position.y);
        right = std::max(right, vertex.position.x);
        bottom = std::max(bottom, vertex.position.y);
    }
    const int x = int(std::floor(left)), y = int(std::floor(top));
    return { x, y, int(std::ceil(right)) - x, int(std::ceil(bottom)) - y };
}
}

template <class Paint>
bool EffectLayers::draw(SDL_Renderer* renderer, RenderStats& stats, SDL_Rect area, Blend blend, Paint paint)
{
    int w, h;
    if (!SDL_GetCurrentRenderOutputSize(renderer, &w, &h)) return false;
    const SDL_Rect frame{ 0, 0, w, h };
    if (!SDL_GetRectIntersection(&frame, &area, &area)) return true;
    if (!pixels || !texture || pixels->w != w || pixels->h != h)
    {
        pixels = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_ARGB8888);
        texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
        if (!pixels || !texture) return false;
        SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST);
    }
    {
        RasterTimer timer{ stats.rasterNs };
        SDL_SetSurfaceClipRect(pixels, &area);
        SDL_FillSurfaceRect(pixels, &area, blend == Blend::Alpha ? 0 : 0xff000000);
        paint(pixels.get(), area);
    }
    const SDL_FRect box{ float(area.x), float(area.y), float(area.w), float(area.h) };
    auto submit = [&](SDL_BlendMode mode)
    {
        return stats.update(texture, &area, argbRow(pixels, area.y) + area.x, pixels->pitch)
            && SDL_SetTextureBlendMode(texture, mode) && SDL_RenderTexture(renderer, texture, &box, &box);
    };
    if (blend == Blend::Alpha) return submit(SDL_BLENDMODE_BLEND);
    // Screen = destination * (1 - light) + light. Standard MOD and ADD
    // reproduce it without reading the scene back from the GPU.
    auto invert = [&]
    {
        for (int y = area.y; y < area.y + area.h; ++y)
        {
            auto* row = argbRow(pixels, y);
            for (int x = area.x; x < area.x + area.w; ++x) row[x] ^= 0x00ffffff;
        }
    };
    invert();
    if (!submit(SDL_BLENDMODE_MOD)) return false;
    invert();
    return submit(SDL_BLENDMODE_ADD);
}

bool EffectLayers::lamps(SDL_Renderer* renderer, RenderStats& stats, const NightLights& lights, SDL_Rect view,
    std::span<const SDL_Vertex> geometry)
{
    stats.localFallback = "lamps";
    return draw(renderer, stats, bounds(geometry), Blend::Screen,
        [&](SDL_Surface* image, SDL_Rect)
        {
            lights.paint(image, view);
        });
}

bool EffectLayers::accent(SDL_Renderer* renderer, RenderStats& stats, const SpriteDraw& sprite, bool sparks,
    std::span<const SDL_Vertex> geometry, float sx, float sy)
{
    stats.localFallback = "accent";
    return draw(renderer, stats, bounds(geometry), Blend::Screen,
        [&](SDL_Surface* image, SDL_Rect clip)
        {
            paintAccent(sprite, image, clip, sx, sy, sparks);
        });
}

bool EffectLayers::contacts(SDL_Renderer* renderer, RenderStats& stats, Environment& light,
    const EnvironmentOptions& settings, const Environment::GpuBattleContacts& data, float sx, float sy)
{
    stats.localFallback = "contacts";
    const auto apply = [&](SDL_Rect box, Blend blend)
    {
        const int x = int(std::floor(box.x * sx)), y = int(std::floor(box.y * sy));
        const SDL_Rect area{ x, y, int(std::ceil((box.x + box.w) * sx)) - x, int(std::ceil((box.y + box.h) * sy)) - y };
        return draw(renderer, stats, area, blend,
            [&](SDL_Surface* image, SDL_Rect clip)
            {
                light.paintContacts(image, sx, sy, settings, clip,
                    blend == Blend::Alpha ? Environment::ContactPass::Shadows : Environment::ContactPass::Lights);
            });
    };
    SDL_Rect shadows{ }, lights{ };
    for (const auto& fighter : data.fighters)
    {
        const auto box = fighter.bounds(data.bearing, data.reflections);
        SDL_GetRectUnion(&shadows, &box, &shadows);
    }
    for (const auto& pool : data.pools)
    {
        const SDL_Rect box{ pool.x - pool.radius, pool.y - (pool.radius + 1) / 2, pool.radius * 2, pool.radius + 1 };
        SDL_GetRectUnion(&lights, &box, &lights);
    }
    return apply(shadows, Blend::Alpha) && apply(lights, Blend::Screen);
}
}
