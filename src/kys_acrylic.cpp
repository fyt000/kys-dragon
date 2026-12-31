#include "kys_acrylic.h"
#include "kys_render_stats.h"
#include <algorithm>
#include <cmath>

namespace kysppc
{
namespace
{
using ui::Panel;
constexpr int density = 4, side = 56, bleed = 4;
constexpr int pixels = side * density;
// Limit spill from bright grass without desaturating the map outside the glass.
constexpr SDL_Color transmission{ 248, 187, 223, 255 };

bool glass(Panel style) { return style == Panel::Window || style == Panel::Caption || style == Panel::Portrait; }

Uint32 rgba(Uint32 rgb, int a) { return rgb | (Uint32(std::clamp(a, 0, 255)) << 24); }

float falloff(float distance, float radius)
{
    const float t = std::max(0.f, 1.f - distance / radius);
    return t * t;
}

// The rim follows the ground plane. The four points sit just beyond it,
// leaving a clear centre even when the fighter covers the back arc.
Uint32 aimInk(float x, float y)
{
    const float a = std::abs(x), b = std::abs(2 * y);
    const float r = std::sqrt(a * a + b * b);
    const float d = std::abs(r - 15.f);
    const float tip = std::abs(std::max(a, b) - 18.f) + std::min(a, b) * (a > b ? 1.15f : 1.65f);
    if (tip < 3.3f) return tip < 1.35f ? 0xfffffae2 : 0xffffce77;
    if (tip < 4.f) return rgba(0x542919, 161);
    const float front = std::clamp(.5f + y / 15.f, 0.f, 1.f);
    const float width = .72f + .48f * front;
    if (d < width) return rgba(0xff0000 | (int(192 + 55 * front) << 8) | int(95 + 104 * front), 250);
    if (d < width + .7f) return rgba(0x512619, 137);
    const float halo = falloff(d, 6.f);
    return rgba(0xffa029, int(144 * halo + (r < 15 ? 14 : 0)));
}

Uint32 diamondInk(Panel style, float x, float y)
{
    const float d = std::abs(x) + std::abs(y);
    if (style == Panel::SkillMark)
    {
        if (d < .31f) return 0xfffff6d5;
        if (d < .63f) return y < 0 ? 0xffffdd95 : 0xffeba04e;
        return rgba(0xffad39, int(132 * falloff(x * x + y * y, 1.f)));
    }
    if (d > 1.f) return 0;
    if (d > .84f) return rgba(0x391d1d, 190);
    if (d > .62f) return y < 0 ? 0xffffedc3 : 0xffffbc65;
    return y < std::abs(x) * .5f - .28f ? 0xffff7954 : 0xffd54e32;
}

// A narrow sword stroke down a line of affected tiles. At the end of
// each arm the wash tapers into a small pointed nib on the last tile.
Uint32 swordTrace(float along, float across, float coverage)
{
    const float taper = std::clamp(1.f - along, 0.f, 1.f);
    const float d = std::abs(across);
    if (d > 18 * taper) return 0;
    const float tip = std::max(0.f, 1.f - std::abs(along - .13f) * 2.f);
    const float stroke = 1.2f * taper + 4.f * tip;
    const float a = coverage * std::min(1.f, taper * 4);
    if (d < stroke) return rgba(0xffefb2, int(a * (221 + tip * 33)));
    if (d < stroke + 1.2f) return rgba(0x713622, int(a * 130));
    return rgba(0xff8f32, int(a * 156 * falloff(d, 18)));
}

// The two axes of a ground diamond project to (-18,9) and (18,9).
// Fade across shared edges to avoid seams when adjacent destinations
// round to different device pixel widths at a fractional display scale.
Uint32 fieldInk(ui::PanelDraw draw, float x, float y)
{
    const float u = x + 2 * y, v = x - 2 * y;
    const float du = 18 - std::abs(u), dv = 18 - std::abs(v);
    if (du < -2 || dv < -2) return 0;
    const auto mask = draw.edges;
    const bool endU = mask & (u < 0 ? ui::NW : ui::SE);
    const bool endV = mask & (v < 0 ? ui::SW : ui::NE);
    const float edge = std::min(endU ? du : 36.f, endV ? dv : 36.f) / std::sqrt(5.f);
    if (edge < 0) return 0;
    const float coverage
        = (endU ? 1.f : std::min(1.f, .5f + du * .25f)) * (endV ? 1.f : std::min(1.f, .5f + dv * .25f));
    const bool attack = draw.style == Panel::Effect;
    if (draw.style == Panel::Trace)
    {
        // The only open ends are along the axis of this arm.
        if ((mask & (ui::SW | ui::NE)) == (ui::SW | ui::NE))
            return swordTrace(mask & ui::NW ? -u / 18.f : mask & ui::SE ? u / 18.f : -1, v, coverage);
        return swordTrace(mask & ui::SW ? -v / 18.f : mask & ui::NE ? v / 18.f : -1, u, coverage);
    }
    if (edge < .38f) return rgba(ui::coal, int(108 * coverage));
    if (edge < 1.18f) return rgba(attack ? 0xffca82 : 0xf6e7c8, int((attack ? 215 : 156) * coverage));
    if (!attack)
    {
        const float point = x * x + 1.5f * y * y;
        if (point < 1.2f) return rgba(ui::ivory, 151);
        if (point < 5.f) return rgba(ui::coal, int(95 * falloff(point - 1.2f, 5.f)));
    }
    const float feather = falloff(edge, 6.f);
    return attack ? rgba(0xff8346, int((42 + 104 * feather) * coverage)) :
                    rgba(0xc3d6ed, int((26 + 66 * feather) * coverage));
}

// Bilinear filtering alone can miss entire strokes when a small marker is
// shrunk. Integrate coverage at the destination size once per cached skin,
// weighting colour by alpha before converting back to SDL's straight alpha.
Uint32 battlePixel(ui::PanelDraw draw, int x, int y, int w, int h)
{
    const bool field = draw.style == Panel::Reach || draw.style == Panel::Effect || draw.style == Panel::Trace;
    if (field)
    {
        // Bound the whole pixel in the same projected coordinates as fieldInk.
        // Empty corners need no samples. Inside the rim, only the centre dot
        // and the sword stroke need more than a single sample of the wash.
        const float px = (x + .5f) * 36 / w - 18, py = (y + .5f) * 18 / h - 9;
        const float distance = std::abs(px) + 2 * std::abs(py);
        const float halfPixel = 18.f / w + 18.f / h;
        if (distance - halfPixel >= 20) return 0;
        if (draw.style != Panel::Trace && distance + halfPixel < 15
            && (draw.style == Panel::Effect || distance - halfPixel > 5))
            return fieldInk(draw, px, py);
    }
    constexpr int samples = 4;
    int a = 0, r = 0, g = 0, b = 0;
    for (int j = 0; j < samples; ++j)
    {
        const float v = (y + (j + .5f) / samples) * 2 / h - 1;
        for (int i = 0; i < samples; ++i)
        {
            const float u = (x + (i + .5f) / samples) * 2 / w - 1;
            const Uint32 color = field   ? fieldInk(draw, u * 18, v * 9) :
                draw.style == Panel::Aim ? aimInk(u * 22, v * 11) :
                                           diamondInk(draw.style, u, v);
            const int alpha = color >> 24;
            a += alpha;
            r += alpha * ((color >> 16) & 255);
            g += alpha * ((color >> 8) & 255);
            b += alpha * (color & 255);
        }
    }
    if (!a) return 0;
    constexpr int count = samples * samples;
    return rgba(((r / a) << 16) | ((g / a) << 8) | (b / a), (a + count / 2) / count);
}

Uint32 ink(Panel style, float x, float y)
{
    const float dx = std::min(x, side - x), dy = std::min(y, side - y);
    const float edge = std::min(dx, dy);
    const float t = y / side;

    if (style == Panel::Advance) return std::abs(x - side / 2) <= (side - y) * .5f ? rgba(ui::light, 240) : 0;
    if (style == Panel::Focus)
    {
        // A brush of amber, with a hairline that tapers into the margins.
        const float weight = std::sin(x * 3.14159265f / side);
        if (dy < 1.35f) return rgba(0xffd394, int(172 * weight));
        return rgba(0xe6a25b, int(80 * weight * (1.f - .45f * t)));
    }
    if (style == Panel::Cursor)
    {
        if (edge < .8f) return 0xff342225;
        if (edge < 2.f) return 0xffffda90;
        if (edge < 3.f && std::max(dx, dy) < 8) return 0xffffedbe;
        return 0;
    }
    if (edge < bleed)
    {
        const float d = std::hypot(std::max(0.f, bleed - dx), std::max(0.f, bleed - dy));
        return rgba(0x0e090b, int(104 * std::max(0.f, 1.f - d / bleed)));
    }
    const float u = dx - bleed, v = dy - bleed;
    const float d = std::min(u, v);
    const bool caption = style == Panel::Caption;
    const bool portrait = style == Panel::Portrait;
    if (d < .5f) return 0xff211a18;
    if (d < 1.25f) return rgba(0xedce97, int((caption ? 135 : 200) - t * 47));
    if (d < 2.f) return 0xee241c1c;

    if (!caption)
    {
        // Inlaid, interlocking corners echo the square fret on the DOS frames.
        const bool key = (u < 8 && v < 8 && (u < 2.8f || v < 2.8f || u > 7.2f || v > 7.2f))
            || (u >= 4 && u < 6 && v >= 4 && v < 6);
        if (key) return rgba(0xe1c08b, 223);
        if (d >= 3.5f && d < 4.1f && std::max(u, v) >= 8) return rgba(0xd5b789, portrait ? 155 : 110);
    }
    if (portrait)
    {
        // Smoked glass with a warm light behind the hair. The portrait
        // itself is drawn unmodified over this translucent inset.
        const float u = (x - 25.f) / 17.f, v = (y - 23.f) / 18.f;
        const float halo = std::exp(-1.15f * (u * u + v * v));
        const int red = 36 + int(102 * halo), green = 29 + int(70 * halo), blue = 36 + int(49 * halo);
        return rgba((red << 16) | (green << 8) | blue, 224);
    }
    // The cool charcoal base offsets the strong yellow-green of sunlit maps.
    const int l = int(13 * (1.f - t));
    return rgba(0x15131c + l * 0x010101, int((caption ? 207 : 186) + 26 * t));
}

struct Slice
{
    SDL_Rect area;
    int border;
    float scale;
};

Slice layout(SDL_Rect dst, float scale, Panel style)
{
    const bool framed = glass(style);
    const int margin = framed ? std::lround(bleed * scale) : 0;
    const int border = framed ? (style == Panel::Caption ? 7 : 14) : style == Panel::Cursor ? 8 : 0;
    const SDL_Rect area{ dst.x - margin, dst.y - margin, dst.w + 2 * margin, dst.h + 2 * margin };
    if (border) scale = std::min(scale, (std::min(area.w, area.h) - 1) / (2.f * border));
    return { area, border * density, scale / density };
}

SDL_FRect asFloat(SDL_Rect r) { return { float(r.x), float(r.y), float(r.w), float(r.h) }; }
}    // namespace

Acrylic::Layer& Acrylic::skin(ui::PanelDraw draw, SDL_Rect dst)
{
    const auto style = draw.style;
    const auto edges = draw.edges & ui::AllEdges;
    BattleSkin* battle = nullptr;
    switch (style)
    {
    case Panel::Reach: battle = &reach[edges]; break;
    case Panel::Effect: battle = &effect[edges]; break;
    case Panel::Trace: battle = &trace[edges]; break;
    case Panel::Aim: battle = &aim; break;
    case Panel::Hit: battle = &hit; break;
    case Panel::SkillMark: battle = &skillMark; break;
    default: break;
    }
    const int w = battle ? dst.w : pixels, h = battle ? dst.h : pixels;
    // Rounded dimensions differ by at most one pixel along either axis.
    auto& layer = battle ? (*battle)[(w & 1) + 2 * (h & 1)] : skins[static_cast<size_t>(style)];
    if (!layer.pixels || layer.pixels->w != w || layer.pixels->h != h)
    {
        layer.texture.reset();
        layer.pixels = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_ARGB8888);
        if (!layer.pixels) return layer;
        for (int y = 0; y < h; ++y)
        {
            auto* row = static_cast<Uint32*>(layer.pixels->pixels) + y * (layer.pixels->pitch / 4);
            for (int x = 0; x < w; ++x)
            {
                row[x] = battle ? battlePixel(draw, x, y, w, h) : ink(style, (x + .5f) / density, (y + .5f) / density);
            }
        }
        SDL_SetSurfaceBlendMode(layer.pixels, SDL_BLENDMODE_BLEND);
    }
    return layer;
}

