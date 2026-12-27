#pragma once
#include "kys_sprite.h"
#include <string_view>

namespace kysppc::mods
{
// Adjust only decoded, recognized Dragon RLE poses. The archives stay intact.
void alignDragonFighters(std::string_view bank, std::span<const int> ends, std::span<const uint8_t> bytes,
                         SpriteGroup& sprites, int firstStance, int stanceEnd);
}
