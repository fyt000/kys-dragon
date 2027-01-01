// Register calibrated poses and private redraw sheets on the Dragon 36 x 18 grid.
// Produce complete four-facing PNGs so other engines need no mirror support.
#include <kys/map_effects/bands.hpp>
#include "kys_sprite.h"
#include <SDL3_image/SDL_image.h>
#include <array>
#include <cmath>
#include <iostream>
#include <string>
#include <vector>

namespace
{
using namespace kysppc;
constexpr int density = 4;

SurfaceHandle load(const std::string& name, int limit)
{
    SurfaceHandle raw, source;
    raw = IMG_Load(name.c_str());
    if (!raw || raw->w > limit || raw->h > limit) throw std::runtime_error("Invalid fighter input " + name);
    source = SDL_ConvertSurface(raw, SDL_PIXELFORMAT_RGBA32);
    if (!source) throw std::runtime_error(SDL_GetError());
    return source;
}

struct Color
{
    double rgb[3]{ }, alpha{ };
};

struct Layer
{
    double x{ }, y{ }, scale{ };
    SDL_Rect rect{ };
    const SDL_Surface* image{ };
    int cutoff{ }, taps{ 1 };

    const uint8_t* pixel(int u, int v) const
    { return static_cast<const uint8_t*>(image->pixels) + image->pitch * v + 4 * u; }

    // Anchor the integer game units at the pose root, independently of trimming.
    SDL_Rect bounds(bool checkMargins = false) const
    {
        int left = image->w, top = image->h, right = 0, bottom = 0;
        for (int v = rect.y; v < rect.y + rect.h; ++v)
            for (int u = rect.x; u < rect.x + rect.w; ++u)
                if (pixel(u, v)[3] > cutoff)
                {
                    left = std::min(left, u);
                    top = std::min(top, v);
                    right = std::max(right, u + 1);
                    bottom = std::max(bottom, v + 1);
                }
        if (left >= right || top >= bottom) throw std::runtime_error("Empty fighter layer");
        if (checkMargins && (left == rect.x || top == rect.y || right == rect.x + rect.w || bottom == rect.y + rect.h))
            throw std::runtime_error("Body touches its cell boundary");
        auto edge = [&](double distance)
        {
            return int(std::ceil((distance + 1.) * scale / density));
        };
        const int dx = edge(x - left), dy = edge(y - top);
        return { -dx, -dy, dx + edge(right - x), dy + edge(bottom - y) };
    }

    // Interpolate premultiplied colors. A shrinking sheet also needs a small
    // area filter so the subpixel edge of a thin blade won't break apart.
    Color sample(double px, double py) const
    {
        Color color;
        for (int sy = 0; sy < taps; ++sy)
            for (int sx = 0; sx < taps; ++sx)
            {
                const double u = (px + (sx + .5) / taps) / scale + x - .5;
                const double v = (py + (sy + .5) / taps) / scale + y - .5;
                const int u0 = int(std::floor(u)), v0 = int(std::floor(v));
                for (int b = 0; b <= 1; ++b)
                    for (int a = 0; a <= 1; ++a)
                    {
                        if (unsigned(u0 + a - rect.x) >= unsigned(rect.w)
                            || unsigned(v0 + b - rect.y) >= unsigned(rect.h))
                            continue;
                        const auto* p = pixel(u0 + a, v0 + b);
                        if (p[3] <= cutoff) continue;
                        const double weight
                            = p[3] * (a ? u - u0 : 1 - (u - u0)) * (b ? v - v0 : 1 - (v - v0)) / (taps * taps);
                        color.alpha += weight;
                        for (int k = 0; k < 3; ++k) color.rgb[k] += p[k] * weight;
                    }
            }
        return color;
    }

