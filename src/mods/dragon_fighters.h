#pragma once
#include "kys_sprite.h"
#include "kys_battle_image.h"
#include <string_view>

namespace kysppc::mods
{
std::string_view dragonFighterVariant(const BattleActorImage& image);
// Adjust only decoded, recognized Dragon RLE poses. The archives stay intact.
void alignDragonFighters(std::string_view bank, std::span<const int> ends, std::span<const uint8_t> bytes,
                         SpriteGroup& sprites, int firstStance, int stanceEnd);
}
