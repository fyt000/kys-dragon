// Register Reimagined's published, calibrated poses on the Dragon 36 x 18 grid.
// Produce complete four-facing PNGs so other engines need no mirror support.
#include "kys_bands.h"
#include "kys_sprite.h"
#include <SDL3_image/SDL_image.h>
#include <cmath>
#include <iostream>
#include <string>
#include <vector>

namespace
{
using namespace kysppc;
constexpr int density = 4;

struct Job
{
    int pose{};
    double x{}, y{}, scale{};
    bool mirror{};
    int dx{}, dy{};
    std::string error;

    void render(int id)
    {
        const std::string name = std::to_string(pose) + ".webp";
        SurfaceHandle raw, source, target;
        raw = IMG_Load(name.c_str());
        if (!raw || raw->w > 2048 || raw->h > 2048)
            throw std::runtime_error("Invalid fighter input " + name);
        source = SDL_ConvertSurface(raw, SDL_PIXELFORMAT_RGBA32);
        if (!source) throw std::runtime_error(SDL_GetError());
        // Keep the complete alpha footprint including the painted weapon trail.
        auto pixel = [&](int u, int v) {
            return static_cast<const uint8_t*>(source->pixels) + source->pitch * v + 4 * u;
        };
        int left = raw->w, top = raw->h, right = 0, bottom = 0;
        for (int v = 0; v < raw->h; ++v)
            for (int u = 0; u < raw->w; ++u)
                if (pixel(u,v)[3])
                {
                    left = std::min(left,u);
                    top = std::min(top,v);
                    right = std::max(right,u+1);
                    bottom = std::max(bottom,v+1);
                }
        if (left >= right || top >= bottom) throw std::runtime_error("Empty fighter input " + name);

        // Align the *pivot* to an integer game unit, not the trimmed image edge.
        auto edge = [&](double distance) { return int(std::ceil((distance + 1.) * scale / density)); };
        dx = edge(x - left);
        dy = edge(y - top);
        const int w = (dx + edge(right - x)) * density;
        const int h = (dy + edge(bottom - y)) * density;
        target = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_RGBA32);
        if (!target) throw std::runtime_error(SDL_GetError());
        auto channel = [](double value) { return uint8_t(std::clamp(value + .5, 0., 255.)); };
        for (int j = 0; j < h; ++j)
        {
            auto* row = static_cast<uint8_t*>(target->pixels) + j * target->pitch;
            const double v = (j + .5 - dy*density) / scale + y - .5;
            const int v0 = int(std::floor(v));
            for (int i = 0; i < w; ++i)
            {
                const double u = (i + .5 - dx*density) / scale + x - .5;
                const int u0 = int(std::floor(u));
                // Interpolate premultiplied color to avoid a black fringe on
                // light terrain. Return straight alpha for the portable pack.
                double rgb[3]{}, alpha = 0;
                for (int b = 0; b <= 1; ++b)
                    for (int a = 0; a <= 1; ++a)
                    {
                        if (unsigned(u0+a) >= unsigned(raw->w) || unsigned(v0+b) >= unsigned(raw->h)) continue;
                        const auto* p = pixel(u0+a,v0+b);
                        const double weight = p[3] * (a ? u-u0 : 1-(u-u0)) * (b ? v-v0 : 1-(v-v0));
                        alpha += weight;
                        for (int k = 0; k < 3; ++k) rgb[k] += p[k]*weight;
                    }
                auto* dest = row + 4 * (mirror ? w-1-i : i);
                dest[3] = channel(alpha);
                for (int k = 0; k < 3; ++k) dest[k] = dest[3] ? channel(rgb[k]/alpha) : 0;
            }
        }
        if (mirror) dx = w/density - dx;
        if (!IMG_SavePNG(target, (std::to_string(id) + ".png").c_str())) throw std::runtime_error(SDL_GetError());
    }
};
}

int main()
{
    std::vector<Job> jobs;
    Job job;
    while (std::cin >> job.pose)
    {
        if (!(std::cin >> job.x >> job.y >> job.scale >> job.mirror) || job.pose < 0
            || !(std::abs(job.x) <= 4096 && std::abs(job.y) <= 4096 && job.scale >= .5 && job.scale <= 2))
            return 1;
        jobs.push_back(job);
    }
    if (!std::cin.eof() || jobs.empty()) return 1;
    rasterBands(int(jobs.size()), 4, [&](int begin, int end) {
        for (int i = begin; i < end; ++i)
        {
            try { jobs[i].render(i); }
            catch (const std::exception& e) { jobs[i].error = e.what(); }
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
