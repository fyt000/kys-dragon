// Offline Dragon EFT renderer. RLE runs supply moving control points, velocity
// cues and palette families. All painted marks come from the local brush atlases.
#include "kys_content_io.h"
#include "kys_sprite.h"
#include <SDL3_image/SDL_image.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <numbers>
#include <stdexcept>

namespace
{
using namespace kysppc;
namespace fs = std::filesystem;
constexpr int Scale = 4, Padding = 8;
constexpr float pi = std::numbers::pi_v<float>;

float unit(float f) { return std::clamp(f, 0.f, 1.f); }

struct Color
{
    float r{ }, g{ }, b{ }, a{ };

    Color operator*(float v) const { return { r * v, g * v, b * v, a * v }; }

    Color operator+(Color p) const { return { r + p.r, g + p.g, b + p.b, a + p.a }; }

    void paint(Color src) { *this = src + *this * (1 - unit(src.a)); }
};

struct Raster
{
    int w, h;
    std::vector<Color> px;

    Raster(int w, int h) : w(w), h(h), px(size_t(w) * h) { }

    Color& at(int x, int y) { return px[y * w + x]; }

    Color get(int x, int y) const
    { return unsigned(x) < unsigned(w) && unsigned(y) < unsigned(h) ? px[y * w + x] : Color{ }; }

    Color sample(float u, float v) const
    {
        u = u * w - .5f;
        v = v * h - .5f;
        int x = int(std::floor(u)), y = int(std::floor(v));
        u -= x;
        v -= y;
        return (get(x, y) * (1 - u) + get(x + 1, y) * u) * (1 - v)
            + (get(x, y + 1) * (1 - u) + get(x + 1, y + 1) * u) * v;
    }

    void save(const fs::path& file) const
    {
        SurfaceHandle out;
        out = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_RGBA32);
        if (!out) throw std::runtime_error(SDL_GetError());
        auto byte = [](float v)
        {
            return uint8_t(unit(v) * 255 + .5f);
        };
        for (int y = 0; y < h; ++y)
        {
            auto* dst = static_cast<uint8_t*>(out->pixels) + y * out->pitch;
            for (int x = 0; x < w; ++x)
            {
                auto p = get(x, y);
                const float fade = unit(std::min({ x, w - 1 - x, y, h - 1 - y }) / 7.f);
                const auto a = byte(p.a * fade);
                const float un = a ? 1.f / p.a : 0.f;
                dst[x * 4] = byte(p.r * un);
                dst[x * 4 + 1] = byte(p.g * un);
                dst[x * 4 + 2] = byte(p.b * un);
                dst[x * 4 + 3] = a;
            }
        }
        if (!IMG_SavePNG(out, file.string().c_str())) throw std::runtime_error(SDL_GetError());
    }
};

enum Brush
{
    IceArc,
    GoldArc,
    IceHit,
    GoldHit,
    Shards,
    Lightning,
    Wave,
    Splinters,
    Flame,
    FireRing,
    Blast,
    Spikes,
    Heart,
    Skull,
    Taiji,
    Portal,
    RedHit,
    RedArc,
    Splash,
    Drop,
    GoldLine,
    BlueLine,
    IceKnife,
    Comet,
    Smoke,
    Wind,
    Star,
    Pearl,
    FireBlade,
    Cinders,
    Burst,
    Violet,
    Ignition,
    Bloom,
    Billow,
    Ash,
    DragonFlame,
    Crown,
    Vortex,
    AmberWave,
    WhiteSlash,
    ShallowCut,
    Spiral,
    FrostPearl,
    Ruby,
    Jade,
    SunPearl,
    Electrons
};

struct Brushes
{
    std::vector<std::vector<Raster>> images;

