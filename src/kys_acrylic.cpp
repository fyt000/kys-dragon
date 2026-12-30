#include "kys_acrylic.h"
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
constexpr SDL_Color transmission{248, 187, 223, 255};

bool glass(Panel style) { return style == Panel::Window || style == Panel::Caption || style == Panel::Portrait; }

Uint32 rgba(Uint32 rgb, int a) { return rgb | (Uint32(std::clamp(a, 0, 255)) << 24); }

// Rasterize at the displayed tile size. The edge of a 36 x 18 cell is
// |x| + 2|y| = 18. Centre the stroke on the actual picking boundary.
Uint32 mapCursor(int x, int y, int w, int h)
{
    const float u = std::abs((x + .5f) / w - .5f) * ui::mapCursorWidth;
    const float v = std::abs((y + .5f) / h - .5f) * ui::mapCursorWidth;
    const float d = (u + v - 18) / std::sqrt(5.f);
    const float tip = std::max(0.f, 1 - std::min(u, v) / 6);
    // A one-pixel transition around each stroke keeps the fine diagonals
    // smooth at fractional zoom. The dark outline separates gold from sand.
    const float scale = float(w) / ui::mapCursorWidth;
    const float edge = std::abs(d) * scale - std::max(.60f, .34f * scale) - .48f * scale * tip * tip;
    const float gold = std::clamp(.5f - edge, 0.f, 1.f);
    const float ink = std::clamp(.5f - edge + std::max(.75f, .48f * scale), 0.f, 1.f);
    const float light = std::clamp(.5f + d + tip, 0.f, 1.f);
    const int r = 53 + int(gold * 202);
    const int g = 29 + int(gold * (142 + light * 70));
    const int b = 20 + int(gold * (56 + light * 116));
    return rgba((r << 16) | (g << 8) | b, int(ink * 210 + gold * 45));
}

// A narrow sword stroke down a line of affected tiles. At the end of
// each arm the wash tapers into a small pointed nib on the last tile.
Uint32 swordTrace(float along, float across, float coverage)
{
    const float taper = std::clamp(1.f - along, 0.f, 1.f);
    const float d = std::abs(across);
    if (d > 18 * taper) return 0;
    const float brush = std::max(0.f, 1.f - d / 17);
    const float tip = std::max(0.f, 1.f - std::abs(along - .13f) * 2.f);
    const float stroke = 1.2f * taper + 4.f * tip;
    const float a = coverage * std::min(1.f, taper * 4);
    if (d < stroke) return rgba(0xffdf98, int(a * (204 + tip * 50)));
    if (d < stroke + 1.35f) return rgba(0x633124, int(a * 149));
    return rgba(0xf17c42, int(a * (24 + 120 * brush * brush)));
}

// The two axes of a ground diamond project to (-18,9) and (18,9).
// Fade across shared edges to avoid seams when adjacent destinations
// round to different device pixel widths at a fractional display scale.
Uint32 fieldInk(ui::PanelDraw draw, float x, float y)
{
    x -= 18;
    y -= 9;
    const float u = x + 2 * y, v = x - 2 * y;
    const float du = 18 - std::abs(u), dv = 18 - std::abs(v);
    if (du < -2 || dv < -2) return 0;
    const auto mask = draw.edges;
    const bool endU = mask & (u < 0 ? ui::NW : ui::SE);
    const bool endV = mask & (v < 0 ? ui::SW : ui::NE);
    const float edge = std::min(endU ? du : 36.f, endV ? dv : 36.f) / std::sqrt(5.f);
    if (edge < 0) return 0;
    const float coverage = (endU ? 1.f : std::min(1.f, .5f + du * .25f)) *
                           (endV ? 1.f : std::min(1.f, .5f + dv * .25f));
    const bool attack = draw.style == Panel::Effect;
    if (draw.style == Panel::Trace)
    {
        // The only open ends are along the axis of this arm.
        if ((mask & (ui::SW | ui::NE)) == (ui::SW | ui::NE))
            return swordTrace(mask & ui::NW ? -u / 18.f : mask & ui::SE ? u / 18.f : -1, v, coverage);
        return swordTrace(mask & ui::SW ? -v / 18.f : mask & ui::NE ? v / 18.f : -1, u, coverage);
    }
    const float feather = std::max(0.f, 1.f - edge / 6.f);
    if (edge < .45f) return rgba(ui::coal, int(155 * coverage));
    if (edge < 1.15f) return rgba(attack ? 0xffc184 : 0xe1d7b8, int((attack ? 202 : 170) * coverage));
    if (!attack)
    {
        // Quiet step marks retain tile precision without a checkerboard.
        float point = std::abs(x) + 1.55f * std::abs(y);
        if (point < 1.75f) return rgba(ui::ivory, 184);
        if (point < 2.55f) return rgba(ui::coal, 114);
    }
    return attack ? rgba(0xeb8050, int((42 + 94 * feather * feather) * coverage))
                  : rgba(0xc3c4d9, int((32 + 80 * feather * feather) * coverage));
}

