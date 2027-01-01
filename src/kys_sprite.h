#pragma once
#include "kys_palette.h"
#include "kys_map_rendering.h"

namespace kysppc
{
// Keep the palette shared by decoded INDEX8 surfaces. Returns true on a color change.
bool updateSpritePalette(PaletteHandle& palette, const DosPalette& colors);
SpriteGroup decodeSprites(std::span<const int> offsets, std::span<const uint8_t> bytes, SDL_Palette* palette,
    SDL_Surface* (*loadRaster)(const char*, int) = nullptr);
}
