// Offline 4x map animation. Keep the original crop, alpha, shadows and pivot
// fixed. The four transparent 4-by-2 sheets supply all moving brush strokes.
#include "kys_sprite.h"
#include <SDL3_image/SDL_image.h>
#include <glaze/glaze.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>

namespace tiles
{
namespace fs = std::filesystem;
using kysppc::SurfaceHandle;

struct Tile
{
    int id = -1, kind = 0;
    std::array<int, 4> mask{ };
};

struct Biomes
{
    std::vector<Tile> world, scene;
};

SurfaceHandle load(const fs::path& file)
{
    SurfaceHandle raw, image;
    raw = IMG_Load(file.string().c_str());
    if (!raw) throw std::runtime_error("Cannot load " + file.string());
    image = SDL_ConvertSurface(raw, SDL_PIXELFORMAT_RGBA32);
    if (!image) throw std::runtime_error(SDL_GetError());
    return image;
}

Uint8* pixel(SDL_Surface* image, int x, int y) { return static_cast<Uint8*>(image->pixels) + y * image->pitch + 4 * x; }

struct Point
{
    int x, y;
};

struct Sheet
{
    SurfaceHandle source;

    explicit Sheet(const fs::path& path) : source(load(path)) { }

    // Area sample in premultiplied color. A fine highlight can be narrower
    // than a destination pixel. Only blend RGB inside the original silhouette.
    template <class Inside>
    void stamp(SDL_Surface* dst, int frame, Point at, int width, float opacity, Inside inside, bool wick = false) const
    {
        const int col = frame % 4, row = frame / 4;
        const auto sx = [&](int x)
        {
            return int(std::lround((col + double(x) / width) * source->w / 4));
        };
        const auto sy = [&](int y)
        {
            return int(std::lround((row + double(y) / width) * source->h / 2));
        };
        // The flame sheets share a wick within each row.
        const int baseline = wick ? int(std::lround(width * (row ? .81 : .77))) : width / 2;
        for (int y = 0; y < width; ++y)
            for (int x = 0; x < width; ++x)
            {
                const int u = at.x + x - width / 2, v = at.y + y - baseline;
                if (u < 0 || u >= dst->w || v < 0 || v >= dst->h || !inside(u, v)) continue;
                auto* out = pixel(dst, u, v);
                if (!out[3]) continue;
                const int l = sx(x), r = sx(x + 1), t = sy(y), b = sy(y + 1);
                int alpha = 0, rgb[3]{ };
                for (int j = t; j < b; ++j)
                    for (int i = l; i < r; ++i)
                    {
                        auto* p = pixel(source, i, j);
                        alpha += p[3];
                        for (int k = 0; k < 3; ++k) rgb[k] += p[k] * p[3];
                    }
                if (!alpha) continue;
                const float weight = opacity * alpha / (255.f * (r - l) * (b - t));
                for (int k = 0; k < 3; ++k)
                    out[k] = Uint8(std::lround(std::lerp(float(out[k]), float(rgb[k]) / alpha, weight)));
            }
    }
};

// Use the original 2x list, excluding IDs which refer to other landmarks here.
bool animated(int id, bool world)
{
    if (id >= 154 && id <= 178) return true;
    if (world)
        return (id >= 180 && id <= 248) || (id >= 257 && id <= 260) || (id >= 262 && id <= 335)
            || (id >= 500 && id <= 507) || (id >= 873 && id <= 894)
            || std::ranges::contains(
                std::array{ 1367, 1377, 1378, 1379, 1388, 1391, 1397, 1400, 1404, 1417, 1423 }, id);
    return (id >= 180 && id <= 190)
        || std::ranges::contains(std::array{ 195, 197, 199, 201, 203, 206, 207, 209, 211, 213, 214, 217, 219, 221, 223,
                                     224, 227, 229, 232, 2035, 2448, 2449, 2451 },
            id);
}

struct Painter
{
    Sheet water, flame, sparkle, falls;
    SurfaceHandle masks;