    void load(const fs::path& path)
    {
        SurfaceHandle raw, image;
        raw = IMG_Load(path.string().c_str());
        if (!raw || raw->w != raw->h || raw->w < 512 || raw->w > 4096)
            throw std::runtime_error("Expected a square 4x4 brush sheet at " + path.string());
        image = SDL_ConvertSurface(raw, SDL_PIXELFORMAT_RGBA32);
        if (!image) throw std::runtime_error(SDL_GetError());
        for (int id = 0; id < 16; ++id)
        {
            const int x0 = image->w * (id % 4) / 4, x1 = image->w * (id % 4 + 1) / 4;
            const int y0 = image->h * (id / 4) / 4, y1 = image->h * (id / 4 + 1) / 4;
            auto rgba = [&](int x, int y)
            {
                return static_cast<const uint8_t*>(image->pixels) + image->pitch * y + 4 * x;
            };
            int l = x1, t = y1, r = x0, b = y0;
            for (int y = y0; y < y1; ++y)
                for (int x = x0; x < x1; ++x)
                    if (rgba(x, y)[3] > 70)
                    {
                        l = std::min(x, l);
                        t = std::min(y, t);
                        r = std::max(x, r);
                        b = std::max(y, b);
                    }
            if (l >= r || t >= b || (l == x0 && r == x1 - 1 && t == y0 && b == y1 - 1))
                throw std::runtime_error("Empty cell or missing transparency on effect atlas");
            l = std::max(x0, l - 9);
            t = std::max(y0, t - 9);
            r = std::min(x1 - 1, r + 9);
            b = std::min(y1 - 1, b + 9);
            auto& levels = images.emplace_back();
            Raster art(r - l + 1, b - t + 1);
            for (int y = t; y <= b; ++y)
                for (int x = l; x <= r; ++x)
                {
                    auto p = rgba(x, y);
                    float a = unit((p[3] - 4.f) / 251.f) * unit(std::min({ x - l, r - x, y - t, b - y }) / 5.f);
                    art.at(x - l, y - t) = { a * p[0] / 255, a * p[1] / 255, a * p[2] / 255, a };
                }
            levels.push_back(std::move(art));
            while (std::min(levels.back().w, levels.back().h) > 6)
            {
                auto& src = levels.back();
                Raster mip((src.w + 1) / 2, (src.h + 1) / 2);
                for (int y = 0; y < mip.h; ++y)
                    for (int x = 0; x < mip.w; ++x)
                        mip.at(x, y) = (src.get(2 * x, 2 * y) + src.get(2 * x + 1, 2 * y) + src.get(2 * x, 2 * y + 1)
                                           + src.get(2 * x + 1, 2 * y + 1))
                            * .25f;
                levels.push_back(std::move(mip));
            }
        }
    }
};

// Segment the run coordinates into motifs. In the composite clips a red
// impact can cross a blue projectile, a white flash or an ink taiji disc.
struct Dot
{
    int x, y, r, g, b;
};

struct Mark
{
    int l = 10000, t = 10000, r = -1, b = -1;
    bool ink{ };
    std::vector<Dot> dots;

    void push(Dot d)
    {
        l = std::min(d.x, l);
        t = std::min(d.y, t);
        r = std::max(d.x, r);
        b = std::max(d.y, b);
        dots.push_back(d);
    }

    int width() const { return r - l + 1; }

    int height() const { return b - t + 1; }

    float x() const { return (l + r + 1) * .5f; }

    float y() const { return (t + b + 1) * .5f; }
};

bool redInk(int clip, const Dot& d)
{
    if (clip == 13 || clip == 14 || clip == 11 || clip == 12 || clip == 34 || clip == 35) return true;
    if (clip < 15 || clip == 22 || clip == 26 || clip == 31 || clip == 32 || clip == 39 || clip == 46 || clip == 52)
        return false;
    return d.r > 65 && d.r > d.g + 55 && d.r > d.b + 40 && d.b + 9 >= d.g;
}

std::vector<Mark> segments(const CachedSprite& sprite, int clip)
{
    auto* s = sprite.surface.get();
    const int w = s->w, h = s->h;
    auto palette = SDL_GetSurfacePalette(s);
    auto dot = [&](int i)
    {
        const auto color = palette->colors[static_cast<const uint8_t*>(s->pixels)[s->pitch * (i / w) + i % w]];
        return Dot{ i % w, i / w, color.r, color.g, color.b };
    };
    auto pending = sprite.coverage;
    std::vector<Mark> marks;
    std::vector<int> stack;
    for (int i = 0; i < w * h; ++i)
    {
        if (!pending[i]) continue;
        auto& m = marks.emplace_back();
        m.ink = redInk(clip, dot(i));
        stack.push_back(i);
        pending[i] = 0;
        while (!stack.empty())
        {
            int n = stack.back();
            stack.pop_back();
            auto d = dot(n);
            m.push(d);
            for (int y = std::max(0, d.y - 1); y <= std::min(h - 1, d.y + 1); ++y)
                for (int x = std::max(0, d.x - 1); x <= std::min(w - 1, d.x + 1); ++x)
                {
                    int j = y * w + x;
                    if (!pending[j] || m.ink != redInk(clip, dot(j))) continue;
                    pending[j] = 0;
                    stack.push_back(j);
                }
        }
    }
    // Draw the two hues independently even when the original marks touch.
    std::ranges::stable_sort(marks, { }, &Mark::ink);
    return marks;
}