    bool valid() const { return std::abs(x) <= 8192 && std::abs(y) <= 8192 && scale >= .125 && scale <= 2; }
};

struct Job
{
    int pose{ }, fx{ -1 }, flash{ };
    std::array<int, 4> outline{ };
    Layer body, trail;
    bool mirror{ }, behind{ };
    int dx{ }, dy{ };
    std::string error;

    // An aura drawn around a different costume leaves a second silhouette.
    // Dilate this pose's resampled alpha, with a bright rim and soft halo.
    // The separable Gaussian maximum preserves narrow weapons and fingers.
    std::vector<float> aura(int w, int h) const
    {
        std::vector<float> mask(w * h), tmp(w * h);
        for (int j = 0; j < h; ++j)
            for (int i = 0; i < w; ++i)
                mask[j * w + i] = float(body.sample(i - dx * density, j - dy * density).alpha / 255.);
        const auto spread = [&](int lines, int length, int pitch, int step)
        {
            constexpr float weight[]{ 1, .94f, .8f, .61f, .41f, .25f, .14f, .066f, .029f, .011f };
            for (int line = 0; line < lines; ++line)
                for (int i = 0; i < length; ++i)
                {
                    const int index = line * pitch + i * step;
                    float a = mask[index];
                    for (int n = 1; n < int(std::size(weight)) && a < weight[n]; ++n)
                    {
                        if (i >= n) a = std::max(a, mask[index - n * step] * weight[n]);
                        if (i + n < length) a = std::max(a, mask[index + n * step] * weight[n]);
                    }
                    tmp[index] = a;
                }
            mask.swap(tmp);
        };
        spread(h, w, w, 1);
        spread(w, h, 1, w);
        return mask;
    }

    void render(int id, const SDL_Surface* sheet, bool portrait)
    {
        SurfaceHandle raw, effect, target;
        if (portrait)
        {
            raw = load("input" + std::to_string(pose), 8192);
            sheet = raw;
        }
        if (sheet)
        {
            body.image = sheet;
            if (body.scale < .85) body.taps = int(std::ceil(1 / body.scale));
            const auto& r = body.rect;
            if (r.w <= 0 || r.h <= 0 || r.x < 0 || r.y < 0 || r.x > sheet->w - r.w || r.y > sheet->h - r.h)
                throw std::runtime_error("Invalid sprite cell");
        }
        else
        {
            raw = load(std::to_string(pose) + ".webp", 2048);
            body.image = raw;
            body.rect = { 0, 0, raw->w, raw->h };
        }
        // Portraits share one 60-unit square. Their registration point is
        // the center of the bottom edge, including any intentional padding.
        SDL_Rect bounds = portrait ? SDL_Rect{ -30, -60, 60, 60 } : body.bounds(sheet != nullptr);
        if (outline[3])
        {
            bounds.x -= 3;
            bounds.y -= 3;
            bounds.w += 6;
            bounds.h += 6;
        }
        if (fx >= 0)
        {
            effect = load("fx" + std::to_string(fx) + ".png", 2048);
            if (trail.scale < .85) trail.taps = int(std::ceil(1 / trail.scale));
            trail.image = effect;
            trail.rect = { 0, 0, effect->w, effect->h };
            const auto extra = trail.bounds();
            SDL_Rect combined;
            if (!SDL_GetRectUnion(&bounds, &extra, &combined)) throw std::runtime_error(SDL_GetError());
            bounds = combined;
        }
        dx = -bounds.x;
        dy = -bounds.y;
        const int w = bounds.w * density, h = bounds.h * density;
        if (w > 4096 || h > 4096) throw std::runtime_error("Oversized pose");
        target = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_RGBA32);
        if (!target) throw std::runtime_error(SDL_GetError());
        const auto mask = outline[3] ? aura(w, h) : std::vector<float>{ };
        auto channel = [](double value)
        {
            return uint8_t(std::clamp(value + .5, 0., 255.));
        };
        for (int j = 0; j < h; ++j)
        {
            auto* row = static_cast<uint8_t*>(target->pixels) + j * target->pitch;
            for (int i = 0; i < w; ++i)
            {
                const int u = i - dx * density, v = j - dy * density;
                Color color = body.sample(u, v);
                // A white silhouette on a hit tick must follow this body,
                // even when the historical FX includes a different costume.
                if (flash)
                    for (auto& c : color.rgb) c += (255 * color.alpha - c) * flash / 255.;
                if (outline[3])
                {
                    const double edge = mask[j * w + i];
                    const double light = std::max(0., (edge - .5) * 1.8);
                    const double alpha = (1 - color.alpha / 255) * outline[3] * edge;
                    for (int k = 0; k < 3; ++k) color.rgb[k] += (outline[k] + (255 - outline[k]) * light) * alpha;
                    color.alpha += alpha;
                }
                if (fx >= 0)
                {
                    auto over = trail.sample(u, v);
                    if (behind) std::swap(over, color);
                    const double through = 1 - over.alpha / 255;
                    color.alpha = over.alpha + color.alpha * through;
                    for (int k = 0; k < 3; ++k) color.rgb[k] = over.rgb[k] + color.rgb[k] * through;
                }
                // The portable pack uses straight alpha.
                auto* dest = row + 4 * (mirror ? w - 1 - i : i);
                dest[3] = channel(color.alpha);
                for (int k = 0; k < 3; ++k) dest[k] = dest[3] ? channel(color.rgb[k] / color.alpha) : 0;
            }
        }
        if (mirror) dx = w / density - dx;
        if (!IMG_SavePNG(target, (std::to_string(id) + ".png").c_str())) throw std::runtime_error(SDL_GetError());
    }
};
}