    void bake(const Tile& tile, const fs::path& file, const fs::path& output)
    {
        auto base = load(file);
        const auto [mx, my, mw, mh] = tile.mask;
        if (mw && (mw != base->w || mh != base->h || mx < 0 || my < 0 || mx + mw > masks->w || my + mh > masks->h))
            throw std::runtime_error("Mismatched water mask " + file.string());
        const int id = tile.id;
        const auto wet = [&](int x, int y)
        {
            return pixel(base, x, y)[3] > 200 && (mw ? pixel(masks, mx + x, my + y)[0] : tile.kind) == 4;
        };
        const auto blue = [&](int x, int y)
        {
            auto* p = pixel(base, x, y);
            return p[2] > p[0] + 20 && p[2] + 20 > p[1];
        };
        const auto any = [](int, int)
        {
            return true;
        };
        // Choose a reproducible patch of open water, biased away from banks.
        std::minstd_rand random(id);
        std::vector<Point> ripples;
        if (id < 900)
        {
            for (int y = 2; y < base->h - 2; ++y)
                for (int x = 10; x < base->w - 10; ++x)
                    if (wet(x, y) && wet(x - 10, y) && wet(x + 10, y) && wet(x, y - 2) && wet(x, y + 2))
                        ripples.push_back({ x, y });
            if (ripples.empty()) throw std::runtime_error("No water in " + file.string());
        }
        const auto pick = random();
        for (int frame = 0; frame < 8; ++frame)
        {
            SurfaceHandle dst;
            dst = SDL_DuplicateSurface(base);
            if (!dst) throw std::runtime_error(SDL_GetError());
            if (id < 900)
            {
                const auto center = ripples[pick % ripples.size()];
                water.stamp(dst, (frame + id) % 8, center, 27 + id % 12, .64f, wet);
            }
            const auto pool = [&](std::initializer_list<Point> points, int width)
            {
                int phase = 0;
                for (auto p : points)
                {
                    water.stamp(dst, (frame + phase) % 8, p, width, .9f, blue);
                    phase += 3;
                }
            };
            const auto waterfall = [&](std::initializer_list<Point> stream)
            {
                int phase = 0;
                for (auto p : stream)
                {
                    falls.stamp(dst, (frame + phase) % 8, p, 76, .82f, blue);
                    phase += 5;
                }
            };
            switch (id)
            {
            case 1367: pool({ { 157, 242 }, { 214, 236 } }, 33); break;
            case 1377:
                waterfall({ { 290, 150 }, { 214, 256 }, { 197, 301 } });
                pool({ { 115, 363 }, { 175, 351 }, { 241, 391 }, { 199, 402 }, { 265, 373 } }, 54);
                break;
            case 1378:
                pool({ { 165, 209 }, { 278, 279 }, { 375, 104 }, { 405, 337 }, { 568, 159 }, { 639, 244 }, { 491, 289 },
                         { 423, 237 } },
                    59);
                break;
            case 1379: pool({ { 299, 138 }, { 343, 162 }, { 360, 151 } }, 44); break;
            case 1388:
                waterfall({ { 143, 229 }, { 132, 276 }, { 129, 329 }, { 108, 380 } });
                pool({ { 84, 419 } }, 29);
                break;
            case 1391: pool({ { 118, 155 } }, 30); break;
            case 1397: pool({ { 141, 171 }, { 239, 119 }, { 247, 185 }, { 316, 155 } }, 40); break;
            case 1400: pool({ { 375, 320 }, { 403, 310 } }, 36); break;
            case 1404:
                waterfall({ { 288, 201 }, { 302, 243 }, { 324, 292 } });
                pool({ { 350, 355 }, { 413, 365 }, { 374, 387 } }, 44);
                break;
            case 1417:
                waterfall({ { 241, 145 }, { 265, 229 }, { 267, 263 } });
                pool({ { 258, 312 }, { 299, 296 } }, 40);
                break;
            case 1423: pool({ { 211, 255 }, { 263, 244 }, { 308, 258 } }, 49); break;
            case 2035:
                sparkle.stamp(dst, frame, { 66, 78 }, 44, 1, any);
                sparkle.stamp(dst, (frame + 3) % 8, { 111, 84 }, 35, .94f, any);
                sparkle.stamp(dst, (frame + 5) % 8, { 81, 99 }, 25, .91f, any);
                break;
            case 2448: flame.stamp(dst, frame, { 10, 33 }, 31, 1, any, true); break;
            case 2449: flame.stamp(dst, frame, { 46, 32 }, 31, 1, any, true); break;
            case 2451: flame.stamp(dst, frame, { 44, 26 }, 28, 1, any, true); break;
            }
            auto path = output / (std::to_string(id) + "_" + std::to_string(frame) + ".png");
            if (!IMG_SavePNG(dst, path.string().c_str())) throw std::runtime_error(SDL_GetError());
        }
    }
};
}    // namespace tiles

int main(int argc, char** argv)
{
    using namespace tiles;
    try
    {
        if (argc != 4) throw std::runtime_error("Usage: kys_tile_baker GAME SHEETS NEW_DIRECTORY");
        const fs::path game = argv[1], sheets = argv[2], output = argv[3];
        Biomes kit;
        std::ifstream file(game / "biomes/biome.json");
        std::string json(std::istreambuf_iterator<char>{ file }, { });
        if (glz::read<glz::opts{ .error_on_unknown_keys = false }>(kit, json))
            throw std::runtime_error("Invalid biome.json");
        Painter paint{ Sheet(sheets / "water.png"), Sheet(sheets / "flame.png"), Sheet(sheets / "sparkle.png"),
            Sheet(sheets / "falls.png"), load(game / "biomes/masks.webp") };
        if (!fs::create_directories(output)) throw std::runtime_error("Use a new output directory");
        for (const bool world : { true, false })
        {
            const auto* group = world ? "mmap" : "smap";
            fs::create_directory(output / group);
            int count = 0;
            for (const auto& tile : world ? kit.world : kit.scene)
                if (animated(tile.id, world))
                {
                    paint.bake(tile, game / "resource" / group / (std::to_string(tile.id) + ".webp"), output / group);
                    ++count;
                }
            std::cout << group << " " << count << " sequences\n";
        }
        return 0;
    } catch (const std::exception& e)
    {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