struct Painter
{
    Raster canvas;
    const Brushes& brushes;
    int clip, frame;

    Painter(int w, int h, const Brushes& bank, int clip, int frame) :
        canvas((w + Padding * 2) * Scale, (h + Padding * 2) * Scale), brushes(bank), clip(clip), frame(frame)
    {
    }

    void print(Brush id, float x, float y, float w, float h, float opacity = 1, float angle = 0)
    {
        if (opacity <= 0 || !w || !h) return;
        const auto& levels = brushes.images.at(id);
        size_t level = 0;
        w *= Scale;
        h *= Scale;
        while (level + 1 < levels.size() && levels[level + 1].w >= std::abs(w) && levels[level + 1].h >= std::abs(h))
            ++level;
        const auto& brush = levels[level];
        float c = std::cos(angle), s = std::sin(angle);
        float cx = (x + Padding) * Scale, cy = (y + Padding) * Scale;
        float rx = .5f * (std::abs(w * c) + std::abs(h * s)), ry = .5f * (std::abs(w * s) + std::abs(h * c));
        for (int v = std::max(0, int(cy - ry)); v < std::min(canvas.h, int(cy + ry) + 1); ++v)
            for (int u = std::max(0, int(cx - rx)); u < std::min(canvas.w, int(cx + rx) + 1); ++u)
            {
                const float dx = u + .5f - cx, dy = v + .5f - cy;
                float a = .5f + (dx * c + dy * s) / w, b = .5f + (dy * c - dx * s) / h;
                if (a < 0 || b < 0 || a > 1 || b > 1) continue;
                canvas.at(u, v).paint(brush.sample(a, b) * unit(opacity));
            }
    }

    // Splat a continuous pressure field along the source motion. Reconstruct
    // narrow filaments and disconnected sparks at 4x, with brush-width
    // control independent of the original one-pixel stair steps.
    void stroke(const Mark& m, float strength)
    {
        if (strength <= 0) return;
        const int w = (m.width() + 4) * Scale, h = (m.height() + 4) * Scale;
        Raster field(w, h);
        for (const auto& dot : m.dots)
        {
            float r = dot.r / 252.f, g = dot.g / 252.f, b = dot.b / 252.f;
            if (clip == 13)
            {
                r += .025f;
                g += .048f;
                b += .1f;
            }
            else if (m.ink)
            {
                r = r * .91f + .055f;
                g *= .78f;
                b *= .83f;
            }
            else if (b > g + .05f && b > r + .1f)
            {
                g = unit(g * 1.03f + .035f);
                b = unit(b + .12f);
            }
            const int x = (dot.x - m.l + 2) * Scale + 2, y = (dot.y - m.t + 2) * Scale + 2;
            for (int j = -6; j < 6; ++j)
                for (int i = -6; i < 6; ++i)
                {
                    float d = (i + .5f) * (i + .5f) + (j + .5f) * (j + .5f);
                    float q = unit(1 - d / 34.f);
                    field.at(x + i, y + j) = field.get(x + i, y + j) + Color{ r, g, b, 1 } * (q * q * q * q);
                }
        }
        for (int j = 0; j < h; ++j)
            for (int i = 0; i < w; ++i)
            {
                auto v = field.get(i, j);
                if (v.a < .006f) continue;
                // Dense source fields are spatial controls for the new motif,
                // not a second opaque silhouette behind it.
                const float fade = m.ink || m.dots.size() < 10 ?
                    1.f :
                    std::max(.08f, 1.f - unit(float(m.dots.size() - 8) / 56.f) * unit(v.a * 1.65f));
                float alpha = unit(v.a * (m.ink ? .95f : 1.14f)) * strength * fade;
                const float ridge = unit((v.a - field.get(i - 1, j - 1).a) * 1.45f);
                const float rim = ridge * (m.ink ? .22f : .36f);
                v = v * (1 / v.a);
                Color color{ unit(v.r + rim), unit(v.g + rim * (m.ink ? .54f : 1.f)),
                    unit(v.b + rim * (m.ink ? .5f : .91f)), 1 };
                canvas.at((m.l + Padding - 2) * Scale + i, (m.t + Padding - 2) * Scale + j).paint(color * alpha);
            }
    }