// Reduce the scene *before* drawing the first window, as in Reimagined.
// Start at logical resolution so even 4K uses under 2 MiB of blur targets.
// A panel-free frame performs no target switches or backdrop work.
bool Acrylic::sample(SDL_Renderer* renderer, SDL_Rect frame)
{
    auto* previous = SDL_GetRenderTarget(renderer);
    auto* source = previous;
    int divisor = 1;
    bool ok = source != nullptr;
    for (auto& level : blur)
    {
        if (!ok) break;
        const int w = std::max(1, frame.w / divisor), h = std::max(1, frame.h / divisor);
        auto& tex = level.texture;
        if (!tex || tex->w != w || tex->h != h)
        {
            tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, w, h);
            if (tex)
            {
                SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_LINEAR);
                SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_NONE);
                if (&level == &blur.back()) SDL_SetTextureColorMod(tex, transmission.r, transmission.g, transmission.b);
            }
        }
        ok = tex && SDL_SetRenderTarget(renderer, tex) && SDL_RenderTexture(renderer, source, nullptr, nullptr);
        source = tex;
        divisor *= 2;
    }
    sampled = true;
    if (!ok) blur.back().texture.reset();
    return SDL_SetRenderTarget(renderer, previous);
}

bool Acrylic::draw(
    SDL_Renderer* renderer, SDL_Rect frame, SDL_Rect dst, SDL_Rect clip, ui::PanelDraw draw, RenderStats& stats)
{
    const auto style = draw.style;
    if (dst.w <= 0 || dst.h <= 0) return true;
    auto* target = SDL_GetRenderTarget(renderer);
    const float scale = target ? float(target->h) / frame.h : 1.f;
    if (glass(style))
    {
        if (!sampled && !sample(renderer, frame)) return false;
        SDL_Rect region;
        if (auto* image = blur.back().texture.get(); image && SDL_GetRectIntersection(&dst, &clip, &region))
        {
            // Clip the upsample, keeping exactly the same texel origin for adjacent panels.
            const bool clipped = SDL_RenderClipEnabled(renderer);
            if (!SDL_SetRenderClipRect(renderer, &region)) return false;
            const bool drawn = SDL_RenderTexture(renderer, image, nullptr, nullptr);
            if (!SDL_SetRenderClipRect(renderer, clipped ? &clip : nullptr) || !drawn) return false;
        }
    }
    auto& layer = skin(draw, dst);
    if (!layer.texture && layer.pixels)
    {
        layer.texture = stats.textureFrom(renderer, layer.pixels);
        if (layer.texture) SDL_SetTextureScaleMode(layer.texture, SDL_SCALEMODE_LINEAR);
    }
    if (!layer.texture) return false;
    const auto slice = layout(dst, scale, style);
    const auto r = asFloat(slice.area);
    const float b = float(slice.border);
    if (!b) return SDL_RenderTexture(renderer, layer.texture, nullptr, &r);
    return SDL_RenderTexture9Grid(renderer, layer.texture, nullptr, b, b, b, b, slice.scale, &r);
}