int main(int argc, char** argv)
{
    SurfaceHandle sheet;
    const bool portraits = argc == 2 && std::string(argv[1]) == "--portraits";
    if (argc == 2 && std::string(argv[1]) == "--sheet")
    {
        try
        {
            sheet = load("sheet.png", 8192);
        } catch (const std::exception& e)
        {
            std::cerr << e.what() << '\n';
            return 1;
        }
    }
    else if (argc != 1 && !portraits)
        return 1;
    std::vector<Job> jobs;
    Job job;
    while (std::cin >> job.pose)
    {
        auto& b = job.body;
        if (!(std::cin >> b.x >> b.y >> b.scale >> job.mirror) || job.pose < 0 || !b.valid()) return 1;
        if (portraits)
        {
            if (!(std::cin >> b.rect.x >> b.rect.y >> b.rect.w >> b.rect.h >> b.cutoff) || b.cutoff < 0
                || b.cutoff > 254)
                return 1;
        }
        else if (sheet)
        {
            auto& t = job.trail;
            for (auto& c : job.outline)
                if (!(std::cin >> c) || c < 0 || c > 255) return 1;
            if (!(std::cin >> b.rect.x >> b.rect.y >> b.rect.w >> b.rect.h >> b.cutoff >> job.flash >> job.behind
                    >> job.fx)
                || job.flash < 0 || job.flash > 255 || b.cutoff < 0 || b.cutoff > 254 || job.fx < -1)
                return 1;
            if (job.fx >= 0 && (!(std::cin >> t.x >> t.y >> t.scale) || !t.valid())) return 1;
        }
        jobs.push_back(job);
    }
    if (!std::cin.eof() || jobs.empty()) return 1;
    maps::rasterBands(int(jobs.size()), 4,
        [&](int begin, int end)
        {
            for (int i = begin; i < end; ++i)
            {
                try
                {
                    jobs[i].render(i, sheet, portraits);
                } catch (const std::exception& e) { jobs[i].error = e.what(); }
            }
        });
    for (const auto& result : jobs)
    {
        if (!result.error.empty())
        {
            std::cerr << result.error << '\n';
            return 1;
        }
        std::cout << result.dx << ' ' << result.dy << '\n';
    }
}