    void glow(float x, float y, float radius, Color tint)
    {
        const float strength = tint.a;
        tint.a = 1;
        const int cx = int((x + Padding) * Scale), cy = int((y + Padding) * Scale);
        const int r = std::max(2, int(radius * Scale));
        for (int j = std::max(0, cy - r); j < std::min(canvas.h, cy + r); ++j)
            for (int i = std::max(0, cx - r); i < std::min(canvas.w, cx + r); ++i)
            {
                float a = unit(1.f - ((i + .5f - cx) * (i + .5f - cx) + (j + .5f - cy) * (j + .5f - cy)) / (r * r));
                canvas.at(i, j).paint(tint * (strength * a * a * a));
            }
    }

    // A continuous center line follows the two distinct sweeps in EFT 24.
    // Keep the second cut above the diminishing points of the first one.
    void cut(bool vertical, float w, float h, float pressure)
    {
        for (int i = 0; i <= 148; ++i)
        {
            float t = i / 148.f, u = 1 - t;
            float x = vertical ? w * (.83f * u * u * u + 3 * 1.18f * u * u * t + 3 * .96f * u * t * t) : w * t;
            float y = vertical ? h * (3 * .44f * u * u * t + 3 * .99f * u * t * t + t * t * t) :
                                 h * (3 * .72f * u * u * t + 3 * 1.21f * u * t * t + .79f * t * t * t);
            float envelope = unit(5 * t) * unit(5 * u);
            float width = pressure * (.23f + envelope * (.75f + 1.42f * t * u));
            const bool blue = vertical && !frame;
            glow(x, y, 2.6f * width, blue ? Color{ .17f, .67f, 1.f, .062f } : Color{ 1.f, .55f, .09f, .05f });
            glow(x, y, width, blue ? Color{ .88f, .98f, 1.f, .67f } : Color{ 1.f, .92f, .58f, .62f });
        }
    }

    // The connected components of some effects merge, split, and reconnect
    // over time. Render the main motif once and let the separated fragments
    // retain their individual original trajectories.
    void render(const std::vector<Mark>& marks)
    {
        const float w = float(canvas.w / Scale - 2 * Padding), h = float(canvas.h / Scale - 2 * Padding);
        const float x = w * .5f, y = h * .5f;
        int small = 0;
        if (clip == 24)
        {
            if (frame < 2)
            {
                print(frame ? GoldArc : WhiteSlash, x + .4f, y, w + 4, h + 4, frame ? .78f : .95f);
                cut(true, w, h, frame ? .48f : .99f);
                return;
            }
            if (frame < 5)
            {
                const float rise = frame == 2 ? 14.f : frame == 3 ? 9.f : 7.f;
                print(ShallowCut, x, rise * .53f, w + 3, rise + 1, .73f - (frame - 2) * .17f);
                cut(false, w, rise, frame == 2 ? 1.12f : frame == 3 ? .64f : .35f);
                small = 5;
            }
        }
        if ((clip == 1 || clip == 31) && frame < 10)
        {
            const bool frost = clip == 1;
            const float fade = unit((10 - frame) * .23f);
            if (!frame)
                print(frost ? FrostPearl : SunPearl, x, y, w + 4, h + 4);
            else
            {
                print(frost ? Wave : AmberWave, x, y, w + 3, h + 2, fade, (frame - 3) * .037f);
                if (frame <= 4) print(frost ? IceHit : Ignition, x, y, w * .52f, h * .52f, (5 - frame) * .12f);
            }
            small = 24;
        }
        if (clip == 9 || clip == 39)
        {
            const int f = frame - (clip == 39);
            if (f >= 0 && f <= 13)
            {
                const float lift = unit((f - 3) * .12f);
                const float cy = y - h * .11f * lift;
                const float spread = unit((f - 1) * .36f);
                if (f < 4) print(Ignition, x, y, w + 5, h + 5, unit(1.3f - spread));
                if (f >= 1 && f <= 6) print(Bloom, x, cy, w + 2, h + 2, unit((7 - f) * .33f));
                if (f >= 2)
                {
                    print(Billow, x, cy, w + 1, h * .95f, spread * unit((11 - f) * .24f));
                    print(Ash, x, cy, w + 2, h, unit((f - 5) * .21f) * unit((14 - f) * .19f));
                }
                small = 34;
            }
        }
        if (clip == 7 && frame <= 4)
        {
            print(Flame, x, y, w * .73f, h + 3, unit((5 - frame) * .27f));
            print(DragonFlame, x, y, w + 3, h + 2, unit((5 - frame) * .26f));
            small = 18;
        }
        if (clip == 10 && frame >= 1 && frame < 13)
        {
            const float fade = unit((13 - frame) * .32f);
            print(Crown, x, y, w + 2, h + 2, fade);
            if (frame > 3) print(FireRing, x, y + h * .1f, w + 3, h * .48f, fade * .64f);
            small = 21;
        }
        if (clip == 26 && frame <= 4)
        {
            print(frame ? Vortex : SunPearl, x, h * .43f, w + 3, h * .85f + 2, 1.f);
            small = 12;
        }
        if (clip == 36 && frame < 7)
        {
            print(Portal, x, y, w + 4, h + 3, unit((7 - frame) * .48f));
            small = 8;
        }
        for (const auto& m : marks)
        {
            if (!m.ink && int(m.dots.size()) > small && small > 0) continue;
            decorate(m);
        }
    }

