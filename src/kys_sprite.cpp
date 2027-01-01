#include "kys_sprite.h"
#include <kys/map_effects/pixels.hpp>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <stdexcept>

namespace kysppc
{
bool updateSpritePalette(PaletteHandle& palette, const DosPalette& colors)
{
    std::array<SDL_Color, paletteColorCount> rgba;
    std::ranges::transform(colors, rgba.begin(),
        [](DosColor color) -> SDL_Color
        {
            return { uint8_t(color.r * DosColor::scale), uint8_t(color.g * DosColor::scale),
                uint8_t(color.b * DosColor::scale), 255 };
        });
    if (!palette || palette->ncolors != paletteColorCount)
    {
        palette = SDL_CreatePalette(paletteColorCount);
        if (!palette) throw std::runtime_error(SDL_GetError());
    }
    else if (std::memcmp(rgba.data(), palette->colors, sizeof(rgba)) == 0)
        return false;
    if (!SDL_SetPaletteColors(palette, rgba.data(), 0, paletteColorCount)) throw std::runtime_error(SDL_GetError());
    return true;
}

SpriteGroup decodeSprites(std::span<const int> offsets, std::span<const uint8_t> bytes, SDL_Palette* palette,
    SDL_Surface* (*loadRaster)(const char*, int))
{
    static std::atomic<uint64_t> nextSpriteId{ 0 };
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
        if (end == begin) { continue; }
        // PNG records stay PNG images. Only RLE records use the indexed palette.
        if (end - begin >= 8 && std::memcmp(bytes.data() + begin, "\x89PNG\r\n\x1a\n", 8) == 0)
        {
            if (!loadRaster) { throw std::runtime_error("PNG sprite needs an image decoder"); }
            SurfaceHandle source;
            source = loadRaster(reinterpret_cast<const char*>(bytes.data() + begin), int(end - begin));
            if (!source) { throw std::runtime_error(SDL_GetError()); }
            sprite.surface = SDL_ConvertSurface(source, SDL_PIXELFORMAT_ARGB8888);
            if (!sprite.surface) { throw std::runtime_error(SDL_GetError()); }
            sprite.id = ++nextSpriteId;
            sprite.coverage.resize(size_t(sprite.surface->w) * sprite.surface->h);
            for (int y = 0; y < sprite.surface->h; ++y)
            {
                const auto* row = maps::argbRow(sprite.surface, y);
                for (int x = 0; x < sprite.surface->w; ++x)
                {
                    sprite.coverage[y * sprite.surface->w + x] = (row[x] >> 24) != 0;
                }
            }
            begin = end;
            continue;
        }
        if (end - begin < 8) { throw std::runtime_error("Truncated sprite header"); }
        int16_t header[4];
        std::memcpy(header, bytes.data() + begin, sizeof(header));
        const int width = header[0], height = header[1];
        sprite.anchorX = header[2];
        sprite.anchorY = header[3];
        size_t cursor = begin + 8;
        begin = end;
        if (width <= 0 || height <= 0) { continue; }
        sprite.surface = SDL_CreateSurface(width, height, SDL_PIXELFORMAT_INDEX8);
        if (!sprite.surface || !SDL_SetSurfacePalette(sprite.surface, palette))
        {
            throw std::runtime_error(SDL_GetError());
        }
        sprite.id = ++nextSpriteId;
        SDL_FillSurfaceRect(sprite.surface, nullptr, 0);
        sprite.coverage.resize(static_cast<size_t>(width) * height);
        for (int y = 0; y < height; ++y)
        {
            if (cursor >= end) { throw std::runtime_error("Truncated sprite row"); }
            const size_t next = cursor + 1 + bytes[cursor];
            ++cursor;
            if (next > end) { throw std::runtime_error("Truncated sprite runs"); }
            int x = 0;
            while (cursor < next)
            {
                x += bytes[cursor++];
                // Some RLE rows finish with a transparent skip.
                if (cursor == next) { break; }
                const int count = bytes[cursor++];
                if (cursor + count > next || x + count > width) { throw std::runtime_error("Invalid sprite run"); }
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
}