void Acrylic::sample(SDL_Surface* target, SDL_Rect frame)
{
    auto* source = target;
    SDL_BlendMode previous;
    SDL_GetSurfaceBlendMode(target, &previous);
    SDL_SetSurfaceBlendMode(target, SDL_BLENDMODE_NONE);
    int divisor = 1;
    sampled = true;
    for (auto& level : blur)
    {
        const int w = std::max(1, frame.w / divisor), h = std::max(1, frame.h / divisor);
        auto& surface = level.pixels;
        if (!surface || surface->w != w || surface->h != h)
        {
            surface = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_ARGB8888);
            if (surface)
            {
                SDL_SetSurfaceBlendMode(surface, SDL_BLENDMODE_NONE);
                if (&level == &blur.back())
                    SDL_SetSurfaceColorMod(surface, transmission.r, transmission.g, transmission.b);
            }
        }
        if (!surface || !SDL_BlitSurfaceScaled(source, nullptr, surface, nullptr, SDL_SCALEMODE_LINEAR))
        {
            blur.back().pixels.reset();
            break;
        }
        source = surface;
        divisor *= 2;
    }
    SDL_SetSurfaceBlendMode(target, previous);
}

void Acrylic::draw(SDL_Surface* target, SDL_Rect frame, SDL_Rect dst, SDL_Rect clip, ui::PanelDraw draw)
{
    const auto style = draw.style;
    if (dst.w <= 0 || dst.h <= 0) return;
    if (glass(style))
    {
        if (!sampled) sample(target, frame);
        SDL_Rect region;
        if (auto* image = blur.back().pixels.get(); image && SDL_GetRectIntersection(&dst, &clip, &region))
        {
            SDL_SetSurfaceClipRect(target, &region);
            SDL_BlitSurfaceScaled(image, nullptr, target, nullptr, SDL_SCALEMODE_LINEAR);
            SDL_SetSurfaceClipRect(target, &clip);
        }
    }
    if (auto* image = skin(draw, dst).pixels.get())
    {
        const auto slice = layout(dst, float(target->h) / frame.h, style);
        const int b = slice.border;
        if (b)
            SDL_BlitSurface9Grid(image, nullptr, b, b, b, b, slice.scale, SDL_SCALEMODE_LINEAR, target, &slice.area);
        else
            SDL_BlitSurfaceScaled(image, nullptr, target, &slice.area, SDL_SCALEMODE_LINEAR);
    }
}
}    // namespace kysppc