    void decorate(const Mark& m)
    {
        const float x = m.x(), y = m.y(), w = float(m.width()), h = float(m.height());
        const auto count = m.dots.size();
        const float fill = count / (w * h);
        const float intensity = unit(float(count) / 65);
        const auto& point = m.dots.front();
        const bool hot = point.r > point.b + 40;
        if (count < 4)
        {
            stroke(m, 1);
            return;
        }
        if (clip == 8 && count >= 20)
        {
            print(Splinters, x, y, w + 3, h + 3, 1);
            return;
        }
        if (clip == 0)
        {
            if (count >= 36 && w >= 7)
            {
                print(Heart, x, y, w + 2, h + 2, 1);
                return;
            }
            glow(x, y, std::max(w, h) * .95f, Color{ 1, .21f, .22f, .52f });
            print(Star, x, y, w + 3, h + 3, 1);
            return;
        }
        if (m.ink)
        {
            if (clip == 13)
            {
                stroke(m, 1);
                if (frame <= 1) print(Wind, x, y, w, h, .32f, pi * .44f);
                return;
            }
            if (clip == 14 || clip == 28)
            {
                if (count > 240)
                    print(RedArc, x, y, w + 2, h + 1, .98f);
                else if (count > 9)
                    print(Drop, x, y, w + 2, h + 2, .81f, pi * .12f);
                else
                    stroke(m, .94f);
            }
            else
            {
                stroke(m, count > 60 ? .22f : .94f);
                if (count > 60)
                {
                    const bool streak = w > h * 1.6f;
                    print(streak ? RedHit : Splash, x, y, w + 2, h + 2, .98f);
                }
                else if (count > 8)
                    print(Drop, x, y, w + 1, h + 1, .59f);
            }
            return;
        }
        if (clip == 30)
        {
            if (frame >= 1 && frame <= 7)
            {
                stroke(m, .09f);
                if (count > 83)
                {
                    print(Smoke, x, y, w + 1, h + 2, .67f);
                    const float appear = std::min({ 1.f, (frame - 1) * .48f, (8 - frame) * .47f });
                    print(Skull, x, y, w + 3, h + 2, appear);
                }
            }
            else
            {
                stroke(m, .72f);
                if (count > 6) print(Smoke, x, y, w + 2, h + 3, .78f);
            }
            return;
        }
        if ((clip == 21 || clip == 28) && frame < 5 && count > 130)
        {
            // Alternating light and dark halves follow the four source poses.
            if (frame == 0) print(FrostPearl, x, y, w, h, .76f);
            print(Taiji, x, y, w + 3, (h + 2) * (frame % 2 ? 1.f : -1.f), frame == 0 ? .48f : 1.f);
            return;
        }
        if (clip == 24)
        {
            print(Star, x, y, w + 3, h + 3, unit((8 - frame) * .22f));
            return;
        }
        if (clip == 36 || clip == 20 || clip == 21 || clip == 28)
        {
            if (clip == 20 && w >= 10)
            {
                print(Spiral, x, y, w + 2, h + 2, .98f, frame * .65f);
                return;
            }
            stroke(m, .67f);
            if (clip == 36 && h > 25 && w > 14)
                print(Portal, x, y, w + 3, h + 2, .89f);
            else if (w >= 14 && h >= 6)
                print(Wind, x, y, w + 1, h + 1, .63f);
            else if (count > 5)
                print(Star, x, y, w + 2, h + 2, .64f);
            return;
        }

        if ((clip == 5 || clip == 6) && h > 88)
        {
            // The bolt landing and the ice splinters share a connected run.
            Mark base;
            for (auto d : m.dots)
                if (d.y > m.b - 50) base.push(d);
            print(Lightning, x, m.t + h * .41f, std::min(32.f, w + 8), h * .9f, .95f);
            stroke(m, .92f);
            if (base.dots.size() > 115)
            {
                const float bw = float(base.width()), bh = float(base.height());
                print(Shards, base.x(), base.y(), bw, bh, .96f);
                if (clip == 6) print(Crown, base.x(), base.b - bh * .32f, bw + 3, bh * .75f, .95f);
            }
            return;
        }
        if ((clip == 3 || clip == 19 || clip == 25 || clip == 4 || clip == 44) && h > 2.7f * w && h >= 12)
        {
            stroke(m, .93f);
            print(clip == 25 ? BlueLine : GoldLine, x, y, h + 4, std::min(22.f, w + 5), .87f, pi * .5f);
            return;
        }
        if (clip == 7)
        {
            if (count > 160)
            {
                stroke(m, .4f);
                print(Flame, x, y, w + 3, h + 5, 1);
            }
            else
            {
                stroke(m, .84f);
                if (count > 10) print(Cinders, x, y, w + 3, h + 3, .88f);
            }
            return;
        }
        if (clip == 9 || clip == 39 || clip == 52)
        {
            if (clip == 52 && count > 50)
            {
                if (frame < 5)
                    print(frame < 2 ? SunPearl : Bloom, x, y, w + 2, h + 1);
                else
                {
                    for (int side : { -1, 0, 1 })
                        print(Flame, x + side * w * .34f, y + (side ? 1.f : -2.f), w * .38f, h * (side ? .89f : 1.2f));
                }
            }
            else if (count > 5)
                print(Cinders, x, y, w + 2, h + 2, .84f);
            else
                stroke(m, .9f);
            return;
        }
        if ((clip == 10 || clip == 6) && hot && count >= 20)
        {
            stroke(m, .19f);
            if (w > 20)
                print(FireRing, x, y, w + 3, h + 4, .97f);
            else
                print(Flame, x, y, w + 2, h + 2, .8f);
            return;
        }
        if (clip == 1 || clip == 31 || clip == 2 || clip == 4 || clip == 5 || clip == 6 || clip == 17)
        {
            stroke(m, count > 96 ? .08f : .56f);
            if (count > 13)
            {
                Brush brush = clip == 4 ? Spikes :
                    clip == 1           ? Wave :
                    clip == 31          ? AmberWave :
                    count > 120         ? Shards :
                                          Splinters;
                print(brush, x, y, w + 2, h + 2, (.59f + .41f * intensity) * unit(.47f + 1.9f * fill));
            }
            return;
        }
        if (fill > .56f && count > 18 && std::max(w, h) < 1.6f * std::min(w, h))
        {
            const Brush pearl = hot                         ? (point.g < 100 ? Ruby : SunPearl) :
                point.g > point.r + 18 && point.g > point.b ? Jade :
                                                              FrostPearl;
            print(pearl, x, y, w + 3, h + 3, 1);
            return;
        }
        if (clip == 8 || clip == 23 || clip == 22 || clip == 26)
        {
            stroke(m, .66f);
            if (count > 7)
            {
                Brush brush = clip == 8 ? Splinters : clip == 23 ? FrostPearl : clip == 26 ? Vortex : SunPearl;
                print(brush, x, y, w + 2, h + 2, .87f);
            }
            return;
        }
        if ((clip == 46 || clip == 49 || clip == 47) && count > 15)
        {
            stroke(m, .28f);
            float lean = 0;
            for (const auto& d : m.dots) lean += (d.x + .5f - x) * (d.y + .5f - y);
            print(clip == 47 ? IceKnife : FireBlade, x, y, lean > 0 ? -(w + 1) : w + 1, h + 2, .86f);
            return;
        }

        stroke(m, count > 95 ? .16f : .82f);
        if (count < 10) return;
        if (w > h * 2.5f)
        {
            print(hot ? Comet : IceKnife, x, y, w + 3, h + 2, .9f);
            return;
        }
        if (clip == 33 && point.g > point.r + 25)
        {
            print(Pearl, x, y, w + 3, h + 3, .98f);
            return;
        }
        if (fill > .6f && count > 36)
        {
            print(hot ? Star : Violet, x, y, w + 5, h + 5, .94f);
            return;
        }
        const bool gold = hot || clip == 27 || clip == 32 || clip == 40 || clip == 51;
        const Brush brush = clip == 18 ? Electrons :
            gold                       ? (count > 150 ? GoldHit : Burst) :
                                         (count > 65 ? IceHit : Violet);
        print(brush, x, y, w + 2, h + 2, unit(.46f + .5f * intensity));
    }
};
}