Uint32 ink(Panel style, float x, float y)
{
    const float dx = std::min(x, side - x), dy = std::min(y, side - y);
    const float edge = std::min(dx, dy);
    const float t = y / side;

    if (style == Panel::Advance)
        return std::abs(x - side / 2) <= (side - y) * .5f ? rgba(ui::light, 240) : 0;
    if (style == Panel::Aim)
    {
        // A foreshortened brush ring with four small gold points. Leave the
        // centre clear enough for both the footing and the ground texture.
        const float a = 1.f - dx / (side / 2), b = 1.f - dy / (side / 2);
        const float r = std::hypot(a, b);
        const float end = std::min(a, b);
        const float tip = std::abs(std::max(a, b) - .78f) + end * (a > b ? 1.25f : 2.f);
        if (tip < .17f) return 0xffffdfa0;
        if (tip < .21f) return rgba(0x38201a, 218);
        const float weight = (.033f + .023f * a + .012f * t) * std::min(1.f, end * 4);
        if (end > .12f && std::abs(r - .69f) < weight) return rgba(t < .5f ? 0xffc179 : 0xffecb4, 253);
        if (end > .11f && std::abs(r - .69f) < weight + .035f) return rgba(0x321d19, 206);
        if (r > .69f) return 0;
        return rgba(0xf8a34f, int(25 + 116 * r * r));
    }
    if (style == Panel::Hit)
    {
        // Vermilion lozenge over an affected opponent, even with HP hidden.
        const float d = std::abs(x - side / 2) + std::abs(y - side / 2);
        if (d > side / 2) return 0;
        if (d > 23) return 0xff391d1d;
        if (d > 17) return 0xffffd499;
        return 0xffd54e32;
    }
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
        if (edge < 3.f && std::max(dx,dy) < 8) return 0xffffedbe;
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
        const bool key = (u < 8 && v < 8 && (u < 2.8f || v < 2.8f || u > 7.2f || v > 7.2f)) ||
                         (u >= 4 && u < 6 && v >= 4 && v < 6);
        if (key) return rgba(0xe1c08b, 223);
        if (d >= 3.5f && d < 4.1f && std::max(u,v) >= 8)
            return rgba(0xd5b789, portrait ? 155 : 110);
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
    const SDL_Rect area{dst.x - margin, dst.y - margin, dst.w + 2 * margin, dst.h + 2 * margin};
    if (border) scale = std::min(scale, (std::min(area.w, area.h) - 1) / (2.f * border));
    return {area, border * density, scale / density};
}

SDL_FRect asFloat(SDL_Rect r) { return {float(r.x), float(r.y), float(r.w), float(r.h)}; }
} // namespace

Acrylic::Layer& Acrylic::skin(ui::PanelDraw draw, SDL_Rect dst)
{
    const auto style = draw.style;
    auto* variants = style == Panel::Reach ? &reach : style == Panel::Effect ? &effect :
                     style == Panel::Trace ? &trace : nullptr;
    auto& layer = variants ? (*variants)[draw.edges & ui::AllEdges] : skins[static_cast<size_t>(style)];
    const bool cursor = style == Panel::MapCursor;
    if (cursor && layer.pixels && (layer.pixels->w != dst.w || layer.pixels->h != dst.h)) layer = {};
    if (!layer.pixels)
    {
        const int w = cursor ? dst.w : variants ? 36 * density : pixels;
        const int h = cursor ? dst.h : variants ? 18 * density : pixels;
        layer.pixels = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_ARGB8888);
        if (!layer.pixels) return layer;
        for (int y = 0; y < h; ++y)
        {
            auto* row = static_cast<Uint32*>(layer.pixels->pixels) + y * (layer.pixels->pitch / 4);
            for (int x = 0; x < w; ++x)
            {
                const float px = (x + .5f) / density, py = (y + .5f) / density;
                row[x] = cursor ? mapCursor(x, y, w, h) : variants ? fieldInk(draw, px, py) : ink(style, px, py);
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

bool Acrylic::draw(SDL_Renderer* renderer, SDL_Rect frame, SDL_Rect dst, SDL_Rect clip, ui::PanelDraw draw)
{
    const auto style = draw.style;
    if (dst.w <= 0 || dst.h <= 0) return true;
    auto* target = SDL_GetRenderTarget(renderer);
    // The map cursor can draw straight to the window without a UI target.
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
        layer.texture = SDL_CreateTextureFromSurface(renderer, layer.pixels);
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
                if (&level == &blur.back()) SDL_SetSurfaceColorMod(surface, transmission.r, transmission.g, transmission.b);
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
        if (b) SDL_BlitSurface9Grid(image, nullptr, b, b, b, b, slice.scale, SDL_SCALEMODE_LINEAR, target, &slice.area);
        else SDL_BlitSurfaceScaled(image, nullptr, target, &slice.area, SDL_SCALEMODE_LINEAR);
    }
}
} // namespace kysppc