int main(int argc, char** argv)
{
    try
    {
        if (argc != 4) throw std::runtime_error("Usage: kys_effect_baker GAME MASTERS NEW_DIRECTORY");
        const fs::path game = argv[1], masters = argv[2], out = argv[3];
        const auto ids = readBinaryVector<int>((game / "resource/eft.idx").string());
        const auto raw = readBinaryVector<uint8_t>((game / "resource/eft.grp").string());
        const auto col = readBinaryVector<uint8_t>((game / "resource/mmap.col").string());
        const auto lengths = readBinaryVector<int16_t>((game / "list/effect.bin").string());
        // These brush recipes refer to this exact source choreography. The
        // runtime validates each frame independently for mod compatibility.
        if (ids.size() != 714 || lengths.size() != 64 || col.size() != 768
            || SDL_crc32(0, ids.data(), ids.size() * sizeof(int)) != 2669703620u
            || SDL_crc32(0, raw.data(), raw.size()) != 3354548268u
            || SDL_crc32(0, lengths.data(), lengths.size() * sizeof(int16_t)) != 312514634u
            || SDL_crc32(0, col.data(), col.size()) != 2458610826u)
            throw std::runtime_error("Effect recipes require the original Dragon EFT, palette and timeline");
        ResourceHandle<SDL_Palette, SDL_DestroyPalette> palette;
        palette = SDL_CreatePalette(256);
        if (!palette) throw std::runtime_error(SDL_GetError());
        std::array<SDL_Color, 256> colors{ };
        for (int i = 0; i < 256; ++i)
            colors[i] = { uint8_t(col[i * 3] * 4), uint8_t(col[i * 3 + 1] * 4), uint8_t(col[i * 3 + 2] * 4), 255 };
        SDL_SetPaletteColors(palette, colors.data(), 0, 256);
        auto sprites = decodeSprites(ids, raw, palette);
        Brushes brushes;
        brushes.load(masters / "eft-elements.png");
        brushes.load(masters / "eft-ink.png");
        brushes.load(masters / "eft-qi.png");
        if (!fs::create_directories(out)) throw std::runtime_error("Expected an empty new output path");
        int clip = 0, start = 0;
        for (int i = 0; i < int(sprites.size()); ++i)
        {
            while (clip < int(lengths.size()) && i >= start + lengths[clip]) start += lengths[clip++];
            const auto& sprite = sprites[i];
            if (!sprite.surface) throw std::runtime_error("Missing EFT record");
            const int w = sprite.surface->w, h = sprite.surface->h;
            const auto path = out / (std::to_string(i) + ".png");
            if (w == 1 && h == 1)
            {
                Raster(Scale, Scale).save(path);
                continue;
            }
            // A trailing archive record is exposable by raw ID only. Its
            // artwork is never appended to an effect.bin clip.
            Painter painter(w, h, brushes, clip, i - start);
            painter.render(segments(sprite, clip));
            painter.canvas.save(path);
        }
        return 0;
    } catch (const std::exception& e)
    {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
